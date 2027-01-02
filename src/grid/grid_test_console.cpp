/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_test_console.cpp Console commands for end to end headless tests of the power grid.
 * They cover a renewable island, storms, an hourly log, timed scripts, hash logging and a grid built
 * through network-safe commands.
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
#include "../object_cmd.h"
#include "../misc_cmd.h"
#include "../landscape_cmd.h"
#include "../object_base.h"
#include "../industry.h"
#include "../town.h"
#include "../map_func.h"
#include "../tile_map.h"
#include "../openttd.h"
#include "../timer/timer.h"
#include "../timer/timer_game_economy.h"
#include "grid.h"
#include "grid_cmd.h"
#include "grid_console.h"
#include "grid_sim.h"
#include "grid_planner_cmd.h"

#include "../safeguards.h"

/**
 * Distance from a tile to the nearest tile of an area.
 * @param a Area.
 * @param tile Tile.
 * @return DistanceMax to the area (0 inside).
 */
static uint GridDistanceToArea(const TileArea &a, TileIndex tile)
{
	int x = Clamp<int>(TileX(tile), TileX(a.tile), TileX(a.tile) + a.w - 1);
	int y = Clamp<int>(TileY(tile), TileY(a.tile), TileY(a.tile) + a.h - 1);
	return DistanceMax(tile, TileXY(x, y));
}

/* ---------- Renewable island ---------- */

/**
 * Build an island grid without thermal plants: a substation next to an industry (the only load),
 * solar farms, a battery and a wind turbine, and a line of pylons to a second substation.
 * @param solar Number of solar farms.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridRenewTestInner(uint solar)
{
	GridGiveTestMoney(_local_company);
	auto far_from_loads = [](TileIndex t, const Industry *allowed) {
		for (const Town *town : Town::Iterate()) {
			if (DistanceMax(t, town->xy) <= GRID_TOWN_CONNECT_RADIUS + 2) return false;
		}
		for (const Industry *ind : Industry::Iterate()) {
			if (ind != allowed && GridDistanceToArea(ind->location, t) <= GRID_PLANT_CONNECT_RADIUS + 1) return false;
		}
		return true;
	};
	for (const Industry *ind : Industry::Iterate()) {
		if (GridIsPowerStation(ind)) continue;
		TileIndex centre = TileAddXY(ind->location.tile, ind->location.w / 2, ind->location.h / 2);
		if (!far_from_loads(centre, ind)) continue;
		/* The substation must be close to this industry only. */
		TileIndex sub = INVALID_TILE;
		for (uint r = 2; r <= 5 && sub == INVALID_TILE; r++) {
			for (DiagDirection d = DiagDirection::Begin; d < DiagDirection::End && sub == INVALID_TILE; d++) {
				TileIndexDiffC off = TileIndexDiffCByDiagDir(d);
				TileIndex t = TileAddWrap(centre, off.x * static_cast<int>(r), off.y * static_cast<int>(r));
				if (t == INVALID_TILE || GridDistanceToArea(ind->location, t) == 0 || GridDistanceToArea(ind->location, t) > GRID_PLANT_CONNECT_RADIUS) continue;
				if (!far_from_loads(t, ind)) continue;
				if (Command<Commands::BuildObject>::Do(DoCommandFlag::Execute, t, OBJECT_SUBSTATION, 0).Succeeded()) sub = t;
			}
		}
		if (sub == INVALID_TILE) continue;

		uint built_solar = 0;
		for (uint i = 0; i < solar; i++) {
			if (GridConsoleBuildNear(sub, OBJECT_SOLAR_FARM, 5) != INVALID_TILE) built_solar++;
		}
		TileIndex battery = GridConsoleBuildNear(sub, OBJECT_BATTERY, 5);
		TileIndex wind = GridConsoleBuildNear(sub, OBJECT_WIND_TURBINE, 5);
		if (built_solar != solar || battery == INVALID_TILE || wind == INVALID_TILE) return "could not build the plants";

		/* A line to a second substation away from loads, for storm faults. */
		TileIndex far_sub = INVALID_TILE;
		for (DiagDirection d = DiagDirection::Begin; d < DiagDirection::End && far_sub == INVALID_TILE; d++) {
			TileIndexDiffC off = TileIndexDiffCByDiagDir(d);
			TileIndex target = TileAddWrap(sub, off.x * 24, off.y * 24);
			if (target == INVALID_TILE || !far_from_loads(target, nullptr)) continue;
			TileIndex s = GridConsoleBuildNear(target, OBJECT_SUBSTATION, 3);
			if (s == INVALID_TILE) continue;
			if (!far_from_loads(s, nullptr) || !GridConsoleConnect(sub, s).empty()) {
				Command<Commands::LandscapeClear>::Do(DoCommandFlag::Execute, s);
				continue;
			}
			far_sub = s;
		}
		if (far_sub == INVALID_TILE) return "no line to a second substation";
		GridConsoleReport(fmt::format("GTD_RENEWTEST island industry={} sub={} far_sub={} solar={} battery={} wind={} spans={}",
			ind->index.base(), sub.base(), far_sub.base(), built_solar, battery.base(), wind.base(), GridSpan::GetNumItems()));
		return {};
	}
	return "no isolated industry";
}

/** @copydoc IConsoleCmdProc */
static bool ConGridRenewTest(std::span<std::string_view> argv)
{
	if (argv.empty() || argv.size() > 2) {
		IConsolePrint(CC_HELP, "Build an island grid with solar farms, a battery and a wind turbine feeding one industry. Usage: 'gtd_renewtest [solar farms]'.");
		return true;
	}
	uint solar = 4;
	if (argv.size() == 2) {
		auto v = ParseInteger(argv[1]);
		if (!v.has_value() || *v < 1 || *v > 20) return false;
		solar = static_cast<uint>(*v);
	}
	std::string result = "no local company";
	if (Company::IsValidID(_local_company)) {
		Backup<CompanyID> cur_company(_current_company, _local_company);
		result = GridRenewTestInner(solar);
		cur_company.Restore();
	}
	GridConsoleReport(result.empty() ? "GTD_RENEWTEST PASS" : "GTD_RENEWTEST FAIL " + result);
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridStorm(std::span<std::string_view> argv)
{
	if (argv.size() != 3) {
		IConsolePrint(CC_HELP, "Start a storm centred on the first substation of the local company. Usage: 'gtd_storm <radius> <hours>'.");
		return true;
	}
	auto radius = ParseInteger(argv[1]);
	auto hours = ParseInteger(argv[2]);
	if (!radius.has_value() || !hours.has_value() || *radius > 255 || *hours < 1 || *hours > 1000) return false;
	for (const Object *o : Object::Iterate()) {
		if (o->type != OBJECT_SUBSTATION || GetTileOwner(o->location.tile) != _local_company) continue;
		GridStartStorm(o->location.tile, static_cast<uint8_t>(*radius), static_cast<uint16_t>(*hours));
		GridConsoleReport(fmt::format("GTD_STORM tile={} radius={} hours={}", o->location.tile.base(), *radius, *hours));
		return true;
	}
	GridConsoleReport("GTD_STORM FAIL no substation");
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridHourLog(std::span<std::string_view> argv)
{
	if (argv.size() != 2) {
		IConsolePrint(CC_HELP, "Print one GTD_HOUR line per grid hour (test log, changes nothing). Usage: 'gtd_hourlog 0|1'.");
		return true;
	}
	_grid_test_hour_log = argv[1] != "0";
	GridConsoleReport(fmt::format("GTD_HOURLOG {}", _grid_test_hour_log ? 1 : 0));
	return true;
}

/* ---------- Timed scripts and hash log (local only, they never change the game state) ---------- */

static std::vector<std::pair<uint, std::string>> _grid_test_after_days; ///< Pending scripts and the days until they run.
static uint _grid_test_hash_period = 0; ///< Print the grid hash on days whose date is a multiple of this (0 = off).

/** Daily: hash log and timed scripts. Only reads the game state, so it is safe in network games. */
static void GridTestOnDay()
{
	if (_game_mode != GameMode::Normal) return;
	if (_grid_test_hash_period != 0 && TimerGameEconomy::date.base() % _grid_test_hash_period == 0) {
		GridConsoleReport(fmt::format("GTD_HASH {:016x} spans={} date={}", GridStateHash(), GridSpan::GetNumItems(), TimerGameEconomy::date.base()));
	}
	std::vector<std::string> due;
	for (auto it = _grid_test_after_days.begin(); it != _grid_test_after_days.end();) {
		if (--it->first == 0) {
			due.push_back(it->second);
			it = _grid_test_after_days.erase(it);
		} else {
			++it;
		}
	}
	for (const std::string &script : due) IConsoleCmdExec(fmt::format("exec {}", script));
}

static const IntervalTimer<TimerGameEconomy> _grid_test_daily({TimerGameEconomy::Trigger::Day, TimerGameEconomy::Priority::None}, [](auto) { GridTestOnDay(); });

/** @copydoc IConsoleCmdProc */
static bool ConGridAfterDays(std::span<std::string_view> argv)
{
	if (argv.size() != 3) {
		IConsolePrint(CC_HELP, "Execute a local script after a number of game days. Usage: 'gtd_after_days <days> <script>'.");
		return true;
	}
	auto days = ParseInteger(argv[1]);
	if (!days.has_value() || *days < 1 || *days > 100000) return false;
	_grid_test_after_days.emplace_back(static_cast<uint>(*days), std::string(argv[2]));
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridHashLog(std::span<std::string_view> argv)
{
	if (argv.size() != 2) {
		IConsolePrint(CC_HELP, "Print the grid hash on every game day whose date is a multiple of the period (0 = off). Usage: 'gtd_hashlog <days>'.");
		return true;
	}
	auto days = ParseInteger(argv[1]);
	if (!days.has_value() || *days > 1000) return false;
	_grid_test_hash_period = static_cast<uint>(*days);
	return true;
}

/* ---------- A grid built through network-safe commands ---------- */

/**
 * Find a tile near a centre where the object can be built (test only, nothing changes).
 * @param centre Centre tile.
 * @param type Object type.
 * @param radius Search radius.
 * @return The tile or INVALID_TILE.
 */
static TileIndex GridFindObjectSite(TileIndex centre, ObjectType type, uint radius)
{
	for (uint r = 0; r <= radius; r++) {
		for (int dx = -static_cast<int>(r); dx <= static_cast<int>(r); dx++) {
			for (int dy = -static_cast<int>(r); dy <= static_cast<int>(r); dy++) {
				if (std::max(std::abs(dx), std::abs(dy)) != static_cast<int>(r)) continue;
				TileIndex t = TileAddWrap(centre, dx, dy);
				if (t == INVALID_TILE) continue;
				/* Query the cost only: the site search must not depend on the money (the loan is posted afterwards). */
				if (Command<Commands::BuildObject>::Do({DoCommandFlag::Auto, DoCommandFlag::QueryCost}, t, type, 0).Succeeded()) return t;
			}
		}
	}
	return INVALID_TILE;
}

/**
 * Stage of the network grid build: substations, plants and a pylon ("objects"), or the lines,
 * tariff, governor and phase shifter ("lines"). Commands are posted like the GUI does.
 * @param stage Stage name.
 * @return Empty string on success, else the reason.
 */
static std::string GridNetBuild(std::string_view stage)
{
	const Town *town = nullptr;
	for (const Town *t : Town::Iterate()) {
		if (town == nullptr || t->cache.population > town->cache.population) town = t;
	}
	if (town == nullptr) return "no town";
	const Industry *station = nullptr;
	for (const Industry *ind : Industry::Iterate()) {
		if (!GridIsPowerStation(ind)) continue;
		if (station == nullptr || DistanceManhattan(ind->location.tile, town->xy) < DistanceManhattan(station->location.tile, town->xy)) station = ind;
	}
	if (station == nullptr) return "no power station";
	TileIndex station_centre = TileAddXY(station->location.tile, station->location.w / 2, station->location.h / 2);

	if (stage == "loan") {
		/* Take the maximum loan first, in its own stage: a network client tests the cost of a command
		 * against its money before sending it, and the substation at the power station buys the station. */
		Command<Commands::IncreaseLoan>::Post(LoanCommand::Max, static_cast<Money>(0));
		GridConsoleReport("GTD_NETBUILD loan posted");
		return {};
	}

	if (stage == "objects") {
		TileIndex s1 = GridFindObjectSite(station_centre, OBJECT_SUBSTATION, 6);
		TileIndex s2 = GridFindObjectSite(town->xy, OBJECT_SUBSTATION, 8);
		if (s1 == INVALID_TILE || s2 == INVALID_TILE) return fmt::format("no substation site (company {})", _current_company.base());
		Command<Commands::BuildObject>::Post(s1, OBJECT_SUBSTATION, 0);
		Command<Commands::BuildObject>::Post(s2, OBJECT_SUBSTATION, 0);
		/* Plants and a pylon next to the town substation; sites are searched away from it so they do not take its tile. */
		uint posted = 2;
		for (ObjectType type : { OBJECT_SOLAR_FARM, OBJECT_BATTERY, OBJECT_WIND_TURBINE, OBJECT_PYLON }) {
			TileIndex t = INVALID_TILE;
			for (uint r = 2; r <= 5 && t == INVALID_TILE; r++) {
				TileIndex c = TileAddWrap(s2, static_cast<int>(r) * (type == OBJECT_PYLON ? -1 : 1), static_cast<int>(r) * (type == OBJECT_BATTERY ? -1 : 1));
				if (c != INVALID_TILE) t = GridFindObjectSite(c, type, 1);
			}
			if (t == INVALID_TILE || t == s1 || t == s2) continue;
			Command<Commands::BuildObject>::Post(t, type, 0);
			posted++;
		}
		Command<Commands::SetGridTariff>::Post(static_cast<uint16_t>(120));
		GridConsoleReport(fmt::format("GTD_NETBUILD objects posted={} s1={} s2={}", posted, s1.base(), s2.base()));
		return {};
	}

	if (stage == "lines") {
		/* The local company's substations at the power station and in the town, and its pylon. */
		TileIndex s1 = INVALID_TILE, s2 = INVALID_TILE, pylon = INVALID_TILE;
		for (const Object *o : Object::Iterate()) {
			if (GetTileOwner(o->location.tile) != _local_company) continue;
			TileIndex t = o->location.tile;
			if (o->type == OBJECT_SUBSTATION) {
				if (GridDistanceToArea(station->location, t) <= GRID_PLANT_CONNECT_RADIUS) s1 = t; else s2 = t;
			}
			if (o->type == OBJECT_PYLON && pylon == INVALID_TILE) pylon = t;
		}
		if (s1 == INVALID_TILE || s2 == INVALID_TILE) return fmt::format("substations missing (money {})", Company::Get(_local_company)->money);
		Command<Commands::BuildPowerRoute>::Post(s1, s2, GridRouteProfile::Balanced, GridLineType::Standard);
		if (pylon != INVALID_TILE) {
			Command<Commands::BuildPowerLine>::Post(s2, pylon, GridLineType::Light);
			Command<Commands::SetPhaseShift>::Post(s2, pylon, 50);
		}
		Command<Commands::SetGovernor>::Post(s1, 45, 3);
		GridConsoleReport(fmt::format("GTD_NETBUILD lines s1={} s2={} pylon={}", s1.base(), s2.base(), pylon.base()));
		return {};
	}
	return "unknown stage";
}

/** @copydoc IConsoleCmdProc */
static bool ConGridNetBuild(std::span<std::string_view> argv)
{
	if (argv.size() != 2) {
		IConsolePrint(CC_HELP, "Build a grid for the local company by posting commands (network safe). Usage: 'gtd_netbuild loan|objects|lines'.");
		return true;
	}
	std::string result = "no local company";
	if (Company::IsValidID(_local_company)) {
		/* Test runs of the commands must see the local company, like the GUI's. */
		Backup<CompanyID> cur_company(_current_company, _local_company);
		result = GridNetBuild(argv[1]);
		cur_company.Restore();
	}
	GridConsoleReport(result.empty() ? "GTD_NETBUILD PASS" : "GTD_NETBUILD FAIL " + result);
	return true;
}

/** Register the console commands of the end to end tests. */
void GridTestRegisterConsoleCommands()
{
	IConsole::CmdRegister("gtd_renewtest", ConGridRenewTest, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_storm", ConGridStorm, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_hourlog", ConGridHourLog);
	IConsole::CmdRegister("gtd_after_days", ConGridAfterDays);
	IConsole::CmdRegister("gtd_hashlog", ConGridHashLog);
	IConsole::CmdRegister("gtd_netbuild", ConGridNetBuild);
}
