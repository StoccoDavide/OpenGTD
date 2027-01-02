/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_rules_console.cpp Console commands that test the game rules: tariff response, licence
 * revocation, map power station purchase, import pricing and town decline (decisions 71-76).
 */

#include "../stdafx.h"
#include "../console_func.h"
#include "../console_internal.h"
#include "../command_func.h"
#include "../company_base.h"
#include "../company_func.h"
#include "../core/backup_type.hpp"
#include "../core/string_consumer.hpp"
#include "../industry.h"
#include "../object_base.h"
#include "../town.h"
#include "../map_func.h"
#include "../window_func.h"
#include "../openttd.h"
#include "../object_cmd.h"
#include "../landscape_cmd.h"
#include "../timer/timer_game_calendar.h"
#include "../timer/timer_game_economy.h"
#include "grid.h"
#include "grid_cmd.h"
#include "grid_console.h"
#include "grid_sim.h"
#include "grid_carbon.h"
#include "grid_interconnector.h"
#include "grid_plant_types.h"
#include "grid_line_types.h"

#include "../safeguards.h"

/** @copydoc IConsoleCmdProc */
static bool ConGridSetMoney(std::span<std::string_view> argv)
{
	if (argv.size() != 2) {
		IConsolePrint(CC_HELP, "Test only: set the cash of the local company (at most +/- the test money). Usage: 'gtd_setmoney <amount>'.");
		return true;
	}
	auto v = ParseInteger<int64_t>(argv[1]);
	Company *c = Company::GetIfValid(_local_company);
	if (!v.has_value() || c == nullptr) return false;
	c->money = Clamp<Money>(*v, -GRID_TEST_MONEY, GRID_TEST_MONEY);
	GridConsoleReport(fmt::format("GTD_SETMONEY money={} loan={} max_loan={}", c->money, c->current_loan, c->GetMaxLoan()));
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridTariff(std::span<std::string_view> argv)
{
	if (argv.size() != 2) {
		IConsolePrint(CC_HELP, "Set the electricity tariff of the local company through the command. Usage: 'gtd_tariff <percent>'.");
		return true;
	}
	auto v = ParseInteger<uint32_t>(argv[1]);
	if (!v.has_value() || !Company::IsValidID(_local_company)) return false;
	Backup<CompanyID> cur_company(_current_company, _local_company);
	CommandCost ret = Command<Commands::SetGridTariff>::Do(DoCommandFlag::Execute, static_cast<uint16_t>(std::min<uint32_t>(*v, UINT16_MAX)));
	cur_company.Restore();
	GridConsoleReport(fmt::format("GTD_TARIFF {} {}", *v, ret.Succeeded() ? "ok" : "refused"));
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridRules(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Report the game rule state: tariff, licence, price cap and supplied towns. Usage: 'gtd_rules'.");
		return true;
	}
	const int32_t year = TimerGameCalendar::year.base();
	for (const Company *c : Company::Iterate()) {
		const GridCompanyState &cs = GridFindCompanyState(c->index);
		Money operating = 0;
		for (uint i = 0; i < to_underlying(GridLedger::End); i++) operating -= cs.last_money[i];
		GridConsoleReport(fmt::format("GTD_RULES company={} year={} month={} money={} loan={} tariff={} avg_tariff={} demand_permille={} price_cap={} licence={} strikes={} months_bankrupt={} last_grid_result={} last_regulator={}",
			c->index.base(), year, TimerGameCalendar::month + 1, c->money, c->current_loan, cs.tariff, cs.avg_tariff, GridTariffDemandPermille(cs.tariff), GridCompanyPriceCap(c->index, year),
			to_underlying(cs.licence), cs.licence_strikes, c->months_of_bankruptcy, operating, cs.last_money[to_underlying(GridLedger::Regulator)]));
	}
	for (const Town *t : Town::Iterate()) {
		auto it = _grid_towns.find(t->index);
		if (it == _grid_towns.end() || !Company::IsValidID(it->second.supplier)) continue;
		const GridTownState &ts = it->second;
		GridConsoleReport(fmt::format("GTD_RULES_TOWN {} supplier={} pop={} houses={} reliability={} poor_months={} opposition={} opp_price={} growth_factor={} opp_pylons={} opp_pollution={} opp_blackouts={} goodwill={} fund={} fund_cooldown={}",
			t->index.base(), ts.supplier.base(), t->cache.population, t->cache.num_houses, ts.last_reliability, ts.poor_months, ts.opposition, ts.opp_price, GridTownGrowthFactor(t),
			ts.opp_pylons, ts.opp_pollution, ts.opp_blackouts, ts.goodwill, ts.fund, ts.fund_cooldown));
	}
	return true;
}

/**
 * Purchase of a map power station: a substation in reach of a station nobody runs pays its book value,
 * the same in the test run and the execution; the next substation in reach pays nothing more.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridTakeoverTest()
{
	const Industry *station = nullptr;
	for (const Industry *ind : Industry::Iterate()) {
		if (!GridIsPowerStation(ind)) continue;
		TileIndex centre = TileAddXY(ind->location.tile, ind->location.w / 2, ind->location.h / 2);
		if (GridSubstationTakeoverPrice(centre) > 0) {
			station = ind;
			break;
		}
	}
	if (station == nullptr) return "no free power station";
	Money price = GridStationTakeoverPrice(station);
	Money coal = GridPlantBuildCost(GridPlantType::Coal);
	uint coal_mw = GetGridPlantTypeInfo(GridPlantType::Coal).capacity;
	GridConsoleReport(fmt::format("GTD_TAKEOVER station={} price={} coal_plant={} coal_mw={} prod_level={}", station->index.base(), price, coal, coal_mw, station->prod_level));
	if (price <= 0) return "station has no price";
	/* Not free, but cheaper per MW than a new plant. */
	if (price * static_cast<int64_t>(coal_mw) >= coal * static_cast<int64_t>(40 * std::max<int>(1, station->prod_level / 16))) return "station dearer per MW than a new coal plant";

	TileIndex centre = TileAddXY(station->location.tile, station->location.w / 2, station->location.h / 2);
	Money money_before = Company::Get(_current_company)->money;
	TileIndex sub = GridConsoleBuildNear(centre, OBJECT_SUBSTATION, 6);
	if (sub == INVALID_TILE) return "no substation site";
	Money paid = money_before - Company::Get(_current_company)->money;
	Money substation = GridGetStructureBuildCost(OBJECT_SUBSTATION);
	GridConsoleReport(fmt::format("GTD_TAKEOVER paid={} substation={} expected={}", paid, substation, substation + price));
	if (paid < substation + price) return "substation did not pay for the station";
	/* A second substation next to it buys nothing. */
	if (GridSubstationTakeoverPrice(centre) != 0) return "station still for sale after the purchase";
	return {};
}

/**
 * Licence revocation: refused commands, the game over screen and the paused game in single player.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridLicenceTest()
{
	if (GridCheckLicence(_current_company).Failed()) return "licence missing at start";
	GridRevokeLicence(_current_company, GridLicence::RevokedUnreliable);
	const GridCompanyState &cs = GridFindCompanyState(_current_company);
	if (cs.licence != GridLicence::RevokedUnreliable) return "licence not revoked";
	if (Command<Commands::SetGridTariff>::Do(DoCommandFlag::Execute, 120).Succeeded()) return "tariff changed without licence";
	if (Command<Commands::BuildObject>::Do(DoCommandFlags{}, TileXY(Map::SizeX() / 2, Map::SizeY() / 2), OBJECT_SUBSTATION, 0).Succeeded()) return "substation built without licence";
	bool endscreen = FindWindowById(WindowClass::Endscreen, 0) != nullptr || FindWindowByClass(WindowClass::Endscreen) != nullptr;
	GridConsoleReport(fmt::format("GTD_LICENCETEST endscreen={} paused={}", endscreen ? 1 : 0, _pause_mode.Any() ? 1 : 0));
	if (!endscreen) return "no end of game screen";
	return {};
}

/** @copydoc IConsoleCmdProc */
static bool ConGridRulesTest(std::span<std::string_view> argv)
{
	if (argv.size() != 2) {
		IConsolePrint(CC_HELP, "Test the game rules. Usage: 'gtd_rulestest takeover|orphan|licence'.");
		return true;
	}
	if (!Company::IsValidID(_local_company)) return false;
	Backup<CompanyID> cur_company(_current_company, _local_company);
	std::string result;
	if (argv[1] == "takeover") {
		GridGiveTestMoney(_local_company);
		result = GridTakeoverTest();
	} else if (argv[1] == "orphan") {
		/* A substation in a town far from the supplied grid, not connected to any generation. */
		GridGiveTestMoney(_local_company);
		const Town *orphan = nullptr;
		for (const Town *t : Town::Iterate()) {
			if (t->cache.population < 200) continue;
			bool near_grid = false;
			for (const Object *o : Object::Iterate()) {
				if (IsGridObjectType(o->type) && DistanceMax(o->location.tile, t->xy) <= GRID_TOWN_CONNECT_RADIUS + GRID_MAX_SPAN_LENGTH) near_grid = true;
			}
			if (near_grid) continue;
			if (orphan == nullptr || t->cache.population > orphan->cache.population) orphan = t;
		}
		TileIndex sub = orphan == nullptr ? INVALID_TILE : GridConsoleBuildNear(orphan->xy, OBJECT_SUBSTATION, 8);
		if (sub == INVALID_TILE) result = "no orphan substation";
		GridConsoleReport(fmt::format("GTD_ORPHAN town={} substation={}", orphan == nullptr ? -1 : static_cast<int>(orphan->index.base()), sub.base()));
	} else if (argv[1] == "licence") {
		result = GridLicenceTest();
	} else {
		result = "unknown test";
	}
	cur_company.Restore();
	GridConsoleReport(fmt::format("GTD_RULESTEST {} {}", argv[1], result.empty() ? "PASS" : "FAIL " + result));
	return true;
}

/**
 * Find a buildable substation site within the interconnector distance of the map edge, close to a tile.
 * @param near Tile to stay close to.
 * @return The new substation, or INVALID_TILE.
 */
static TileIndex GridRulesBuildEdgeSubstation(TileIndex near)
{
	TileIndex edge = GridInterconnectorEdgeTile(near);
	int dx = static_cast<int>(TileX(near)) - static_cast<int>(TileX(edge));
	int dy = static_cast<int>(TileY(near)) - static_cast<int>(TileY(edge));
	int dist = std::max(1, std::max(std::abs(dx), std::abs(dy)));
	for (int back = 3; back <= static_cast<int>(GRID_INTERCONNECTOR_EDGE_DISTANCE); back++) {
		TileIndex t = TileAddWrap(edge, dx * back / dist, dy * back / dist);
		if (t == INVALID_TILE) continue;
		TileIndex s = GridConsoleBuildNear(t, OBJECT_SUBSTATION, 2);
		if (s != INVALID_TILE && DistanceFromEdge(s) <= GRID_INTERCONNECTOR_EDGE_DISTANCE) return s;
		if (s != INVALID_TILE) Command<Commands::LandscapeClear>::Do(DoCommandFlag::Execute, s);
	}
	return INVALID_TILE;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridImportOnly(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Supply the town closest to the map edge only through an interconnector (no plant). Usage: 'gtd_importonly'.");
		return true;
	}
	if (!Company::IsValidID(_local_company)) return false;
	Backup<CompanyID> cur_company(_current_company, _local_company);
	GridGiveTestMoney(_local_company);
	std::string result;
	const Town *town = nullptr;
	for (const Town *t : Town::Iterate()) {
		if (t->cache.population < 300) continue;
		if (town == nullptr || DistanceFromEdge(t->xy) < DistanceFromEdge(town->xy)) town = t;
	}
	TileIndex s_town = town == nullptr ? INVALID_TILE : GridConsoleBuildNear(town->xy, OBJECT_SUBSTATION, 8);
	TileIndex s_edge = s_town == INVALID_TILE ? INVALID_TILE : GridRulesBuildEdgeSubstation(s_town);
	if (s_town == INVALID_TILE || s_edge == INVALID_TILE) {
		result = "no substation sites";
	} else {
		result = GridConsoleConnect(s_edge, s_town);
		if (result.empty() && Command<Commands::SetInterconnector>::Do(DoCommandFlag::Execute, s_edge, 1).Failed()) result = "interconnector refused";
	}
	/* Start the measurement with the default loan as cash, like a new company. */
	Company *c = Company::Get(_local_company);
	c->current_loan = c->GetMaxLoan();
	c->money = c->current_loan;
	cur_company.Restore();
	GridConsoleReport(fmt::format("GTD_IMPORTONLY town={} pop={} {}", town == nullptr ? -1 : static_cast<int>(town->index.base()), town == nullptr ? 0 : town->cache.population, result.empty() ? "PASS" : "FAIL " + result));
	return true;
}

/**
 * Town for the society commands: the given id, or the largest town.
 * @param argv Arguments; the town id is the second one, if any.
 * @return The town, or nullptr.
 */
static Town *GridSocietyTown(std::span<std::string_view> argv)
{
	if (argv.size() > 1 && argv[1] != "largest") {
		auto v = ParseInteger<uint32_t>(argv[1]);
		return v.has_value() ? Town::GetIfValid(*v) : nullptr;
	}
	Town *town = nullptr;
	for (Town *t : Town::Iterate()) {
		if (town == nullptr || t->cache.population > town->cache.population) town = t;
	}
	return town;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridFund(std::span<std::string_view> argv)
{
	if (argv.empty() || argv.size() > 2) {
		IConsolePrint(CC_HELP, "Pay into the community fund of a town through the command (default: the largest town). Usage: 'gtd_fund [<town id>|largest]'.");
		return true;
	}
	Town *t = GridSocietyTown(argv);
	if (t == nullptr || !Company::IsValidID(_local_company)) return false;
	Company *c = Company::Get(_local_company);
	const uint16_t before = _grid_towns.contains(t->index) ? _grid_towns[t->index].opposition : 0;
	const Money money = c->money;
	Backup<CompanyID> cur_company(_current_company, _local_company);
	CommandCost ret = Command<Commands::GridCommunityFund>::Do(DoCommandFlag::Execute, t->index);
	cur_company.Restore();
	const GridTownState &ts = _grid_towns[t->index];
	GridConsoleReport(fmt::format("GTD_FUND town={} {} cost={} paid={} opposition_before={} opposition={} fund={} cooldown={}",
		t->index.base(), ret.Succeeded() ? "ok" : "refused", ret.Succeeded() ? ret.GetCost() : Money(0), money - c->money, before, ts.opposition, ts.fund, ts.fund_cooldown));
	return true;
}

/**
 * Run the society's month for a town with a given month of supply, without running the simulation.
 * @param ts Grid state of the town.
 * @param reliability Reliability of the month (permille).
 * @param blackout_hours Blackout hours of the month.
 */
static void GridSocietyTestMonth(GridTownState &ts, uint16_t reliability, uint16_t blackout_hours)
{
	ts.last_reliability = reliability;
	ts.last_blackout_hours = blackout_hours;
	GridOnMonthSociety();
}

/**
 * Opposition can be won back (DECISIONS 85): structures alone never make a town refuse, every cause is
 * remembered and fades, reliable supply earns goodwill, the refusal names its main cause and the ways
 * out, and a community fund lowers the opposition at once.
 * @param town Town of the test.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridSocietyTest(Town *town)
{
	const CompanyID cid = _current_company;
	Company *c = Company::Get(cid);
	GridGiveTestMoney(cid);
	/* Pylons all around the town centre. */
	uint built = 0;
	const uint radius = GridTownConcernRadius(town);
	for (uint i = 0; i < 60; i++) {
		TileIndex t = GridConsoleBuildNear(TileAddWrap(town->xy, static_cast<int>(i % 8) - 4, static_cast<int>(i / 8) - 4), OBJECT_PYLON, std::min(radius, 6u));
		if (t != INVALID_TILE) built++;
	}
	GridTownState &ts = _grid_towns[town->index];
	ts = {};
	ts.supplier = cid;
	GridCompanyState &cs = GridGetCompanyState(cid);
	cs.avg_tariff = 100;
	for (uint m = 0; m < 24; m++) GridSocietyTestMonth(ts, 1000, 0);
	GridConsoleReport(fmt::format("GTD_SOCIETYTEST pylons built={} opp_pylons={} goodwill={} opposition={}", built, ts.opp_pylons, ts.goodwill, ts.opposition));
	if (ts.opp_pylons != 450) return fmt::format("structure opposition {} is not at its cap of 450 (built {} pylons)", ts.opp_pylons, built);
	if (ts.goodwill != 200) return fmt::format("goodwill {} after 24 reliable months, expected 200", ts.goodwill);
	if (ts.opposition != 250) return fmt::format("opposition {} is not pylons less goodwill", ts.opposition);
	uint extra = 0;
	if (GridCheckOpposition(town->xy, extra).Failed()) return "pylons alone make the town refuse";

	/* A month of 80 blackout hours: the blackout opposition rises a third of the way to 400, then fades slowly. */
	GridSocietyTestMonth(ts, 700, 80);
	const uint16_t peak = ts.opp_blackouts;
	const uint16_t goodwill_bad = ts.goodwill;
	GridSocietyTestMonth(ts, 1000, 0);
	const uint16_t after = ts.opp_blackouts;
	GridConsoleReport(fmt::format("GTD_SOCIETYTEST blackouts peak={} next_month={} goodwill={}", peak, after, ts.goodwill));
	if (peak != 133) return fmt::format("blackout opposition {} after one bad month, expected 133", peak);
	if (after != 117) return fmt::format("blackout opposition {} a month later, expected 117 (an eighth fades)", after);
	if (goodwill_bad != 160) return fmt::format("goodwill {} after a poor month, expected 160", goodwill_bad);
	for (uint m = 0; m < 36; m++) GridSocietyTestMonth(ts, 1000, 0);
	if (ts.opp_blackouts != 0) return fmt::format("blackout opposition {} did not fade away", ts.opp_blackouts);

	/* A high price: the town refuses, and the error names the price and the ways out. */
	cs.avg_tariff = 300;
	for (uint m = 0; m < 12; m++) GridSocietyTestMonth(ts, 1000, 0);
	CommandCost refused = GridCheckOpposition(town->xy, extra);
	std::string message = refused.Failed() ? refused.GetEncodedMessage().GetDecodedString() : std::string{};
	GridConsoleReport(fmt::format("GTD_SOCIETYTEST price opp_price={} goodwill={} opposition={} message=\"{}\"", ts.opp_price, ts.goodwill, ts.opposition, message));
	if (refused.Succeeded()) return "a high price does not make the town refuse";
	if (message.find("electricity price") == std::string::npos || message.find("cable") == std::string::npos || message.find("accepted") == std::string::npos) return "refusal does not name the price, cable and the accepted profile";

	/* The community fund: paid through the command, the opposition falls at once; a second one is refused. */
	const uint16_t before = ts.opposition;
	const Money money = c->money;
	CommandCost fund = Command<Commands::GridCommunityFund>::Do(DoCommandFlag::Execute, town->index);
	GridConsoleReport(fmt::format("GTD_SOCIETYTEST fund cost={} paid={} opposition_before={} opposition={} fund={}", fund.GetCost(), money - c->money, before, ts.opposition, ts.fund));
	if (fund.Failed() || fund.GetCost() <= 0 || fund.GetCost() != GridCommunityFundCost(town)) return "community fund not paid";
	if (ts.fund != 300 || ts.opposition >= before) return "community fund does not lower the opposition";
	if (Command<Commands::GridCommunityFund>::Do(DoCommandFlag::Execute, town->index).Succeeded()) return "second community fund accepted at once";
	/* A fair price again: the price opposition fades, the fund fades over a year, and the town accepts building again. */
	cs.avg_tariff = 100;
	for (uint m = 0; m < 24; m++) GridSocietyTestMonth(ts, 1000, 0);
	GridConsoleReport(fmt::format("GTD_SOCIETYTEST recovered opp_price={} fund={} cooldown={} opposition={}", ts.opp_price, ts.fund, ts.fund_cooldown, ts.opposition));
	if (ts.fund != 0 || ts.fund_cooldown != 0) return "community fund did not expire";
	if (GridCheckOpposition(town->xy, extra).Failed()) return "town still refuses after two years of fair prices";
	return {};
}

/** @copydoc IConsoleCmdProc */
static bool ConGridSocietyTest(std::span<std::string_view> argv)
{
	if (argv.empty() || argv.size() > 2) {
		IConsolePrint(CC_HELP, "Test that opposition can be won back: structure cap, memory and fading, goodwill, refusal message, community fund. Changes the state of the town. Usage: 'gtd_societytest [<town id>|largest]'.");
		return true;
	}
	Town *t = GridSocietyTown(argv);
	if (t == nullptr || !Company::IsValidID(_local_company)) return false;
	Backup<CompanyID> cur_company(_current_company, _local_company);
	std::string result = GridSocietyTest(t);
	cur_company.Restore();
	GridConsoleReport(fmt::format("GTD_SOCIETYTEST {}", result.empty() ? "PASS" : "FAIL " + result));
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridTariffPreview(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Print the overview's tariff projection of the local company for 50% to 300%. Usage: 'gtd_tariff_preview'.");
		return true;
	}
	if (!Company::IsValidID(_local_company)) return false;
	for (uint tariff = 50; tariff <= 300; tariff += 10) {
		GridTariffPreview pv = GridPreviewTariff(_local_company, tariff);
		GridConsoleReport(fmt::format("GTD_TARIFF_PREVIEW tariff={} demand_permille={} sales={} clawback={} margin={} growth_factor={} opposition={}",
			tariff, pv.demand_permille, pv.sales, pv.clawback, pv.margin, pv.growth_factor, pv.opposition));
	}
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridSetLineTypes(std::span<std::string_view> argv)
{
	if (argv.size() != 2 || (argv[1] != "light" && argv[1] != "standard")) {
		IConsolePrint(CC_HELP, "Test only: rebuild every span of the local company as a light or standard line through the command (to test the balance player's reinforcement). Usage: 'gtd_setlinetypes <light|standard>'.");
		return true;
	}
	if (!Company::IsValidID(_local_company)) return false;
	const GridLineType type = argv[1] == "light" ? GridLineType::Light : GridLineType::Standard;
	std::vector<std::pair<TileIndex, TileIndex>> spans;
	for (const GridSpan *sp : GridSpan::Iterate()) {
		if (sp->owner == _local_company && sp->line_type != type) spans.emplace_back(sp->tile_a, sp->tile_b);
	}
	Backup<CompanyID> cur_company(_current_company, _local_company);
	uint done = 0;
	for (const auto &[a, b] : spans) done += Command<Commands::UpgradePowerLine>::Do(DoCommandFlag::Execute, a, b, type).Succeeded() ? 1 : 0;
	cur_company.Restore();
	GridConsoleReport(fmt::format("GTD_SETLINETYPES type={} spans={} changed={}", argv[1], spans.size(), done));
	return true;
}

/** Register the console commands of the game rules. */
void GridRulesRegisterConsoleCommands()
{
	IConsole::CmdRegister("gtd_setmoney", ConGridSetMoney, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_tariff", ConGridTariff, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_rules", ConGridRules);
	IConsole::CmdRegister("gtd_rulestest", ConGridRulesTest, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_importonly", ConGridImportOnly, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_fund", ConGridFund, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_societytest", ConGridSocietyTest, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_tariff_preview", ConGridTariffPreview);
	IConsole::CmdRegister("gtd_setlinetypes", ConGridSetLineTypes, ConHookGridNoNetwork);
}
