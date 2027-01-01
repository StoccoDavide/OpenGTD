/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_regress_console.cpp Console regression tests of fixed power grid bugs (headless tests only). */

#include "../stdafx.h"
#include "../console_func.h"
#include "../console_internal.h"
#include "../command_func.h"
#include "../company_base.h"
#include "../company_func.h"
#include "../core/backup_type.hpp"
#include "../object_base.h"
#include "../object_cmd.h"
#include "../landscape_cmd.h"
#include "../town.h"
#include "../industry.h"
#include "../map_func.h"
#include "../tile_map.h"
#include "grid.h"
#include "grid_base.h"
#include "grid_cmd.h"
#include "grid_console.h"
#include "grid_sim.h"
#include "grid_planner.h"
#include "grid_planner_cmd.h"

#include "../safeguards.h"

/**
 * The route command must cost the same in test and execution and must not build anything when
 * the residents at one end refuse it.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridRegressRouteOpposition()
{
	Company *c = Company::Get(_current_company);
	c->money = INT64_MAX / 4;

	Town *town = nullptr;
	for (Town *t : Town::Iterate()) {
		if (town == nullptr || t->cache.population > town->cache.population) town = t;
	}
	if (town == nullptr) return "no towns";
	int radius = static_cast<int>(GridTownConcernRadius(town));

	/* One substation just inside the concern radius, the other one far outside, in the same direction. */
	TileIndex sub_a = INVALID_TILE, sub_b = INVALID_TILE;
	static const int dirs[4][2] = { {1, 0}, {-1, 0}, {0, 1}, {0, -1} };
	for (const auto &d : dirs) {
		if (sub_a != INVALID_TILE) Command<Commands::LandscapeClear>::Do(DoCommandFlag::Execute, sub_a);
		sub_a = INVALID_TILE;
		for (int r = radius; r > radius - 4 && sub_a == INVALID_TILE; r--) {
			TileIndex t = TileAddWrap(town->xy, d[0] * r, d[1] * r);
			if (t != INVALID_TILE && Command<Commands::BuildObject>::Do({DoCommandFlag::Execute, DoCommandFlag::Auto}, t, OBJECT_SUBSTATION, 0).Succeeded()) sub_a = t;
		}
		if (sub_a == INVALID_TILE) continue;
		TileIndex far = TileAddWrap(town->xy, d[0] * (radius + 30), d[1] * (radius + 30));
		if (far == INVALID_TILE) continue;
		sub_b = GridConsoleBuildNear(far, OBJECT_SUBSTATION, 4);
		if (sub_b != INVALID_TILE) break;
	}
	if (sub_a == INVALID_TILE || sub_b == INVALID_TILE) return "could not build the substations";

	GridRoutePlan plan = GridPlanRoute(sub_a, sub_b, GridRouteProfile::Cheap, GridLineType::Standard);
	if (!plan.found || plan.pylons.empty()) return "no route with pylons";
	GridConsoleReport(fmt::format("GTD_REGRESS route a_dist={} radius={} pylons={} first_pylon_dist={}",
			DistanceMax(sub_a, town->xy), radius, plan.pylons.size(), DistanceMax(plan.pylons.front(), town->xy)));

	GridTownState &ts = _grid_towns[town->index];
	auto count_state = [&]() { return fmt::format("objects={} spans={} money={}", Object::GetNumItems(), GridSpan::GetNumItems(), static_cast<int64_t>(c->money)); };
	auto route = [&](DoCommandFlags flags) { return Command<Commands::BuildPowerRoute>::Do(flags, sub_a, sub_b, GridRouteProfile::Cheap, GridLineType::Standard); };

	/* Refusing town: the test fails and the execution fails without building anything. */
	ts.opposition = 700;
	std::string before = count_state();
	if (route({}).Succeeded()) return "test succeeded although the town refuses";
	CommandCost res = route(DoCommandFlag::Execute);
	std::string after = count_state();
	if (res.Succeeded()) return "execution succeeded although the town refuses";
	if (before != after) return fmt::format("failed execution changed the game: {} -> {}", before, after);

	/* Opposing town: the surcharge is part of the test cost and equals the execution cost. */
	ts.opposition = 0;
	CommandCost plain = route({});
	ts.opposition = 300;
	CommandCost test = route({});
	if (plain.Failed() || test.Failed()) return "route test failed";
	if (test.GetCost() <= plain.GetCost()) return fmt::format("no opposition surcharge in the test cost ({} vs {})", static_cast<int64_t>(test.GetCost()), static_cast<int64_t>(plain.GetCost()));
	res = route(DoCommandFlag::Execute);
	if (res.Failed()) return "route execution failed";
	GridConsoleReport(fmt::format("GTD_REGRESS route plain={} test={} exec={}", static_cast<int64_t>(plain.GetCost()), static_cast<int64_t>(test.GetCost()), static_cast<int64_t>(res.GetCost())));
	if (res.GetCost() != test.GetCost()) return fmt::format("execution cost {} differs from test cost {}", static_cast<int64_t>(res.GetCost()), static_cast<int64_t>(test.GetCost()));
	ts.opposition = 0;
	return {};
}

/**
 * Demolishing a wind turbine must not leave its plant in the substation's plant list until the next
 * grid hour: reading the structure window text or tuning governors in the same tick must not crash,
 * also when the freed plant id is reused at once.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridRegressStalePlant()
{
	Company::Get(_current_company)->money = INT64_MAX / 4;
	TileIndex centre = TileXY(Map::SizeX() / 2, Map::SizeY() / 2);
	TileIndex sub = GridConsoleBuildNear(centre, OBJECT_SUBSTATION, 20);
	if (sub == INVALID_TILE) return "could not build the substation";
	TileIndex turbine = GridConsoleBuildNear(sub, OBJECT_WIND_TURBINE, 4);
	if (turbine == INVALID_TILE) return "could not build the turbine";
	GridRunHour(_grid_state.last_hour < GRID_HOURS_PER_DAY ? _grid_state.last_hour : 0);

	GridPlantID id = GridPlantID::Invalid();
	for (GridPlantID pid : GridGetBusPlants(sub)) {
		if (GridPlant::Get(pid)->tile == turbine) id = pid;
	}
	if (id == GridPlantID::Invalid()) return "turbine not attached to the substation";

	if (Command<Commands::LandscapeClear>::Do(DoCommandFlag::Execute, turbine).Failed()) return "could not demolish the turbine";
	if (GridPlant::IsValidID(id)) return "turbine plant not removed";
	std::vector<std::string> lines;
	GridBuildStructureLines(sub, lines);
	Command<Commands::SetGovernor>::Do({}, sub, 50, 5);
	for (GridPlantID pid : GridGetBusPlants(sub)) {
		if (pid == id) return "demolished plant still attached";
	}

	/* A battery far away reuses the plant id; it must not appear at the substation. */
	TileIndex far = TileAddWrap(sub, 30, 30);
	if (far == INVALID_TILE) far = TileAddWrap(sub, -30, -30);
	TileIndex battery = GridConsoleBuildNear(far, OBJECT_BATTERY, 10);
	if (battery == INVALID_TILE) return "could not build the battery";
	lines.clear();
	GridBuildStructureLines(sub, lines);
	for (GridPlantID pid : GridGetBusPlants(sub)) {
		if (GridPlant::Get(pid)->tile == battery) return "reused plant id attached to the wrong substation";
	}
	GridConsoleReport(fmt::format("GTD_REGRESS stale_plant id={} lines={} reused={}", id.base(), lines.size(), GridPlant::IsValidID(id) && GridPlant::Get(id)->tile == battery ? 1 : 0));
	return {};
}

/**
 * A thermal plant whose industry id now belongs to an industry that is not a power station
 * (the power station closed and the id was reused) must be removed at the next topology rebuild.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridRegressThermalReuse()
{
	GridRunHour(_grid_state.last_hour < GRID_HOURS_PER_DAY ? _grid_state.last_hour : 0);
	GridPlant *plant = nullptr;
	for (GridPlant *p : GridPlant::Iterate()) {
		if (p->IsIndustryPlant()) plant = p;
	}
	if (plant == nullptr) return "no thermal plant";
	const Industry *other = nullptr;
	for (const Industry *ind : Industry::Iterate()) {
		if (!GridIsPowerStation(ind)) other = ind;
	}
	if (other == nullptr) return "no other industry";
	/* Simulate the reuse of the industry id. */
	plant->industry = other->index;
	GridRunHour(_grid_state.last_hour < GRID_HOURS_PER_DAY ? _grid_state.last_hour : 0);
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (p->IsIndustryPlant() && !GridIsPowerStation(Industry::Get(p->industry))) return fmt::format("thermal plant {} kept for industry {} which is not a power station", p->index.base(), p->industry.base());
	}
	return {};
}

/** A regression test case. */
struct GridRegressCase {
	std::string_view name; ///< Name on the console.
	std::string (*proc)(); ///< Test procedure, returns the failure reason or an empty string.
};

static const GridRegressCase _grid_regress_cases[] = {
	{ "route_opposition", GridRegressRouteOpposition },
	{ "stale_plant", GridRegressStalePlant },
	{ "thermal_reuse", GridRegressThermalReuse },
};

/** @copydoc IConsoleCmdProc */
static bool ConGridRegress(std::span<std::string_view> argv)
{
	if (argv.size() != 2) {
		IConsolePrint(CC_HELP, "Run a regression test of the power grid as the local company. Usage: 'gtd_regress <case>'.");
		return true;
	}
	for (const GridRegressCase &rc : _grid_regress_cases) {
		if (rc.name != argv[1]) continue;
		std::string result = "no local company";
		if (Company::IsValidID(_local_company)) {
			Backup<CompanyID> cur_company(_current_company, _local_company);
			result = rc.proc();
			cur_company.Restore();
		}
		GridConsoleReport(fmt::format("GTD_REGRESS {} {}", rc.name, result.empty() ? "PASS" : "FAIL " + result));
		return true;
	}
	IConsolePrint(CC_ERROR, "Unknown regression test.");
	return true;
}

/** Register the console commands of the grid regression tests. */
void GridRegressRegisterConsoleCommands()
{
	IConsole::CmdRegister("gtd_regress", ConGridRegress, ConHookGridNoNetwork);
}
