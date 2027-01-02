/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_console.cpp Console commands of the power grid, used by headless tests and scenario creation.
 * Results are printed to the console and to the "grid" debug category (run with -d grid=4).
 */

#include "../stdafx.h"
#include "../core/format.hpp"
#include "../console_func.h"
#include "../console_internal.h"
#include "../command_func.h"
#include "../company_base.h"
#include "../company_func.h"
#include "../core/backup_type.hpp"
#include "../landscape_cmd.h"
#include "../object_cmd.h"
#include "../object_map.h"
#include "../object_base.h"
#include "../town.h"
#include "../map_func.h"
#include "../tile_map.h"
#include "../debug.h"
#include "../core/string_consumer.hpp"
#include "../timer/timer_game_economy.h"
#include "grid.h"
#include "grid_cmd.h"
#include "grid_console.h"
#include "grid_events.h"
#include "../network/network.h"
#include "grid_sim.h"
#include "grid_planner.h"
#include "grid_planner_cmd.h"
#include "grid_prices.h"
#include "../industry.h"
#include "../misc_cmd.h"
#include "../story_base.h"
#include "../goal_base.h"
#include "../economy_func.h"
#include "../gui.h"
#include "../goal_gui.h"
#include "../help_gui.h"
#include "../news_gui.h"
#include "../window_func.h"
#include "../viewport_func.h"
#include "grid_gui.h"
#include "grid_line_types.h"
#include "grid_news.h"
#include "../graph_gui.h"
#include "../company_gui.h"

#include "../table/strings.h"

#include "../safeguards.h"

/**
 * Console hook for test commands that change the game state outside the command system:
 * they would desynchronise a network game.
 * @param echo Print an error when disallowed.
 * @return Whether the command may run.
 */
ConsoleHookResult ConHookGridNoNetwork(bool echo)
{
	if (_networking) {
		if (echo) IConsolePrint(CC_ERROR, "This OpenGTD test command is forbidden in multiplayer.");
		return ConsoleHookResult::Disallow;
	}
	return ConsoleHookResult::Allow;
}

/**
 * Print a line to the console and to the grid debug log.
 * @param text Text to print.
 */
void GridConsoleReport(const std::string &text)
{
	IConsolePrint(CC_DEFAULT, text);
	Debug(Facility::Grid, Severity::Info, "{}", text);
}

/**
 * Give a company the money of the test console commands: enough to build anything the tests
 * need, far below the range where money overflows in the windows (decision 75).
 * @param company Company.
 */
void GridGiveTestMoney(CompanyID company)
{
	Company *c = Company::GetIfValid(company);
	if (c != nullptr) c->money = std::max<Money>(c->money, GRID_TEST_MONEY);
}

/**
 * Build a structure on the first suitable tile around a centre.
 * @param centre Centre tile.
 * @param type Object type.
 * @param radius Search radius.
 * @return The tile where it was built, or INVALID_TILE.
 */
TileIndex GridConsoleBuildNear(TileIndex centre, ObjectType type, uint radius)
{
	for (uint r = 0; r <= radius; r++) {
		for (int dx = -static_cast<int>(r); dx <= static_cast<int>(r); dx++) {
			for (int dy = -static_cast<int>(r); dy <= static_cast<int>(r); dy++) {
				if (std::max(std::abs(dx), std::abs(dy)) != static_cast<int>(r)) continue;
				TileIndex t = TileAddWrap(centre, dx, dy);
				if (t == INVALID_TILE) continue;
				if (Command<Commands::BuildObject>::Do({DoCommandFlag::Execute, DoCommandFlag::Auto}, t, type, 0).Succeeded()) return t;
			}
		}
	}
	return INVALID_TILE;
}

extern Company *DoStartupNewCompany(bool is_ai, CompanyID company);

/** @copydoc IConsoleCmdProc */
static bool ConGridCompany(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Create a player company and make it the local company (for headless tests). Usage: 'gtd_company'.");
		return true;
	}
	if (!Company::IsValidID(_local_company)) {
		Company *c = Company::IsValidID(CompanyID::Begin()) ? Company::Get(CompanyID::Begin()) : DoStartupNewCompany(false, CompanyID::Invalid());
		SetLocalCompany(c->index);
	}
	GridConsoleReport(fmt::format("GTD_COMPANY {}", _local_company.base()));
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridHash(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Print a hash of the power grid state. Usage: 'gtd_hash'.");
		return true;
	}
	uint structures = 0;
	for (const Object *o : Object::Iterate()) {
		if (IsGridObjectType(o->type)) structures++;
	}
	GridConsoleReport(fmt::format("GTD_HASH {:016x} spans={} structures={} date={}", GridStateHash(), GridSpan::GetNumItems(), structures, TimerGameEconomy::date.base()));
	return true;
}

/**
 * Self test of building and demolishing grid structures and lines as the local company.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridSelfTestInner()
{
	GridGiveTestMoney(_local_company);

	/* Find the largest town as a starting point. */
	const Town *town = nullptr;
	for (const Town *t : Town::Iterate()) {
		if (town == nullptr || t->cache.population > town->cache.population) town = t;
	}

	size_t spans_before = GridSpan::GetNumItems();
	TileIndex sub_a = GridConsoleBuildNear(TileAddWrap(town->xy, 6, 6) != INVALID_TILE ? TileAddWrap(town->xy, 6, 6) : town->xy, OBJECT_SUBSTATION, 8);
	if (sub_a == INVALID_TILE) return "could not build substation A";

	/* Walk away from the town building pylons every 6 tiles and connecting them. */
	std::vector<TileIndex> chain = { sub_a };
	for (int i = 1; i <= 4; i++) {
		TileIndex target = TileAddWrap(sub_a, 6 * i, 0);
		if (target == INVALID_TILE) target = TileAddWrap(sub_a, -6 * i, 0);
		if (target == INVALID_TILE) return "map too small";
		TileIndex p = GridConsoleBuildNear(target, i == 4 ? OBJECT_SUBSTATION : OBJECT_PYLON, 2);
		if (p == INVALID_TILE) return fmt::format("could not build structure {}", i);
		if (Command<Commands::BuildPowerLine>::Do(DoCommandFlag::Execute, chain.back(), p, GridLineType::Standard).Failed()) return fmt::format("could not build span {}", i);
		chain.push_back(p);
	}
	if (GridSpan::GetNumItems() != spans_before + 4) return "wrong span count after building";

	/* Invalid spans must be refused. */
	if (Command<Commands::BuildPowerLine>::Do(DoCommandFlag::Execute, chain[0], chain[1], GridLineType::Standard).Succeeded()) return "duplicate span accepted";
	if (Command<Commands::BuildPowerLine>::Do(DoCommandFlag::Execute, chain[0], chain[4], GridLineType::Standard).Succeeded()) return "too long span accepted";

	/* Demolishing a pylon removes its two spans. */
	if (Command<Commands::LandscapeClear>::Do(DoCommandFlag::Execute, chain[2]).Failed()) return "could not demolish pylon";
	if (GridSpan::GetNumItems() != spans_before + 2) return "spans not removed with pylon";
	if (FindGridSpan(chain[1], chain[2]) != nullptr || FindGridSpan(chain[2], chain[3]) != nullptr) return "dangling span";

	/* Rebuild the pylon and reconnect. */
	if (Command<Commands::BuildObject>::Do(DoCommandFlag::Execute, chain[2], OBJECT_PYLON, 0).Failed()) return "could not rebuild pylon";
	if (Command<Commands::BuildPowerLine>::Do(DoCommandFlag::Execute, chain[1], chain[2], GridLineType::Standard).Failed()) return "could not rebuild span 2";
	if (Command<Commands::BuildPowerLine>::Do(DoCommandFlag::Execute, chain[2], chain[3], GridLineType::Standard).Failed()) return "could not rebuild span 3";

	/* Removing a single span. */
	if (Command<Commands::RemovePowerLine>::Do(DoCommandFlag::Execute, chain[3], chain[4]).Failed()) return "could not remove span";
	if (Command<Commands::BuildPowerLine>::Do(DoCommandFlag::Execute, chain[3], chain[4], GridLineType::Standard).Failed()) return "could not rebuild span 4";
	if (GridSpan::GetNumItems() != spans_before + 4) return "wrong final span count";


	return {};
}

/**
 * Run the self test as the local company.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridSelfTest()
{
	if (!Company::IsValidID(_local_company)) return "no local company";
	if (Town::GetNumItems() == 0) return "no towns";

	Backup<CompanyID> cur_company(_current_company, _local_company);
	std::string result = GridSelfTestInner();
	cur_company.Restore();
	return result;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridSelfTest(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Build and demolish a test power line near the largest town. Usage: 'gtd_selftest'.");
		return true;
	}
	std::string result = GridSelfTest();
	GridConsoleReport(result.empty() ? "GTD_SELFTEST PASS" : "GTD_SELFTEST FAIL " + result);
	return true;
}

/**
 * Build a line of pylons and spans between two structures, roughly straight.
 * @param from Start structure.
 * @param to End structure.
 * @param type Line type of the spans.
 * @return Empty string on success, else the reason.
 */
std::string GridConsoleConnect(TileIndex from, TileIndex to, GridLineType type)
{
	const uint max_span = GetGridLineTypeSpec(type).max_span;
	const int step = std::min<int>(8, max_span - 2);
	TileIndex prev = from;
	for (int guard = 0; guard < 64; guard++) {
		if (GetGridSpanDistance(prev, to) <= max_span) {
			if (Command<Commands::BuildPowerLine>::Do(DoCommandFlag::Execute, prev, to, type).Failed()) return "final span failed";
			return {};
		}
		/* Next pylon about 8 tiles towards the target. */
		int dx = static_cast<int>(TileX(to)) - static_cast<int>(TileX(prev));
		int dy = static_cast<int>(TileY(to)) - static_cast<int>(TileY(prev));
		int dist = std::max(std::abs(dx), std::abs(dy));
		TileIndex target = TileXY(TileX(prev) + dx * step / dist, TileY(prev) + dy * step / dist);
		TileIndex p = INVALID_TILE;
		for (uint r = 0; r <= 2 && p == INVALID_TILE; r++) {
			for (int ox = -static_cast<int>(r); ox <= static_cast<int>(r) && p == INVALID_TILE; ox++) {
				for (int oy = -static_cast<int>(r); oy <= static_cast<int>(r) && p == INVALID_TILE; oy++) {
					TileIndex t = TileAddWrap(target, ox, oy);
					if (t == INVALID_TILE || GetGridSpanDistance(prev, t) > max_span) continue;
					if (Command<Commands::BuildObject>::Do({DoCommandFlag::Execute, DoCommandFlag::Auto}, t, OBJECT_PYLON, 0).Succeeded()) p = t;
				}
			}
		}
		if (p == INVALID_TILE) return "no pylon site";
		if (Command<Commands::BuildPowerLine>::Do(DoCommandFlag::Execute, prev, p, type).Failed()) return "span failed";
		prev = p;
	}
	return "too long";
}

/**
 * Connect the power station closest to the largest town to that town.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridBuildTestInner(bool free_money = true)
{
	if (free_money) GridGiveTestMoney(_local_company);
	const Town *town = nullptr;
	const Industry *station = nullptr;
	if (free_money) {
		for (const Town *t : Town::Iterate()) {
			if (town == nullptr || t->cache.population > town->cache.population) town = t;
		}
		for (const Industry *ind : Industry::Iterate()) {
			if (!GridIsPowerStation(ind)) continue;
			if (station == nullptr || DistanceManhattan(ind->location.tile, town->xy) < DistanceManhattan(station->location.tile, town->xy)) station = ind;
		}
	} else {
		/* Paying normal prices, like a player: the closest power station and town of at least 500 inhabitants. */
		uint best = UINT_MAX;
		for (const Town *t : Town::Iterate()) {
			if (t->cache.population < 500) continue;
			for (const Industry *ind : Industry::Iterate()) {
				if (!GridIsPowerStation(ind)) continue;
				uint d = DistanceManhattan(ind->location.tile, t->xy);
				if (d < best) {
					best = d;
					town = t;
					station = ind;
				}
			}
		}
	}
	if (town == nullptr) return "no town";
	if (station == nullptr) return "no power station on the map";

	TileIndex s1 = GridConsoleBuildNear(TileAddXY(station->location.tile, station->location.w / 2, station->location.h / 2), OBJECT_SUBSTATION, 6);
	if (s1 == INVALID_TILE) return "no substation site at the power station";
	TileIndex s2 = GridConsoleBuildNear(town->xy, OBJECT_SUBSTATION, 8);
	if (s2 == INVALID_TILE) return "no substation site in the town";
	std::string r = GridConsoleConnect(s1, s2);
	if (!r.empty()) return r;
	GridConsoleReport(fmt::format("GTD_BUILDTEST station={} town={} pop={} s1={} s2={} distance={}", station->index.base(), town->index.base(), town->cache.population, s1.base(), s2.base(), DistanceMax(s1, s2)));
	return {};
}

/** @copydoc IConsoleCmdProc */
static bool ConGridBuildTest(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Connect the power station closest to the largest town with that town. Usage: 'gtd_buildtest'.");
		return true;
	}
	std::string result;
	if (!Company::IsValidID(_local_company)) {
		result = "no local company";
	} else {
		Backup<CompanyID> cur_company(_current_company, _local_company);
		result = GridBuildTestInner();
		cur_company.Restore();
	}
	GridConsoleReport(result.empty() ? "GTD_BUILDTEST PASS" : "GTD_BUILDTEST FAIL " + result);
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridEconTest(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Economy test: take the maximum loan and connect the power station closest to the largest town with it, paying normal prices. Usage: 'gtd_econtest'.");
		return true;
	}
	std::string result;
	if (!Company::IsValidID(_local_company)) {
		result = "no local company";
	} else {
		Backup<CompanyID> cur_company(_current_company, _local_company);
		Command<Commands::IncreaseLoan>::Do(DoCommandFlag::Execute, LoanCommand::Max, 0);
		const Company *c = Company::Get(_local_company);
		Money before = c->money;
		result = GridBuildTestInner(false);
		GridConsoleReport(fmt::format("GTD_ECONTEST cost={} money={} loan={} max_loan={}", before - c->money, c->money, c->current_loan, c->GetMaxLoan()));
		cur_company.Restore();
	}
	GridConsoleReport(result.empty() ? "GTD_ECONTEST PASS" : "GTD_ECONTEST FAIL " + result);
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridReport(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Print the state of the power grid simulation. Usage: 'gtd_report'.");
		return true;
	}
	GridConsoleReport(fmt::format("GTD_SCENARIO_STATE scenario={} step={} steps={} steps_done={} story_pages={} goals={}", to_underlying(_grid_state.scenario), _grid_state.tutorial_step,
		GridTutorialStepCount(), _grid_stats.tutorial_steps_done, StoryPage::GetNumItems(), Goal::GetNumItems()));
	GridConsoleReport(fmt::format("GTD_REPORT hours={} trips={} cascade_rounds={} storm_faults={} spans={} plants={} wind={} cloud={} dyn_runs={} ufls={} collapses={} last_nadir_mhz={} last_damping_pct={} fuel_delivered={} fuel_from_stock={} fuel_bought={} unit_trips={}",
		_grid_stats.hours, _grid_stats.trips, _grid_stats.cascade_rounds, _grid_stats.storm_faults, GridSpan::GetNumItems(), GridPlant::GetNumItems(), _grid_state.wind, _grid_state.cloud,
		_grid_stats.dynamic_runs, _grid_stats.ufls, _grid_stats.collapses, FixToInt(_grid_last_event.nadir * 1000), FixToInt(_grid_last_event.damping * 100),
		FixToInt(_grid_stats.fuel_delivered), FixToInt(_grid_stats.fuel_from_stock), FixToInt(_grid_stats.fuel_bought), _grid_stats.unit_trips));
	for (const Town *t : Town::Iterate()) {
		GridConsoleReport(fmt::format("GTD_TOWNPOP {} pop={} houses={} service={} growth_rate={} growing={}",
			t->index.base(), t->cache.population, t->cache.num_houses, GridTownServiceLevel(t), t->growth_rate, t->flags.Test(TownFlag::IsGrowing) ? 1 : 0));
	}
	for (const auto &[tid, ts] : _grid_towns) {
		if (!Company::IsValidID(ts.supplier) && tid != _grid_state.tutorial_town) continue;
		const Town *t = Town::Get(tid);
		GridConsoleReport(fmt::format("GTD_TOWN {} supplier={} pop={} demand={} served={} reliability={} blackout_h={} opposition={} growth_factor={} service={} growth_rate={} growing={}",
			tid.base(), ts.supplier.base(), t->cache.population, FixToInt(ts.demand), FixToInt(ts.served), ts.last_reliability, ts.last_blackout_hours, ts.opposition, GridTownGrowthFactor(t), GridTownServiceLevel(t), t->growth_rate, t->flags.Test(TownFlag::IsGrowing) ? 1 : 0));
	}
	for (const auto &[cid, cs] : _grid_companies) {
		GridConsoleReport(fmt::format("GTD_LEDGER company={} tariff={} sales={} fuel={} maint={} penalties={} last_sales={} energy={} last_energy={} carbon={} regulator={} last_fuel={}",
			cid.base(), cs.tariff, -cs.month_money[0], cs.month_money[1], cs.month_money[2], cs.month_money[3], -cs.last_money[0], FixToInt(cs.month_energy), FixToInt(cs.last_energy),
			cs.month_money[to_underlying(GridLedger::Carbon)], cs.month_money[to_underlying(GridLedger::Regulator)], cs.last_money[to_underlying(GridLedger::Fuel)]));
	}
	for (const Company *c : Company::Iterate()) {
		/* Finances as the finance window shows them: this year and last year, by category (positive = cost). */
		auto year = [&](int y) {
			const Expenses &e = c->yearly_expenses[y];
			Money total = 0;
			for (Money m : e) total += m;
			return fmt::format("sales={} fuel={} maint={} penalties={} construction={} interest={} total={}",
				-e[ExpensesType::TrainRevenue], e[ExpensesType::TrainRun], e[ExpensesType::Property], e[ExpensesType::RoadVehRun],
				e[ExpensesType::Construction], e[ExpensesType::LoanInterest], -total);
		};
		GridConsoleReport(fmt::format("GTD_FINANCE company={} year={} money={} loan={} value={} this_year: {} last_year: {}",
			c->index.base(), TimerGameEconomy::year.base(), c->money, c->current_loan, c->old_economy[0].company_value, year(0), year(1)));
	}
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (!Company::IsValidID(p->owner)) continue;
		GridConsoleReport(fmt::format("GTD_PLANT {} kind={} owner={} output={} fuel={} soc={}", p->index.base(), to_underlying(p->kind), p->owner.base(), FixToInt(p->output), FixToInt(p->fuel), FixToInt(p->soc)));
	}
	GridCarbonConsoleReport();
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridGovernor(std::span<std::string_view> argv)
{
	if (argv.size() != 3) {
		IConsolePrint(CC_HELP, "Set governor gain (MW/Hz) and delay (0.1 s) of all thermal plants of the local company. Usage: 'gtd_governor <gain> <delay>'.");
		return true;
	}
	auto gain = ParseInteger(argv[1]);
	auto delay = ParseInteger(argv[2]);
	if (!gain.has_value() || !delay.has_value()) return false;
	/* Through the command system, for every substation of the local company with a thermal plant. */
	uint count = 0;
	Backup<CompanyID> cur_company(_current_company, _local_company);
	for (const Object *o : Object::Iterate()) {
		if (o->type != OBJECT_SUBSTATION || GetTileOwner(o->location.tile) != _local_company) continue;
		if (Command<Commands::SetGovernor>::Do(DoCommandFlag::Execute, o->location.tile, static_cast<uint16_t>(*gain), static_cast<uint8_t>(*delay)).Succeeded()) count++;
	}
	cur_company.Restore();
	GridConsoleReport(fmt::format("GTD_GOVERNOR substations={} gain={} delay={}", count, *gain, *delay));
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridScenario(std::span<std::string_view> argv)
{
	if (argv.size() != 2) {
		IConsolePrint(CC_HELP, "Turn the current game into a scenario. Usage: 'gtd_scenario tutorial|stability|economy|weak'.");
		return true;
	}
	std::string result = GridCreateScenario(argv[1]);
	GridConsoleReport(result.empty() ? "GTD_SCENARIO PASS" : "GTD_SCENARIO FAIL " + result);
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridTutorialAutoplay(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Play the current tutorial step automatically (test). Usage: 'gtd_tutorial_autoplay'.");
		return true;
	}
	std::string result = GridTutorialAutoplay();
	GridConsoleReport(result.empty() ? "GTD_AUTOPLAY PASS" : "GTD_AUTOPLAY FAIL " + result);
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridTileInfo(std::span<std::string_view> argv)
{
	if (argv.size() != 2) {
		IConsolePrint(CC_HELP, "Describe the grid structure on a tile. Usage: 'gtd_tileinfo <tile>'.");
		return true;
	}
	auto tile = ParseInteger(argv[1]);
	if (!tile.has_value() || *tile >= Map::Size()) return false;
	std::vector<std::string> lines;
	GridBuildStructureLines(TileIndex(*tile), lines);
	GridConsoleReport(fmt::format("GTD_TILE {} type={} lines={}", *tile, GetGridStructureType(TileIndex(*tile)), lines.size()));
	for (const std::string &l : lines) GridConsoleReport("GTD_TILE  " + l);
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridRatingDivisor(std::span<std::string_view> argv)
{
	if (argv.size() != 2) {
		IConsolePrint(CC_HELP, "Test only: divide all line ratings. Not saved and not multiplayer safe. Usage: 'gtd_rating_divisor <divisor>'.");
		return true;
	}
	auto v = ParseInteger(argv[1]);
	if (!v.has_value() || *v < 1 || *v > 1000) return false;
	_grid_test_rating_divisor = static_cast<uint>(*v);
	GridConsoleReport(fmt::format("GTD_RATING_DIVISOR {}", *v));
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridOutages(std::span<std::string_view> argv)
{
	if (argv.size() != 2) {
		IConsolePrint(CC_HELP, "Test only: switch the forced outages of generating units off (0) or on (1), for tests of other features. Not saved and not multiplayer safe. Usage: 'gtd_outages <0|1>'.");
		return true;
	}
	auto v = ParseInteger(argv[1]);
	if (!v.has_value() || *v > 1) return false;
	_grid_test_outages = *v == 1;
	GridConsoleReport(fmt::format("GTD_OUTAGES {}", *v));
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridDemandScale(std::span<std::string_view> argv)
{
	if (argv.size() != 2) {
		IConsolePrint(CC_HELP, "Test only: multiply all town demand. Not saved and not multiplayer safe. Usage: 'gtd_demand_scale <factor>'.");
		return true;
	}
	auto v = ParseInteger(argv[1]);
	if (!v.has_value() || *v < 1 || *v > 1000) return false;
	_grid_test_demand_scale = static_cast<uint>(*v);
	GridConsoleReport(fmt::format("GTD_DEMAND_SCALE {}", *v));
	return true;
}

/**
 * Connect every town above a size with its nearest power station through the route planner, building a meshed grid.
 * @return Number of routes built.
 */
static uint GridStressBuild()
{
	GridGiveTestMoney(_local_company);
	std::vector<TileIndex> station_subs;
	for (const Industry *ind : Industry::Iterate()) {
		if (!GridIsPowerStation(ind)) continue;
		TileIndex s = GridConsoleBuildNear(TileAddXY(ind->location.tile, ind->location.w / 2, ind->location.h / 2), OBJECT_SUBSTATION, 6);
		if (s != INVALID_TILE) station_subs.push_back(s);
	}
	uint built = 0;
	std::vector<TileIndex> town_subs;
	for (const Town *t : Town::Iterate()) {
		if (t->cache.population < 200) continue;
		TileIndex s = GridConsoleBuildNear(t->xy, OBJECT_SUBSTATION, 8);
		if (s == INVALID_TILE) continue;
		/* Two nearest power stations, so that the grid is meshed. */
		std::vector<TileIndex> sorted = station_subs;
		/* Ties broken by tile: std::sort orders equal keys differently in each standard library. */
		std::sort(sorted.begin(), sorted.end(), [&](TileIndex a, TileIndex b) {
			uint da = DistanceMax(a, s), db = DistanceMax(b, s);
			return da != db ? da < db : a < b;
		});
		for (size_t i = 0; i < std::min<size_t>(2, sorted.size()); i++) {
			if (Command<Commands::BuildPowerRoute>::Do({DoCommandFlag::Execute, DoCommandFlag::Auto}, sorted[i], s, GridRouteProfile::Balanced, GridLineType::Standard).Succeeded()) built++;
		}
		if (!town_subs.empty() && Command<Commands::BuildPowerRoute>::Do({DoCommandFlag::Execute, DoCommandFlag::Auto}, town_subs.back(), s, GridRouteProfile::Cheap, GridLineType::Standard).Succeeded()) built++;
		town_subs.push_back(s);
	}
	return built;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridStressBuild(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Build a meshed grid connecting towns and power stations with the route planner. Usage: 'gtd_stressbuild'.");
		return true;
	}
	if (!Company::IsValidID(_local_company)) return false;
	Backup<CompanyID> cur_company(_current_company, _local_company);
	uint built = GridStressBuild();
	cur_company.Restore();
	GridConsoleReport(fmt::format("GTD_STRESSBUILD routes={} spans={}", built, GridSpan::GetNumItems()));
	return true;
}

/**
 * Test the player commands that tune the grid: phase shifter, tariff and governor.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridCommandTestInner()
{
	GridGiveTestMoney(_local_company);
	uint hour = 12;
	GridRunHour(hour);

	/* Phase shifter: find a loaded span in a mesh whose flow responds to a shift. */
	bool pst_ok = false;
	std::vector<GridSpan *> candidates;
	for (GridSpan *sp : GridSpan::Iterate()) {
		if (sp->owner == _local_company && sp->IsInService() && FixAbs(sp->flow) > FIX_ONE) candidates.push_back(sp);
	}
	for (GridSpan *sp : candidates) {
		TileIndex a = sp->tile_a, b = sp->tile_b;
		Fix before = sp->flow;
		/* Shift against the current flow direction: the flow from a to b must drop. */
		int16_t shift = before > 0 ? 200 : -200;
		if (Command<Commands::SetPhaseShift>::Do(DoCommandFlag::Execute, a, b, shift).Failed()) return "SetPhaseShift failed";
		GridRunHour(hour);
		GridSpan *after_span = FindGridSpan(a, b);
		if (after_span == nullptr) return "span vanished";
		Fix after = after_span->flow;
		GridConsoleReport(fmt::format("GTD_CMDTEST pst span={} flow_before={} flow_after={}", after_span->index.base(), FixToInt(before), FixToInt(after)));
		Command<Commands::SetPhaseShift>::Do(DoCommandFlag::Execute, a, b, 0);
		if (FixAbs(after - before) < FIX_ONE) continue; // radial: the shift cannot move power
		if ((before > 0 && after >= before) || (before < 0 && after <= before)) return "phase shift moved the flow the wrong way";
		pst_ok = true;
		break;
	}
	if (!pst_ok) return "no meshed span responded to a phase shift";
	GridRunHour(hour);

	/* Tariff: sales per MWh must scale with the tariff. */
	GridCompanyState &cs = GridGetCompanyState(_local_company);
	auto sales_per_mwh = [&](uint16_t tariff) -> Fix {
		if (Command<Commands::SetGridTariff>::Do(DoCommandFlag::Execute, tariff).Failed()) return -1;
		Fix sales0 = cs.pending[to_underlying(GridLedger::Sales)];
		Fix energy0 = cs.month_energy;
		GridRunHour(hour);
		Fix energy = cs.month_energy - energy0;
		if (energy <= 0) return -1;
		return FixDiv(sales0 - cs.pending[to_underlying(GridLedger::Sales)], energy);
	};
	Fix p100 = sales_per_mwh(100);
	Fix p200 = sales_per_mwh(200);
	if (p100 <= 0 || p200 <= 0) return "no energy sold or tariff command failed";
	GridConsoleReport(fmt::format("GTD_CMDTEST tariff per_mwh_100={} per_mwh_200={}", FixToInt(p100 * 1000), FixToInt(p200 * 1000)));
	if (FixAbs(p200 - 2 * p100) * 100 > p100) return "sales did not scale with the tariff";
	Command<Commands::SetGridTariff>::Do(DoCommandFlag::Execute, 100);
	if (Command<Commands::SetGridTariff>::Do(DoCommandFlag::Execute, 20).Succeeded()) return "invalid tariff accepted";

	/* Governor: values must land on every thermal plant of the substation. */
	uint tuned = 0;
	for (const Object *o : Object::Iterate()) {
		if (o->type != OBJECT_SUBSTATION || GetTileOwner(o->location.tile) != _local_company) continue;
		if (Command<Commands::SetGovernor>::Do(DoCommandFlag::Execute, o->location.tile, 55, 7).Failed()) continue;
		for (GridPlantID id : GridGetBusPlants(o->location.tile)) {
			const GridPlant *p = GridPlant::Get(id);
			if (p->kind != GridPlantKind::Thermal || p->owner != _local_company) continue;
			if (p->gov_gain != FixFromInt(55) || p->gov_delay != 7) return "governor values not applied";
			tuned++;
		}
	}
	if (tuned == 0) return "no governor tuned";
	if (Command<Commands::SetGovernor>::Do(DoCommandFlag::Execute, TileIndex{0}, 10, 1).Succeeded()) return "governor on a non-substation accepted";
	GridConsoleReport(fmt::format("GTD_CMDTEST governors_tuned={}", tuned));
	return {};
}

/** @copydoc IConsoleCmdProc */
static bool ConGridCommandTest(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Test the phase shifter, tariff and governor commands on the local company's grid. Usage: 'gtd_cmdtest'.");
		return true;
	}
	std::string result = "no local company";
	if (Company::IsValidID(_local_company)) {
		Backup<CompanyID> cur_company(_current_company, _local_company);
		result = GridCommandTestInner();
		cur_company.Restore();
	}
	GridConsoleReport(result.empty() ? "GTD_CMDTEST PASS" : "GTD_CMDTEST FAIL " + result);
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridSaveDated(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Save the game as gtd_<economy date>. Usage: 'gtd_save_dated'.");
		return true;
	}
	IConsoleCmdExec(fmt::format("save gtd_{}", TimerGameEconomy::date.base()));
	GridConsoleReport(fmt::format("GTD_SAVED gtd_{}", TimerGameEconomy::date.base()));
	return true;
}

/**
 * Print the probe data of one bus.
 * @param bus Bus index in #_grid_probe.
 */
static void GridConsoleProbeBus(uint32_t bus)
{
	const GridProbeBus &pb = _grid_probe.buses[bus];
	const GridProbeIsland &isl = _grid_probe.islands[pb.island];
	GridConsoleReport(fmt::format("GTD_PROBE_BUS tile={} x={} y={} island={} slack={} theta_urad={} theta_ddeg={} inj_kw={} load={} served={} gen={} blackout={} loss_kw={}",
		pb.tile.base(), TileX(pb.tile), TileY(pb.tile), pb.island, isl.slack == bus ? 1 : 0, FixToInt(pb.theta * 1000000), GridAngleDeciDegrees(pb.theta), FixToInt(pb.injection * 1000),
		FixToInt(pb.load), FixToInt(pb.served), FixToInt(pb.gen), (isl.load > 0 && isl.served <= 0) ? 1 : 0, FixToInt(pb.loss * 1000)));
}

/**
 * Print the probe data of one branch.
 * @param br Branch.
 */
static void GridConsoleProbeBranch(const GridProbeBranch &br)
{
	const GridProbeBus &a = _grid_probe.buses[br.bus_a];
	const GridProbeBus &b = _grid_probe.buses[br.bus_b];
	int loading = br.rating > 0 ? static_cast<int>(FixToInt(FixDiv(FixAbs(br.flow), br.rating) * 100)) : 0;
	GridConsoleReport(fmt::format("GTD_PROBE_LINE a={} b={} length={} in_service={} b_mmw={} shift_urad={} theta_a_urad={} theta_b_urad={} flow_kw={} rating_mw={} loading_pct={} heat_pct={} loss_kw={}",
		a.tile.base(), b.tile.base(), br.length, br.in_service ? 1 : 0, FixToInt(br.susceptance * 1000), FixToInt(br.phase_shift * 1000000),
		FixToInt(a.theta * 1000000), FixToInt(b.theta * 1000000), FixToInt(br.flow * 1000), FixToInt(br.rating), loading, FixToInt(br.temperature * 100), FixToInt(br.loss * 1000)));
}

/** @copydoc IConsoleCmdProc */
static bool ConGridProbe(std::span<std::string_view> argv)
{
	if (argv.size() != 2) {
		IConsolePrint(CC_HELP, "Measure phase angles, line flows and heating at a grid tile, or everywhere. Usage: 'gtd_probe <tile>|all'.");
		return true;
	}
	const GridProbeState &p = _grid_probe;
	if (argv[1] == "all") {
		GridConsoleReport(fmt::format("GTD_PROBE_ALL hour={} buses={} branches={} islands={}", p.hour, p.buses.size(), p.branches.size(), p.islands.size()));
		for (size_t i = 0; i < p.islands.size(); i++) {
			const GridProbeIsland &isl = p.islands[i];
			GridConsoleReport(fmt::format("GTD_PROBE_ISLAND id={} slack_tile={} slack_theta_urad={} buses={} load={} served={} gen={} loss_kw={}",
				i, p.buses[isl.slack].tile.base(), FixToInt(p.buses[isl.slack].theta * 1000000), isl.num_buses, FixToInt(isl.load), FixToInt(isl.served), FixToInt(isl.gen), FixToInt(isl.loss * 1000)));
		}
		for (uint32_t b = 0; b < p.buses.size(); b++) GridConsoleProbeBus(b);
		for (const GridProbeBranch &br : p.branches) GridConsoleProbeBranch(br);
		/* The probe window text of the bus with the largest angle, the most interesting one. */
		const GridProbeBus *widest = nullptr;
		for (const GridProbeBus &pb : p.buses) {
			if (widest == nullptr || FixAbs(pb.theta) > FixAbs(widest->theta)) widest = &pb;
		}
		if (widest != nullptr) {
			std::vector<std::string> lines;
			GridBuildProbeLines(widest->tile, lines);
			for (const std::string &l : lines) GridConsoleReport("GTD_PROBE_TEXT " + l);
		}
		return true;
	}
	auto tile = ParseInteger(argv[1]);
	if (!tile.has_value() || *tile >= Map::Size()) return false;
	GridProbeTarget target = GridResolveProbeTarget(TileIndex(*tile));
	GridConsoleReport(fmt::format("GTD_PROBE tile={} hour={} bus={} branch={}", *tile, p.hour, target.bus, target.branch));
	if (target.bus >= 0) {
		GridConsoleProbeBus(static_cast<uint32_t>(target.bus));
		for (const GridProbeBranch &br : p.branches) {
			if (br.bus_a == static_cast<uint32_t>(target.bus) || br.bus_b == static_cast<uint32_t>(target.bus)) GridConsoleProbeBranch(br);
		}
	} else if (target.branch >= 0) {
		GridConsoleProbeBranch(p.branches[target.branch]);
	}
	std::vector<std::string> lines;
	GridBuildProbeLines(TileIndex(*tile), lines);
	for (const std::string &l : lines) GridConsoleReport("GTD_PROBE_TEXT " + l);
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridPrices(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Print the current prices of the power grid (construction costs follow the cost settings and inflation). Usage: 'gtd_prices'.");
		return true;
	}
	GridConsoleReport(fmt::format("GTD_PRICES pylon={} substation={} wind={} solar={} battery={} ocgt={} line_per_tile={} phase_shifter={}",
		GridGetStructureBuildCost(OBJECT_PYLON), GridGetStructureBuildCost(OBJECT_SUBSTATION), GridGetStructureBuildCost(OBJECT_WIND_TURBINE),
		GridGetStructureBuildCost(OBJECT_SOLAR_FARM), GridGetStructureBuildCost(OBJECT_BATTERY), GridGetStructureBuildCost(OBJECT_GAS_OCGT), GridGetLineBuildCost(1), GridCapitalPrice(GridPriceItem::PhaseShifter)));
	if (Company::IsValidID(_local_company)) {
		GridConsoleReport(fmt::format("GTD_PRICES tariff={}% price_per_mwh={}", GridFindCompanyState(_local_company).tariff, GridFormatSmallMoney(GridGetTariff(_local_company))));
	}
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridProbeWindow(std::span<std::string_view> argv)
{
	if (argv.size() != 2) {
		IConsolePrint(CC_HELP, "GUI only: open the probe window on a tile (or on the bus with the largest angle), scroll there and show the phase angle overlay. Usage: 'gtd_probe_window <tile>|widest'.");
		return true;
	}
	TileIndex tile = INVALID_TILE;
	if (argv[1] == "widest") {
		const GridProbeBus *widest = nullptr;
		for (const GridProbeBus &pb : _grid_probe.buses) {
			if (widest == nullptr || FixAbs(pb.theta) > FixAbs(widest->theta)) widest = &pb;
		}
		if (widest != nullptr) tile = widest->tile;
	} else {
		auto v = ParseInteger(argv[1]);
		if (v.has_value() && *v < Map::Size()) tile = TileIndex(*v);
	}
	if (tile == INVALID_TILE) return false;
	_grid_overlay_mode = GridOverlayMode::PhaseAngle;
	ShowGridProbeWindow(tile);
	ScrollMainWindowToTile(tile, true);
	MarkWholeScreenDirty();
	GridConsoleReport(fmt::format("GTD_PROBE_WINDOW tile={}", tile.base()));
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridStartTutorial(std::span<std::string_view> argv)
{
	if (argv.size() != 2) {
		IConsolePrint(CC_HELP, "Start a tutorial as the main menu's Tutorials button does (0 = first grid, 1 = stability, 2 = economy, 3 = weak region). Usage: 'gtd_start_tutorial <n>'.");
		return true;
	}
	auto n = ParseInteger(argv[1]);
	if (!n.has_value() || *n >= GridTutorialCount()) return false;
	bool ok = GridStartTutorial(*n);
	GridConsoleReport(fmt::format("GTD_START_TUTORIAL index={} found={} path={}", *n, ok ? 1 : 0, GridTutorialPath(*n)));
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridMenu(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Print the buttons of the main menu and whether the tutorial scenarios are installed. Usage: 'gtd_menu'.");
		return true;
	}
	GridConsoleReport(GridReportMainMenu());
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridOverlay(std::span<std::string_view> argv)
{
	static const std::string_view names[] = { "off", "wires", "loading", "stability", "phase" };
	static_assert(std::size(names) == to_underlying(GridOverlayMode::End));
	if (argv.size() != 2) {
		IConsolePrint(CC_HELP, "Set what the grid overlay of the map shows (client side only). Usage: 'gtd_overlay off|wires|loading|stability|phase'.");
		return true;
	}
	for (uint i = 0; i < std::size(names); i++) {
		if (argv[1] != names[i]) continue;
		_grid_overlay_mode = static_cast<GridOverlayMode>(i);
		SetWindowClassesDirty(WindowClass::GridToolbar);
		MarkWholeScreenDirty();
		return true;
	}
	return false;
}

/**
 * The local company's substation closest to a place of the running scenario.
 * @param what "town", "town2" or "station".
 * @return The substation tile or INVALID_TILE.
 */
static TileIndex GridScenarioSubstation(std::string_view what)
{
	TileIndex centre = INVALID_TILE;
	if (what == "town" && Town::IsValidID(_grid_state.tutorial_town)) centre = Town::Get(_grid_state.tutorial_town)->xy;
	if (what == "town2" && Town::IsValidID(_grid_state.tutorial_town2)) centre = Town::Get(_grid_state.tutorial_town2)->xy;
	if (what == "station" && Industry::IsValidID(_grid_state.tutorial_station)) centre = Industry::Get(_grid_state.tutorial_station)->location.tile;
	if (centre == INVALID_TILE) return INVALID_TILE;
	TileIndex best = INVALID_TILE;
	for (const Object *o : Object::Iterate()) {
		if (o->type != OBJECT_SUBSTATION || GetTileOwner(o->location.tile) != _local_company) continue;
		if (best == INVALID_TILE || DistanceMax(o->location.tile, centre) < DistanceMax(best, centre)) best = o->location.tile;
	}
	return best;
}

void ShowIndustryViewWindow(IndustryID industry);

/** @copydoc IConsoleCmdProc */
static bool ConGridShow(std::span<std::string_view> argv)
{
	if (argv.size() < 2) {
		IConsolePrint(CC_HELP, "Open a window of the game (used for screenshots of the manual). Usage: 'gtd_show toolbar|overview|story [last]|goals|help|about|manual|settings [advisors|limitations]|news|highscores|finances|industry [<id>]|scenario|closeall|structure <tile>|object <pylon|substation|wind|solar|battery>|town [<id>]|substation town|town2|station|planner <from> <to>'.");
		IConsolePrint(CC_HELP, "  'scenario' scrolls the map to the town of the running scenario. 'closeall' closes all windows that are not sticky.");
		IConsolePrint(CC_HELP, "  'object' opens your structure of a type closest to the scenario town; 'industry' opens the power station of the scenario, or the industry with that id.");
		IConsolePrint(CC_HELP, "  'substation' opens your substation closest to the scenario town, second town or power station; 'planner' plans a route between two of them.");
		return true;
	}
	std::string_view what = argv[1];
	if (what == "toolbar") {
		ShowGridToolbar();
	} else if (what == "overview") {
		ShowGridOverviewWindow();
	} else if (what == "story") {
		StoryPageID last = StoryPageID::Invalid();
		if (argv.size() == 3 && argv[2] == "last") {
			for (const StoryPage *p : StoryPage::Iterate()) last = p->index;
		}
		ShowStoryBook(_local_company, last);
	} else if (what == "goals") {
		ShowGoalsList(_local_company);
	} else if (what == "help") {
		ShowHelpWindow();
	} else if (what == "about") {
		ShowAboutWindow();
	} else if (what == "manual") {
		ShowOpenGTDManual();
	} else if (what == "settings") {
		StringID page = STR_NULL;
		if (argv.size() == 3 && argv[2] == "advisors") page = STR_CONFIG_SETTING_ADVISORS;
		if (argv.size() == 3 && argv[2] == "limitations") page = STR_CONFIG_SETTING_LIMITATIONS;
		ShowGameOptionsSettings(page);
	} else if (what == "news") {
		ShowMessageHistory();
	} else if (what == "highscores") {
		ShowGridHighScores();
	} else if (what == "closeall") {
		CloseNonVitalWindows();
	} else if (what == "scenario") {
		const Town *t = Town::GetIfValid(_grid_state.tutorial_town);
		if (t == nullptr) return false;
		ScrollMainWindowToTile(t->xy, true);
	} else if (what == "substation" && argv.size() == 3) {
		TileIndex tile = GridScenarioSubstation(argv[2]);
		if (tile == INVALID_TILE) return false;
		ShowGridStructureWindow(tile);
		GridConsoleReport(fmt::format("GTD_SHOW substation {}", tile.base()));
	} else if (what == "planner" && argv.size() == 4) {
		TileIndex from = GridScenarioSubstation(argv[2]);
		TileIndex to = GridScenarioSubstation(argv[3]);
		if (from == INVALID_TILE || to == INVALID_TILE || from == to) return false;
		ShowGridPlannerWindow(from, to);
	} else if (what == "structure" && argv.size() == 3) {
		auto tile = ParseInteger(argv[2]);
		if (!tile.has_value() || *tile >= Map::Size() || GetGridStructureType(TileIndex(*tile)) == INVALID_OBJECT_TYPE) return false;
		ShowGridStructureWindow(TileIndex(*tile));
	} else if (what == "object" && argv.size() == 3) {
		/* The local company's structure of a type closest to the scenario town (or to tile 0). */
		static const std::pair<std::string_view, ObjectType> types[] = {
			{"pylon", OBJECT_PYLON}, {"substation", OBJECT_SUBSTATION}, {"wind", OBJECT_WIND_TURBINE}, {"solar", OBJECT_SOLAR_FARM}, {"battery", OBJECT_BATTERY},
		};
		auto type = std::ranges::find(types, argv[2], &std::pair<std::string_view, ObjectType>::first);
		if (type == std::end(types)) return false;
		const Town *t = Town::GetIfValid(_grid_state.tutorial_town);
		TileIndex centre = t != nullptr ? t->xy : TileIndex{0};
		TileIndex best = INVALID_TILE;
		for (const Object *o : Object::Iterate()) {
			if (o->type != type->second || GetTileOwner(o->location.tile) != _local_company) continue;
			if (best == INVALID_TILE || DistanceMax(o->location.tile, centre) < DistanceMax(best, centre)) best = o->location.tile;
		}
		if (best == INVALID_TILE) return false;
		ShowGridStructureWindow(best);
		GridConsoleReport(fmt::format("GTD_SHOW object {} {}", argv[2], best.base()));
	} else if (what == "industry" && argv.size() == 2) {
		if (!Industry::IsValidID(_grid_state.tutorial_station)) return false;
		ShowIndustryViewWindow(_grid_state.tutorial_station);
	} else if (what == "industry" && argv.size() == 3) {
		auto id = ParseInteger(argv[2]);
		if (!id.has_value() || !Industry::IsValidID(IndustryID(*id))) return false;
		ShowIndustryViewWindow(IndustryID(*id));
	} else if (what == "finances" && argv.size() == 2) {
		if (!Company::IsValidID(_local_company)) return false;
		ShowCompanyFinances(_local_company);
	} else if (what == "town" && argv.size() == 2) {
		if (!Town::IsValidID(_grid_state.tutorial_town)) return false;
		ShowTownViewWindow(_grid_state.tutorial_town);
	} else if (what == "town" && argv.size() == 3) {
		auto id = ParseInteger(argv[2]);
		if (!id.has_value() || !Town::IsValidID(TownID(*id))) return false;
		ShowTownViewWindow(TownID(*id));
	} else {
		return false;
	}
	return true;
}

/**
 * Build a small grid across the largest town for visual checks: lines over houses and one of each plant.
 * @return Report line.
 */
static std::string GridShowcaseInner()
{
	GridGiveTestMoney(_local_company);
	const Town *town = nullptr;
	for (const Town *t : Town::Iterate()) {
		if (town == nullptr || t->cache.population > town->cache.population) town = t;
	}
	if (town == nullptr) return "GTD_SHOWCASE FAIL no town";

	/* A substation north of the centre, a line across the town to a pylon south of it and a second line crossing it. */
	auto near = [&](int dx, int dy, ObjectType type) {
		TileIndex t = TileAddWrap(town->xy, dx, dy);
		return t == INVALID_TILE ? INVALID_TILE : GridConsoleBuildNear(t, type, 2);
	};
	TileIndex sub = near(-4, -4, OBJECT_SUBSTATION);
	TileIndex p1 = near(4, 4, OBJECT_PYLON);
	TileIndex p2 = near(-4, 4, OBJECT_PYLON);
	TileIndex p3 = near(4, -4, OBJECT_PYLON);
	uint spans = 0;
	for (auto [a, b] : { std::pair{sub, p1}, std::pair{sub, p2}, std::pair{sub, p3}, std::pair{p2, p1}, std::pair{p3, p1} }) {
		if (a != INVALID_TILE && b != INVALID_TILE && Command<Commands::BuildPowerLine>::Do(DoCommandFlag::Execute, a, b, GridLineType::Standard).Succeeded()) spans++;
	}
	uint plants = 0;
	if (sub != INVALID_TILE) {
		for (ObjectType type : { OBJECT_WIND_TURBINE, OBJECT_WIND_TURBINE, OBJECT_SOLAR_FARM, OBJECT_SOLAR_FARM, OBJECT_BATTERY }) {
			TileIndex t = TileAddWrap(sub, -3, -1);
			if (t != INVALID_TILE && GridConsoleBuildNear(t, type, 3) != INVALID_TILE) plants++;
		}
	}
	ScrollMainWindowToTile(town->xy, true);
	return fmt::format("GTD_SHOWCASE town={} xy={} sub={} spans={} plants={}", town->index.base(), town->xy.base(), sub.base(), spans, plants);
}

/** @copydoc IConsoleCmdProc */
static bool ConGridShowcase(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Build a small grid across the largest town and centre the main view on it (for screenshots). Usage: 'gtd_showcase'.");
		return true;
	}
	if (!Company::IsValidID(_local_company)) return false;
	Backup<CompanyID> cur_company(_current_company, _local_company);
	std::string result = GridShowcaseInner();
	cur_company.Restore();
	GridConsoleReport(result);
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridStats(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Print the monthly grid statistics of all companies, newest month first. Usage: 'gtd_stats'.");
		return true;
	}
	for (const auto &[cid, cs] : _grid_companies) {
		GridConsoleReport(fmt::format("GTD_STATS company={} months={}", cid.base(), cs.num_old_stats));
		for (uint i = 0; i < cs.num_old_stats; i++) {
			const GridMonthStats &st = cs.old_stats[i];
			GridConsoleReport(fmt::format("GTD_STATS_MONTH company={} ago={} demand={} served={} thermal={} wind={} solar={} battery={} nadir_mhz={} income={} costs={} population={} houses={}",
				cid.base(), i + 1, FixToInt(st.demand), FixToInt(st.served),
				FixToInt(st.generation[to_underlying(GridPlantKind::Thermal)]), FixToInt(st.generation[to_underlying(GridPlantKind::Wind)]),
				FixToInt(st.generation[to_underlying(GridPlantKind::Solar)]), FixToInt(st.generation[to_underlying(GridPlantKind::Battery)]),
				FixToInt(st.nadir * 1000), st.income, st.costs, st.population, st.houses) + fmt::format(" co2={} saidi={} ufls={} collapses={}",
				FixToInt(st.co2), st.saidi, st.ufls, st.collapses));
		}
	}
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridStatsWindow(std::span<std::string_view> argv)
{
	if (argv.empty() || argv.size() > 3) {
		IConsolePrint(CC_HELP, "Open the grid statistics graph. Usage: 'gtd_stats_window [<page 0-6> [<company number> | all]]'.");
		return true;
	}
	uint8_t page = 0;
	CompanyID company = _local_company;
	if (argv.size() >= 2) {
		auto p = ParseInteger(argv[1]);
		if (!p.has_value()) return false;
		page = static_cast<uint8_t>(*p);
	}
	if (argv.size() == 3) {
		if (argv[2] == "all") {
			company = CompanyID::Invalid();
		} else {
			auto c = ParseInteger(argv[2]);
			if (!c.has_value() || *c < 1 || *c > MAX_COMPANIES) return false;
			company = CompanyID(*c - 1);
		}
	}
	ShowGridStatisticsGraph(page, company);
	return true;
}

/** Register the power grid console commands. */
void GridRegisterConsoleCommands()
{
	IConsole::CmdRegister("gtd_stats", ConGridStats);
	IConsole::CmdRegister("gtd_stats_window", ConGridStatsWindow);
	IConsole::CmdRegister("gtd_showcase", ConGridShowcase, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_company", ConGridCompany, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_hash", ConGridHash);
	IConsole::CmdRegister("gtd_cmdtest", ConGridCommandTest, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_buildtest", ConGridBuildTest, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_econtest", ConGridEconTest, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_report", ConGridReport);
	IConsole::CmdRegister("gtd_save_dated", ConGridSaveDated);
	IConsole::CmdRegister("gtd_governor", ConGridGovernor, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_scenario", ConGridScenario, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_demand_scale", ConGridDemandScale, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_rating_divisor", ConGridRatingDivisor, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_outages", ConGridOutages, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_stressbuild", ConGridStressBuild, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_tileinfo", ConGridTileInfo);
	IConsole::CmdRegister("gtd_probe", ConGridProbe);
	IConsole::CmdRegister("gtd_probe_window", ConGridProbeWindow);
	IConsole::CmdRegister("gtd_tutorial_autoplay", ConGridTutorialAutoplay, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_selftest", ConGridSelfTest, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_prices", ConGridPrices);
	IConsole::CmdRegister("gtd_overlay", ConGridOverlay);
	IConsole::CmdRegister("gtd_start_tutorial", ConGridStartTutorial, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_menu", ConGridMenu);
	IConsole::CmdRegister("gtd_show", ConGridShow);
	GridPlannerRegisterConsoleCommands();
	GridLineTypesRegisterConsoleCommands();
	GridPlantRegisterConsoleCommands();
	GridCarbonRegisterConsoleCommands();
	GridTestRegisterConsoleCommands();
	GridRegressRegisterConsoleCommands();
	GridNewsRegisterConsoleCommands();
	GridRulesRegisterConsoleCommands();
	GridEventsRegisterConsoleCommands();
}
