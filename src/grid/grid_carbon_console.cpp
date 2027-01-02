/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_carbon_console.cpp Console commands and report lines for demand, CO2 and scores.
 * They cover the demand by era, industry demand, CO2, the regulator and the sandbox scores (used by the headless tests).
 */

#include "../stdafx.h"
#include "../core/format.hpp"
#include "../console_func.h"
#include "../console_internal.h"
#include "../command_func.h"
#include "../company_base.h"
#include "../company_func.h"
#include "../core/backup_type.hpp"
#include "../core/string_consumer.hpp"
#include "../industry.h"
#include "../league_base.h"
#include "../object_base.h"
#include "../tile_map.h"
#include "../map_func.h"
#include "../settings_type.h"
#include "../timer/timer_game_calendar.h"
#include "grid.h"
#include "grid_console.h"
#include "grid_sim.h"
#include "grid_demand.h"
#include "grid_carbon.h"

#include "../safeguards.h"

/** Print the report lines of demand by era, industries, CO2, regulator and scores ('gtd_report'). */
void GridCarbonConsoleReport()
{
	const int32_t year = TimerGameCalendar::year.base();
	const uint month = TimerGameCalendar::month;
	const uint climate = std::min<uint>(to_underlying(_settings_game.game_creation.landscape), GRID_DEMAND_CLIMATES - 1);
	uint peak_hour = 0;
	Fix peak = GridDemandDailyPeakAt(year, month, climate, &peak_hour);
	GridConsoleReport(fmt::format("GTD_DEMAND year={} month={} percap_peak_permille={} peak_hour={} industry_permille={} carbon_price_permille={} saidi_target={} events_allowed={}",
		year, month + 1, FixToInt(peak * 1000), peak_hour, GridIndustryEraFactor(year, month), GridCarbonPricePermille(year, month),
		GridRegulatorSaidiTarget(year, month), GridRegulatorEventsAllowed(year)));

	for (const Industry *ind : Industry::Iterate()) {
		if (GridIsPowerStation(ind)) continue;
		auto it = _grid_industries.find(ind->index);
		if (it == _grid_industries.end()) continue;
		const GridIndustryState &is = it->second;
		uint production = 0;
		for (const auto &p : ind->produced) {
			if (IsValidCargoType(p.cargo)) production += p.history[LAST_MONTH].production;
		}
		GridConsoleReport(fmt::format("GTD_INDUSTRY {} type={} supplier={} powered={} factor={} demand_kw={} production={} prod_level={}",
			ind->index.base(), ind->type, is.supplier.base(), is.last_powered, is.power_factor, FixToInt(GridIndustryDemandNow(ind) * 1000), production, ind->prod_level));
	}

	for (const auto &[cid, cs] : _grid_companies) {
		if (!Company::IsValidID(cid)) continue;
		const GridMonthStats last = cs.num_old_stats > 0 ? cs.old_stats[0] : GridMonthStats{};
		Fix co2, gen;
		bool has_gen = GridCompanyCarbonIntensity(cs, 12, co2, gen);
		GridConsoleReport(fmt::format("GTD_CARBON company={} co2={} last_co2={} last_thermal={} last_wind={} last_solar={} carbon_cost={} last_carbon_cost={} price_per_100t={} intensity_kg={} step={} goal={}",
			cid.base(), FixToInt(cs.cur_stats.co2), FixToInt(last.co2), FixToInt(last.generation[to_underlying(GridPlantKind::Thermal)]),
			FixToInt(last.generation[to_underlying(GridPlantKind::Wind)]), FixToInt(last.generation[to_underlying(GridPlantKind::Solar)]),
			cs.month_money[to_underlying(GridLedger::Carbon)], cs.last_money[to_underlying(GridLedger::Carbon)], FixToInt(GridCarbonPrice() * 100),
			has_gen ? FixToInt(FixDiv(co2, gen) * 1000) : -1, _grid_state.carbon_step, cs.carbon_goal == 0xFFFF ? -1 : static_cast<int>(cs.carbon_goal)));
		GridConsoleReport(fmt::format("GTD_REGULATOR company={} last_saidi={} last_events={} last_money={} money={} verdict={} standard_saidi={} standard_events={} last_unserved={} last_excused={} last_excused_events={} last_unit_trips={} last_reserve={} last_capacity_payment={} cap={} cap_cut={}",
			cid.base(), last.saidi, last.ufls + last.collapses, cs.last_money[to_underlying(GridLedger::Regulator)], cs.month_money[to_underlying(GridLedger::Regulator)],
			cs.regulator_verdict, GridRegulatorSaidiTarget(year, month), GridRegulatorEventsAllowed(year), FixToInt(last.unserved), FixToInt(last.excused), last.excused_events,
			last.unit_trips, FixToInt(last.reserve), last.capacity_payment, GridCompanyPriceCap(cid, year), cs.cap_cut));
		GridCompanyScores sc = GridGetCompanyScores(cid);
		GridConsoleReport(fmt::format("GTD_SCORES company={} value={} reliability={} population={} growth={} league_tables={} league_elements={}",
			cid.base(), sc.value, sc.reliability, sc.population, sc.growth, LeagueTable::GetNumItems(), LeagueTableElement::GetNumItems()));
	}
}

/** @copydoc IConsoleCmdProc */
static bool ConGridDemandCurve(std::span<std::string_view> argv)
{
	if (argv.size() < 3 || argv.size() > 4) {
		IConsolePrint(CC_HELP, "Print the demand per inhabitant of a month (permille of the 1950 peak, per hour). Usage: 'gtd_demand <year> <month 1-12> [<climate 0-3>]'.");
		return true;
	}
	auto y = ParseInteger<int32_t>(argv[1]);
	auto m = ParseInteger(argv[2]);
	auto c = argv.size() == 4 ? ParseInteger(argv[3]) : std::optional<uint32_t>(0);
	if (!y.has_value() || !m.has_value() || *m < 1 || *m > 12 || !c.has_value() || *c > 3) return false;
	uint peak_hour = 0;
	Fix peak = GridDemandDailyPeakAt(*y, *m - 1, *c, &peak_hour);
	std::string hours;
	Fix sum = 0;
	for (uint h = 0; h < GRID_HOURS_PER_DAY; h++) {
		Fix v = GridDemandCurveAt(*y, *m - 1, h, *c);
		sum += v;
		hours += fmt::format("{}{}", h == 0 ? "" : ",", FixToInt(v * 1000));
	}
	GridConsoleReport(fmt::format("GTD_DEMAND_CURVE year={} month={} climate={} peak={} peak_hour={} average={} industry={} hours={}",
		*y, *m, *c, FixToInt(peak * 1000), peak_hour, FixToInt(sum * 1000 / GRID_HOURS_PER_DAY), GridIndustryEraFactor(*y, *m - 1), hours));
	return true;
}

/**
 * Supply the industry closest to the local company's first thermal plant: build a substation next to it and connect it.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridSupplyIndustryInner()
{
	GridGiveTestMoney(_local_company);
	/* The local company's substation closest to a power station, and that station. */
	const Industry *station = nullptr;
	TileIndex from = INVALID_TILE;
	uint best = UINT_MAX;
	for (const Object *o : Object::Iterate()) {
		if (o->type != OBJECT_SUBSTATION || GetTileOwner(o->location.tile) != _local_company) continue;
		for (const Industry *ind : Industry::Iterate()) {
			if (!GridIsPowerStation(ind)) continue;
			uint d = DistanceMax(o->location.tile, ind->location.tile);
			if (d < best) {
				best = d;
				from = o->location.tile;
				station = ind;
			}
		}
	}
	if (station == nullptr) return "no substation near a power station";
	/* The closest other industry that is not yet connected. */
	const Industry *target = nullptr;
	for (const Industry *ind : Industry::Iterate()) {
		if (GridIsPowerStation(ind)) continue;
		auto it = _grid_industries.find(ind->index);
		if (it != _grid_industries.end() && Company::IsValidID(it->second.supplier)) continue;
		if (target == nullptr || DistanceManhattan(ind->location.tile, station->location.tile) < DistanceManhattan(target->location.tile, station->location.tile)) target = ind;
	}
	if (target == nullptr) return "no industry";
	TileIndex sub = GridConsoleBuildNear(TileAddXY(target->location.tile, target->location.w / 2, target->location.h / 2), OBJECT_SUBSTATION, 5);
	if (sub == INVALID_TILE) return "no substation site at the industry";
	std::string r = GridConsoleConnect(from, sub);
	if (!r.empty()) return r;
	GridConsoleReport(fmt::format("GTD_SUPPLY_INDUSTRY {} type={} substation={} distance={}", target->index.base(), target->type, sub.base(), DistanceMax(from, sub)));
	return {};
}

/** @copydoc IConsoleCmdProc */
static bool ConGridSupplyIndustry(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Test: connect the industry closest to the local company's power station. Usage: 'gtd_supply_industry'.");
		return true;
	}
	std::string result = "no local company";
	if (Company::IsValidID(_local_company)) {
		Backup<CompanyID> cur_company(_current_company, _local_company);
		result = GridSupplyIndustryInner();
		cur_company.Restore();
	}
	if (!result.empty()) GridConsoleReport("GTD_SUPPLY_INDUSTRY FAIL " + result);
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridBuildPlants(std::span<std::string_view> argv)
{
	if (argv.size() != 3) {
		IConsolePrint(CC_HELP, "Test: build plants next to the local company's substation with the most towns. Usage: 'gtd_build_plants <wind|solar|battery> <count>'.");
		return true;
	}
	ObjectType type;
	if (argv[1] == "wind") {
		type = OBJECT_WIND_TURBINE;
	} else if (argv[1] == "solar") {
		type = OBJECT_SOLAR_FARM;
	} else if (argv[1] == "battery") {
		type = OBJECT_BATTERY;
	} else {
		return false;
	}
	auto count = ParseInteger(argv[2]);
	if (!count.has_value() || *count > 50 || !Company::IsValidID(_local_company)) return false;
	TileIndex sub = INVALID_TILE;
	size_t towns = 0;
	for (const Object *o : Object::Iterate()) {
		if (o->type != OBJECT_SUBSTATION || GetTileOwner(o->location.tile) != _local_company) continue;
		size_t n = GridGetBusTowns(o->location.tile).size();
		if (sub == INVALID_TILE || n > towns) {
			sub = o->location.tile;
			towns = n;
		}
	}
	uint built = 0;
	if (sub != INVALID_TILE) {
		Backup<CompanyID> cur_company(_current_company, _local_company);
		GridGiveTestMoney(_local_company);
		for (uint i = 0; i < *count; i++) {
			if (GridConsoleBuildNear(sub, type, GRID_PLANT_CONNECT_RADIUS) != INVALID_TILE) built++;
		}
		cur_company.Restore();
	}
	GridConsoleReport(fmt::format("GTD_BUILD_PLANTS type={} built={}", argv[1], built));
	return true;
}

/** Register the console commands of demand, carbon and regulator. */
void GridCarbonRegisterConsoleCommands()
{
	IConsole::CmdRegister("gtd_demand", ConGridDemandCurve);
	IConsole::CmdRegister("gtd_supply_industry", ConGridSupplyIndustry, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_build_plants", ConGridBuildPlants, ConHookGridNoNetwork);
}
