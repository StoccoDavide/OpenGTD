/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_plant_types.cpp The table of power plant technologies, their siting rules, unlock years and costs. */

#include "../stdafx.h"
#include "../map_func.h"
#include "../tile_map.h"
#include "../water_map.h"
#include "../town.h"
#include "../company_func.h"
#include "../economy_func.h"
#include "../strings_func.h"
#include "../timer/timer_game_calendar.h"
#include "grid.h"
#include "grid_sim.h"
#include "grid_plant_types.h"

#include "../table/strings.h"

#include "../safeguards.h"

static constexpr int32_t GRID_YEAR_ALWAYS = 0; ///< First year of technologies available from the start of any game.
static constexpr int32_t GRID_YEAR_NEVER_ENDS = 5000000; ///< Last year of technologies that never retire.

/**
 * All power plant technologies.
 *
 * Gameplay scale: towns demand 10 kW per inhabitant (a town of 2000 people peaks at 20 MW) and a
 * line carries 200 MW, so unit sizes are scaled down from real plants (which are 10-50 times
 * larger), keeping their order. Money is in pounds of the game's base year (OpenTTD inflation
 * applies); the standard tariff is 1.5 pounds per MWh, so one pound is roughly 50-75 real US
 * dollars of today. Capex and O&M per MW are calibrated for play (a first coal plant must be
 * affordable with the maximum starting loan of 300,000 together with two substations and a short
 * line, checked by the headless test "plants_starter"); their order between technologies follows generic public
 * figures (IEA/NEA "Projected Costs of Generating Electricity", US EIA capital cost reports,
 * IPCC AR5 annex III for direct CO2 per MWh): nuclear > hydro > pumped hydro > coal > CCGT > oil
 * > OCGT per MW. Efficiencies are typical net values of the technology (coal steam 36 %, oil
 * steam 33 %, OCGT 30 %, CCGT 52 %, nuclear 33 %, pumped storage round trip 75 %, lithium
 * batteries 90 %). Unlock years are the usual dates of commercial use: coal, oil and hydro before
 * 1900, pumped storage from the 1930s, gas turbines for power in the 1950s, commercial nuclear
 * around 1960, modern wind turbines in the 1980s, combined cycle gas in the 1990s, utility solar
 * in the 2000s and grid batteries in the 2010s.
 *
 * Wind, solar and battery costs, maintenance and opposition equal the values the game used before
 * this table; build cost, maintenance and lasting opposition of every plant object come from here.
 *
 * @note The economics work (historic 1950-based price table, grid_prices.h) will be unified with
 *       this table at merge: prices there, technology data here.
 */
static const GridPlantTypeInfo _grid_plant_types[] = {
	/* type                          kind                  object                name                         console    MW min ramp fuel              eff   CO2  capex/MW  O&M/MW-yr h  first  last  water river head radius town  struct baseload */
	{ GridPlantType::IndustryThermal, GridPlantKind::Thermal, INVALID_OBJECT_TYPE, STR_GRID_PLANT_NAME_INDUSTRY, "industry",  0,  0,   0, GridFuel::Coal,    360, 950,     0,     0, 0, GRID_YEAR_ALWAYS, GRID_YEAR_NEVER_ENDS, 0, 0, 0, 0,   0,   0, false },
	{ GridPlantType::Wind,       GridPlantKind::Wind,    OBJECT_WIND_TURBINE,  STR_GRID_PLANT_NAME_WIND,     "wind",      6,  0,   0, GridFuel::None,      0,   0, 20000,  1200, 0, 1980, GRID_YEAR_NEVER_ENDS, 0, 0, 0, 0,   0,  60, false },
	{ GridPlantType::Solar,      GridPlantKind::Solar,   OBJECT_SOLAR_FARM,    STR_GRID_PLANT_NAME_SOLAR,    "solar",     5,  0,   0, GridFuel::None,      0,   0, 20000,   960, 0, 2000, GRID_YEAR_NEVER_ENDS, 0, 0, 0, 0,   0,   0, false },
	{ GridPlantType::Battery,    GridPlantKind::Battery, OBJECT_BATTERY,       STR_GRID_PLANT_NAME_BATTERY,  "battery",  20,  0,   0, GridFuel::None,    900,   0,  8000,   480, 4, 2010, GRID_YEAR_NEVER_ENDS, 0, 0, 0, 0,   0,  10, false },
	{ GridPlantType::Coal,       GridPlantKind::Thermal, OBJECT_COAL_PLANT,    STR_GRID_PLANT_NAME_COAL,     "coal",     30, 40,  50, GridFuel::Coal,    360, 950,  3500,  1200, 0, GRID_YEAR_ALWAYS, GRID_YEAR_NEVER_ENDS, 4, 0, 0, 0,   0,  40, false },
	{ GridPlantType::Oil,        GridPlantKind::Thermal, OBJECT_OIL_PLANT,     STR_GRID_PLANT_NAME_OIL,      "oil",      20, 30,  80, GridFuel::Oil,     330, 800,  3000,   900, 0, GRID_YEAR_ALWAYS, GRID_YEAR_NEVER_ENDS, 4, 0, 0, 0,   0,  40, false },
	{ GridPlantType::GasOCGT,    GridPlantKind::Thermal, OBJECT_GAS_OCGT,      STR_GRID_PLANT_NAME_GAS_OCGT, "ocgt",     25,  0, 100, GridFuel::Gas,     300, 650,  2500,   600, 0, 1955, GRID_YEAR_NEVER_ENDS, 0, 0, 0, 0,   0,  30, false },
	{ GridPlantType::GasCCGT,    GridPlantKind::Thermal, OBJECT_GAS_CCGT,      STR_GRID_PLANT_NAME_GAS_CCGT, "ccgt",     80, 40,  70, GridFuel::Gas,     520, 380,  3200,   900, 0, 1990, GRID_YEAR_NEVER_ENDS, 4, 0, 0, 0,   0,  30, false },
	{ GridPlantType::Hydro,      GridPlantKind::Thermal, OBJECT_HYDRO_PLANT,   STR_GRID_PLANT_NAME_HYDRO,    "hydro",    20, 20, 100, GridFuel::None,      0,   0,  6000,   800, 12, GRID_YEAR_ALWAYS, GRID_YEAR_NEVER_ENDS, 0, 2, 2, 3,   0,  20, false },
	{ GridPlantType::Nuclear,    GridPlantKind::Thermal, OBJECT_NUCLEAR_PLANT, STR_GRID_PLANT_NAME_NUCLEAR,  "nuclear", 150, 70,  10, GridFuel::Uranium, 330,   0, 12000,  2400, 0, 1960, GRID_YEAR_NEVER_ENDS, 3, 0, 0, 0, 700,   0, true },
	{ GridPlantType::PumpedHydro, GridPlantKind::Battery, OBJECT_PUMPED_HYDRO, STR_GRID_PLANT_NAME_PUMPED_HYDRO, "pumped", 40,  0,   0, GridFuel::None,    750,   0,  5000,   600, 8, 1930, GRID_YEAR_NEVER_ENDS, 3, 0, 3, 4,   0,  20, false },
};
static_assert(lengthof(_grid_plant_types) == to_underlying(GridPlantType::End));

/** Fuel prices in thousandths of a pound (base year) per MWh of heat; see the note on #_grid_plant_types. */
static const uint16_t _grid_fuel_price[] = {
	0, // none
	180, // coal: the 150 pounds per tonne at 300 MWh electric per tonne of the map power stations, at 36 %
	420, // oil
	280, // gas
	40, // uranium
};
static_assert(lengthof(_grid_fuel_price) == to_underlying(GridFuel::End));

/**
 * Get the data of a plant technology.
 * @param type Technology.
 * @return Its data.
 */
const GridPlantTypeInfo &GetGridPlantTypeInfo(GridPlantType type)
{
	assert(type < GridPlantType::End);
	const GridPlantTypeInfo &info = _grid_plant_types[to_underlying(type)];
	assert(info.type == type);
	return info;
}

/**
 * Technology built as an object type.
 * @param object Object type.
 * @return The technology, or #GridPlantType::End when the object is not a plant.
 */
GridPlantType GridPlantTypeForObject(ObjectType object)
{
	if (object == INVALID_OBJECT_TYPE) return GridPlantType::End;
	for (const GridPlantTypeInfo &info : _grid_plant_types) {
		if (info.object == object) return info.type;
	}
	return GridPlantType::End;
}

/**
 * Technology of a plant from a savegame before player-built plants.
 * @param kind Saved kind.
 * @return The technology.
 */
GridPlantType GridPlantTypeFromLegacyKind(GridPlantKind kind)
{
	switch (kind) {
		case GridPlantKind::Wind: return GridPlantType::Wind;
		case GridPlantKind::Solar: return GridPlantType::Solar;
		case GridPlantKind::Battery: return GridPlantType::Battery;
		default: return GridPlantType::IndustryThermal;
	}
}

/**
 * Technology by its console name.
 * @param name Name, e.g. "coal".
 * @return The technology, or #GridPlantType::End.
 */
GridPlantType GridPlantTypeFromName(std::string_view name)
{
	for (const GridPlantTypeInfo &info : _grid_plant_types) {
		if (info.object != INVALID_OBJECT_TYPE && info.console_name == name) return info.type;
	}
	return GridPlantType::End;
}

/**
 * Name of a fuel.
 * @param fuel Fuel.
 * @return String.
 */
StringID GridFuelName(GridFuel fuel)
{
	switch (fuel) {
		case GridFuel::Coal: return STR_GRID_FUEL_COAL;
		case GridFuel::Oil: return STR_GRID_FUEL_OIL;
		case GridFuel::Gas: return STR_GRID_FUEL_GAS;
		case GridFuel::Uranium: return STR_GRID_FUEL_URANIUM;
		default: return STR_GRID_FUEL_NONE;
	}
}

/**
 * Market price of a fuel.
 * @param fuel Fuel.
 * @return Thousandths of a pound (base year) per MWh of heat.
 */
uint GridFuelPrice(GridFuel fuel)
{
	return _grid_fuel_price[to_underlying(fuel)];
}

/**
 * Whether the unlock years of technologies apply. The tutorials and scenarios were designed with
 * all technologies available, so they are exempt.
 * @return True in free play.
 */
bool GridPlantYearRulesApply()
{
	return _grid_state.scenario == GridScenario::None;
}

/**
 * Whether a technology can be built in the current year.
 * @param type Technology.
 * @return True when available.
 */
bool GridIsPlantTypeAvailable(GridPlantType type)
{
	if (!GridPlantYearRulesApply()) return true;
	const GridPlantTypeInfo &info = GetGridPlantTypeInfo(type);
	int32_t year = TimerGameCalendar::year.base();
	return year >= info.first_year && year <= info.last_year;
}

/**
 * Build cost of a player-built plant.
 * @param type Technology.
 * @return Cost including inflation.
 */
Money GridPlantBuildCost(GridPlantType type)
{
	const GridPlantTypeInfo &info = GetGridPlantTypeInfo(type);
	/* Price::BuildObject is 40 at the base year: see GridMoneyUnit. */
	return GetPrice(Price::BuildObject, info.capex * info.capacity, nullptr) / 40;
}

/**
 * Monthly maintenance of a player-built plant.
 * @param object Object type of the plant.
 * @return Cost in money units (fixed point), 0 for other objects.
 */
Fix GridPlantMonthlyMaintenance(ObjectType object)
{
	GridPlantType type = GridPlantTypeForObject(object);
	if (type == GridPlantType::End) return 0;
	const GridPlantTypeInfo &info = GetGridPlantTypeInfo(type);
	return GridMoneyUnit() * static_cast<int64_t>(info.om) * info.capacity / 12;
}

/**
 * Marginal cost of generation (fuel only), used for the merit order.
 * @param type Technology.
 * @return Pounds (base year) per MWh of electricity, fixed point; 0 without fuel.
 */
Fix GridPlantTypeMarginalCost(GridPlantType type)
{
	const GridPlantTypeInfo &info = GetGridPlantTypeInfo(type);
	if (info.fuel == GridFuel::None || info.efficiency == 0) return 0;
	return FixFromRatio(GridFuelPrice(info.fuel), info.efficiency);
}

/**
 * Energy capacity of a storage plant, or the daily water of a hydro plant.
 * @param type Technology.
 * @return MWh, 0 for other technologies.
 */
Fix GridPlantEnergyCapacity(GridPlantType type)
{
	const GridPlantTypeInfo &info = GetGridPlantTypeInfo(type);
	return FixFromInt(static_cast<int64_t>(info.capacity) * info.energy_hours);
}

/**
 * Lasting public opposition caused by a plant object near a town.
 * @param object Object type.
 * @return Permille, 0 for other objects.
 */
uint GridPlantStructureOpposition(ObjectType object)
{
	GridPlantType type = GridPlantTypeForObject(object);
	return type == GridPlantType::End ? 0 : GetGridPlantTypeInfo(type).structure_opposition;
}

/**
 * Error with several parameters.
 * @param str Error string.
 * @param params Parameters of the string.
 * @return The error.
 */
template <typename... Args>
static CommandCost GridPlantError(StringID str, const Args &... params)
{
	CommandCost error(str);
	if (IsLocalCompany()) error.SetEncodedMessage(GetEncodedString(str, params...));
	return error;
}

/**
 * Whether a tile within a distance satisfies a condition.
 * @param tile Centre.
 * @param radius Distance (DistanceMax).
 * @param pred Condition.
 * @return True when a tile matches.
 */
template <typename F>
static bool GridAnyTileWithin(TileIndex tile, uint radius, F pred)
{
	int r = static_cast<int>(radius);
	for (int dy = -r; dy <= r; dy++) {
		for (int dx = -r; dx <= r; dx++) {
			TileIndex t = TileAddWrap(tile, dx, dy);
			if (t != INVALID_TILE && pred(t)) return true;
		}
	}
	return false;
}

/**
 * Height difference of the land around a tile.
 * @param tile Centre.
 * @param radius Distance (DistanceMax).
 * @return Highest corner minus lowest corner, in height levels.
 */
static int GridHeightDifference(TileIndex tile, uint radius)
{
	int lo = INT_MAX, hi = INT_MIN;
	int r = static_cast<int>(radius);
	for (int dy = -r; dy <= r; dy++) {
		for (int dx = -r; dx <= r; dx++) {
			TileIndex t = TileAddWrap(tile, dx, dy);
			if (t == INVALID_TILE) continue;
			lo = std::min(lo, GetTileZ(t));
			hi = std::max(hi, GetTileMaxZ(t));
		}
	}
	return hi >= lo ? hi - lo : 0;
}

/**
 * Check the natural siting rules of a technology (water and height), independent of towns and years.
 * @param tile Tile of the plant.
 * @param type Technology.
 * @return Success or the reason.
 */
CommandCost GridCheckPlantSiting(TileIndex tile, GridPlantType type)
{
	const GridPlantTypeInfo &info = GetGridPlantTypeInfo(type);
	if (info.river_radius > 0 && !GridAnyTileWithin(tile, info.river_radius, [](TileIndex t) { return IsTileType(t, TileType::Water) && IsRiver(t); })) {
		return CommandCostWithParam(STR_ERROR_GRID_PLANT_NEEDS_RIVER, info.river_radius);
	}
	if (info.water_radius > 0 && !GridAnyTileWithin(tile, info.water_radius, [](TileIndex t) { return IsWaterTile(t); })) {
		return CommandCostWithParam(info.kind == GridPlantKind::Battery ? STR_ERROR_GRID_PLANT_NEEDS_RESERVOIR_WATER : STR_ERROR_GRID_PLANT_NEEDS_COOLING_WATER, info.water_radius);
	}
	if (info.head_radius > 0 && GridHeightDifference(tile, info.head_radius) < info.head) {
		return GridPlantError(STR_ERROR_GRID_PLANT_NEEDS_HEIGHT, info.head, info.head_radius);
	}
	return CommandCost();
}

/**
 * Check a player-built plant before building: unlock year, siting and public opposition near towns.
 * @param tile Tile of the plant.
 * @param object Object type.
 * @param[in,out] extra Extra cost factor in permille caused by opposition; raised by opposition to this technology.
 * @return Success or an error.
 */
CommandCost GridCheckPlantBuild(TileIndex tile, ObjectType object, uint &extra)
{
	GridPlantType type = GridPlantTypeForObject(object);
	if (type == GridPlantType::End) return CommandCost();
	const GridPlantTypeInfo &info = GetGridPlantTypeInfo(type);

	if (GridPlantYearRulesApply()) {
		int32_t year = TimerGameCalendar::year.base();
		if (year < info.first_year) return GridPlantError(STR_ERROR_GRID_PLANT_NOT_YET_AVAILABLE, info.name, info.first_year);
		if (year > info.last_year) return GridPlantError(STR_ERROR_GRID_PLANT_NO_LONGER_AVAILABLE, info.name, info.last_year);
	}

	CommandCost ret = GridCheckPlantSiting(tile, type);
	if (ret.Failed()) return ret;

	if (info.town_opposition > 0) {
		/* Strong opposition inside a town's concern radius, half of it up to twice that distance. */
		for (const Town *t : Town::Iterate()) {
			uint radius = GridTownConcernRadius(t);
			uint d = DistanceMax(tile, t->xy);
			if (d > 2 * radius) continue;
			uint add = d <= radius ? info.town_opposition : info.town_opposition / 2;
			auto it = _grid_towns.find(t->index);
			uint opposition = (it == _grid_towns.end() ? 0 : it->second.opposition) + add;
			if (opposition >= 600) return CommandCostWithParam(STR_ERROR_GRID_PLANT_TOWN_REFUSES, t->index);
			extra = std::max(extra, std::min(1000u, opposition));
		}
	}
	return CommandCost();
}
