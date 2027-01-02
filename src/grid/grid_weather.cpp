/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_weather.cpp Weather: wind and clouds for renewable generation, and storms that fault lines.
 * All randomness comes from the game random generator, so every client sees the same weather.
 */

#include "../stdafx.h"
#include "../core/random_func.hpp"
#include "../map_func.h"
#include "../town.h"
#include "../news_func.h"
#include "../strings_func.h"
#include "../company_func.h"
#include "../timer/timer_game_economy.h"
#include "grid.h"
#include "grid_sim.h"
#include "grid_events.h"
#include "grid_line_types.h"
#include "grid_news.h"

#include "../table/strings.h"

#include "../safeguards.h"

/**
 * Draw from the grid's own random generator. It is part of the saved game state, but separate
 * from the game's generator so that grids do not change the rest of the game's random events.
 * @param limit Exclusive upper bound.
 * @return Value in [0, limit).
 */
uint32_t GridRandom(uint32_t limit)
{
	Randomizer r;
	r.state[0] = _grid_state.random_state[0];
	r.state[1] = _grid_state.random_state[1];
	uint32_t v = r.Next(limit);
	_grid_state.random_state[0] = r.state[0];
	_grid_state.random_state[1] = r.state[1];
	return v;
}

/**
 * Random chance from the grid's generator.
 * @param a Numerator.
 * @param b Denominator.
 * @return True with probability a/b.
 */
bool GridChance(uint32_t a, uint32_t b)
{
	return GridRandom(b) < a;
}

/**
 * Wind power availability for the current wind speed (simplified power curve with storm cut-out).
 * @return Factor of wind turbine capacity.
 */
Fix GridWindFactor()
{
	uint w = _grid_state.wind;
	if (w >= 950) return 0; // storm protection: turbines are stopped
	if (w < 120) return 0; // below cut-in speed
	if (w >= 700) return FIX_ONE;
	/* Cubic-ish rise between cut-in and rated speed. */
	Fix x = FixFromRatio(w - 120, 700 - 120);
	return FixMul(FixMul(x, x), x);
}

/**
 * Current sunshine: clouds and season.
 * @return Factor of the clear sky solar output.
 */
Fix GridSunFactor()
{
	/* Season: month 0 = January; summer is 1.0, winter 0.5 (northern hemisphere). */
	static const uint16_t season[12] = { 500, 580, 700, 820, 940, 1000, 1000, 950, 840, 700, 560, 500 };
	uint month = TimerGameEconomy::month % 12;
	return FixFromRatio(static_cast<int64_t>(season[month]) * (1000 - _grid_state.cloud * 7 / 10), 1000 * 1000);
}

/**
 * Advance a value by a bounded random walk.
 * @param v Value in permille.
 * @param step Maximum change.
 * @param target Mean the walk is pulled towards.
 * @return New value.
 */
static uint16_t RandomWalk(uint16_t v, int step, int target)
{
	int r = static_cast<int>(GridRandom(2 * step + 1)) - step;
	int pull = (target - static_cast<int>(v)) / 16;
	return static_cast<uint16_t>(Clamp(static_cast<int>(v) + r + pull, 0, 1000));
}

/**
 * Hourly weather update; storms may fault line spans.
 * @return Number of spans faulted by a storm this hour.
 */
uint GridWeatherHour()
{
	GridGlobalState &g = _grid_state;
	uint faults = 0;

	if (g.storm_hours > 0) {
		g.storm_hours--;
		g.wind = static_cast<uint16_t>(900 + GridRandom(100));
		g.cloud = static_cast<uint16_t>(850 + GridRandom(150));
		/* Each span inside the storm has a small chance of a fault per hour. */
		for (GridSpan *s : GridSpan::Iterate()) {
			if (!s->IsInService()) continue;
			if (DistanceMax(s->tile_a, g.storm_tile) > g.storm_radius && DistanceMax(s->tile_b, g.storm_tile) > g.storm_radius) continue;
			/* Underground cables are not exposed; other types fault more or less often than a standard line (1 in 40). */
			uint16_t exposure = GetGridLineTypeSpec(s->line_type).storm;
			if (exposure == 0) continue;
			/* Vegetation management bought for the storm season halves the faults (the draw stays the same). */
			if (GridEventsStormHardened(s->owner)) exposure = std::max<uint16_t>(1, exposure / 2);
			if (!GridChance(exposure, 40000)) continue;
			s->flags.Set(GridSpanFlag::Tripped);
			s->reclose_hours = 8;
			s->flow = 0;
			faults++;
		}
		if (g.storm_hours == 0) g.storm_tile = INVALID_TILE;
	} else {
		g.wind = RandomWalk(g.wind, 60, 420);
		g.cloud = RandomWalk(g.cloud, 80, 350);
		/* On average one storm every two months; none while a tutorial runs. */
		if (GridChance(1, 24 * 60) && !GridTutorialRunning()) {
			g.storm_hours = static_cast<uint16_t>(6 + GridRandom(10));
			/* Separate statements: the evaluation order of function arguments is unspecified (GCC draws
			 * Y first, Clang X first), which would desync multiplayer games between platforms. */
			const uint storm_x = GridRandom(Map::SizeX());
			const uint storm_y = GridRandom(Map::SizeY());
			g.storm_tile = TileXY(storm_x, storm_y);
			g.storm_radius = static_cast<uint8_t>(12 + GridRandom(20));
			GridNewsOnStorm(g.storm_tile, g.storm_radius);
		}
	}
	if (faults > 0) _grid_stats.storm_faults += faults;
	return faults;
}

/**
 * Force a storm (used by scenarios and tests).
 * @param tile Centre.
 * @param radius Radius in tiles.
 * @param hours Duration.
 */
void GridStartStorm(TileIndex tile, uint8_t radius, uint16_t hours)
{
	_grid_state.storm_tile = tile;
	_grid_state.storm_radius = radius;
	_grid_state.storm_hours = hours;
}
