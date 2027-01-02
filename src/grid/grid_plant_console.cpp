/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_plant_console.cpp Console commands and headless tests of player-built power plants. */

#include "../stdafx.h"
#include "../core/format.hpp"
#include "../console_func.h"
#include "../console_internal.h"
#include "../command_func.h"
#include "../company_base.h"
#include "../company_func.h"
#include "../core/backup_type.hpp"
#include "../core/string_consumer.hpp"
#include "../object_cmd.h"
#include "../landscape_cmd.h"
#include "../object_base.h"
#include "../industry.h"
#include "../town.h"
#include "../map_func.h"
#include "../tile_map.h"
#include "../water_map.h"
#include "../strings_func.h"
#include "../timer/timer_game_calendar.h"
#include "../timer/timer_game_economy.h"
#include "../viewport_func.h"
#include "../misc_cmd.h"
#include "../signs_cmd.h"
#include "../window_gui.h"
#include "../window_func.h"
#include "../widgets/grid_widget.h"
#include "grid_gui.h"
#include "grid.h"
#include "grid_console.h"
#include "grid_sim.h"
#include "grid_plant_types.h"
#include "grid_demand.h"
#include "grid_carbon.h"
#include "grid_line_types.h"
#include "grid_cmd.h"

#include "../table/strings.h"

#include "../safeguards.h"

/**
 * Parse a tile given as an index or as "x,y".
 * @param text Text.
 * @return The tile or INVALID_TILE.
 */
static TileIndex GridParseTile(std::string_view text)
{
	auto comma = text.find(',');
	if (comma != std::string_view::npos) {
		auto x = ParseInteger(text.substr(0, comma));
		auto y = ParseInteger(text.substr(comma + 1));
		if (!x.has_value() || !y.has_value() || *x >= Map::SizeX() || *y >= Map::SizeY()) return INVALID_TILE;
		return TileXY(*x, *y);
	}
	auto t = ParseInteger(text);
	if (!t.has_value() || *t >= Map::Size()) return INVALID_TILE;
	return TileIndex{*t};
}

/**
 * Text of the error of a failed command.
 * @param res Result.
 * @return Error text.
 */
static std::string GridErrorText(CommandCost &res)
{
	if (!res.GetEncodedMessage().empty()) return res.GetEncodedMessage().GetDecodedString();
	if (res.GetErrorMessage() == INVALID_STRING_ID) return "unknown error";
	return GetString(res.GetErrorMessage());
}

/** @copydoc IConsoleCmdProc */
static bool ConGridBuildPlant(std::span<std::string_view> argv)
{
	if (argv.size() != 3) {
		IConsolePrint(CC_HELP, "Build a power plant as the local company (test command). Usage: 'gtd_buildplant <coal|oil|ocgt|ccgt|hydro|nuclear|pumped|wind|solar|battery> <tile index or x,y>'.");
		return true;
	}
	GridPlantType type = GridPlantTypeFromName(argv[1]);
	TileIndex tile = GridParseTile(argv[2]);
	if (type == GridPlantType::End || tile == INVALID_TILE || !Company::IsValidID(_local_company)) return false;
	Backup<CompanyID> cur_company(_current_company, _local_company);
	CommandCost res = Command<Commands::BuildObject>::Do(DoCommandFlag::Execute, tile, GetGridPlantTypeInfo(type).object, 0);
	cur_company.Restore();
	if (res.Succeeded()) {
		GridConsoleReport(fmt::format("GTD_BUILDPLANT type={} tile={} result=OK cost={}", argv[1], tile.base(), res.GetCost()));
	} else {
		GridConsoleReport(fmt::format("GTD_BUILDPLANT type={} tile={} result=FAIL {}", argv[1], tile.base(), GridErrorText(res)));
	}
	return true;
}

/* ---------- Headless test of the plants ---------- */

/**
 * Independent check of the water and height rules (the test does not call the siting code).
 * @param tile Tile.
 * @param radius Distance.
 * @param river_only Only river water counts.
 * @return True when water is within the distance.
 */
static bool TestWaterNear(TileIndex tile, uint radius, bool river_only)
{
	TileArea area(tile, 1, 1);
	area.Expand(radius);
	for (TileIndex t : area) {
		if (!IsTileType(t, TileType::Water) || !IsWater(t)) continue;
		if (!river_only || GetWaterClass(t) == WaterClass::River) return true;
	}
	return false;
}

/**
 * Independent height difference around a tile.
 * @param tile Tile.
 * @param radius Distance.
 * @return Height levels between the lowest and the highest corner.
 */
static int TestHeadNear(TileIndex tile, uint radius)
{
	TileArea area(tile, 1, 1);
	area.Expand(radius);
	int lo = INT_MAX, hi = 0;
	for (TileIndex t : area) {
		for (auto [dx, dy] : { std::pair{0, 0}, std::pair{1, 0}, std::pair{0, 1}, std::pair{1, 1} }) {
			int h = TileHeight(TileXY(std::min<uint>(TileX(t) + dx, Map::MaxX()), std::min<uint>(TileY(t) + dy, Map::MaxY())));
			lo = std::min(lo, h);
			hi = std::max(hi, h);
		}
	}
	return hi - lo;
}

/**
 * Whether a tile is within twice the concern radius of a town (nuclear exclusion).
 * @param tile Tile.
 * @return True when close to a town.
 */
static bool TestNearTown(TileIndex tile)
{
	for (const Town *t : Town::Iterate()) {
		if (DistanceMax(tile, t->xy) <= 2 * GridTownConcernRadius(t)) return true;
	}
	return false;
}

/** Player-built technologies tested. */
static const GridPlantType _test_types[] = {
	GridPlantType::Coal, GridPlantType::Oil, GridPlantType::GasOCGT, GridPlantType::GasCCGT, GridPlantType::Hydro,
	GridPlantType::Nuclear, GridPlantType::PumpedHydro, GridPlantType::Wind, GridPlantType::Solar, GridPlantType::Battery,
};

/**
 * Siting property test over the whole map: every tile accepted by the build command satisfies
 * the documented water, height and town rules, and every technology with a rule has tiles
 * accepted and tiles refused for that rule.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridPlantSitingTest()
{
	std::string result;
	for (GridPlantType type : _test_types) {
		const GridPlantTypeInfo &info = GetGridPlantTypeInfo(type);
		uint accepted = 0, refused_site = 0, refused_town = 0, refused_year = 0, refused_other = 0, violations = 0;
		for (TileIndex tile : Map::Iterate()) {
			if (!IsTileType(tile, TileType::Clear) && !IsTileType(tile, TileType::Trees)) continue;
			CommandCost res = Command<Commands::BuildObject>::Do(DoCommandFlag::Auto, tile, info.object, 0);
			if (res.Succeeded()) {
				accepted++;
				bool ok = true;
				if (info.water_radius > 0 && !TestWaterNear(tile, info.water_radius, false)) ok = false;
				if (info.river_radius > 0 && !TestWaterNear(tile, info.river_radius, true)) ok = false;
				if (info.head_radius > 0 && TestHeadNear(tile, info.head_radius) < info.head) ok = false;
				if (info.town_opposition > 0 && TestNearTown(tile)) {
					/* Only allowed beyond a town's concern radius with little opposition. */
					for (const Town *t : Town::Iterate()) {
						if (DistanceMax(tile, t->xy) <= GridTownConcernRadius(t)) ok = false;
					}
				}
				if (!ok) violations++;
				continue;
			}
			StringID err = res.GetErrorMessage();
			if (err == STR_ERROR_GRID_PLANT_NEEDS_COOLING_WATER || err == STR_ERROR_GRID_PLANT_NEEDS_RESERVOIR_WATER || err == STR_ERROR_GRID_PLANT_NEEDS_RIVER || err == STR_ERROR_GRID_PLANT_NEEDS_HEIGHT) {
				refused_site++;
			} else if (err == STR_ERROR_GRID_PLANT_TOWN_REFUSES) {
				refused_town++;
			} else if (err == STR_ERROR_GRID_PLANT_NOT_YET_AVAILABLE) {
				refused_year++;
			} else {
				refused_other++;
			}
		}
		GridConsoleReport(fmt::format("GTD_PLANTTEST_SITING type={} accepted={} refused_site={} refused_town={} refused_year={} refused_other={} violations={}",
			info.console_name, accepted, refused_site, refused_town, refused_year, refused_other, violations));
		bool has_site_rule = info.water_radius > 0 || info.river_radius > 0 || info.head_radius > 0;
		if (violations > 0 && result.empty()) result = fmt::format("{} accepted on {} tiles breaking its siting rules", info.console_name, violations);
		if (accepted == 0 && result.empty()) result = fmt::format("{} has no site on this map", info.console_name);
		if (has_site_rule && refused_site == 0 && result.empty()) result = fmt::format("{} siting never refused", info.console_name);
		if (!has_site_rule && refused_site > 0 && result.empty()) result = fmt::format("{} refused for water or height without such a rule", info.console_name);
		if (info.town_opposition > 0 && refused_town == 0 && result.empty()) result = fmt::format("{} never refused near a town", info.console_name);
		if (refused_year > 0 && result.empty()) result = fmt::format("{} refused for its year", info.console_name);
	}
	return result;
}

/**
 * Find a site for a technology: the first tile (in map order, from a start tile) where the
 * build command would succeed.
 * @param type Technology.
 * @param near Search around this tile (INVALID_TILE: whole map).
 * @param radius Search radius around near.
 * @param avoid Tiles closer than 10 to one of these are skipped.
 * @return The tile or INVALID_TILE.
 */
static TileIndex GridTestFindSite(GridPlantType type, TileIndex near, uint radius, const std::vector<TileIndex> &avoid)
{
	ObjectType object = GetGridPlantTypeInfo(type).object;
	auto check = [&](TileIndex t) {
		for (TileIndex a : avoid) {
			if (DistanceMax(a, t) < 10) return false;
		}
		return Command<Commands::BuildObject>::Do(DoCommandFlag::Auto, t, object, 0).Succeeded();
	};
	if (near == INVALID_TILE) {
		for (TileIndex t : Map::Iterate()) {
			if (check(t)) return t;
		}
		return INVALID_TILE;
	}
	for (uint r = 0; r <= radius; r++) {
		for (int dy = -static_cast<int>(r); dy <= static_cast<int>(r); dy++) {
			for (int dx = -static_cast<int>(r); dx <= static_cast<int>(r); dx++) {
				if (std::max(std::abs(dx), std::abs(dy)) != static_cast<int>(r)) continue;
				TileIndex t = TileAddWrap(near, dx, dy);
				if (t != INVALID_TILE && check(t)) return t;
			}
		}
	}
	return INVALID_TILE;
}

/**
 * Unlock years: at a valid site each technology can be built exactly when the current year is
 * within its availability range; otherwise the command says from which year.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridPlantYearTest()
{
	int32_t year = TimerGameCalendar::year.base();
	std::string summary;
	for (GridPlantType type : _test_types) {
		const GridPlantTypeInfo &info = GetGridPlantTypeInfo(type);
		/* A site that satisfies water, height and towns, found without the command. */
		TileIndex site = INVALID_TILE;
		for (TileIndex t : Map::Iterate()) {
			if (!IsTileType(t, TileType::Clear)) continue;
			if (info.town_opposition > 0 && TestNearTown(t)) continue;
			if (GridCheckPlantSiting(t, type).Failed()) continue;
			uint extra = 0;
			if (GridCheckOpposition(t, extra).Failed()) continue;
			/* The rest of the build (slope, clearing) must work as for any object. */
			if (Command<Commands::BuildObject>::Do(DoCommandFlag::Auto, t, OBJECT_PYLON, 0).Failed()) continue;
			site = t;
			break;
		}
		if (site == INVALID_TILE) return fmt::format("no site for {}", info.console_name);
		CommandCost res = Command<Commands::BuildObject>::Do(DoCommandFlag::Auto, site, info.object, 0);
		bool expected = year >= info.first_year && year <= info.last_year;
		summary += fmt::format(" {}={}", info.console_name, res.Succeeded() ? "ok" : "locked");
		if (res.Succeeded() != expected) return fmt::format("{} in {}: built={} expected={}", info.console_name, year, res.Succeeded(), expected);
		if (!expected && res.GetErrorMessage() != STR_ERROR_GRID_PLANT_NOT_YET_AVAILABLE) return fmt::format("{} refused for another reason than its year", info.console_name);
	}
	GridConsoleReport(fmt::format("GTD_PLANTTEST_YEAR year={}{}", year, summary));
	return {};
}

/**
 * Build a player-owned generation park without any power station industry and check the
 * dispatch: cheap plants first, pumped hydro charging at night and generating at the peak, hydro
 * limited by its daily water.
 * @param gas_type Gas technology next to the coal plant: the open cycle gas turbine, or the
 *                 combined cycle, which is dearer than coal on fuel alone but cheaper with a high
 *                 carbon price (decision 69).
 * @return Empty string on success, else the failure reason.
 */
static std::string GridPlantDispatchTest(GridPlantType gas_type)
{
	std::vector<TileIndex> industry_plants;
	for (const Industry *ind : Industry::Iterate()) {
		if (GridIsPowerStation(ind)) industry_plants.push_back(ind->location.tile);
	}
	/* The largest town whose peak demand of today (demand by era) is at most 1.2 times the larger of
	 * the coal and the gas plant: the cheaper plant covers the night with room for pumping, the
	 * dearer one and pumped hydro top up the peaks. */
	const Fix max_peak = FixFromInt(std::max(GetGridPlantTypeInfo(GridPlantType::Coal).capacity, GetGridPlantTypeInfo(gas_type).capacity)) * 6 / 5;
	const Town *town = nullptr;
	for (const Town *t : Town::Iterate()) {
		if (FixMul(GridTownPeakDemand(t), GridDemandDailyPeakNow()) > max_peak) continue;
		if (town == nullptr || t->cache.population > town->cache.population) town = t;
	}
	if (town == nullptr) return "no town small enough for the test grid";

	/* The pumped hydro site is the rarest: start there, closest to the town. */
	TileIndex pumped = GridTestFindSite(GridPlantType::PumpedHydro, town->xy, 80, industry_plants);
	if (pumped == INVALID_TILE) return "no pumped hydro site";
	if (Command<Commands::BuildObject>::Do({DoCommandFlag::Execute, DoCommandFlag::Auto}, pumped, OBJECT_PUMPED_HYDRO, 0).Failed()) return "could not build pumped";
	TileIndex sub = GridConsoleBuildNear(pumped, OBJECT_SUBSTATION, 3);
	if (sub == INVALID_TILE) return "no substation next to the pumped hydro site";
	TileIndex tiles[3] = { pumped, INVALID_TILE, INVALID_TILE };
	GridPlantType types[3] = { GridPlantType::PumpedHydro, GridPlantType::Coal, gas_type };
	for (int i = 1; i < 3; i++) {
		tiles[i] = GridTestFindSite(types[i], sub, GRID_PLANT_CONNECT_RADIUS, {});
		if (tiles[i] == INVALID_TILE) return fmt::format("no site for {} at the substation", GetGridPlantTypeInfo(types[i]).console_name);
		if (Command<Commands::BuildObject>::Do({DoCommandFlag::Execute, DoCommandFlag::Auto}, tiles[i], GetGridPlantTypeInfo(types[i]).object, 0).Failed()) return fmt::format("could not build {}", GetGridPlantTypeInfo(types[i]).console_name);
	}
	TileIndex town_sub = GridConsoleBuildNear(town->xy, OBJECT_SUBSTATION, 8);
	if (town_sub == INVALID_TILE) return "no substation site in the town";
	std::string r = GridConsoleConnect(sub, town_sub);
	if (!r.empty()) return "connecting the town: " + r;

	auto plant_at = [](TileIndex t) -> GridPlant * {
		for (GridPlant *p : GridPlant::Iterate()) {
			if (p->tile == t && !p->IsIndustryPlant()) return p;
		}
		return nullptr;
	};
	GridPlant *p_pumped = plant_at(tiles[0]), *p_coal = plant_at(tiles[1]), *p_gas = plant_at(tiles[2]);
	if (p_pumped == nullptr || p_coal == nullptr || p_gas == nullptr) return "plants missing";
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (p->IsIndustryPlant() && p->owner == _local_company) return "an industry power station joined the test grid";
	}

	/* The cheaper of coal and the gas plant by merit order cost (fuel plus carbon price): coal
	 * before the carbon price, the gas turbine in 2020, the combined cycle when the carbon price is
	 * high although its fuel alone costs more than coal's (2030, decision 69). */
	const bool coal_cheaper = GridPlantMarginalCost(p_coal) <= GridPlantMarginalCost(p_gas);
	GridPlant *p_cheap = coal_cheaper ? p_coal : p_gas;
	GridPlant *p_dear = coal_cheaper ? p_gas : p_coal;
	std::string_view gas_name = GetGridPlantTypeInfo(gas_type).console_name;
	GridConsoleReport(fmt::format("GTD_PLANTTEST_COST coal_per_100mwh={} {}_per_100mwh={} fuel_cheap={} cheap={}", FixToInt(GridPlantMarginalCost(p_coal) * 100),
		gas_name, FixToInt(GridPlantMarginalCost(p_gas) * 100), GridPlantFuelCost(p_coal) <= GridPlantFuelCost(p_gas) ? "coal" : gas_name,
		GetGridPlantTypeInfo(p_cheap->type).console_name));

	/* Two days: the first warms up the ramps, the second is checked. */
	bool charged_night = false, generated_peak = false, dear_before_cheap = false, cheap_used = false;
	Fix cheap_cap = p_cheap->GetCapacity();
	/* The most the cheap plant can give in an hour: its capacity, or less while it ramps up. */
	const uint cheap_ramp = GetGridPlantTypeInfo(p_cheap->type).ramp;
	auto cheap_limit = [&]() { return cheap_ramp == 0 ? cheap_cap : std::min(cheap_cap, std::max<Fix>(0, p_cheap->output) + cheap_cap * cheap_ramp / 100); };
	Fix cheap_max = cheap_cap;
	for (uint day = 0; day < 2; day++) {
		for (uint hour = 0; hour < GRID_HOURS_PER_DAY; hour++) {
			cheap_max = cheap_limit();
			GridRunHour(hour);
			GridConsoleReport(fmt::format("GTD_PLANTTEST_HOUR day={} hour={} coal={} {}={} pumped={} pumped_soc={}", day, hour,
				FixToInt(p_coal->output), gas_name, FixToInt(p_gas->output), FixToInt(p_pumped->output), FixToInt(p_pumped->soc)));
			if (day == 0) continue;
			if (p_cheap->output > 0) cheap_used = true;
			if (p_dear->output > 0 && p_cheap->output < cheap_max) dear_before_cheap = true;
			if (hour <= 5 && p_dear->output > 0) dear_before_cheap = true; // low demand: never the dearer plant, not even for pumping
			if (hour <= 5 && p_pumped->output < 0) charged_night = true;
			if (hour >= 17 && hour <= 21 && p_pumped->output > 0) generated_peak = true;
		}
	}
	if (!cheap_used) return "the cheaper plant never ran";
	if (dear_before_cheap) return "the dearer plant ran while the cheaper plant had spare (ramp limited) capacity, or at night";
	if (!charged_night) return "pumped hydro did not charge at night";
	if (!generated_peak) return "pumped hydro did not generate at the evening peak";

	/* Much more demand: the dearer plant must join once the cheaper one is at full output. */
	uint old_scale = _grid_test_demand_scale;
	_grid_test_demand_scale = 20;
	bool dear_needed = false;
	for (uint hour = 8; hour < 14; hour++) {
		cheap_max = cheap_limit();
		GridRunHour(hour);
		GridConsoleReport(fmt::format("GTD_PLANTTEST_HIGH hour={} coal={} {}={}", hour, FixToInt(p_coal->output), gas_name, FixToInt(p_gas->output)));
		if (p_dear->output > 0 && p_cheap->output == cheap_cap) dear_needed = true;
		if (p_dear->output > 0 && p_cheap->output < cheap_max) dear_before_cheap = true;
	}
	_grid_test_demand_scale = old_scale;
	if (dear_before_cheap) return "the dearer plant ran while the cheaper one had spare capacity (high demand)";
	if (!dear_needed) return "the dearer plant did not cover the extra demand";
	GridConsoleReport(fmt::format("GTD_PLANTTEST_GRID town={} sub={} town_sub={} pumped={} coal={} {}={}", town->index.base(), sub.base(), town_sub.base(), tiles[0].base(), tiles[1].base(), gas_name, tiles[2].base()));
	return {};
}

/**
 * Build a substation on the first possible tile around a centre (costs counted).
 * @param centre Centre.
 * @param from First ring.
 * @param radius Last ring.
 * @param spent Money spent, increased by the cost.
 * @return The tile or INVALID_TILE.
 */
static TileIndex GridTestBuildSubstation(TileIndex centre, uint from, uint radius, Money &spent)
{
	for (uint r = from; r <= radius; r++) {
		for (int dy = -static_cast<int>(r); dy <= static_cast<int>(r); dy++) {
			for (int dx = -static_cast<int>(r); dx <= static_cast<int>(r); dx++) {
				if (std::max(std::abs(dx), std::abs(dy)) != static_cast<int>(r)) continue;
				TileIndex t = TileAddWrap(centre, dx, dy);
				if (t == INVALID_TILE) continue;
				CommandCost res = Command<Commands::BuildObject>::Do({DoCommandFlag::Execute, DoCommandFlag::Auto}, t, OBJECT_SUBSTATION, 0);
				if (res.Failed()) continue;
				spent += res.GetCost();
				return t;
			}
		}
	}
	return INVALID_TILE;
}

/**
 * A new company on a map without any power station industry starts its grid with its own money:
 * maximum loan, a coal plant at the coal site closest to the largest town, substations and the
 * line to the town. Everything must fit in the money available, and it is paid for.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridPlantStarterTest()
{
	Company *c = Company::Get(_local_company);
	Command<Commands::IncreaseLoan>::Do(DoCommandFlag::Execute, LoanCommand::Max, 0);
	Money budget = c->money;
	const Town *town = nullptr;
	for (const Town *t : Town::Iterate()) {
		if (town == nullptr || t->cache.population > town->cache.population) town = t;
	}
	if (town == nullptr) return "no town";

	TileIndex plant = GridTestFindSite(GridPlantType::Coal, town->xy, 40, {});
	if (plant == INVALID_TILE) return "no coal site near the town";
	CommandCost res = Command<Commands::BuildObject>::Do({DoCommandFlag::Execute, DoCommandFlag::Auto}, plant, OBJECT_COAL_PLANT, 0);
	if (res.Failed()) return "coal plant refused";
	Money spent = res.GetCost();
	Money plant_cost = spent;
	TileIndex sub = GridTestBuildSubstation(plant, 1, 3, spent);
	if (sub == INVALID_TILE) return "no substation site at the plant";
	if (DistanceMax(sub, town->xy) > GRID_TOWN_CONNECT_RADIUS) {
		TileIndex town_sub = GridTestBuildSubstation(town->xy, 0, 8, spent);
		if (town_sub == INVALID_TILE) return "no substation site in the town";
		/* The line: pylons and spans built by the connection helper. */
		size_t objects_before = Object::GetNumItems();
		std::set<GridSpanID> spans_before;
		for (const GridSpan *sp : GridSpan::Iterate()) spans_before.insert(sp->index);
		std::string r = GridConsoleConnect(sub, town_sub);
		if (!r.empty()) return "line: " + r;
		spent += GridGetStructureBuildCost(OBJECT_PYLON) * static_cast<int64_t>(Object::GetNumItems() - objects_before);
		for (const GridSpan *sp : GridSpan::Iterate()) {
			if (!spans_before.contains(sp->index)) spent += GridGetLineBuildCost(sp->GetLength());
		}
	}
	GridConsoleReport(fmt::format("GTD_PLANTTEST_STARTER year={} budget={} plant={} total={} town={}", TimerGameCalendar::year.base(), budget, plant_cost, spent, town->index.base()));
	if (spent > budget) return "the starter grid costs more than the money with the maximum loan";
	SubtractMoneyFromCompany(_local_company, CommandCost(ExpensesType::Construction, spent));
	return {};
}

/**
 * Build one plant of every technology near the first pumped hydro site and centre the view on it
 * (for screenshots).
 * @return Empty string on success, else the failure reason.
 */
static std::string GridPlantShowcase()
{
	TileIndex centre = GridTestFindSite(GridPlantType::PumpedHydro, INVALID_TILE, 0, {});
	if (centre == INVALID_TILE) return "no pumped hydro site";
	std::string built;
	for (GridPlantType type : _test_types) {
		TileIndex t = GridTestFindSite(type, centre, 10, {});
		if (t == INVALID_TILE || Command<Commands::BuildObject>::Do({DoCommandFlag::Execute, DoCommandFlag::Auto}, t, GetGridPlantTypeInfo(type).object, 0).Failed()) continue;
		built += fmt::format(" {}={}", GetGridPlantTypeInfo(type).console_name, t.base());
	}
	ScrollMainWindowToTile(centre, true);
	GridConsoleReport(fmt::format("GTD_PLANTSHOWCASE centre={}{}", centre.base(), built));
	return {};
}

/* ---------- Balance: a reasonable player (docs/opengtd/BALANCE.md) ---------- */

static constexpr Money GRID_BALANCE_RESERVE = 100000; ///< Cash the balance test player keeps after an investment.
static constexpr Money GRID_BALANCE_CASH_KEPT = 200000; ///< Cash the balance test player keeps when it repays its loan (N-1 reserve units raise the fixed costs, DECISIONS 72).

/**
 * Peak demand of a town in the current month (demand by era).
 * @param t Town.
 * @return MW.
 */
static Fix GridBalanceTownPeak(const Town *t)
{
	return FixMul(GridTownPeakDemand(t), GridDemandDailyPeakNow());
}

/**
 * Build cost of everything the local company owns on the grid: structures, plants and lines,
 * at today's prices (without town surcharges).
 * @param c Company.
 * @return Money.
 */
static Money GridBalanceAssets(CompanyID c)
{
	Money total = 0;
	for (const Object *o : Object::Iterate()) {
		if (GetTileOwner(o->location.tile) != c) continue;
		if (o->type != OBJECT_PYLON && o->type != OBJECT_SUBSTATION && GridPlantTypeForObject(o->type) == GridPlantType::End) continue;
		total += GridGetStructureBuildCost(o->type);
	}
	for (const GridSpan *sp : GridSpan::Iterate()) {
		if (sp->owner == c) total += GridGetLineBuildCost(sp->GetLength(), sp->line_type);
	}
	return total;
}

/**
 * A reasonable player starts a grid with its own money: maximum loan, one power station
 * technology (units sized for the demand), optional wind, solar and batteries at the plant, the
 * largest town and its neighbours connected until the planned demand is reached, then the
 * unused loan repaid.
 * @param main Main technology (thermal).
 * @param demand_permille Planned peak demand, permille of the main capacity (850: normal margin; above 1000: reliability neglected).
 * @param wind Wind turbines.
 * @param solar Solar farms.
 * @param battery Batteries.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridBalanceBuild(GridPlantType main, uint demand_permille, uint wind, uint solar, uint battery)
{
	Company *c = Company::Get(_local_company);
	Command<Commands::IncreaseLoan>::Do(DoCommandFlag::Execute, LoanCommand::Max, 0);
	const Money budget = c->money;
	/* Units of the main technology: as many as the largest town needs with the planned margin,
	 * but no more than the money pays for (the rest of the grid and a reserve need about 400,000). */
	const GridPlantTypeInfo &info = GetGridPlantTypeInfo(main);
	const Fix unit_planned = FixFromInt(info.capacity) * demand_permille / 1000;
	/* Batteries are firm capacity for the evening peak. */
	const Fix battery_planned = FixFromInt(GetGridPlantTypeInfo(GridPlantType::Battery).capacity) * battery * demand_permille / 1000;
	const Town *largest = nullptr;
	for (const Town *t : Town::Iterate()) {
		if (largest == nullptr || t->cache.population > largest->cache.population) largest = t;
	}
	if (largest == nullptr) return "no town";
	Money extras = GridPlantBuildCost(GridPlantType::Wind) * wind + GridPlantBuildCost(GridPlantType::Solar) * solar + GridPlantBuildCost(GridPlantType::Battery) * battery;
	int64_t affordable = (budget - extras - 400000) / std::max<Money>(1, GridPlantBuildCost(main));
	uint units = std::max<uint>(1, static_cast<uint>((GridBalanceTownPeak(largest) + unit_planned - 1) / unit_planned));
	units = static_cast<uint>(std::clamp<int64_t>(affordable, 1, units));
	const Fix planned = unit_planned * units + battery_planned;
	/* The largest town whose peak fits the plan. */
	const Town *anchor = nullptr;
	for (const Town *t : Town::Iterate()) {
		if (GridBalanceTownPeak(t) > planned) continue;
		if (anchor == nullptr || t->cache.population > anchor->cache.population) anchor = t;
	}
	if (anchor == nullptr) return "no town small enough";
	const Fix anchor_peak = GridBalanceTownPeak(anchor);

	/* The towns: the largest, then its neighbours (closest first) while the plan has room. */
	std::vector<const Town *> towns = { anchor };
	Fix peak = anchor_peak;
	std::vector<const Town *> near;
	for (const Town *t : Town::Iterate()) {
		if (t != anchor && DistanceMax(t->xy, anchor->xy) <= 40) near.push_back(t);
	}
	std::sort(near.begin(), near.end(), [&](const Town *a, const Town *b) {
		uint da = DistanceMax(a->xy, anchor->xy), db = DistanceMax(b->xy, anchor->xy);
		return da != db ? da < db : a->index < b->index;
	});
	for (const Town *t : near) {
		Fix p = GridBalanceTownPeak(t);
		if (peak + p > planned) continue;
		peak += p;
		towns.push_back(t);
	}

	/* The power station(s) and their substation. */
	TileIndex site = GridTestFindSite(main, anchor->xy, 40, {});
	if (site == INVALID_TILE) return fmt::format("no {} site near the town", info.console_name);
	if (Command<Commands::BuildObject>::Do({DoCommandFlag::Execute, DoCommandFlag::Auto}, site, info.object, 0).Failed()) return "plant refused";
	Money spent = 0;
	TileIndex sub = GridTestBuildSubstation(site, 1, 3, spent);
	if (sub == INVALID_TILE) return "no substation site at the plant";
	for (uint i = 1; i < units; i++) {
		TileIndex t = GridTestFindSite(main, sub, GRID_PLANT_CONNECT_RADIUS, {});
		if (t == INVALID_TILE || Command<Commands::BuildObject>::Do({DoCommandFlag::Execute, DoCommandFlag::Auto}, t, info.object, 0).Failed()) return "no site for another unit";
	}
	auto build_near_sub = [&](ObjectType type, uint count) {
		for (uint i = 0; i < count; i++) {
			if (GridConsoleBuildNear(sub, type, GRID_PLANT_CONNECT_RADIUS - 1) == INVALID_TILE) return false;
		}
		return true;
	};
	if (!build_near_sub(OBJECT_WIND_TURBINE, wind) || !build_near_sub(OBJECT_SOLAR_FARM, solar) || !build_near_sub(OBJECT_BATTERY, battery)) return "no site for the renewables";

	/* Every town gets a substation (unless one is already in reach), connected to the closest one built. */
	std::vector<TileIndex> subs = { sub };
	std::string town_list;
	for (const Town *t : towns) {
		bool covered = false;
		for (TileIndex s : subs) covered |= DistanceMax(s, t->xy) <= GRID_TOWN_CONNECT_RADIUS;
		if (!covered) {
			TileIndex ts = GridConsoleBuildNear(t->xy, OBJECT_SUBSTATION, 8);
			if (ts == INVALID_TILE) return "no substation site in a town";
			TileIndex from = subs[0];
			for (TileIndex s : subs) {
				if (DistanceManhattan(s, ts) < DistanceManhattan(from, ts)) from = s;
			}
			std::string r = GridConsoleConnect(from, ts);
			if (!r.empty()) return "line: " + r;
			subs.push_back(ts);
		}
		town_list += fmt::format("{}{}:{}", town_list.empty() ? "" : ",", t->index.base(), t->cache.population);
	}

	spent = GridBalanceAssets(_local_company);
	GridConsoleReport(fmt::format("GTD_BALANCE_BUILD year={} tech={} units={} capacity={} wind={} solar={} battery={} planned_peak={} peak={} towns={} budget={} spent={}",
		TimerGameCalendar::year.base(), info.console_name, units, info.capacity * units, wind, solar, battery, FixToInt(planned), FixToInt(peak), town_list, budget, spent));
	/* The build commands ran with Execute and paid for themselves (DoCommand books the cost). */
	if (spent > budget) return "the grid costs more than the money with the maximum loan";
	/* Repay the loan not needed, keeping a cash reserve. */
	Money spare = c->money - GRID_BALANCE_CASH_KEPT;
	spare -= spare % LOAN_INTERVAL;
	if (spare >= LOAN_INTERVAL) Command<Commands::DecreaseLoan>::Do(DoCommandFlag::Execute, LoanCommand::Amount, std::min<Money>(spare, c->current_loan));
	return {};
}

/** @copydoc IConsoleCmdProc */
static bool ConGridBalance(std::span<std::string_view> argv)
{
	if (argv.size() < 2 || argv.size() > 6) {
		IConsolePrint(CC_HELP, "Balance test: a reasonable player builds a grid with its own money. Usage: 'gtd_balance <auto|coal|oil|ocgt|ccgt|hydro|nuclear> [<demand permille of capacity, default 850>] [<wind>] [<solar>] [<battery>]'. 'auto' picks the era's best value: coal before 1990, combined cycle gas from 1990, plus two wind turbines from 2010 and two solar farms from 2020.");
		return true;
	}
	if (!Company::IsValidID(_local_company)) return false;
	const int32_t year = TimerGameCalendar::year.base();
	GridPlantType main = GridPlantTypeFromName(argv[1]);
	uint wind = 0, solar = 0, battery = 0;
	if (argv[1] == "auto") {
		main = year < 1990 ? GridPlantType::Coal : GridPlantType::GasCCGT;
		if (year >= 2020) {
			wind = 2;
			solar = 2;
		} else if (year >= 2010) {
			wind = 2;
		}
	}
	if (main == GridPlantType::End || GetGridPlantTypeInfo(main).kind != GridPlantKind::Thermal) return false;
	uint demand = 850;
	if (argv.size() > 2) demand = ParseInteger(argv[2]).value_or(850);
	if (argv.size() > 3) wind = ParseInteger(argv[3]).value_or(0);
	if (argv.size() > 4) solar = ParseInteger(argv[4]).value_or(0);
	if (argv.size() > 5) battery = ParseInteger(argv[5]).value_or(0);
	Backup<CompanyID> cur_company(_current_company, _local_company);
	std::string result = GridBalanceBuild(main, std::clamp<uint>(demand, 100, 3000), wind, solar, battery);
	cur_company.Restore();
	GridConsoleReport(fmt::format("GTD_BALANCE {}", result.empty() ? "PASS" : "FAIL " + result));
	return true;
}

/**
 * Peak demand of the towns the local company supplies (this month's curve) and its dispatchable capacity.
 * @param[out] peak MW.
 * @param[out] capacity MW of thermal plants.
 */
static void GridBalancePeakAndCapacity(Fix &peak, Fix &capacity, Fix *stranded = nullptr, Fix *largest = nullptr)
{
	peak = 0;
	capacity = 0;
	if (stranded != nullptr) *stranded = 0;
	if (largest != nullptr) *largest = 0;
	for (const auto &[tid, ts] : _grid_towns) {
		if (ts.supplier == _local_company && Town::IsValidID(tid)) peak += GridBalanceTownPeak(Town::Get(tid));
	}
	/* Only plants whose substation reaches a customer count (a stranded unit serves nobody). */
	std::set<TileIndex> reach = GridSubstationsReachingLoad();
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (p->owner != _local_company || (p->kind != GridPlantKind::Thermal && p->kind != GridPlantKind::Battery)) continue;
		if (GridPlantIsStranded(p, &reach)) {
			if (stranded != nullptr) *stranded += p->GetCapacity();
			continue;
		}
		capacity += p->GetCapacity();
		if (largest != nullptr && GridPlantHasOutages(p)) *largest = std::max(*largest, GridPlantUnitSize(p));
	}
}

/**
 * The reasonable player reconnects its stranded plants: a line from each own substation that holds a
 * stranded plant to the nearest own substation that reaches a customer.
 * @return Number of substations reconnected.
 */
static uint GridBalanceReconnect()
{
	std::set<TileIndex> reach = GridSubstationsReachingLoad();
	std::set<TileIndex> stranded;
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (p->owner != _local_company || !GridPlantIsStranded(p, &reach)) continue;
		stranded.insert(GridFindPlantSubstation(p, &reach));
	}
	uint done = 0;
	for (TileIndex s : stranded) {
		TileIndex from = INVALID_TILE;
		for (TileIndex r : reach) {
			if (GetTileOwner(r) != _local_company) continue;
			if (from == INVALID_TILE || DistanceManhattan(r, s) < DistanceManhattan(from, s)) from = r;
		}
		if (from == INVALID_TILE) continue;
		std::string r = GridConsoleConnect(from, s);
		GridConsoleReport(fmt::format("GTD_BALANCE_RECONNECT year={} sub={} from={} result={}", TimerGameCalendar::year.base(), s.base(), from.base(), r.empty() ? "OK" : r));
		if (r.empty()) done++;
	}
	return done;
}

/**
 * The reasonable player pays into the community fund of the towns that refuse construction near some
 * tiles, when it has the money to spare (DECISIONS 85).
 * @param tiles Tiles the player wants to build at.
 * @return Number of towns funded.
 */
static uint GridBalanceFundTowns(std::initializer_list<TileIndex> tiles)
{
	Company *c = Company::Get(_local_company);
	uint funded = 0;
	for (const Town *t : Town::Iterate()) {
		auto it = _grid_towns.find(t->index);
		if (it == _grid_towns.end() || it->second.opposition < 600 || it->second.fund_cooldown > 0) continue;
		bool near = false;
		for (TileIndex tile : tiles) near |= tile != INVALID_TILE && DistanceMax(tile, t->xy) <= GridTownConcernRadius(t);
		if (!near || c->money - GRID_BALANCE_RESERVE < GridCommunityFundCost(t)) continue;
		CommandCost ret = Command<Commands::GridCommunityFund>::Do(DoCommandFlag::Execute, t->index);
		GridConsoleReport(fmt::format("GTD_BALANCE_FUND year={} month={} town={} cost={} opposition={} result={}", TimerGameCalendar::year.base(), TimerGameCalendar::month + 1,
			t->index.base(), ret.GetCost(), it->second.opposition, ret.Succeeded() ? "OK" : "refused"));
		if (ret.Succeeded()) funded++;
	}
	return funded;
}

/**
 * The reasonable player reinforces its most loaded line: a span whose flow at the daily peak (the flow
 * of this hour scaled by the demand curve) passes 90 % of its rating becomes a heavy line; near a town
 * that refuses it, the player pays into the community fund, and where that does not help a short span
 * becomes an underground cable when that carries more.
 * @return Whether a span was upgraded.
 */
static bool GridBalanceReinforce()
{
	const Fix now = GridDemandCurve(TimerGameEconomy::date_fract * GRID_HOURS_PER_DAY / Ticks::DAY_TICKS);
	const Fix peak = GridDemandDailyPeakNow();
	if (now <= 0) return false;
	GridSpan *worst = nullptr;
	Fix worst_load = 0;
	for (GridSpan *sp : GridSpan::Iterate()) {
		if (sp->owner != _local_company || sp->line_type == GridLineType::Heavy) continue;
		Fix rating = FixFromInt(GetGridLineTypeSpec(sp->line_type).rating);
		/* A tripped span carries nothing now but was loaded: count it as overloaded. */
		Fix load = sp->IsInService() ? FixDiv(FixMul(FixAbs(sp->flow), FixDiv(peak, now)), rating) : FIX_ONE * 2;
		if (load > worst_load) {
			worst = sp;
			worst_load = load;
		}
	}
	if (worst == nullptr || worst_load * 10 < FIX_ONE * 9) return false;
	Company *c = Company::Get(_local_company);
	const TileIndex a = worst->tile_a, b = worst->tile_b;
	auto upgrade = [&](GridLineType type) {
		Money cost = GridGetLineBuildCost(worst->GetLength(), type) - GridGetLineBuildCost(worst->GetLength(), worst->line_type);
		if (c->money + (c->GetMaxLoan() - c->current_loan) - GRID_BALANCE_RESERVE < cost) return std::string("no money");
		Money need = cost + GRID_BALANCE_RESERVE - c->money;
		if (need > 0) {
			need += LOAN_INTERVAL - 1;
			need -= need % LOAN_INTERVAL;
			Command<Commands::IncreaseLoan>::Do(DoCommandFlag::Execute, LoanCommand::Amount, std::min<Money>(need, c->GetMaxLoan() - c->current_loan));
		}
		CommandCost ret = Command<Commands::UpgradePowerLine>::Do(DoCommandFlag::Execute, a, b, type);
		return ret.Succeeded() ? std::string{} : std::string("refused");
	};
	const uint length = worst->GetLength();
	std::string result = upgrade(GridLineType::Heavy);
	GridLineType done = GridLineType::Heavy;
	if (result == "refused" && GridBalanceFundTowns({a, b}) > 0) result = upgrade(GridLineType::Heavy);
	if (result == "refused" && worst->line_type != GridLineType::Cable && GetGridLineTypeSpec(GridLineType::Cable).rating > GetGridLineTypeSpec(worst->line_type).rating) {
		result = upgrade(GridLineType::Cable);
		done = GridLineType::Cable;
	}
	GridConsoleReport(fmt::format("GTD_BALANCE_REINFORCE year={} month={} span={}-{} length={} peak_loading={} type={} result={}", TimerGameCalendar::year.base(), TimerGameCalendar::month + 1,
		a.base(), b.base(), length, FixToInt(worst_load * 100), done == GridLineType::Heavy ? "heavy" : "cable", result.empty() ? "OK" : result));
	return result.empty();
}

/**
 * The reasonable player's monthly investment: when the peak demand of its towns passes 95 % of its
 * dispatchable capacity without its largest unit (N-1), it builds another unit of its first technology (or a cheaper peaking unit) at a substation,
 * borrowing if needed (within the maximum loan).
 * @return Console name of the technology built, or empty.
 */
static std::string GridBalanceExpand()
{
	/* N-1: the peak must be covered with the largest unit out (forced outage or maintenance), with a 5 % margin. */
	Fix peak, capacity, largest;
	GridBalancePeakAndCapacity(peak, capacity, nullptr, &largest);
	if (capacity == 0 || peak * 100 <= (capacity - largest) * 95) return {};
	const GridPlant *first = nullptr;
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (p->owner == _local_company && p->kind == GridPlantKind::Thermal) { first = p; break; }
	}
	if (first == nullptr) return {};
	Company *c = Company::Get(_local_company);
	/* Another unit of the first technology; when the money does not reach, a cheaper peaking unit
	 * (open cycle gas turbine, else oil). The unit, a substation and a short line if it cannot join
	 * an existing substation. */
	GridPlantType type = GridPlantType::End;
	Money cost = 0;
	for (GridPlantType t : { first->type, GridPlantType::GasOCGT, GridPlantType::Oil }) {
		if (!GridIsPlantTypeAvailable(t)) continue;
		cost = GridPlantBuildCost(t) + GridGetStructureBuildCost(OBJECT_SUBSTATION) + GridGetLineBuildCost(20);
		if (c->money + (c->GetMaxLoan() - c->current_loan) - GRID_BALANCE_RESERVE >= cost) {
			type = t;
			break;
		}
	}
	if (type == GridPlantType::End) return {};
	const GridPlantTypeInfo &info = GetGridPlantTypeInfo(type);
	/* Only substations that reach a customer: a plant beside a stranded substation would be stranded too. */
	std::set<TileIndex> reach = GridSubstationsReachingLoad();
	std::vector<TileIndex> subs;
	for (const Object *o : Object::Iterate()) {
		if (o->type == OBJECT_SUBSTATION && GetTileOwner(o->location.tile) == _local_company && reach.contains(o->location.tile)) subs.push_back(o->location.tile);
	}
	if (subs.empty()) return {};
	/* Borrow first: the build commands check the money. Unused loan is repaid in January. */
	Money need = cost + GRID_BALANCE_RESERVE - c->money;
	if (need > 0) {
		need += LOAN_INTERVAL - 1;
		need -= need % LOAN_INTERVAL;
		Command<Commands::IncreaseLoan>::Do(DoCommandFlag::Execute, LoanCommand::Amount, std::min<Money>(need, c->GetMaxLoan() - c->current_loan));
	}
	std::string result;
	TileIndex site = INVALID_TILE;
	for (TileIndex s : subs) {
		site = GridTestFindSite(type, s, GRID_PLANT_CONNECT_RADIUS, {});
		if (site != INVALID_TILE) break;
	}
	TileIndex new_sub = INVALID_TILE;
	if (site == INVALID_TILE) site = GridTestFindSite(type, first->tile, 24, {});
	if (site == INVALID_TILE) {
		/* No site near the grid: the towns around refuse, or the land is taken. Win back the supplied
		 * towns that refuse (community fund), then look near the grid again and farther away. */
		std::vector<TileIndex> refusing;
		for (const auto &[tid, ts] : _grid_towns) {
			if (ts.supplier == _local_company && ts.opposition >= 600 && Town::IsValidID(tid)) refusing.push_back(Town::Get(tid)->xy);
		}
		uint funded = 0;
		for (TileIndex t : refusing) funded += GridBalanceFundTowns({t});
		if (funded > 0) {
			for (TileIndex s : subs) {
				site = GridTestFindSite(type, s, GRID_PLANT_CONNECT_RADIUS, {});
				if (site != INVALID_TILE) break;
			}
			if (site == INVALID_TILE) site = GridTestFindSite(type, first->tile, 24, {});
		}
		if (site == INVALID_TILE) site = GridTestFindSite(type, first->tile, 48, {});
	}
	if (site == INVALID_TILE) {
		result = "no site";

	} else {
		/* A site away from the grid gets its substation and line first; when the line cannot be
		 * built, the substation is removed again and no plant is built (it would be stranded). */
		bool joined = false;
		for (TileIndex s : subs) joined |= DistanceMax(s, site) <= GRID_PLANT_CONNECT_RADIUS;
		if (!joined) {
			Money spent = 0;
			new_sub = GridTestBuildSubstation(site, 1, 3, spent);
			TileIndex from = subs[0];
			for (TileIndex s : subs) {
				if (DistanceManhattan(s, site) < DistanceManhattan(from, site)) from = s;
			}
			if (new_sub == INVALID_TILE || !GridConsoleConnect(from, new_sub).empty()) {
				result = "not connected";
				if (new_sub != INVALID_TILE) Command<Commands::LandscapeClear>::Do(DoCommandFlag::Execute, new_sub);
			}
		}
		if (result.empty() && Command<Commands::BuildObject>::Do({DoCommandFlag::Execute, DoCommandFlag::Auto}, site, info.object, 0).Failed()) result = "refused";
	}
	GridConsoleReport(fmt::format("GTD_BALANCE_EXPAND year={} month={} tech={} site={} new_sub={} peak={} capacity={} result={}", TimerGameCalendar::year.base(), TimerGameCalendar::month + 1,
		info.console_name, site.base(), new_sub.base(), FixToInt(peak), FixToInt(capacity), result.empty() ? "OK" : result));
	/* Refused near a town: win it back for the next attempt. */
	if (!result.empty() && site != INVALID_TILE) GridBalanceFundTowns({site, subs[0]});
	return result.empty() ? std::string(info.console_name) : std::string{};
}

/** @copydoc IConsoleCmdProc */
static bool ConGridBalanceReport(std::span<std::string_view> argv)
{
	if (argv.empty() || argv.size() > 2) {
		IConsolePrint(CC_HELP, "Balance test report, run monthly: money, loan, the finances of last year and the grid of the local company; with 'play', the player also adds a unit when the peak passes 95 % of its capacity without its largest unit (N-1), reinforces a line loaded above 90 % at the peak (heavy line, else cable; a community fund for a refusing town), reconnects stranded plants and, in January, repays the loan down to a cash reserve. Usage: 'gtd_balance_report [play]'.");
		return true;
	}
	if (!Company::IsValidID(_local_company)) return false;
	Company *c = Company::Get(_local_company);
	std::string expanded;
	if (argv.size() == 2 && argv[1] == "play") {
		Backup<CompanyID> cur_company(_current_company, _local_company);
		if (TimerGameCalendar::month == 0) GridBalanceReconnect();
		expanded = GridBalanceExpand();
		if (GridBalanceReinforce()) expanded += expanded.empty() ? "reinforce" : "+reinforce";
		if (TimerGameCalendar::month == 0) {
			/* Once a year: repay the loan down to a cash reserve. */
			Money spare = std::min<Money>(c->money - GRID_BALANCE_CASH_KEPT, c->current_loan);
			spare -= spare % LOAN_INTERVAL;
			if (spare >= LOAN_INTERVAL) Command<Commands::DecreaseLoan>::Do(DoCommandFlag::Execute, LoanCommand::Amount, spare);
		}
		cur_company.Restore();
	}
	const Expenses &e = c->yearly_expenses[1];
	Money total = 0;
	for (Money m : e) total += m;
	GridCompanyScores sc = GridGetCompanyScores(_local_company);
	const GridCompanyState &cs = GridFindCompanyState(_local_company);
	Fix co2 = 0, gen = 0, wind = 0, solar = 0;
	for (uint i = 0; i < std::min<uint>(12, cs.num_old_stats); i++) {
		co2 += cs.old_stats[i].co2;
		wind += cs.old_stats[i].generation[to_underlying(GridPlantKind::Wind)];
		solar += cs.old_stats[i].generation[to_underlying(GridPlantKind::Solar)];
		for (uint k = 0; k < std::size(cs.old_stats[i].generation); k++) {
			if (!GridPlantIsStorage(static_cast<GridPlantKind>(k))) gen += cs.old_stats[i].generation[k];
		}
	}
	uint32_t saidi = 0, events = 0;
	for (uint i = 0; i < std::min<uint>(12, cs.num_old_stats); i++) {
		saidi += cs.old_stats[i].saidi;
		events += cs.old_stats[i].ufls + cs.old_stats[i].collapses;
	}
	Fix peak, capacity, stranded;
	GridBalancePeakAndCapacity(peak, capacity, &stranded);
	uint opposition = 0;
	for (const auto &[tid, ts] : _grid_towns) {
		if (ts.supplier == _local_company) opposition = std::max<uint>(opposition, ts.opposition);
	}
	Money capacity_payment = 0;
	Fix unserved = 0, excused = 0;
	uint excused_events = 0;
	for (uint i = 0; i < std::min<uint>(12, cs.num_old_stats); i++) {
		capacity_payment += cs.old_stats[i].capacity_payment;
		unserved += cs.old_stats[i].unserved;
		excused += cs.old_stats[i].excused;
		excused_events += cs.old_stats[i].excused_events;
	}
	GridConsoleReport(fmt::format("GTD_BALANCE_YEAR year={} month={} money={} loan={} value={} last_year: sales={} fuel={} maint={} penalties={} carbon={} regulator={} construction={} interest={} total={} grid: reliability={} saidi_12m={} events_12m={} trips_total={} population={} growth={} expanded={} opposition={} peak_mw={} firm_mw={} gen_mwh={} wind_mwh={} solar_mwh={} co2_t={} stranded_mw={}",
		TimerGameCalendar::year.base(), TimerGameCalendar::month + 1, c->money, c->current_loan, sc.value,
		-e[ExpensesType::TrainRevenue], e[ExpensesType::TrainRun], e[ExpensesType::Property], e[ExpensesType::RoadVehRun], e[ExpensesType::AircraftRun], e[ExpensesType::ShipRun],
		e[ExpensesType::Construction], e[ExpensesType::LoanInterest], -total, sc.reliability, saidi, events, _grid_stats.trips, sc.population, sc.growth, expanded.empty() ? "-" : expanded, opposition, FixToInt(peak), FixToInt(capacity), FixToInt(gen), FixToInt(wind), FixToInt(solar), FixToInt(co2), FixToInt(stranded))
		+ fmt::format(" capacity_payment_12m={} unserved_12m={} excused_12m={} excused_events_12m={} tariff={} cap={}",
		capacity_payment, FixToInt(unserved), FixToInt(excused), excused_events, cs.tariff, GridCompanyPriceCap(_local_company, TimerGameCalendar::year.base())));
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridPlantTest(std::span<std::string_view> argv)
{
	if (argv.size() != 2 && !(argv.size() == 3 && argv[1] == "dispatch")) {
		IConsolePrint(CC_HELP, "Test player-built power plants (headless tests). Usage: 'gtd_planttest <siting|year|dispatch [ocgt|ccgt]|showcase|starter>'.");
		return true;
	}
	if (!Company::IsValidID(_local_company)) return false;
	Backup<CompanyID> cur_company(_current_company, _local_company);
	std::string result;
	if (argv[1] == "starter") {
		/* Real money: no override. */
		result = GridPlantStarterTest();
		cur_company.Restore();
		GridConsoleReport(fmt::format("GTD_PLANTTEST {} {}", argv[1], result.empty() ? "PASS" : "FAIL " + result));
		return true;
	}
	GridGiveTestMoney(_local_company);
	if (argv[1] == "siting") {
		result = GridPlantSitingTest();
	} else if (argv[1] == "year") {
		result = GridPlantYearTest();
	} else if (argv[1] == "dispatch") {
		GridPlantType gas = argv.size() == 3 ? GridPlantTypeFromName(argv[2]) : GridPlantType::GasOCGT;
		if (gas != GridPlantType::GasOCGT && gas != GridPlantType::GasCCGT) {
			cur_company.Restore();
			return false;
		}
		result = GridPlantDispatchTest(gas);
	} else if (argv[1] == "showcase") {
		result = GridPlantShowcase();
	} else {
		cur_company.Restore();
		return false;
	}
	cur_company.Restore();
	GridConsoleReport(fmt::format("GTD_PLANTTEST {} {}", argv[1], result.empty() ? "PASS" : "FAIL " + result));
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridPlants(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "List the power plants of all companies. Usage: 'gtd_plants'.");
		return true;
	}
	for (const GridPlant *p : GridPlant::Iterate()) {
		GridConsoleReport(fmt::format("GTD_PLANTINFO {} type={} kind={} owner={} tile={} output={} soc={} cap={} outage_hours={} planned={} maint_year={}", p->index.base(), GetGridPlantTypeInfo(p->type).console_name,
			to_underlying(p->kind), p->owner.base(), p->tile.base(), FixToInt(p->output), FixToInt(p->soc), FixToInt(p->GetCapacity()), p->outage_hours, p->outage_planned ? 1 : 0, p->maint_year));
	}
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridPlantWindows(std::span<std::string_view> argv)
{
	if (argv.size() < 2) {
		IConsolePrint(CC_HELP, "Open plant windows (for screenshots). Usage: 'gtd_plantwindow picker [<technology>]' (the power station picker, with a technology selected), 'gtd_plantwindow pickerlist' (open the picker and report its rows) or 'gtd_plantwindow <coal|oil|ocgt|ccgt|hydro|nuclear|pumped|wind|solar|battery>' (structure window of the first such plant).");
		return true;
	}
	if (argv[1] == "picker" || argv[1] == "pickerlist") {
		ShowGridToolbar();
		Window *w = FindWindowById(WindowClass::GridToolbar, 0);
		if (w == nullptr) return false;
		if (FindWindowById(WindowClass::GridPlantPicker, 0) == nullptr) w->OnClick({}, WID_GRT_PLANT, 1);
		if (argv[1] == "pickerlist") return GridReportPlantPicker();
		if (argv.size() > 2) return GridSelectPickerPlant(GridPlantTypeFromName(argv[2]));
		return true;
	}
	GridPlantType type = GridPlantTypeFromName(argv[1]);
	if (type == GridPlantType::End) return false;
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (p->type != type) continue;
		ShowGridStructureWindow(p->tile);
		return true;
	}
	return false;
}

/**
 * Place the signs that steer the main menu view over the title game (see intro_gui.cpp): the
 * largest town, the first thermal plant and the first wind turbine of the local company. The
 * view pans from one to the next; each sign is offset so that its subject shows beside the
 * main menu window instead of behind it. Used by tools/make_title_save.sh.
 * @copydoc IConsoleCmdProc
 */
static bool ConGridTitleSigns(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Place the main menu view signs (T1, T2, ...) on the largest town and the local company's plants, for the title game. Usage: 'gtd_title_signs'.");
		return true;
	}
	const Town *town = nullptr;
	for (const Town *t : Town::Iterate()) {
		if (town == nullptr || t->cache.population > town->cache.population) town = t;
	}
	std::vector<std::pair<TileIndex, int>> stops; // Subject and horizontal offset in tiles (positive: the subject shows left of the centre).
	if (town != nullptr) stops.emplace_back(town->xy, 7);
	for (GridPlantKind kind : {GridPlantKind::Thermal, GridPlantKind::Wind}) {
		for (const GridPlant *p : GridPlant::Iterate()) {
			if (p->owner != _local_company || p->kind != kind) continue;
			stops.emplace_back(p->tile, stops.size() % 2 == 0 ? 7 : -7);
			break;
		}
	}
	uint placed = 0;
	Backup<CompanyID> cur_company(_current_company, OWNER_DEITY);
	for (const auto &[tile, offset] : stops) {
		TileIndex t = TileAddWrap(tile, -offset, offset);
		if (t == INVALID_TILE) t = tile;
		if (auto result = Command<Commands::PlaceSign>::Do(DoCommandFlag::Execute, t, fmt::format("T{} P 12", placed + 1));
			std::get<CommandCost>(result).Succeeded()) {
			placed++;
		}
	}
	cur_company.Restore();
	GridConsoleReport(fmt::format("GTD_TITLE_SIGNS {}", placed));
	return true;
}

/** Register the console commands of the player-built plants. */
void GridPlantRegisterConsoleCommands()
{
	IConsole::CmdRegister("gtd_buildplant", ConGridBuildPlant, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_planttest", ConGridPlantTest, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_balance", ConGridBalance, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_balance_report", ConGridBalanceReport, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_plants", ConGridPlants);
	IConsole::CmdRegister("gtd_plantwindow", ConGridPlantWindows);
	IConsole::CmdRegister("gtd_title_signs", ConGridTitleSigns, ConHookGridNoNetwork);
}
