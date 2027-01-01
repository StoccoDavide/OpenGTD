/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_planner.h Route planner for power lines between two substations. */

#ifndef GRID_PLANNER_H
#define GRID_PLANNER_H

#include "../economy_type.h"
#include "../tile_type.h"
#include "grid_type.h"

/** How a planned route trades construction cost against public opposition. */
enum class GridRouteProfile : uint8_t {
	Cheap, ///< Shortest and cheapest route, ignoring residents.
	Balanced, ///< Moderate detours around houses and town centres.
	Accepted, ///< Strong detours to keep away from towns.
	End, ///< End marker.
};

static constexpr uint GRID_PLANNER_MAX_DISTANCE = 200; ///< Maximum distance (DistanceMax) between the two ends of a planned route.
static constexpr int GRID_PLANNER_MAX_NODES = 100000; ///< Maximum number of A* nodes visited while planning.

/** Result of planning a route. */
struct GridRoutePlan {
	bool found = false; ///< Whether a route was found.
	std::vector<TileIndex> pylons; ///< New pylon tiles in order from the start, excluding the two end substations.
	Money cost = 0; ///< Estimated cost of the pylons and spans.
	uint32_t length_tiles = 0; ///< Sum of the span lengths.
	uint32_t opposition = 0; ///< Opposition score of the residents, summed over the pylons.
	uint32_t houses_near = 0; ///< Number of houses near the pylons, summed over the pylons.
};

GridRoutePlan GridPlanRoute(TileIndex from, TileIndex to, GridRouteProfile profile, GridLineType type = GridLineType::Standard);
std::string_view GridRouteProfileName(GridRouteProfile profile);

#endif /* GRID_PLANNER_H */
