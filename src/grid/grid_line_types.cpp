/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_line_types.cpp The table of power line types and helpers around it. */

#include "../stdafx.h"
#include "../economy_func.h"
#include "../map_func.h"
#include "../object_type.h"
#include "grid.h"
#include "grid_base.h"
#include "grid_line_types.h"
#include "grid_prices.h"
#include "grid_sim.h"

#include "../table/strings.h"

#include "../safeguards.h"

/**
 * The line types. The standard line keeps exactly the values every line had before line types existed.
 * Cost and maintenance are factors relative to the standard line, whose price comes from the historic price table (grid_prices.h).
 */
static const GridLineTypeSpec _grid_line_types[] = {
	/*  name                        MW   react  cost  maint  opp  storm span height width circuits colour */
	{ STR_GRID_LINE_TYPE_LIGHT,     90,  1500,   14,    6,  500, 1400,   8,   38,    1,      1, Colours::Brown },
	{ STR_GRID_LINE_TYPE_STANDARD, 200,  1000,   25,   10, 1000, 1000,  10,   52,    1,      1, Colours::Grey },
	{ STR_GRID_LINE_TYPE_HEAVY,    500,   450,   60,   22, 1800,  600,  10,   64,    2,      2, Colours::DarkBlue },
	{ STR_GRID_LINE_TYPE_CABLE,    260,   350,  160,   30,    0,    0,   6,    0,    1,      1, Colours::Orange },
};
static_assert(std::size(_grid_line_types) == to_underlying(GridLineType::End));

/**
 * Whether a value is a valid line type (commands get it from the network).
 * @param type Line type.
 * @return True when valid.
 */
bool IsValidGridLineType(GridLineType type)
{
	return to_underlying(type) < to_underlying(GridLineType::End);
}

/**
 * Get the properties of a line type.
 * @param type Line type; invalid values give the standard line.
 * @return The properties.
 */
const GridLineTypeSpec &GetGridLineTypeSpec(GridLineType type)
{
	if (!IsValidGridLineType(type)) type = GridLineType::Standard;
	return _grid_line_types[to_underlying(type)];
}

/**
 * Build cost of a span of a line type.
 * @param type Line type.
 * @param length Length in tiles.
 * @return Cost.
 */
Money GridGetLineTypeBuildCost(GridLineType type, uint length)
{
	/* The historic price table (grid_prices.h) prices the standard line; other types scale it by their cost factor. */
	return GridCapitalPrice(GridPriceItem::LineTile, length) * GetGridLineTypeSpec(type).cost / GetGridLineTypeSpec(GridLineType::Standard).cost;
}

/**
 * Monthly maintenance of a span of a line type.
 * @param type Line type.
 * @param length Length in tiles.
 * @return Maintenance per month.
 */
Fix GridLineTypeMonthlyOM(GridLineType type, uint length)
{
	return GridMonthlyOM(GridPriceItem::LineTile, length) * GetGridLineTypeSpec(type).maintenance / GetGridLineTypeSpec(GridLineType::Standard).maintenance;
}

Fix GridLineTypeRating(GridLineType type)
{
	return FixFromInt(GetGridLineTypeSpec(type).rating) / _grid_test_rating_divisor;
}

/**
 * Length of cable that continues from a line end through pass-through pylons.
 * @param tile Line end.
 * @param skip_a One end of the span that is not followed.
 * @param skip_b Other end of the span that is not followed.
 * @return Length in tiles of the cable run beyond the end.
 */
static uint GridCableRunFrom(TileIndex tile, TileIndex skip_a, TileIndex skip_b)
{
	uint run = 0;
	TileIndex prev_a = skip_a, prev_b = skip_b;
	for (uint guard = 0; guard < 256; guard++) {
		if (GetGridStructureType(tile) != OBJECT_PYLON) break;
		GridSpan *next = nullptr;
		uint count = 0;
		for (GridSpan *s : GetGridSpansAt(tile)) {
			if ((s->tile_a == prev_a && s->tile_b == prev_b) || (s->tile_a == prev_b && s->tile_b == prev_a)) continue;
			count++;
			next = s;
		}
		/* Only a pylon with exactly one other span is passed through; anything else ends the run at a bus. */
		if (count != 1 || next->line_type != GridLineType::Cable) break;
		run += next->GetLength();
		prev_a = next->tile_a;
		prev_b = next->tile_b;
		tile = next->GetOtherEnd(tile);
	}
	return run;
}

/**
 * Length of the continuous cable run that a cable span between two structures would be part of.
 * @param tile_a One end of the span.
 * @param tile_b Other end of the span.
 * @return Length in tiles, including the span itself.
 */
uint GridGetCableRun(TileIndex tile_a, TileIndex tile_b)
{
	return std::max(1u, GetGridSpanDistance(tile_a, tile_b)) + GridCableRunFrom(tile_a, tile_a, tile_b) + GridCableRunFrom(tile_b, tile_a, tile_b);
}

/**
 * Visual weight of a pylon for the public opposition: the most visible line type hanging on it.
 * @param tile Pylon tile.
 * @return Weight in permille of a standard pylon (a pylon without lines counts as standard).
 */
uint GridPylonVisualWeight(TileIndex tile)
{
	uint weight = 0;
	bool any = false;
	for (const GridSpan *s : GetGridSpansAt(tile)) {
		any = true;
		weight = std::max<uint>(weight, GetGridLineTypeSpec(s->line_type).opposition);
	}
	return any ? weight : 1000;
}
