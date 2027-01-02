/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_demand.cpp Electricity demand by era and the demand of industries.
 *
 * The demand of a town per inhabitant is the sum of components (lighting, appliances,
 * electric heating, air conditioning, electric vehicles, heat pumps). Each component has
 * a weight that follows the calendar year, a seasonal factor per month and a daily
 * profile. All tables are integers (permille) interpolated linearly by month, so the
 * result is identical on every client. The tables are documented in docs/opengtd/DEMAND.md.
 *
 * Industries consume power by type and production level. A reliably supplied industry
 * raises its production step by step, a badly supplied or unconnected one declines.
 */

#include "../stdafx.h"
#include "../industry.h"
#include "../company_base.h"
#include "../settings_type.h"
#include "../strings_func.h"
#include "../window_func.h"
#include "../timer/timer_game_calendar.h"
#include "grid.h"
#include "grid_sim.h"
#include "grid_demand.h"

#include "../table/strings.h"

#include "../safeguards.h"

/** One node of an era table: values valid from the first month of the year. */
struct GridEraNode {
	int32_t year; ///< Calendar year of the node.
	std::array<uint16_t, to_underlying(GridDemandComponent::End)> weight; ///< Weight of each component, permille of the 1950 peak.
	uint16_t industry; ///< Electricity use of industry per unit of production, permille of 1950.
};

/**
 * Weights of the demand components by year. 1950 to 1955 is flat and equals the
 * calibrated curve of the original game (lighting only); later decades add appliances,
 * electric heating, air conditioning, electric vehicles and heat pumps.
 */
static const GridEraNode _grid_era_nodes[] = {
	/* year   light  appl  heat  cool   EV   HP     industry */
	{ 1950, { 1000,    0,    0,    0,    0,    0 }, 1000 },
	{ 1955, { 1000,    0,    0,    0,    0,    0 }, 1000 },
	{ 1960, { 1050,  200,   50,    0,    0,    0 }, 1100 },
	{ 1970, { 1100,  450,  250,   50,    0,    0 }, 1250 },
	{ 1980, { 1100,  650,  350,  120,    0,    0 }, 1350 },
	{ 1990, { 1050,  800,  350,  200,    0,    0 }, 1400 },
	{ 2000, { 1000,  900,  350,  300,    0,   20 }, 1450 },
	{ 2010, {  900,  950,  300,  350,   10,   50 }, 1500 },
	{ 2015, {  850,  975,  275,  375,   40,  100 }, 1520 },
	{ 2020, {  800, 1000,  250,  400,  100,  150 }, 1550 },
	{ 2030, {  750, 1000,  200,  450,  350,  300 }, 1600 },
	{ 2040, {  700, 1000,  150,  500,  600,  450 }, 1650 },
	{ 2050, {  700, 1000,  100,  550,  800,  550 }, 1700 },
};

/** Daily profile of each component, permille of its own peak, hours 0 to 23. */
static const uint16_t _grid_component_profile[to_underlying(GridDemandComponent::End)][GRID_HOURS_PER_DAY] = {
	/* Lighting and basic uses: the original 1950 curve with morning and evening peaks. */
	{  600,  560,  540,  530,  540,  600,  720,  850,  900,  880,  860,  850,  850,  840,  830,  840,  880,  950, 1000,  980,  920,  820,  720,  650 },
	/* Appliances: refrigerators run all day, washing and cooking add a broad day and evening load. */
	{  450,  420,  400,  400,  420,  500,  650,  800,  850,  850,  850,  850,  850,  850,  850,  850,  880,  950, 1000,  980,  900,  750,  600,  500 },
	/* Electric heating: night storage heaters charge at night, direct heaters peak morning and evening. */
	{  700,  700,  700,  700,  750,  850, 1000, 1000,  900,  800,  750,  700,  700,  700,  700,  750,  850,  950, 1000,  950,  900,  850,  800,  750 },
	/* Air conditioning: afternoon peak. */
	{  300,  250,  220,  200,  200,  220,  250,  300,  400,  500,  650,  800,  900,  980, 1000, 1000,  950,  850,  750,  650,  550,  450,  400,  350 },
	/* Electric vehicles: charging after coming home and overnight. */
	{  850,  750,  600,  450,  300,  200,  120,   80,   60,   60,   60,   60,   60,   60,   80,  100,  100,  150,  300,  550,  800, 1000, 1000,  950 },
	/* Heat pumps: winter base load with a morning peak. */
	{  800,  780,  760,  760,  800,  900, 1000,  950,  850,  750,  700,  650,  650,  650,  650,  700,  800,  900,  950,  950,  900,  880,  850,  820 },
};

/** Seasonal factor of the heating and cooling components in a temperate climate, permille, January to December. */
static const uint16_t _grid_season_heating[12] = { 1600, 1500, 1200,  700,  200,    0,    0,    0,  150,  600, 1100, 1500 };
static const uint16_t _grid_season_cooling[12] = {    0,    0,    0,  100,  400,  900, 1300, 1200,  600,  100,    0,    0 };
static const uint16_t _grid_season_heat_pumps[12] = { 1500, 1400, 1150,  800,  450,  300,  300,  300,  450,  800, 1150, 1450 };

/** Climate multipliers (permille) of heating and cooling: temperate, sub-arctic, sub-tropical, toyland. */
static const uint16_t _grid_climate_heating[GRID_DEMAND_CLIMATES] = { 1000, 1500, 100, 1000 };
static const uint16_t _grid_climate_cooling[GRID_DEMAND_CLIMATES] = { 1000, 300, 2500, 1000 };

/**
 * Electricity demand of the original industry types at the default production level in 1950, in tenths of a MW.
 * Indexed by the original industry type; power stations are generators and have no demand.
 */
static const uint8_t _grid_industry_type_demand[NEW_INDUSTRYOFFSET] = {
	40, //  0 coal mine
	0,  //  1 power station
	40, //  2 sawmill
	10, //  3 forest
	80, //  4 oil refinery
	20, //  5 oil rig
	60, //  6 factory
	30, //  7 printing works
	120, // 8 steel mill
	10, //  9 farm
	50, // 10 copper ore mine
	10, // 11 oil wells
	10, // 12 bank
	40, // 13 food processing plant
	60, // 14 paper mill
	40, // 15 gold mine
	10, // 16 bank (sub-tropical)
	50, // 17 diamond mine
	40, // 18 iron ore mine
	10, // 19 fruit plantation
	10, // 20 rubber plantation
	30, // 21 water supply
	10, // 22 water tower
	60, // 23 factory (sub-tropical)
	10, // 24 farm (sub-tropical)
	30, // 25 lumber mill
	10, // 26 cotton candy forest
	40, // 27 candy factory
	10, // 28 battery farm
	20, // 29 cola wells
	10, // 30 toy shop
	40, // 31 toy factory
	20, // 32 plastic fountains
	40, // 33 fizzy drink factory
	20, // 34 bubble generator
	30, // 35 toffee quarry
	40, // 36 sugar mine
};

/**
 * Interpolate a value of the era table.
 * @param year Calendar year.
 * @param month Month of the year (0 to 11).
 * @param get Accessor of the value in a node.
 * @return Interpolated value (integer, rounded towards the earlier node).
 */
template <typename Tget>
static uint GridEraInterpolate(int32_t year, uint month, Tget get)
{
	const int64_t t = static_cast<int64_t>(year) * 12 + std::min(month, 11u);
	const size_t n = std::size(_grid_era_nodes);
	if (t <= static_cast<int64_t>(_grid_era_nodes[0].year) * 12) return get(_grid_era_nodes[0]);
	for (size_t i = 1; i < n; i++) {
		const int64_t tb = static_cast<int64_t>(_grid_era_nodes[i].year) * 12;
		if (t >= tb) continue;
		const int64_t ta = static_cast<int64_t>(_grid_era_nodes[i - 1].year) * 12;
		const int64_t a = get(_grid_era_nodes[i - 1]);
		const int64_t b = get(_grid_era_nodes[i]);
		return static_cast<uint>(a + (b - a) * (t - ta) / (tb - ta));
	}
	return get(_grid_era_nodes[n - 1]);
}

/**
 * Weight of a demand component in a month.
 * @param comp Component.
 * @param year Calendar year.
 * @param month Month (0 to 11).
 * @return Weight in permille of the 1950 peak demand per inhabitant.
 */
uint GridDemandComponentWeight(GridDemandComponent comp, int32_t year, uint month)
{
	return GridEraInterpolate(year, month, [comp](const GridEraNode &node) -> uint { return node.weight[to_underlying(comp)]; });
}

/**
 * Seasonal factor of a demand component.
 * @param comp Component.
 * @param month Month (0 to 11).
 * @param climate Landscape (0 temperate, 1 sub-arctic, 2 sub-tropical, 3 toyland).
 * @return Factor in permille.
 */
uint GridDemandSeasonFactor(GridDemandComponent comp, uint month, uint climate)
{
	month = std::min(month, 11u);
	climate = std::min(climate, GRID_DEMAND_CLIMATES - 1);
	switch (comp) {
		case GridDemandComponent::Heating: return _grid_season_heating[month] * _grid_climate_heating[climate] / 1000;
		case GridDemandComponent::HeatPumps: return _grid_season_heat_pumps[month] * _grid_climate_heating[climate] / 1000;
		case GridDemandComponent::Cooling: return _grid_season_cooling[month] * _grid_climate_cooling[climate] / 1000;
		default: return 1000;
	}
}

/**
 * Daily profile of a demand component.
 * @param comp Component.
 * @param hour Hour of the day.
 * @return Share of the component's peak in permille.
 */
uint GridDemandComponentProfile(GridDemandComponent comp, uint hour)
{
	return _grid_component_profile[to_underlying(comp)][hour % GRID_HOURS_PER_DAY];
}

/**
 * Demand per inhabitant in an hour, relative to the 1950 peak.
 * In 1950 to 1955 this is exactly the original demand curve.
 * @param year Calendar year.
 * @param month Month (0 to 11).
 * @param hour Hour of the day.
 * @param climate Landscape.
 * @return Factor in fixed point (1.0 = peak demand per inhabitant in 1950).
 */
Fix GridDemandCurveAt(int32_t year, uint month, uint hour, uint climate)
{
	int64_t sum = 0;
	for (uint c = 0; c < to_underlying(GridDemandComponent::End); c++) {
		GridDemandComponent comp = static_cast<GridDemandComponent>(c);
		uint weight = GridDemandComponentWeight(comp, year, month);
		if (weight == 0) continue;
		sum += static_cast<int64_t>(weight) * GridDemandSeasonFactor(comp, month, climate) * GridDemandComponentProfile(comp, hour);
	}
	return FixFromRatio(sum, 1000000000);
}

/**
 * Highest hourly demand per inhabitant of a day.
 * @param year Calendar year.
 * @param month Month (0 to 11).
 * @param climate Landscape.
 * @param[out] peak_hour Hour of the peak (first hour on ties), when not nullptr.
 * @return Peak factor (1.0 = 1950 peak).
 */
Fix GridDemandDailyPeakAt(int32_t year, uint month, uint climate, uint *peak_hour)
{
	Fix best = -1;
	uint best_hour = 0;
	for (uint h = 0; h < GRID_HOURS_PER_DAY; h++) {
		Fix v = GridDemandCurveAt(year, month, h, climate);
		if (v > best) {
			best = v;
			best_hour = h;
		}
	}
	if (peak_hour != nullptr) *peak_hour = best_hour;
	return best;
}

/**
 * Electricity use of industry per unit of production in a month.
 * @param year Calendar year.
 * @param month Month (0 to 11).
 * @return Factor in permille of 1950.
 */
uint GridIndustryEraFactor(int32_t year, uint month)
{
	return GridEraInterpolate(year, month, [](const GridEraNode &node) -> uint { return node.industry; });
}

/**
 * Demand of an industry type at the default production level in 1950.
 * @param type Industry type.
 * @return Demand in tenths of a MW.
 */
uint GridIndustryTypeDemand(IndustryType type)
{
	if (type < NEW_INDUSTRYOFFSET) return _grid_industry_type_demand[type];
	const IndustrySpec *spec = GetIndustrySpec(type);
	/* NewGRF industries: use the original industry they replace, else their kind of production. */
	if (spec->grf_prop.subst_id < NEW_INDUSTRYOFFSET) return _grid_industry_type_demand[spec->grf_prop.subst_id];
	if (spec->life_type.Test(IndustryLifeType::Processing)) return 50;
	if (spec->life_type.Test(IndustryLifeType::Extractive)) return 40;
	return 10;
}

/**
 * Landscape of the current game as index of the climate tables.
 * @return Climate index.
 */
static uint GridClimate()
{
	return std::min<uint>(to_underlying(_settings_game.game_creation.landscape), GRID_DEMAND_CLIMATES - 1);
}

/**
 * Demand curve factor of an hour at the current calendar date.
 * @param hour Hour of the day.
 * @return Factor (1.0 = 1950 peak per inhabitant).
 */
Fix GridDemandCurveNow(uint hour)
{
	return GridDemandCurveAt(TimerGameCalendar::year.base(), TimerGameCalendar::month, hour, GridClimate());
}

/**
 * Highest demand per inhabitant of today's curve.
 * @return Factor (1.0 = 1950 peak).
 */
Fix GridDemandDailyPeakNow()
{
	return GridDemandDailyPeakAt(TimerGameCalendar::year.base(), TimerGameCalendar::month, GridClimate());
}

/**
 * Overview line about the demand per inhabitant of the current era.
 * @param lines Output lines.
 */
void GridBuildDemandLines(std::vector<std::string> &lines)
{
	const int32_t year = TimerGameCalendar::year.base();
	uint peak_hour = 0;
	Fix peak = GridDemandDailyPeakAt(year, TimerGameCalendar::month, GridClimate(), &peak_hour);
	Fix sum = 0;
	for (uint h = 0; h < GRID_HOURS_PER_DAY; h++) sum += GridDemandCurveNow(h);
	lines.push_back(GetString(STR_GRID_OVERVIEW_DEMAND_ERA, year, FixToInt(peak * 100), peak_hour, FixToInt(sum * 100 / GRID_HOURS_PER_DAY)));
}

/**
 * Production factor of an industry caused by its power supply.
 * @param ind Industry.
 * @return Factor in permille (1000 = normal).
 */
uint16_t GridIndustryPowerFactor(const Industry *ind)
{
	auto it = _grid_industries.find(ind->index);
	return it == _grid_industries.end() ? 1000 : it->second.power_factor;
}

/**
 * Current electricity demand of an industry: its type, production level, power driven
 * production factor and the era. Industries consume a flat load over the day.
 * @param ind Industry.
 * @return Demand in MW.
 */
Fix GridIndustryDemandNow(const Industry *ind)
{
	if (GridIsPowerStation(ind)) return 0;
	int64_t num = static_cast<int64_t>(GridIndustryTypeDemand(ind->type)) * ind->prod_level * GridIndustryPowerFactor(ind) *
		GridIndustryEraFactor(TimerGameCalendar::year.base(), TimerGameCalendar::month);
	/* The supplier's tariff scales the demand (price elasticity, see GridTariffDemandPermille). */
	auto it = _grid_industries.find(ind->index);
	uint price = it == _grid_industries.end() ? 1000 : GridCustomerDemandPermille(it->second.supplier);
	return FixFromRatio(num * price / 1000, static_cast<int64_t>(10) * PRODLEVEL_DEFAULT * 1000 * 1000);
}

/**
 * Next monthly production factor of an industry.
 * @param factor Current factor in permille.
 * @param powered Served share of the month in permille, or -1 when not connected.
 * @return New factor.
 */
uint16_t GridIndustryNextFactor(uint16_t factor, int powered)
{
	int f = factor;
	if (powered < 0) {
		f -= GRID_INDUSTRY_FACTOR_DOWN_UNCONNECTED;
	} else if (powered >= GRID_INDUSTRY_SUPPLIED) {
		f += GRID_INDUSTRY_FACTOR_UP;
	} else if (powered < GRID_INDUSTRY_UNDERSUPPLIED) {
		f -= GRID_INDUSTRY_FACTOR_DOWN;
	}
	return static_cast<uint16_t>(Clamp<int>(f, GRID_INDUSTRY_FACTOR_MIN, GRID_INDUSTRY_FACTOR_MAX));
}

/**
 * Scale the amount an industry produces by its power driven production factor.
 * @param ind Industry.
 * @param amount Amount the industry would produce.
 * @return Scaled amount (at least 1 when amount is not 0).
 */
uint GridIndustryScaleProduction(const Industry *ind, uint amount)
{
	if (amount == 0) return 0;
	uint factor = GridIndustryPowerFactor(ind);
	if (factor == 1000) return amount;
	return std::max(1u, (amount * factor + 500) / 1000);
}

/**
 * Service share of an industry for OpenTTD's own production changes: a reliably powered industry
 * counts like an industry whose cargo is transported.
 * @param ind Industry.
 * @param transported Share of the production transported last month (0 to 255).
 * @return The larger of the transported and the served power share (0 to 255).
 */
uint8_t GridIndustryServiceShare(const Industry *ind, uint8_t transported)
{
	auto it = _grid_industries.find(ind->index);
	if (it == _grid_industries.end() || it->second.last_powered < 0) return transported;
	return std::max<uint8_t>(transported, static_cast<uint8_t>(std::min(1000, static_cast<int>(it->second.last_powered)) * 255 / 1000));
}

/** Monthly bookkeeping of the industry loads: served share and production drift. */
void GridOnMonthIndustries()
{
	for (auto it = _grid_industries.begin(); it != _grid_industries.end();) {
		it = Industry::IsValidID(it->first) ? std::next(it) : _grid_industries.erase(it);
	}
	for (Industry *ind : Industry::Iterate()) {
		if (GridIsPowerStation(ind)) continue;
		GridIndustryState &is = _grid_industries[ind->index];
		int powered = is.month_demand > 0 ? static_cast<int>(std::min<int64_t>(1000, FixToInt(FixDiv(is.month_served, is.month_demand) * 1000))) : -1;
		is.last_powered = static_cast<int16_t>(powered);
		is.month_demand = 0;
		is.month_served = 0;
		uint16_t next = GridIndustryNextFactor(is.power_factor, powered);
		if (next > is.power_factor && ind->ctlflags.Test(IndustryControlFlag::NoProductionIncrease)) continue;
		if (next < is.power_factor && ind->ctlflags.Test(IndustryControlFlag::NoProductionDecrease)) continue;
		if (next != is.power_factor) {
			is.power_factor = next;
			SetWindowDirty(WindowClass::IndustryView, ind->index);
		}
	}
}

/**
 * Text lines for the industry window about the power supply of the industry.
 * @param ind Industry.
 * @param lines Output lines.
 */
void GridBuildIndustryLines(const Industry *ind, std::vector<std::string> &lines)
{
	if (GridIsPowerStation(ind)) return;
	auto it = _grid_industries.find(ind->index);
	GridIndustryState is = it == _grid_industries.end() ? GridIndustryState{} : it->second;
	int64_t demand = FixToInt(GridIndustryDemandNow(ind) * 10);
	if (Company::IsValidID(is.supplier)) {
		lines.push_back(GetString(STR_INDUSTRY_VIEW_GRID_SUPPLY, is.supplier, demand / 10, demand % 10));
		if (is.last_powered >= 0) {
			lines.push_back(GetString(STR_INDUSTRY_VIEW_GRID_SERVED, is.last_powered / 10, is.last_powered % 10));
		}
	} else {
		lines.push_back(GetString(STR_INDUSTRY_VIEW_GRID_NO_SUPPLY, GRID_INDUSTRY_CONNECT_RADIUS, demand / 10, demand % 10));
	}
	StringID trend;
	if (!Company::IsValidID(is.supplier) || is.last_powered < 0) {
		trend = STR_INDUSTRY_VIEW_GRID_TREND_UNCONNECTED;
	} else if (is.last_powered >= GRID_INDUSTRY_SUPPLIED) {
		trend = STR_INDUSTRY_VIEW_GRID_TREND_UP;
	} else if (is.last_powered < GRID_INDUSTRY_UNDERSUPPLIED) {
		trend = STR_INDUSTRY_VIEW_GRID_TREND_DOWN;
	} else {
		trend = STR_INDUSTRY_VIEW_GRID_TREND_STEADY;
	}
	lines.push_back(GetString(STR_INDUSTRY_VIEW_GRID_FACTOR, is.power_factor / 10, trend));
}
