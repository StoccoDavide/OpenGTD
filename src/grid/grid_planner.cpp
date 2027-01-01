/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_planner.cpp Route planner for power lines between two substations.
 *
 * A tile level A* search (using the YAPF core, like the river builder) finds a corridor between
 * the two substations. Steps in all eight directions cost the same, because span lengths are
 * measured with DistanceMax. Each tile adds penalties for slopes, water and tiles where no pylon
 * can stand, plus a profile dependent weight times the opposition of the residents near the tile.
 * The corridor is then converted to pylon positions, each as far along the corridor as a span reaches.
 * The planner is deterministic, so it can be run inside a command.
 */

#include "../stdafx.h"
#include "../command_func.h"
#include "../company_base.h"
#include "../company_func.h"
#include "../map_func.h"
#include "../object_cmd.h"
#include "../slope_func.h"
#include "../tile_map.h"
#include "../town.h"
#include "../pathfinder/yapf/yapf.hpp"
#include "grid.h"
#include "grid_cmd.h"
#include "grid_planner.h"
#include "grid_planner_cmd.h"
#include "grid_line_types.h"

#include "../table/strings.h"

#include "../safeguards.h"

static constexpr int GRID_PLANNER_STEP_COST = 10; ///< Cost of one step in any of the eight directions.
static constexpr int GRID_PLANNER_SLOPE_COST = 3; ///< Extra cost of a sloped tile.
static constexpr int GRID_PLANNER_STEEP_SLOPE_COST = 8; ///< Extra cost of a steep sloped tile.
static constexpr int GRID_PLANNER_OBSTACLE_COST = 6; ///< Extra cost of a tile where no pylon can stand (houses, roads, rails, ...).
static constexpr int GRID_PLANNER_WATER_COST = 40; ///< Extra cost of a water tile; the line has to bridge it.
static constexpr int GRID_PLANNER_SEARCH_MARGIN = 32; ///< Tiles the search may leave the bounding box of the two ends.
static constexpr int GRID_PLANNER_HOUSE_RADIUS = 2; ///< Radius (DistanceMax) in which houses near a tile are counted.
static constexpr uint GRID_PLANNER_HOUSE_WEIGHT = 3; ///< Opposition per house near a tile.
static constexpr uint GRID_PLANNER_TOWN_WEIGHT = 20; ///< Opposition at a town centre, falling to 0 at the town edge.
static constexpr uint GRID_PLANNER_VIEW_WEIGHT = 4; ///< Opposition for being in sight of a town, falling to 0 at twice the town radius.

/** Opposition of the residents against a structure on a tile. */
struct GridTileOpposition {
	uint32_t houses = 0; ///< Houses near the tile.
	uint32_t score = 0; ///< Opposition score.
};

/**
 * Compute the opposition of the residents against a pylon on a tile.
 * @param tile Tile to evaluate.
 * @return Number of nearby houses and the opposition score.
 */
static GridTileOpposition GetGridTileOpposition(TileIndex tile)
{
	GridTileOpposition result;
	for (int dx = -GRID_PLANNER_HOUSE_RADIUS; dx <= GRID_PLANNER_HOUSE_RADIUS; dx++) {
		for (int dy = -GRID_PLANNER_HOUSE_RADIUS; dy <= GRID_PLANNER_HOUSE_RADIUS; dy++) {
			TileIndex t = TileAddWrap(tile, dx, dy);
			if (t != INVALID_TILE && IsTileType(t, TileType::House)) result.houses++;
		}
	}
	result.score = result.houses * GRID_PLANNER_HOUSE_WEIGHT;

	const Town *town = CalcClosestTownFromTile(tile);
	if (town != nullptr) {
		uint32_t r2 = town->cache.squared_town_zone_radius[to_underlying(HouseZone::TownEdge)];
		uint32_t d2 = DistanceSquare(tile, town->xy);
		if (d2 < r2) result.score += static_cast<uint32_t>(static_cast<uint64_t>(r2 - d2) * GRID_PLANNER_TOWN_WEIGHT / r2);
		/* Pylons in sight of the town (up to twice the town radius) still upset some residents. */
		uint32_t v2 = 4 * std::max<uint32_t>(r2, 16);
		if (d2 < v2) result.score += static_cast<uint32_t>(static_cast<uint64_t>(v2 - d2) * GRID_PLANNER_VIEW_WEIGHT / v2);
	}
	return result;
}

/**
 * Weight of the opposition in the route cost of a profile.
 * @param profile Route profile.
 * @return Multiplier of the opposition score.
 */
static int GetGridProfileOppositionWeight(GridRouteProfile profile)
{
	switch (profile) {
		case GridRouteProfile::Cheap: return 0;
		case GridRouteProfile::Balanced: return 1;
		case GridRouteProfile::Accepted: return 6;
		default: NOT_REACHED();
	}
}

/**
 * Get the name of a route profile.
 * @param profile Route profile.
 * @return Lower case name.
 */
std::string_view GridRouteProfileName(GridRouteProfile profile)
{
	switch (profile) {
		case GridRouteProfile::Cheap: return "cheap";
		case GridRouteProfile::Balanced: return "balanced";
		case GridRouteProfile::Accepted: return "accepted";
		default: return "invalid";
	}
}

/**
 * Whether a tile can carry a new pylon of the current company.
 * Only free land (clear or trees) is used, so no buildings are demolished. The command is only tested.
 * @param tile Tile to test.
 * @return True when a pylon can be built.
 */
static bool CanPlaceGridPylon(TileIndex tile)
{
	if (!IsValidTile(tile)) return false;
	if (!IsTileType(tile, TileType::Clear) && !IsTileType(tile, TileType::Trees)) return false;
	return Command<Commands::BuildObject>::Do(DoCommandFlag::QueryCost, tile, OBJECT_PYLON, 0).Succeeded();
}

namespace {

/** Grid planner pathfinder node. */
struct GridPlannerNode : CYapfNodeT<CYapfNodeKeyTrackDir, GridPlannerNode> {};

/** Grid planner pathfinder node list. */
using GridPlannerNodeList = NodeList<GridPlannerNode, 10, 14>;

/** No follower is needed, but YAPF requires one. */
struct GridPlannerFollower {};

/** No vehicle is needed, but YAPF requires one. */
struct GridPlannerVehicle : Vehicle {};

class GridPlannerPathfinder;

/** Types struct required for YAPF components. */
struct GridPlannerTypes {
	using Tpf = GridPlannerPathfinder;
	using TrackFollower = GridPlannerFollower;
	using NodeList = GridPlannerNodeList;
	using VehicleType = GridPlannerVehicle;
};

/** Power line corridor pathfinder over plain tiles with eight neighbours. */
class GridPlannerPathfinder
	: public CYapfBaseT<GridPlannerTypes>
	, public CYapfSegmentCostCacheNoneT<GridPlannerTypes>
{
public:
	using Node = GridPlannerTypes::NodeList::Item;
	using Key = Node::Key;

protected:
	TileIndex end_tile = INVALID_TILE; ///< Destination substation.
	int opposition_weight = 0; ///< Weight of the opposition score in the cost.
	int opposition_scale = 0; ///< Visual opposition of the line type in permille of a standard line.
	int min_x = 0, min_y = 0, max_x = 0, max_y = 0; ///< Search area.
	std::vector<int32_t> tile_cost_cache; ///< Cached extra cost per tile in the search area, -1 when not computed.

	inline GridPlannerPathfinder &Yapf()
	{
		return *static_cast<GridPlannerPathfinder *>(this);
	}

	/**
	 * Extra cost of entering a tile, on top of the step cost.
	 * @param tile Tile inside the search area.
	 * @return Non negative extra cost.
	 */
	int GetTileExtraCost(TileIndex tile)
	{
		size_t index = static_cast<size_t>(TileY(tile) - this->min_y) * (this->max_x - this->min_x + 1) + (TileX(tile) - this->min_x);
		int32_t &cached = this->tile_cost_cache[index];
		if (cached >= 0) return cached;

		int cost = 0;
		if (IsTileType(tile, TileType::Water)) {
			cost += GRID_PLANNER_WATER_COST;
		} else if (!IsTileType(tile, TileType::Clear) && !IsTileType(tile, TileType::Trees)) {
			cost += GRID_PLANNER_OBSTACLE_COST;
		}
		Slope slope = GetTileSlope(tile);
		if (IsSteepSlope(slope)) {
			cost += GRID_PLANNER_STEEP_SLOPE_COST;
		} else if (slope != SLOPE_FLAT) {
			cost += GRID_PLANNER_SLOPE_COST;
		}
		if (this->opposition_weight > 0 && this->opposition_scale > 0) cost += this->opposition_weight * static_cast<int>(GetGridTileOpposition(tile).score) * this->opposition_scale / 1000;
		cached = cost;
		return cost;
	}

public:
	/**
	 * Create the pathfinder.
	 * @param start_tile Start substation.
	 * @param end_tile Destination substation.
	 * @param profile Route profile.
	 * @param type Line type.
	 */
	GridPlannerPathfinder(TileIndex start_tile, TileIndex end_tile, GridRouteProfile profile, GridLineType type)
	{
		this->max_search_nodes = GRID_PLANNER_MAX_NODES;
		this->end_tile = end_tile;
		this->opposition_weight = GetGridProfileOppositionWeight(profile);
		this->opposition_scale = GetGridLineTypeSpec(type).opposition;
		this->min_x = std::max<int>(0, std::min(TileX(start_tile), TileX(end_tile)) - GRID_PLANNER_SEARCH_MARGIN);
		this->min_y = std::max<int>(0, std::min(TileY(start_tile), TileY(end_tile)) - GRID_PLANNER_SEARCH_MARGIN);
		this->max_x = std::min<int>(Map::MaxX(), std::max(TileX(start_tile), TileX(end_tile)) + GRID_PLANNER_SEARCH_MARGIN);
		this->max_y = std::min<int>(Map::MaxY(), std::max(TileY(start_tile), TileY(end_tile)) + GRID_PLANNER_SEARCH_MARGIN);
		this->tile_cost_cache.assign(static_cast<size_t>(this->max_x - this->min_x + 1) * (this->max_y - this->min_y + 1), -1);

		Node &node = Yapf().CreateNewNode();
		node.Set(nullptr, start_tile, Trackdir::Invalid, false);
		Yapf().AddStartupNode(node);
	}

	/** @copydoc CYapfBaseT::PfDetectDestinationFunc */
	inline bool PfDetectDestination(Node &n) const
	{
		return n.GetTile() == this->end_tile;
	}

	/** @copydoc CYapfBaseT::PfCalcCostFunc */
	inline bool PfCalcCost(Node &n, [[maybe_unused]] const GridPlannerFollower *follower)
	{
		n.cost = n.parent->cost + GRID_PLANNER_STEP_COST + this->GetTileExtraCost(n.GetTile());
		return true;
	}

	/** @copydoc CYapfBaseT::PfCalcEstimateFunc */
	inline bool PfCalcEstimate(Node &n)
	{
		/* Every step costs at least GRID_PLANNER_STEP_COST and covers at most one tile of DistanceMax, so this is consistent. */
		n.estimate = n.cost + GRID_PLANNER_STEP_COST * static_cast<int>(DistanceMax(this->end_tile, n.GetTile()));
		assert(n.estimate >= n.parent->estimate);
		return true;
	}

	/** @copydoc CYapfBaseT::PfFollowNodeFunc */
	inline void PfFollowNode(Node &old_node)
	{
		for (int dy = -1; dy <= 1; dy++) {
			for (int dx = -1; dx <= 1; dx++) {
				if (dx == 0 && dy == 0) continue;
				TileIndex t = TileAddWrap(old_node.GetTile(), dx, dy);
				if (t == INVALID_TILE || !IsValidTile(t)) continue;
				int x = TileX(t), y = TileY(t);
				if (x < this->min_x || x > this->max_x || y < this->min_y || y > this->max_y) continue;
				Node &node = Yapf().CreateNewNode();
				node.Set(&old_node, t, Trackdir::Invalid, true);
				Yapf().AddNewNode(node, GridPlannerFollower{});
			}
		}
	}

	/** @copydoc CYapfBaseT::TransportTypeCharFunc */
	inline char TransportTypeChar() const
	{
		return 'G';
	}

	/**
	 * Find the corridor.
	 * @param[out] path Tiles of the corridor from start to end, including both.
	 * @return True when the destination was reached.
	 */
	bool FindCorridor(std::vector<TileIndex> &path)
	{
		if (!this->FindPath(nullptr)) return false;
		for (Node *node = this->GetBestNode(); node != nullptr; node = node->parent) path.push_back(node->GetTile());
		std::reverse(path.begin(), path.end());
		return true;
	}
};

} // namespace

/**
 * Choose the next pylon after an anchor along a corridor.
 * @param path Corridor tiles.
 * @param anchor Tile of the previous pylon or the start substation.
 * @param anchor_index Index in the corridor that the anchor stands for.
 * @param pylons Pylons chosen so far.
 * @param[out] next_index Index in the corridor that the new pylon stands for.
 * @param max_span Longest span of the line type.
 * @return Tile of the new pylon, or INVALID_TILE when no pylon can be placed.
 */
static TileIndex ChooseNextGridPylon(const std::vector<TileIndex> &path, TileIndex anchor, size_t anchor_index, const std::vector<TileIndex> &pylons, size_t &next_index, uint max_span)
{
	const TileIndex from = path.front();
	const TileIndex to = path.back();
	auto usable = [&](TileIndex t) {
		return t != INVALID_TILE && t != from && t != to && t != anchor && GetGridSpanDistance(anchor, t) <= max_span &&
				std::find(pylons.begin(), pylons.end(), t) == pylons.end() && CanPlaceGridPylon(t);
	};

	/* Furthest corridor tile within reach of the anchor. */
	for (size_t i = path.size() - 2; i > anchor_index; i--) {
		if (usable(path[i])) {
			next_index = i;
			return path[i];
		}
	}

	/* No corridor tile can carry a pylon; try tiles beside the corridor, still preferring progress. */
	for (size_t i = path.size() - 2; i > anchor_index; i--) {
		if (GetGridSpanDistance(anchor, path[i]) > max_span + 2) continue;
		for (int r = 1; r <= 2; r++) {
			for (int dy = -r; dy <= r; dy++) {
				for (int dx = -r; dx <= r; dx++) {
					if (std::max(std::abs(dx), std::abs(dy)) != r) continue;
					TileIndex t = TileAddWrap(path[i], dx, dy);
					if (usable(t)) {
						next_index = i;
						return t;
					}
				}
			}
		}
	}
	return INVALID_TILE;
}

/**
 * Plan a power line route between two substations for the current company.
 * Only tests commands, so the game state is not changed. Deterministic.
 * @param from Start substation.
 * @param to End substation.
 * @param profile Route profile.
 * @param type Line type.
 * @return The plan; check GridRoutePlan::found.
 */
GridRoutePlan GridPlanRoute(TileIndex from, TileIndex to, GridRouteProfile profile, GridLineType type)
{
	GridRoutePlan plan;
	if (profile >= GridRouteProfile::End || !IsValidGridLineType(type)) return plan;
	const GridLineTypeSpec &spec = GetGridLineTypeSpec(type);
	const uint max_span = spec.max_span;
	if (!IsValidTile(from) || !IsValidTile(to) || from == to) return plan;
	if (DistanceMax(from, to) > GRID_PLANNER_MAX_DISTANCE) return plan;

	std::vector<TileIndex> path;
	if (GetGridSpanDistance(from, to) <= max_span) {
		path = { from, to };
	} else {
		GridPlannerPathfinder pf(from, to, profile, type);
		if (!pf.FindCorridor(path)) return plan;
	}

	/* Convert the corridor to pylon positions. */
	TileIndex anchor = from;
	size_t anchor_index = 0;
	while (GetGridSpanDistance(anchor, to) > max_span) {
		size_t next_index = 0;
		TileIndex next = ChooseNextGridPylon(path, anchor, anchor_index, plan.pylons, next_index, max_span);
		if (next == INVALID_TILE) {
			plan.pylons.clear();
			return plan;
		}
		plan.pylons.push_back(next);
		anchor = next;
		anchor_index = next_index;
	}

	/* Evaluate the plan. */
	TileIndex prev = from;
	auto add_span = [&](TileIndex t) {
		uint length = GetGridSpanDistance(prev, t);
		plan.length_tiles += length;
		plan.cost += GridGetLineBuildCost(length, type);
		prev = t;
	};
	for (TileIndex p : plan.pylons) {
		add_span(p);
		plan.cost += GridGetStructureBuildCost(OBJECT_PYLON);
		GridTileOpposition opposition = GetGridTileOpposition(p);
		plan.opposition += opposition.score * spec.opposition / 1000;
		plan.houses_near += opposition.houses;
	}
	add_span(to);
	plan.found = true;
	return plan;
}

/**
 * Check that a tile is a substation of the current company.
 * @param tile Tile to check.
 * @return Success or an error.
 */
static CommandCost CheckRouteSubstation(TileIndex tile)
{
	if (!IsValidTile(tile) || GetGridStructureType(tile) != OBJECT_SUBSTATION) return CommandCost(STR_ERROR_GRID_ROUTE_NEEDS_SUBSTATIONS);
	return CheckTileOwnership(tile);
}

/**
 * Plan and build a power line route of pylons and spans between two substations.
 * @param flags Operation to perform.
 * @param from Start substation.
 * @param to End substation.
 * @param profile Route profile.
 * @param type Line type of the spans.
 * @return The cost of this operation or an error.
 */
CommandCost CmdBuildPowerRoute(DoCommandFlags flags, TileIndex from, TileIndex to, GridRouteProfile profile, GridLineType type)
{
	if (!Company::IsValidID(_current_company)) return CMD_ERROR;
	if (profile >= GridRouteProfile::End || !IsValidGridLineType(type)) return CMD_ERROR;

	CommandCost ret = CheckRouteSubstation(from);
	if (ret.Failed()) return ret;
	ret = CheckRouteSubstation(to);
	if (ret.Failed()) return ret;
	if (from == to) return CommandCost(STR_ERROR_GRID_LINE_SAME_END);
	if (DistanceMax(from, to) > GRID_PLANNER_MAX_DISTANCE) return CommandCost(STR_ERROR_GRID_ROUTE_TOO_FAR);

	GridRoutePlan plan = GridPlanRoute(from, to, profile, type);
	if (!plan.found) return CommandCost(STR_ERROR_GRID_ROUTE_NOT_FOUND);
	if (type == GridLineType::Cable && plan.length_tiles > GRID_CABLE_MAX_RUN) return CommandCostWithParam(STR_ERROR_GRID_CABLE_RUN_TOO_LONG, GRID_CABLE_MAX_RUN);

	std::vector<TileIndex> chain;
	chain.push_back(from);
	chain.insert(chain.end(), plan.pylons.begin(), plan.pylons.end());
	chain.push_back(to);

	/* The pylons do not exist yet, so the spans can not be tested with their command. Check and cost
	 * everything first, also when executing, so the execution never fails after building a part. */
	if (GetGridSpansAt(from).size() >= GRID_MAX_SUBSTATION_SPANS || GetGridSpansAt(to).size() >= GRID_MAX_SUBSTATION_SPANS) {
		return CommandCost(STR_ERROR_GRID_TOO_MANY_LINES);
	}
	if (plan.pylons.empty() && FindGridSpan(from, to) != nullptr) return CommandCost(STR_ERROR_ALREADY_BUILT);
	if (!GridSpan::CanAllocateItem(chain.size() - 1)) return CommandCost(STR_ERROR_GRID_TOO_MANY_LINES);

	DoCommandFlags test_flags = flags;
	test_flags.Reset(DoCommandFlag::Execute);
	CommandCost total(ExpensesType::Construction);
	for (TileIndex p : plan.pylons) {
		ret = Command<Commands::BuildObject>::Do(test_flags, p, OBJECT_PYLON, 0);
		if (ret.Failed()) return ret;
		total.AddCost(ret.GetCost());
	}
	for (size_t i = 1; i < chain.size(); i++) {
		ret = GridGetNewSpanCost(chain[i - 1], chain[i], type);
		if (ret.Failed()) return ret;
		total.AddCost(ret.GetCost());
	}
	if (!flags.Test(DoCommandFlag::Execute)) return total;

	CommandCost built(ExpensesType::Construction);
	for (size_t i = 1; i < chain.size(); i++) {
		if (i + 1 < chain.size()) {
			ret = Command<Commands::BuildObject>::Do(flags, chain[i], OBJECT_PYLON, 0);
			if (ret.Failed()) return ret;
			built.AddCost(ret.GetCost());
		}
		ret = Command<Commands::BuildPowerLine>::Do(flags, chain[i - 1], chain[i], type);
		if (ret.Failed()) return ret;
		built.AddCost(ret.GetCost());
	}
	return built;
}
