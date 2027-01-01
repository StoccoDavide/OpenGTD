/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_type.h Basic types of the power grid. */

#ifndef GRID_TYPE_H
#define GRID_TYPE_H

#include "../core/pool_type.hpp"
#include "../core/enum_type.hpp"

/** Unique identifier of a power line span. */
using GridSpanID = PoolID<uint32_t, struct GridSpanIDTag, 0x100000, 0xFFFFFFFF>;
/** Unique identifier of a power plant (generator or storage). */
using GridPlantID = PoolID<uint16_t, struct GridPlantIDTag, 64000, 0xFFFF>;

struct GridSpan;
struct GridPlant;

/** State flags of a span. */
enum class GridSpanFlag : uint8_t {
	Tripped, ///< Out of service after a protection trip.
	PhaseShifter, ///< A phase-shifting transformer is installed on this span.
};
/** Bitset of #GridSpanFlag. */
using GridSpanFlags = EnumBitSet<GridSpanFlag, uint8_t>;

/** Kinds of power plants. */
enum class GridPlantKind : uint8_t {
	Thermal, ///< Fuel burning power station (industry).
	Wind, ///< Wind turbine (object).
	Solar, ///< Solar farm (object).
	Battery, ///< Battery storage (object).
	End, ///< End marker.
};

/** Types of power lines; see grid_line_types.h for their properties. */
enum class GridLineType : uint8_t {
	Light, ///< Light line on wooden poles: cheap, low capacity, little visual impact.
	Standard, ///< Standard overhead line (the only type before savegame version GridLineTypes).
	Heavy, ///< Heavy double circuit line on tall pylons: high capacity, low reactance, expensive.
	Cable, ///< Underground cable: expensive, invisible, immune to storms, short runs only.
	End, ///< End marker.
};

/**
 * Technology of a power plant. The coarse #GridPlantKind is derived from it (see grid_plant_types.cpp);
 * the values are saved, so only append.
 */
enum class GridPlantType : uint8_t {
	IndustryThermal, ///< Power station industry of the map, taken over by a substation (legacy, coal and oil).
	Wind, ///< Wind turbine.
	Solar, ///< Solar farm.
	Battery, ///< Battery storage.
	Coal, ///< Player-built coal fired steam plant.
	Oil, ///< Player-built oil fired steam plant.
	GasOCGT, ///< Player-built open cycle gas turbine (peaker).
	GasCCGT, ///< Player-built combined cycle gas turbine.
	Hydro, ///< Player-built hydro plant with a reservoir (limited energy per day).
	Nuclear, ///< Player-built nuclear plant (baseload).
	PumpedHydro, ///< Player-built pumped hydro storage.
	End, ///< End marker.
};

static constexpr uint GRID_MAX_SPAN_LENGTH = 10; ///< Maximum length of one span in tiles (of any line type).
static constexpr uint GRID_MAX_PYLON_SPANS = 4; ///< Maximum number of spans on a pylon.
static constexpr uint GRID_MAX_SUBSTATION_SPANS = 8; ///< Maximum number of spans on a substation.
static constexpr uint GRID_PLANT_CONNECT_RADIUS = 6; ///< Plants connect to a substation within this many tiles.
static constexpr uint GRID_TOWN_CONNECT_RADIUS = 12; ///< Towns are served by a substation within this many tiles of the centre.
static constexpr uint GRID_HOURS_PER_DAY = 24; ///< Grid steps per economy day.
static constexpr uint GRID_TILE_LENGTH_M = 500; ///< Length of one tile for line costs and display, in metres (see DECISIONS.md and docs/opengtd/ECONOMICS.md).

#endif /* GRID_TYPE_H */
