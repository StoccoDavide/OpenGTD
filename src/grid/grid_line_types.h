/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_line_types.h Properties of the power line types (light, standard, heavy, underground cable).
 *
 * All line types share one network: a branch made of spans of different types
 * gets the sum of their reactances and the lowest thermal limit.
 */

#ifndef GRID_LINE_TYPES_H
#define GRID_LINE_TYPES_H

#include "../economy_type.h"
#include "../strings_type.h"
#include "../gfx_type.h"
#include "../tile_type.h"
#include "grid_type.h"
#include "grid_fixed.h"

/**
 * Properties of one line type.
 * @note The cost and maintenance figures are multipliers of the game's base prices, like the other grid prices
 *       in grid.cpp and grid_economy.cpp; they are to be unified with the price table of the economics work
 *       (grid_prices.h) when the branches are merged.
 */
struct GridLineTypeSpec {
	StringID name; ///< Name of the type.
	uint16_t rating; ///< Thermal limit in MW.
	uint16_t reactance; ///< Series reactance per tile in permille of a standard line.
	uint16_t cost; ///< Build cost per tile, relative to the standard line's cost value (which is priced by grid_prices.h).
	uint16_t maintenance; ///< Monthly maintenance per tile, relative to the standard line's value (priced by grid_prices.h).
	uint16_t opposition; ///< Visual opposition of its pylons in permille of a standard line.
	uint16_t storm; ///< Fault chance per hour inside a storm in units of 1/40000 (1000 = one in 40).
	uint8_t max_span; ///< Longest span in tiles.
	uint8_t wire_height; ///< Height of the top of its pylon in world pixels (0 = underground); the pylon shapes are in grid_line_draw.cpp.
	uint8_t wire_width; ///< Drawn thickness of the conductors (1 = standard).
	uint8_t circuits; ///< Number of three-phase circuits (three conductors each).
	Colours colour; ///< Colour of the conductors (or of the cable trace) in the neutral overlay.
};

/** Electrical data of a line type used for the losses (kept apart from the drawing data of #GridLineTypeSpec). */
struct GridLineElectrical {
	uint16_t kv; ///< Voltage class in kV (line to line).
	uint16_t milliohm_per_tile; ///< Series resistance per phase per tile in milliohm.
};

static constexpr uint64_t GRID_LOSS_COEFF_SCALE = 1'000'000'000'000ULL; ///< Scale of #GridLineLossCoefficient (1e12).

static constexpr uint GRID_CABLE_MAX_RUN = 40; ///< Longest continuous run of underground cable between two buses, in tiles (charging current).

const GridLineTypeSpec &GetGridLineTypeSpec(GridLineType type);
bool IsValidGridLineType(GridLineType type);
Money GridGetLineTypeBuildCost(GridLineType type, uint length);
Fix GridLineTypeMonthlyOM(GridLineType type, uint length);
uint GridGetCableRun(TileIndex tile_a, TileIndex tile_b);
uint GridPylonVisualWeight(TileIndex tile);
const GridLineElectrical &GetGridLineElectrical(GridLineType type);
uint64_t GridLineLossCoefficient(GridLineType type, uint length);

Fix GridLineTypeRating(GridLineType type);

#endif /* GRID_LINE_TYPES_H */
