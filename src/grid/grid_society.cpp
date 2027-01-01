/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_society.cpp Society: towns react to the power supply.
 *
 * Reliable and cheap power speeds up town growth and improves the supplier's
 * rating; blackouts do the opposite. Pylons, substations and wind turbines near
 * a town, pollution of thermal plants, blackouts and high tariffs raise public
 * opposition, which makes building near the town expensive and finally refused.
 */

#include "../stdafx.h"
#include "../town.h"
#include "../industry.h"
#include "../object_base.h"
#include "../tile_map.h"
#include "../company_base.h"
#include "../company_func.h"
#include "../core/backup_type.hpp"
#include "../core/random_func.hpp"
#include "../strings_func.h"
#include "../window_func.h"
#include "../command_func.h"
#include "../newgrf_house.h"
#include "grid.h"
#include "grid_sim.h"
#include "grid_line_types.h"
#include "grid_plant_types.h"
#include "grid_demand.h"

#include "../table/strings.h"

#include "../safeguards.h"

static constexpr uint16_t GRID_OPPOSITION_REFUSE = 600; ///< Opposition (permille) above which the town refuses grid construction.
static constexpr uint GRID_OPPOSITION_PRICE_PER_PERCENT = 4; ///< Price opposition (permille) per percent of average tariff above the standard price.
static constexpr uint GRID_OPPOSITION_PRICE_MAX = 800; ///< Highest price opposition (permille): very high prices alone make a town refuse construction.
static constexpr uint GRID_OPPOSITION_PRICE_MEMORY = 4; ///< Price opposition moves a quarter of the way to its target each month.
static constexpr uint16_t GRID_TOWN_POOR_SUPPLY = 500; ///< Reliability (permille) below which a month counts as very poor supply for the town.
static constexpr uint8_t GRID_TOWN_DECLINE_MONTHS = 6; ///< Months of very poor supply in a row after which a town starts to lose houses.
static constexpr uint GRID_TOWN_DECLINE_HOUSES = 50; ///< A declining town loses one house per this many houses each month (at least one).

/**
 * Demand of customers at a tariff, relative to the demand at the standard price (price elasticity).
 * Near the standard price demand responds weakly (short-run elasticity about -0.3); far above it
 * customers switch to other fuels and their own generation and demand falls steeply, so the revenue
 * peaks at about twice the standard price.
 * @param tariff Tariff in percent of the standard price.
 * @return Demand in permille.
 */
uint GridTariffDemandPermille(uint tariff)
{
	struct Node { uint16_t tariff; uint16_t demand; };
	static const Node nodes[] = {
		{ 50, 1150 }, { 75, 1060 }, { 100, 1000 }, { 125, 930 }, { 150, 850 }, { 200, 680 }, { 250, 520 }, { 300, 400 },
	};
	if (tariff <= nodes[0].tariff) return nodes[0].demand;
	for (size_t i = 1; i < std::size(nodes); i++) {
		if (tariff > nodes[i].tariff) continue;
		const Node &a = nodes[i - 1];
		const Node &b = nodes[i];
		return a.demand - (a.demand - b.demand) * (tariff - a.tariff) / (b.tariff - a.tariff);
	}
	return nodes[std::size(nodes) - 1].demand;
}

/**
 * Demand of the customers of a supplier relative to the demand at the standard price.
 * @param supplier Supplying company, or an invalid company for customers without supply.
 * @return Demand in permille (1000 without a supplier).
 */
uint GridCustomerDemandPermille(CompanyID supplier)
{
	if (!Company::IsValidID(supplier)) return 1000;
	return GridTariffDemandPermille(GridFindCompanyState(supplier).tariff);
}

/**
 * Radius around a town centre in which grid structures upset the inhabitants.
 * @param t Town.
 * @return Radius in tiles.
 */
uint GridTownConcernRadius(const Town *t)
{
	return IntSqrt(t->cache.squared_town_zone_radius[0]) + 4;
}

/**
 * Recompute the public opposition of a town and its causes.
 * @param t Town.
 * @param ts Grid state of the town.
 */
static void GridUpdateOpposition(const Town *t, GridTownState &ts)
{
	uint radius = GridTownConcernRadius(t);
	uint pylons = 0;
	for (const Object *o : Object::Iterate()) {
		if (!IsGridObjectType(o->type) || DistanceMax(o->location.tile, t->xy) > radius) continue;
		switch (o->type) {
			case OBJECT_PYLON: pylons += 40 * GridPylonVisualWeight(o->location.tile) / 1000; break;
			case OBJECT_SUBSTATION: pylons += 20; break;
			default: pylons += GridPlantStructureOpposition(o->type); break; // power plants, from the plant table
		}
	}
	ts.opp_pylons = static_cast<uint16_t>(std::min(600u, pylons));

	/* Pollution: thermal output weighted by closeness. */
	int64_t pollution = 0;
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (!GridPlantPollutes(p) || p->output <= 0) continue;
		uint d = DistanceMax(p->tile, t->xy);
		if (d > 20) continue;
		pollution += FixToInt(p->output) * 20 / std::max(2u, d);
	}
	ts.opp_pollution = static_cast<uint16_t>(std::min<int64_t>(500, pollution));

	ts.opp_blackouts = static_cast<uint16_t>(std::min(400, ts.last_blackout_hours * 5));

	/* Customers judge the price by last month's average tariff and remember it: the opposition moves a
	 * part of the way towards the level of that price every month. */
	uint tariff = Company::IsValidID(ts.supplier) ? GridFindCompanyState(ts.supplier).avg_tariff : 100;
	int target = tariff > 100 ? static_cast<int>(std::min(GRID_OPPOSITION_PRICE_MAX, (tariff - 100) * GRID_OPPOSITION_PRICE_PER_PERCENT)) : 0;
	int diff = target - ts.opp_price;
	int step = diff / static_cast<int>(GRID_OPPOSITION_PRICE_MEMORY);
	if (step == 0) step = (diff > 0) - (diff < 0);
	ts.opp_price = static_cast<uint16_t>(ts.opp_price + step);

	ts.opposition = static_cast<uint16_t>(std::min(1000, ts.opp_pylons + ts.opp_pollution + ts.opp_blackouts + ts.opp_price));
}

/**
 * A town with a very poor supply for a long time loses houses: people and businesses move away.
 * The houses farthest from the centre go first (a deterministic scan, no random numbers).
 * @param t Town.
 */
static void GridTownDecline(Town *t)
{
	uint remove = std::max(1u, t->cache.num_houses / GRID_TOWN_DECLINE_HOUSES);
	uint radius = IntSqrt(t->cache.squared_town_zone_radius[0]) + 2;
	Backup<CompanyID> cur_company(_current_company, OWNER_TOWN);
	/* Rings from the outside in; each ring in tile index order. */
	for (uint r = radius; r > 0 && remove > 0; r--) {
		for (int dy = -static_cast<int>(r); dy <= static_cast<int>(r) && remove > 0; dy++) {
			for (int dx = -static_cast<int>(r); dx <= static_cast<int>(r) && remove > 0; dx++) {
				if (std::max(std::abs(dx), std::abs(dy)) != static_cast<int>(r)) continue;
				TileIndex tile = TileAddWrap(t->xy, dx, dy);
				if (tile == INVALID_TILE || !IsTileType(tile, TileType::House) || GetTownIndex(tile) != t->index) continue;
				if (!IsHouseCompleted(tile) || !CanDeleteHouse(tile)) continue;
				ClearTownHouse(t, tile);
				remove--;
			}
		}
	}
	cur_company.Restore();
}

/**
 * Monthly reaction of towns and industries to the power supply.
 * Called after the monthly reliability has been computed.
 */
void GridOnMonthSociety()
{
	for (Town *t : Town::Iterate()) {
		GridTownState &ts = _grid_towns[t->index];
		GridUpdateOpposition(t, ts);

		/* Long very poor supply: the town stops growing (service level 0) and then declines. A town
		 * that got no energy at all is not yet connected to generation and does not count. */
		if (Company::IsValidID(ts.supplier) && ts.last_reliability > 0 && ts.last_reliability < GRID_TOWN_POOR_SUPPLY) {
			if (ts.poor_months < UINT8_MAX) ts.poor_months++;
			if (ts.poor_months > GRID_TOWN_DECLINE_MONTHS) GridTownDecline(t);
		} else {
			ts.poor_months = 0;
		}

		if (!Company::IsValidID(ts.supplier)) continue;
		Backup<CompanyID> cur_company(_current_company, ts.supplier);
		if (ts.last_reliability >= 980 && ts.last_blackout_hours == 0) {
			ChangeTownRating(t, 15, RATING_GROWTH_MAXIMUM, {});
		} else if (ts.last_reliability < 900) {
			ChangeTownRating(t, -std::min(200, 20 + ts.last_blackout_hours * 3), RATING_MINIMUM, {});
		}
		cur_company.Restore();
		SetWindowDirty(WindowClass::TownView, t->index);
	}
}

/**
 * Growth factor of a town caused by its power supply.
 * @param t Town.
 * @return Factor in permille applied to the growth interval (lower = faster growth).
 */
uint GridTownGrowthFactor(const Town *t)
{
	auto it = _grid_towns.find(t->index);
	if (it == _grid_towns.end() || !Company::IsValidID(it->second.supplier)) return 1000;
	const GridTownState &ts = it->second;
	uint tariff = GridFindCompanyState(ts.supplier).avg_tariff;
	uint factor;
	if (ts.last_reliability >= 980) {
		factor = 1000;
	} else if (ts.last_reliability >= 900) {
		factor = 1200;
	} else {
		factor = 1400;
	}
	/* Expensive power slows growth, cheap power speeds it up: the growth interval grows with the
	 * average tariff, and once more with the demand lost to the price (see GridTariffDemandPermille). */
	factor = factor * Clamp<uint>(tariff, 70, 300) / 100;
	factor = factor * 1000 / GridTariffDemandPermille(tariff);
	return Clamp<uint>(factor, 400, 6000);
}

/**
 * Service level of a town by the power grid, used by town growth in place of served stations.
 * In OpenGTD the player does not transport passengers or goods; a town develops on its own
 * when it receives reliable and affordable electricity.
 * @param t Town.
 * @return 0 (not supplied or frequent blackouts) to 5 (reliable and cheap power).
 */
int GridTownServiceLevel(const Town *t)
{
	auto it = _grid_towns.find(t->index);
	if (it == _grid_towns.end() || !Company::IsValidID(it->second.supplier)) return 0;
	const GridTownState &ts = it->second;
	int level;
	if (ts.last_reliability >= 980) {
		level = 5;
	} else if (ts.last_reliability >= 900) {
		level = 3;
	} else if (ts.last_reliability >= 700) {
		level = 1;
	} else {
		return 0;
	}
	/* Expensive electricity holds the town back. */
	uint tariff = GridFindCompanyState(ts.supplier).avg_tariff;
	if (tariff > 200) level -= 2;
	else if (tariff > 130) level -= 1;
	return std::max(level, 0);
}

/**
 * Adjust the normal growth interval of a town for its power supply.
 * @param t Town.
 * @param rate Growth interval in ticks.
 * @return Adjusted interval.
 */
uint16_t GridAdjustTownGrowthRate(const Town *t, uint16_t rate)
{
	return static_cast<uint16_t>(std::min<uint>(UINT16_MAX - 1, static_cast<uint>(rate) * GridTownGrowthFactor(t) / 1000));
}

/**
 * Check public opposition before building grid structures near towns.
 * @param tile Tile of the construction.
 * @param[out] extra Extra cost factor in permille caused by opposition.
 * @return Success or an error.
 */
CommandCost GridCheckOpposition(TileIndex tile, uint &extra)
{
	extra = 0;
	for (const Town *t : Town::Iterate()) {
		if (DistanceMax(tile, t->xy) > GridTownConcernRadius(t)) continue;
		auto it = _grid_towns.find(t->index);
		if (it == _grid_towns.end()) continue;
		if (it->second.opposition >= GRID_OPPOSITION_REFUSE) {
			return CommandCostWithParam(STR_ERROR_GRID_OPPOSITION_REFUSES, t->index);
		}
		extra = std::max<uint>(extra, it->second.opposition);
	}
	return CommandCost();
}

/**
 * Text lines for the town window explaining the power supply and public opinion.
 * @param t Town.
 * @param lines Output lines.
 */
void GridBuildTownLines(const Town *t, std::vector<std::string> &lines)
{
	auto it = _grid_towns.find(t->index);
	GridTownState ts = it == _grid_towns.end() ? GridTownState{} : it->second;
	if (Company::IsValidID(ts.supplier)) {
		lines.push_back(GetString(STR_TOWN_VIEW_GRID_SUPPLY, ts.supplier, FixToInt(ts.served), FixToInt(ts.demand)));
		lines.push_back(GetString(STR_TOWN_VIEW_GRID_RELIABILITY, ts.last_reliability / 10, ts.last_reliability % 10, ts.last_blackout_hours));
		uint factor = GridTownGrowthFactor(t);
		if (factor < 1000) {
			lines.push_back(GetString(STR_TOWN_VIEW_GRID_GROWTH_FASTER, 1000 * 100 / factor - 100));
		} else if (factor > 1000) {
			lines.push_back(GetString(STR_TOWN_VIEW_GRID_GROWTH_SLOWER, 100 - 100 * 1000 / factor));
		} else {
			lines.push_back(GetString(STR_TOWN_VIEW_GRID_GROWTH_NORMAL));
		}
	} else {
		lines.push_back(GetString(STR_TOWN_VIEW_GRID_NO_SUPPLY, FixToInt(FixMul(GridTownPeakDemand(t), GridDemandDailyPeakNow()))));
	}
	lines.push_back(GetString(STR_TOWN_VIEW_GRID_OPPOSITION, ts.opposition / 10, ts.opposition >= GRID_OPPOSITION_REFUSE ? STR_TOWN_VIEW_GRID_OPPOSITION_REFUSING : STR_EMPTY));
	if (ts.opposition > 0) {
		lines.push_back(GetString(STR_TOWN_VIEW_GRID_OPPOSITION_CAUSES, ts.opp_pylons / 10, ts.opp_pollution / 10, ts.opp_blackouts / 10, ts.opp_price / 10));
	}
}
