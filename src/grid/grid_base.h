/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_base.h Persistent power grid entities: line spans and plants. */

#ifndef GRID_BASE_H
#define GRID_BASE_H

#include "../core/pool_type.hpp"
#include "../company_type.h"
#include "../tile_type.h"
#include "grid_type.h"
#include "grid_fixed.h"

using GridSpanPool = Pool<GridSpan, GridSpanID, 64>;
extern GridSpanPool _grid_span_pool;

/** One overhead line span between two grid structures (pylons or substations). */
struct GridSpan : GridSpanPool::PoolItem<&_grid_span_pool> {
	TileIndex tile_a = INVALID_TILE; ///< First end (structure tile).
	TileIndex tile_b = INVALID_TILE; ///< Second end (structure tile).
	Owner owner = INVALID_OWNER; ///< Owner of the span.
	GridSpanFlags flags{}; ///< State flags.
	uint16_t reclose_hours = 0; ///< Hours until an automatic reclose after a trip.
	int16_t phase_shift = 0; ///< Phase shift in milliradians (only with #GridSpanFlag::PhaseShifter).
	Fix temperature = 0; ///< Conductor heating, 0 = ambient, #FIX_ONE = trip limit.
	Fix flow = 0; ///< Last computed active power flow from a to b in MW.

	GridSpan(GridSpanID index) : GridSpanPool::PoolItem<&_grid_span_pool>(index) {}
	GridSpan(GridSpanID index, TileIndex a, TileIndex b, Owner owner) :
		GridSpanPool::PoolItem<&_grid_span_pool>(index), tile_a(a), tile_b(b), owner(owner) {}

	uint GetLength() const;
	bool IsInService() const { return !this->flags.Test(GridSpanFlag::Tripped); }

	/**
	 * Get the other end of this span.
	 * @param tile One end.
	 * @return The other end.
	 */
	TileIndex GetOtherEnd(TileIndex tile) const { return tile == this->tile_a ? this->tile_b : this->tile_a; }
	/**
	 * Whether this span ends at the given tile.
	 * @param tile Tile to test.
	 * @return True when tile is one of the ends.
	 */
	bool Touches(TileIndex tile) const { return tile == this->tile_a || tile == this->tile_b; }
};

#endif /* GRID_BASE_H */
