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
 * Every cause is remembered and fades slowly when its reason goes away; reliable,
 * fairly priced supply earns goodwill, and a community fund buys relief for a
 * while (DECISIONS 85).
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
#include "grid_cmd.h"
#include "grid_prices.h"
#include "grid_carbon.h"

#include "../table/strings.h"

#include "../safeguards.h"

static constexpr uint16_t GRID_OPPOSITION_REFUSE = 600; ///< Opposition (permille) above which the town refuses grid construction.
static constexpr uint GRID_OPPOSITION_PYLONS_MAX = 450; ///< Highest opposition caused by structures (permille), below the refusal line: structures alone never make a town refuse.
static constexpr uint GRID_OPPOSITION_POLLUTION_MAX = 500; ///< Highest opposition caused by pollution (permille).
static constexpr uint GRID_OPPOSITION_BLACKOUTS_MAX = 400; ///< Highest opposition caused by blackouts (permille).
static constexpr uint GRID_OPPOSITION_RISE = 3; ///< A cause of opposition moves a third of the way up towards its level each month.
static constexpr uint GRID_OPPOSITION_FADE = 8; ///< A cause of opposition fades an eighth of the way down towards its level each month.
static constexpr uint GRID_GOODWILL_STEP = 10; ///< Goodwill (permille) earned by a month of reliable and fairly priced supply.
static constexpr uint GRID_GOODWILL_MAX = 200; ///< Highest goodwill (permille).
static constexpr uint GRID_GOODWILL_LOSS = 40; ///< Goodwill (permille) lost in a month of poor supply.
static constexpr uint16_t GRID_GOODWILL_RELIABILITY = 995; ///< Reliability (permille) of a month that earns goodwill (and no blackout hour).
static constexpr uint16_t GRID_GOODWILL_POOR = 950; ///< Reliability (permille) below which a month costs goodwill.
static constexpr uint GRID_GOODWILL_FAIR_TARIFF = 120; ///< Highest average tariff (percent) of a month that earns goodwill.
static constexpr uint GRID_FUND_RELIEF = 300; ///< Opposition relief (permille) of a community fund when it is paid.
static constexpr uint GRID_FUND_FADE = 25; ///< The relief of a community fund fades by this much (permille) each month (a year in all).
static constexpr uint8_t GRID_FUND_COOLDOWN = 18; ///< Months after a community fund before the town accepts another one.
static constexpr uint GRID_FUND_MIN_INHABITANTS = 500; ///< A community fund costs at least as much as for a town of this size.
static constexpr uint GRID_POLLUTION_REFERENCE_CO2 = 950; ///< CO2 (kg per MWh) of the plant whose output counts fully for pollution (a coal plant); cleaner plants count less.
static constexpr uint GRID_OPPOSITION_PRICE_PER_PERCENT = 4; ///< Price opposition (permille) per percent of average tariff above the standard price.
static constexpr uint GRID_OPPOSITION_PRICE_MAX = 800; ///< Highest price opposition (permille): very high prices alone make a town refuse construction.
static constexpr uint GRID_OPPOSITION_PRICE_MEMORY = 4; ///< Price opposition moves a quarter of the way to its target each month.

/**
 * Level of the price opposition at an average tariff.
 * @param tariff Average tariff in percent.
 * @return Opposition (permille) the price opposition moves towards.
 */
uint GridPriceOppositionTarget(uint tariff)
{
	return tariff > 100 ? std::min(GRID_OPPOSITION_PRICE_MAX, (tariff - 100) * GRID_OPPOSITION_PRICE_PER_PERCENT) : 0;
}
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
 * Move a smoothed cause of opposition towards its level: quickly up, slowly down.
 * @param value Current value (permille).
 * @param target Level the cause has now (permille).
 * @param rise Divisor of the step up.
 * @param fade Divisor of the step down.
 * @return New value.
 */
static uint16_t GridOppositionSmooth(uint16_t value, int target, int rise, int fade)
{
	int diff = target - value;
	int step = diff / (diff > 0 ? rise : fade);
	if (step == 0) step = (diff > 0) - (diff < 0);
	return static_cast<uint16_t>(value + step);
}

/**
 * Total public opposition of a town: its causes, less the goodwill and the relief of a community fund.
 * @param ts Grid state of the town.
 * @return Opposition (permille).
 */
static uint16_t GridOppositionTotal(const GridTownState &ts)
{
	int total = ts.opp_pylons + ts.opp_pollution + ts.opp_blackouts + ts.opp_price - ts.goodwill - ts.fund;
	return static_cast<uint16_t>(std::clamp(total, 0, 1000));
}

/**
 * Recompute the public opposition of a town and its causes. Every cause is remembered: it rises by a
 * part of the way to its level each month and fades slowly when the reason goes away (DECISIONS 85).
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
	ts.opp_pylons = GridOppositionSmooth(ts.opp_pylons, std::min(GRID_OPPOSITION_PYLONS_MAX, pylons), GRID_OPPOSITION_RISE, GRID_OPPOSITION_FADE);

	/* Pollution: output weighted by closeness and by the CO2 per MWh of the plant (gas pollutes less than coal). */
	int64_t pollution = 0;
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (!GridPlantPollutes(p) || p->output <= 0) continue;
		uint d = DistanceMax(p->tile, t->xy);
		if (d > 20) continue;
		int64_t co2 = std::min<int64_t>(GRID_POLLUTION_REFERENCE_CO2, FixToInt(GridPlantCO2PerMWh(p) * 1000));
		pollution += FixToInt(p->output) * 20 / std::max(2u, d) * co2 / GRID_POLLUTION_REFERENCE_CO2;
	}
	ts.opp_pollution = GridOppositionSmooth(ts.opp_pollution, static_cast<int>(std::min<int64_t>(GRID_OPPOSITION_POLLUTION_MAX, pollution)), GRID_OPPOSITION_RISE, GRID_OPPOSITION_FADE);

	ts.opp_blackouts = GridOppositionSmooth(ts.opp_blackouts, static_cast<int>(std::min<uint>(GRID_OPPOSITION_BLACKOUTS_MAX, ts.last_blackout_hours * 5u)), GRID_OPPOSITION_RISE, GRID_OPPOSITION_FADE);

	/* Customers judge the price by last month's average tariff and remember it: the opposition moves a
	 * part of the way towards the level of that price every month. */
	uint tariff = Company::IsValidID(ts.supplier) ? GridFindCompanyState(ts.supplier).avg_tariff : 100;
	ts.opp_price = GridOppositionSmooth(ts.opp_price, static_cast<int>(GridPriceOppositionTarget(tariff)), GRID_OPPOSITION_PRICE_MEMORY, GRID_OPPOSITION_PRICE_MEMORY);

	/* Goodwill: a month of reliable supply at a fair price earns some, a poor month loses more. */
	if (Company::IsValidID(ts.supplier) && ts.last_reliability >= GRID_GOODWILL_RELIABILITY && ts.last_blackout_hours == 0 && tariff <= GRID_GOODWILL_FAIR_TARIFF) {
		ts.goodwill = static_cast<uint16_t>(std::min<uint>(GRID_GOODWILL_MAX, ts.goodwill + GRID_GOODWILL_STEP));
	} else if (!Company::IsValidID(ts.supplier) || ts.last_reliability < GRID_GOODWILL_POOR) {
		ts.goodwill = static_cast<uint16_t>(ts.goodwill > GRID_GOODWILL_LOSS ? ts.goodwill - GRID_GOODWILL_LOSS : 0);
	}
	/* The relief of a community fund fades over a year. */
	ts.fund = static_cast<uint16_t>(ts.fund > GRID_FUND_FADE ? ts.fund - GRID_FUND_FADE : 0);
	if (ts.fund_cooldown > 0) ts.fund_cooldown--;

	ts.opposition = GridOppositionTotal(ts);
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
	return GridTownGrowthFactorAt(it->second.last_reliability, GridFindCompanyState(it->second.supplier).avg_tariff);
}

/**
 * Growth factor of a town at a reliability and an average tariff.
 * @param reliability Reliability of the last month (permille).
 * @param tariff Average tariff in percent.
 * @return Factor in permille applied to the growth interval (lower = faster growth).
 */
uint GridTownGrowthFactorAt(uint reliability, uint tariff)
{
	uint factor;
	if (reliability >= 980) {
		factor = 1000;
	} else if (reliability >= 900) {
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
		const GridTownState &ts = it->second;
		if (ts.opposition >= GRID_OPPOSITION_REFUSE) {
			CommandCost error(STR_ERROR_GRID_OPPOSITION_REFUSES);
			if (IsLocalCompany()) {
				/* Name the largest cause, and the ways out (DECISIONS 85). */
				StringID cause = STR_GRID_OPPOSITION_CAUSE_PYLONS;
				uint16_t most = ts.opp_pylons;
				if (ts.opp_pollution > most) { most = ts.opp_pollution; cause = STR_GRID_OPPOSITION_CAUSE_POLLUTION; }
				if (ts.opp_blackouts > most) { most = ts.opp_blackouts; cause = STR_GRID_OPPOSITION_CAUSE_BLACKOUTS; }
				if (ts.opp_price > most) { cause = STR_GRID_OPPOSITION_CAUSE_PRICE; }
				error.SetEncodedMessage(GetEncodedString(STR_ERROR_GRID_OPPOSITION_REFUSES, t->index, ts.opposition / 10, cause));
			}
			return error;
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
	if (ts.opposition > 0 || ts.goodwill > 0 || ts.fund > 0) {
		lines.push_back(GetString(STR_TOWN_VIEW_GRID_OPPOSITION_CAUSES, ts.opp_pylons / 10, ts.opp_pollution / 10, ts.opp_blackouts / 10, ts.opp_price / 10));
		lines.push_back(GetString(STR_TOWN_VIEW_GRID_OPPOSITION_RELIEF, ts.goodwill / 10, ts.fund / 10));
	}
	if (ts.fund_cooldown > 0) {
		lines.push_back(GetString(STR_TOWN_VIEW_GRID_FUND_WAIT, ts.fund_cooldown));
	} else {
		lines.push_back(GetString(STR_TOWN_VIEW_GRID_FUND_COST, GridCommunityFundCost(t), GRID_FUND_RELIEF / 10));
	}
}

/**
 * Price of a community fund for a town: a sum per inhabitant (at least for a small town).
 * @param t Town.
 * @return Money, with inflation.
 */
Money GridCommunityFundCost(const Town *t)
{
	return GridCapitalPrice(GridPriceItem::CommunityFund, std::max<uint>(GRID_FUND_MIN_INHABITANTS, t->cache.population));
}

/**
 * Pay into a community fund of a town: parks, a local energy scheme, a community hall. The town's
 * opposition to power infrastructure falls by #GRID_FUND_RELIEF at once; the relief fades over a year,
 * and the town accepts another fund only #GRID_FUND_COOLDOWN months later (DECISIONS 85).
 * @param flags Operation to perform.
 * @param town Town.
 * @return The cost of this operation or an error.
 */
CommandCost CmdGridCommunityFund(DoCommandFlags flags, TownID town)
{
	if (!Company::IsValidID(_current_company)) return CMD_ERROR;
	Town *t = Town::GetIfValid(town);
	if (t == nullptr) return CMD_ERROR;
	CommandCost licence = GridCheckLicence(_current_company);
	if (licence.Failed()) return licence;
	auto it = _grid_towns.find(town);
	if (it != _grid_towns.end() && it->second.fund_cooldown > 0) return CommandCostWithParam(STR_ERROR_GRID_FUND_TOO_SOON, it->second.fund_cooldown);
	CommandCost cost(ExpensesType::Other, GridCommunityFundCost(t));
	if (flags.Test(DoCommandFlag::Execute)) {
		GridTownState &ts = _grid_towns[town];
		ts.fund = GRID_FUND_RELIEF;
		ts.fund_cooldown = GRID_FUND_COOLDOWN;
		ts.opposition = GridOppositionTotal(ts);
		SetWindowDirty(WindowClass::TownView, town);
		InvalidateWindowClassesData(WindowClass::GridOverview);
	}
	return cost;
}
