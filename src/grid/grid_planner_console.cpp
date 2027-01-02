/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_planner_console.cpp Console test of the power line route planner. */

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
#include "../town.h"
#include "../map_func.h"
#include "../tile_map.h"
#include "grid.h"
#include "grid_console.h"
#include "grid_planner.h"
#include "grid_planner_cmd.h"

#include "../safeguards.h"

/**
 * Check that two structures are connected through the given spans only.
 * @param a Start structure.
 * @param b End structure.
 * @param spans Spans that may be used.
 * @return True when b can be reached from a.
 */
static bool GridPlanTestConnected(TileIndex a, TileIndex b, const std::vector<const GridSpan *> &spans)
{
	std::vector<TileIndex> visited = { a };
	std::vector<TileIndex> queue = { a };
	while (!queue.empty()) {
		TileIndex t = queue.back();
		queue.pop_back();
		if (t == b) return true;
		for (const GridSpan *s : spans) {
			if (!s->Touches(t)) continue;
			TileIndex other = s->GetOtherEnd(t);
			if (std::find(visited.begin(), visited.end(), other) != visited.end()) continue;
			visited.push_back(other);
			queue.push_back(other);
		}
	}
	return false;
}

/**
 * Planner test as the current company.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridPlanTestInner()
{
	Company::Get(_current_company)->money = INT64_MAX / 4;

	const Town *town = nullptr;
	for (const Town *t : Town::Iterate()) {
		if (town == nullptr || t->cache.population > town->cache.population) town = t;
	}

	/* Two substations about 40 tiles apart on opposite sides of the town centre, so the direct line crosses the town. */
	TileIndex sub_a = INVALID_TILE, sub_b = INVALID_TILE;
	for (int axis = 0; axis < 2 && sub_b == INVALID_TILE; axis++) {
		TileIndex ca = axis == 0 ? TileAddWrap(town->xy, -20, 0) : TileAddWrap(town->xy, 0, -20);
		TileIndex cb = axis == 0 ? TileAddWrap(town->xy, 20, 0) : TileAddWrap(town->xy, 0, 20);
		if (ca == INVALID_TILE || cb == INVALID_TILE) continue;
		if (sub_a != INVALID_TILE) Command<Commands::LandscapeClear>::Do(DoCommandFlag::Execute, sub_a);
		sub_a = GridConsoleBuildNear(ca, OBJECT_SUBSTATION, 8);
		if (sub_a == INVALID_TILE) continue;
		sub_b = GridConsoleBuildNear(cb, OBJECT_SUBSTATION, 8);
	}
	if (sub_a == INVALID_TILE || sub_b == INVALID_TILE) return "could not build the substations";
	GridConsoleReport(fmt::format("GTD_PLANINFO substations a=({},{}) b=({},{}) town=({},{}) distance={}",
			TileX(sub_a), TileY(sub_a), TileX(sub_b), TileY(sub_b), TileX(town->xy), TileY(town->xy), DistanceMax(sub_a, sub_b)));

	std::array<GridRoutePlan, to_underlying(GridRouteProfile::End)> plans;
	for (GridRouteProfile profile = GridRouteProfile::Cheap; profile < GridRouteProfile::End; profile = static_cast<GridRouteProfile>(to_underlying(profile) + 1)) {
		GridRoutePlan &plan = plans[to_underlying(profile)];
		plan = GridPlanRoute(sub_a, sub_b, profile);
		uint min_dist = UINT_MAX;
		for (TileIndex p : plan.pylons) min_dist = std::min(min_dist, DistanceMax(p, town->xy));
		GridConsoleReport(fmt::format("GTD_PLAN {} found={} pylons={} cost={} opposition={} houses={} length={} min_town_dist={}",
				GridRouteProfileName(profile), plan.found ? 1 : 0, plan.pylons.size(), static_cast<int64_t>(plan.cost), plan.opposition, plan.houses_near, plan.length_tiles, min_dist));
	}
	const GridRoutePlan &cheap = plans[to_underlying(GridRouteProfile::Cheap)];
	const GridRoutePlan &balanced = plans[to_underlying(GridRouteProfile::Balanced)];
	const GridRoutePlan &accepted = plans[to_underlying(GridRouteProfile::Accepted)];

	std::string failure;
	auto fail = [&](const std::string &reason) {
		GridConsoleReport("GTD_PLANINFO check failed: " + reason);
		if (failure.empty()) failure = reason;
	};
	if (!cheap.found || !balanced.found || !accepted.found) return "a profile found no route";
	if (accepted.opposition > balanced.opposition) fail(fmt::format("accepted opposition {} > balanced opposition {}", accepted.opposition, balanced.opposition));
	if (balanced.opposition > cheap.opposition) fail(fmt::format("balanced opposition {} > cheap opposition {}", balanced.opposition, cheap.opposition));
	if (accepted.opposition >= cheap.opposition) fail(fmt::format("accepted opposition {} not below cheap opposition {}", accepted.opposition, cheap.opposition));
	if (cheap.cost > accepted.cost) fail(fmt::format("cheap cost {} > accepted cost {}", static_cast<int64_t>(cheap.cost), static_cast<int64_t>(accepted.cost)));
	if (!failure.empty()) return failure;

	/* Planning must not change the game state and must be deterministic. */
	GridRoutePlan again = GridPlanRoute(sub_a, sub_b, GridRouteProfile::Balanced);
	if (again.pylons != balanced.pylons) return "planning is not deterministic";

	/* Build the balanced route through the command. */
	std::vector<GridSpanID> old_spans;
	for (const GridSpan *s : GridSpan::Iterate()) old_spans.push_back(s->index);

	CommandCost test = Command<Commands::BuildPowerRoute>::Do(DoCommandFlags{}, sub_a, sub_b, GridRouteProfile::Balanced, GridLineType::Standard);
	if (test.Failed()) return "route command test failed";
	if (GridSpan::GetNumItems() != old_spans.size()) return "route command test changed spans";
	CommandCost res = Command<Commands::BuildPowerRoute>::Do(DoCommandFlag::Execute, sub_a, sub_b, GridRouteProfile::Balanced, GridLineType::Standard);
	if (res.Failed()) return "route command failed";
	if (res.GetCost() != test.GetCost()) return fmt::format("route command cost {} differs from test cost {}", static_cast<int64_t>(res.GetCost()), static_cast<int64_t>(test.GetCost()));
	if (res.GetCost() < balanced.cost) return fmt::format("route command cost {} below planned cost {}", static_cast<int64_t>(res.GetCost()), static_cast<int64_t>(balanced.cost));

	std::vector<const GridSpan *> new_spans;
	for (const GridSpan *s : GridSpan::Iterate()) {
		if (std::find(old_spans.begin(), old_spans.end(), s->index) == old_spans.end()) new_spans.push_back(s);
	}
	if (new_spans.size() != balanced.pylons.size() + 1) return fmt::format("built {} spans, expected {}", new_spans.size(), balanced.pylons.size() + 1);
	for (TileIndex p : balanced.pylons) {
		if (GetGridStructureType(p) != OBJECT_PYLON || GetTileOwner(p) != _current_company) return "planned pylon not built";
	}
	for (const GridSpan *s : new_spans) {
		if (s->owner != _current_company || s->GetLength() > GRID_MAX_SPAN_LENGTH) return "invalid new span";
	}
	if (!GridPlanTestConnected(sub_a, sub_b, new_spans)) return "substations not connected by the new spans";
	GridConsoleReport(fmt::format("GTD_PLANINFO built balanced spans={} cost={}", new_spans.size(), static_cast<int64_t>(res.GetCost())));
	return {};
}

/** @copydoc IConsoleCmdProc */
static bool ConGridPlanTest(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Plan power line routes with all profiles near the largest town and build the balanced one. Usage: 'gtd_plantest'.");
		return true;
	}
	std::string result;
	if (!Company::IsValidID(_local_company)) {
		result = "no local company";
	} else if (Town::GetNumItems() == 0) {
		result = "no towns";
	} else {
		Backup<CompanyID> cur_company(_current_company, _local_company);
		result = GridPlanTestInner();
		cur_company.Restore();
	}
	GridConsoleReport(result.empty() ? "GTD_PLANTEST PASS" : "GTD_PLANTEST FAIL " + result);
	return true;
}

/** Register the console commands of the route planner. */
void GridPlannerRegisterConsoleCommands()
{
	IConsole::CmdRegister("gtd_plantest", ConGridPlanTest, ConHookGridNoNetwork);
}
