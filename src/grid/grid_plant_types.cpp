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
#include "../currency_func.h"
#include "../timer/timer_game_calendar.h"
#include "grid.h"
#include "grid_sim.h"
#include "grid_plant_types.h"
#include "grid_carbon.h"

#include "../table/strings.h"

#include <cmath>

#include "../safeguards.h"

static constexpr int32_t GRID_YEAR_ALWAYS = 0; ///< First year of technologies available from the start of any game.
static constexpr int32_t GRID_YEAR_NEVER_ENDS = 5000000; ///< Last year of technologies that never retire.

/**
 * All power plant technologies.
 *
 * Gameplay scale: towns demand 10 kW per inhabitant (a town of 2000 people peaks at 20 MW) and a
 * line carries 200 MW, so unit sizes are scaled down from real plants (which are 10-50 times
 * larger), keeping their order.
 *
 * Money is on the one scale of the price table (grid_prices.h): capex and fixed O&M per MW are
 * typical 2020s UK/European figures divided by #GRID_PRICE_DEFLATOR (1950 pounds; OpenTTD inflation
 * applies from there). References (2020s pounds per MW; IEA/NEA "Projected Costs of Generating
 * Electricity", BEIS electricity generation costs, US EIA capital cost reports): coal 2.0M, oil
 * 1.6M, open cycle gas 0.8M, combined cycle 1.0M, hydro 3.0M, nuclear 6.0M, pumped hydro 2.0M;
 * fixed O&M per MW and year coal 30k (as the map power stations, #GridPriceItem::ThermalFixedOM),
 * oil 25k, open cycle 15k, combined cycle 20k, hydro 40k, nuclear 100k, pumped hydro 20k. Wind, solar
 * and batteries are rows of the price table: their capex here equals it (checked below) and their
 * maintenance is the O&M of the price table. Direct CO2 per MWh from IPCC AR5 annex III.
 * Efficiencies are typical net values of the technology (coal steam 36 %, oil steam 33 %, OCGT 30 %,
 * CCGT 52 %, nuclear 33 %, pumped storage round trip 75 %, lithium batteries 90 %); coal and oil
 * plants never beat the average new steam plant of the year (see #GridPlantEfficiency). Fuel is
 * bought on the fuel market by year (#GridPlantFuelCost). Unlock years are the usual dates of
 * commercial use: coal, oil and hydro before 1900, pumped storage from the 1930s, gas turbines for
 * power in the 1950s, commercial nuclear around 1960, modern wind turbines in the 1980s, combined
 * cycle gas in the 1990s, utility solar in the 2000s and grid batteries in the 2010s.
 *
 * Minimum stable output is enforced only where the dispatch models it (decision 69): nuclear
 * (baseload, 70 %) and the minimum flow of hydro (20 %). Coal, oil and combined cycle plants are not
 * committed (no start-up decisions), so they may turn down to zero within their ramp; their
 * minimum is 0 in the table so that the plant window shows what the dispatch does. The combined
 * cycle unit is 40 MW (a single-shaft block of about 400 MW scaled like the 30 MW coal unit of
 * about 300-500 MW), so that a first gas grid fits in the default loan (decision 69).
 */
static constexpr GridPlantTypeInfo _grid_plant_types[] = {
	/* type                          kind                  object                name                         console    MW min ramp fuel              eff   CO2  capex/MW  O&M/MW-yr h  first  last  water river head radius town  struct baseload */
	{ GridPlantType::IndustryThermal, GridPlantKind::Thermal, INVALID_OBJECT_TYPE, STR_GRID_PLANT_NAME_INDUSTRY, "industry",  0,  0,   0, GridFuel::Coal,    360, 950,      0,     0, 0, GRID_YEAR_ALWAYS, GRID_YEAR_NEVER_ENDS, 0, 0, 0, 0,   0,   0, false },
	{ GridPlantType::Wind,       GridPlantKind::Wind,    OBJECT_WIND_TURBINE,  STR_GRID_PLANT_NAME_WIND,     "wind",      6,  0,   0, GridFuel::None,      0,   0,  35000,     0, 0, 1980, GRID_YEAR_NEVER_ENDS, 0, 0, 0, 0,   0,  60, false },
	{ GridPlantType::Solar,      GridPlantKind::Solar,   OBJECT_SOLAR_FARM,    STR_GRID_PLANT_NAME_SOLAR,    "solar",     5,  0,   0, GridFuel::None,      0,   0,  17500,     0, 0, 2000, GRID_YEAR_NEVER_ENDS, 0, 0, 0, 0,   0,   0, false },
	{ GridPlantType::Battery,    GridPlantKind::Battery, OBJECT_BATTERY,       STR_GRID_PLANT_NAME_BATTERY,  "battery",  20,  0,   0, GridFuel::None,    900,   0,  30000,     0, 4, 2010, GRID_YEAR_NEVER_ENDS, 0, 0, 0, 0,   0,  10, false },
	{ GridPlantType::Coal,       GridPlantKind::Thermal, OBJECT_COAL_PLANT,    STR_GRID_PLANT_NAME_COAL,     "coal",     30,  0,  50, GridFuel::Coal,    360, 950,  50000,   750, 0, GRID_YEAR_ALWAYS, GRID_YEAR_NEVER_ENDS, 4, 0, 0, 0,   0,  40, false },
	{ GridPlantType::Oil,        GridPlantKind::Thermal, OBJECT_OIL_PLANT,     STR_GRID_PLANT_NAME_OIL,      "oil",      20,  0,  80, GridFuel::Oil,     330, 800,  40000,   625, 0, GRID_YEAR_ALWAYS, GRID_YEAR_NEVER_ENDS, 4, 0, 0, 0,   0,  40, false },
	{ GridPlantType::GasOCGT,    GridPlantKind::Thermal, OBJECT_GAS_OCGT,      STR_GRID_PLANT_NAME_GAS_OCGT, "ocgt",     25,  0, 100, GridFuel::Gas,     300, 650,  20000,   375, 0, 1955, GRID_YEAR_NEVER_ENDS, 0, 0, 0, 0,   0,  30, false },
	{ GridPlantType::GasCCGT,    GridPlantKind::Thermal, OBJECT_GAS_CCGT,      STR_GRID_PLANT_NAME_GAS_CCGT, "ccgt",     40,  0,  70, GridFuel::Gas,     520, 380,  25000,   500, 0, 1990, GRID_YEAR_NEVER_ENDS, 4, 0, 0, 0,   0,  30, false },
	{ GridPlantType::Hydro,      GridPlantKind::Thermal, OBJECT_HYDRO_PLANT,   STR_GRID_PLANT_NAME_HYDRO,    "hydro",    20, 20, 100, GridFuel::None,      0,   0,  75000,  1000, 12, GRID_YEAR_ALWAYS, GRID_YEAR_NEVER_ENDS, 0, 2, 2, 3,   0,  20, false },
	{ GridPlantType::Nuclear,    GridPlantKind::Thermal, OBJECT_NUCLEAR_PLANT, STR_GRID_PLANT_NAME_NUCLEAR,  "nuclear", 150, 70,  10, GridFuel::Uranium, 330,   0, 150000,  2500, 0, 1960, GRID_YEAR_NEVER_ENDS, 3, 0, 0, 0, 700,   0, true },
	{ GridPlantType::PumpedHydro, GridPlantKind::Battery, OBJECT_PUMPED_HYDRO, STR_GRID_PLANT_NAME_PUMPED_HYDRO, "pumped", 40,  0,   0, GridFuel::None,    750,   0,  50000,   500, 8, 1930, GRID_YEAR_NEVER_ENDS, 3, 0, 3, 4,   0,  20, false },
};
static_assert(lengthof(_grid_plant_types) == to_underlying(GridPlantType::End));

/**
 * Whether the capex of a plant type equals its row of the price table (same build price for the picker and the build command).
 * @param type Plant type.
 * @param item Row of the price table.
 * @return True when equal.
 */
static consteval bool GridPlantCapexMatchesPriceTable(GridPlantType type, GridPriceItem item)
{
	const GridPlantTypeInfo &info = _grid_plant_types[to_underlying(type)];
	return static_cast<int64_t>(info.capex) * info.capacity * GRID_PRICE_DEFLATOR == GridPriceReal(item);
}
static_assert(GridPlantCapexMatchesPriceTable(GridPlantType::Wind, GridPriceItem::WindTurbine));
static_assert(GridPlantCapexMatchesPriceTable(GridPlantType::Solar, GridPriceItem::SolarFarm));
static_assert(GridPlantCapexMatchesPriceTable(GridPlantType::Battery, GridPriceItem::Battery));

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
 * Row of the price table of a plant type that is priced there.
 * @param type Technology.
 * @return The row (wind, solar, battery), or #GridPriceItem::End (priced by the plant table).
 */
GridPriceItem GridPlantPriceItem(GridPlantType type)
{
	switch (type) {
		case GridPlantType::Wind: return GridPriceItem::WindTurbine;
		case GridPlantType::Solar: return GridPriceItem::SolarFarm;
		case GridPlantType::Battery: return GridPriceItem::Battery;
		default: return GridPriceItem::End;
	}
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

/** Real build price of a young technology in a year, permille of its 2020s price in the price table. */
struct GridLearningNode {
	int32_t year; ///< Calendar year.
	uint16_t wind; ///< Onshore wind.
	uint16_t solar; ///< Utility solar PV.
	uint16_t battery; ///< Lithium-ion grid battery.
};

/**
 * Learning curves of wind, solar and batteries: the price table holds 2020s prices; earlier
 * turbines, panels and cells cost more in real terms (approximate IRENA/BNEF history of installed
 * costs: onshore wind about 4x in 1980, 2x in 1990, 1.5x in 2000, 1.2x in 2010; utility PV about
 * 8x in 2000, 4x in 2010, 1.6x in 2015; lithium-ion storage about 4x in 2010, 2x in 2015, 1.2x in
 * 2020). Before the first year the first value applies, after the last one 1000. Years in between
 * are interpolated linearly (decision 69).
 */
static const GridLearningNode _grid_learning[] = {
	{ 1980, 4000, 8000, 4000 },
	{ 1990, 2000, 8000, 4000 },
	{ 2000, 1500, 8000, 4000 },
	{ 2010, 1200, 4000, 4000 },
	{ 2015, 1100, 1600, 2000 },
	{ 2020, 1000, 1100, 1200 },
	{ 2023, 1000, 1000, 1000 },
};

/**
 * Build price factor of a technology in a year (learning curve of wind, solar and batteries).
 * The tutorials and scenarios (built with every technology available from 1950) keep the 2020s prices.
 * @param type Technology.
 * @param year Calendar year.
 * @return Permille of the price table price (1000 for every other technology).
 */
uint GridPlantLearningFactor(GridPlantType type, int32_t year)
{
	uint16_t GridLearningNode::*column;
	switch (type) {
		case GridPlantType::Wind: column = &GridLearningNode::wind; break;
		case GridPlantType::Solar: column = &GridLearningNode::solar; break;
		case GridPlantType::Battery: column = &GridLearningNode::battery; break;
		default: return 1000;
	}
	if (!GridPlantYearRulesApply()) return 1000;
	if (year <= _grid_learning[0].year) return _grid_learning[0].*column;
	for (size_t i = 1; i < std::size(_grid_learning); i++) {
		const GridLearningNode &lo = _grid_learning[i - 1];
		const GridLearningNode &hi = _grid_learning[i];
		if (year > hi.year) continue;
		return static_cast<uint>(lo.*column + (static_cast<int>(hi.*column) - static_cast<int>(lo.*column)) * (year - lo.year) / (hi.year - lo.year));
	}
	return 1000;
}

/**
 * Default governor gain of a newly built synchronous plant: 30 MW/Hz per 80 MW (as the map power
 * stations), at least 5 MW/Hz. Inertia and damping scale with the capacity (grid_sim.cpp), so the
 * gain per MW, and thus the stability with the default delay of 0.2 s, is the same for every unit
 * size: a 150 MW nuclear plant at 56 MW/Hz behaves like an 80 MW plant at 30 MW/Hz (decision 70).
 * @param type Technology.
 * @return Gain in MW/Hz.
 */
Fix GridPlantDefaultGovernorGain(GridPlantType type)
{
	return std::max<Fix>(FixFromInt(5), FixFromRatio(30 * GetGridPlantTypeInfo(type).capacity, 80));
}

/**
 * Build cost of a player-built plant: capex per MW times the capacity, on the scale of the price table.
 * @param type Technology.
 * @return Cost including inflation and the construction cost setting.
 */
Money GridPlantBuildCost(GridPlantType type)
{
	GridPriceItem item = GridPlantPriceItem(type);
	if (item != GridPriceItem::End) return GridCapitalPrice(item) * GridPlantLearningFactor(type, TimerGameCalendar::year.base()) / 1000;
	const GridPlantTypeInfo &info = GetGridPlantTypeInfo(type);
	/* Price::BuildObject starts at 40 per pound, as in GridCapitalPrice. */
	return GetPrice(Price::BuildObject, 1, nullptr) * (static_cast<int64_t>(info.capex) * info.capacity) / static_cast<Money>(40);
}

/**
 * Monthly maintenance of a player-built plant: the O&M of the price table for wind, solar and
 * batteries, the fixed O&M of the plant table for the power stations.
 * @param object Object type of the plant.
 * @return Cost in money units (fixed point), 0 for other objects.
 */
Fix GridPlantMonthlyMaintenance(ObjectType object)
{
	GridPlantType type = GridPlantTypeForObject(object);
	if (type == GridPlantType::End) return 0;
	GridPriceItem item = GridPlantPriceItem(type);
	if (item != GridPriceItem::End) return GridMonthlyOM(item);
	const GridPlantTypeInfo &info = GetGridPlantTypeInfo(type);
	return GridMoneyUnit() * static_cast<int64_t>(info.om) * info.capacity / 12;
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
 * Load factor assumed for the levelised cost of a technology: the share of the year it runs at full
 * power. Coal 70 %, combined cycle 60 %, wind 20.5 % and solar 16 % are the values of the cost table
 * of BALANCE.md (wind and solar as measured in the balance runs); oil runs mid merit (30 %) and the
 * open cycle gas turbine covers peaks (10 %). Hydro runs its daily water and storage one full cycle a
 * day (energy hours / 24), nuclear whenever it is available (forced outages and refuelling of the
 * outage table).
 * @param type Technology.
 * @return Permille, 0 for the map power stations.
 */
uint GridPlantTypeLoadFactor(GridPlantType type)
{
	const GridPlantTypeInfo &info = GetGridPlantTypeInfo(type);
	switch (type) {
		case GridPlantType::Wind: return 205;
		case GridPlantType::Solar: return 160;
		case GridPlantType::Coal: return 700;
		case GridPlantType::Oil: return 300;
		case GridPlantType::GasOCGT: return 100;
		case GridPlantType::GasCCGT: return 600;
		case GridPlantType::Nuclear: {
			const GridOutageData &d = GridPlantTypeOutageData(type);
			return 1000 - d.forced_permille - d.maintenance_days * 1000 / 365;
		}
		default: break;
	}
	if (info.energy_hours > 0) return info.energy_hours * 1000 / 24;
	return 0;
}

/**
 * Decision figures of a technology now: costs at the current year and inflation, and its levelised
 * cost of electricity from the same tables the game charges (build cost, fixed O&M, fuel market,
 * carbon price, variable O&M), with the build cost annualised at the company's loan interest over
 * #GRID_LCOE_LIFE_YEARS and the energy of #GridPlantTypeLoadFactor. Reads the game state only.
 * @param type Technology (a player-built one).
 * @return The figures.
 */
GridPlantTypeFigures GridGetPlantTypeFigures(GridPlantType type)
{
	const GridPlantTypeInfo &info = GetGridPlantTypeInfo(type);
	const int32_t year = TimerGameCalendar::year.base();
	GridPlantTypeFigures f{};
	f.available = GridIsPlantTypeAvailable(type);
	f.build_cost = info.object == INVALID_OBJECT_TYPE ? Money{0} : GridGetStructureBuildCost(info.object);
	f.fixed_om = info.object == INVALID_OBJECT_TYPE ? Money{0} : Money{FixToInt(GridPlantMonthlyMaintenance(info.object) * 12)};
	f.efficiency = info.kind == GridPlantKind::Battery ? info.efficiency : GridPlantTypeEfficiency(type, year);
	if (info.fuel != GridFuel::None && f.efficiency > 0) {
		/* As GridPlantFuelCost and GridPlantBurnFuel, without the local discount near a mine or well. */
		f.fuel = FixMul(GridFuelCostPerMWh(info.fuel, year, f.efficiency), GridMoneyUnit()) / GRID_PRICE_DEFLATOR;
		f.variable_om = GridRunningPrice(GridPriceItem::ThermalVariableOM);
	}
	if (!GridPlantIsStorage(info.kind)) f.carbon = FixMul(GridPlantTypeCO2PerMWh(type), GridCarbonPrice());
	f.load_factor = GridPlantTypeLoadFactor(type);
	f.interest = _economy.interest_rate;

	if (f.load_factor > 0 && info.capacity > 0) {
		/* Capital recovery factor: the yearly payment of an annuity that repays the build cost. */
		const double i = f.interest / 100.0;
		const double crf = i > 0 ? i / (1.0 - std::pow(1.0 + i, -static_cast<double>(GRID_LCOE_LIFE_YEARS))) : 1.0 / GRID_LCOE_LIFE_YEARS;
		const double per_year = static_cast<double>(f.build_cost) * crf + static_cast<double>(f.fixed_om);
		const double mwh_per_year = info.capacity * 8760.0 * f.load_factor / 1000.0;
		f.lcoe = static_cast<Fix>(per_year / mwh_per_year * FIX_ONE) + f.Running();
	}
	return f;
}

/**
 * Short description of the siting rules of a technology, from its row of the plant table.
 * @param type Technology.
 * @return The text, e.g. "water within 4 tiles".
 */
std::string GridPlantTypeSitingSummary(GridPlantType type)
{
	const GridPlantTypeInfo &info = GetGridPlantTypeInfo(type);
	std::vector<std::string> parts;
	if (info.river_radius > 0) parts.push_back(GetString(STR_GRID_PLANT_SITE_RIVER, info.river_radius));
	if (info.water_radius > 0) parts.push_back(GetString(STR_GRID_PLANT_SITE_WATER, info.water_radius));
	if (info.head_radius > 0) parts.push_back(GetString(STR_GRID_PLANT_SITE_HEIGHT, info.head, info.head_radius));
	if (info.town_opposition > 0) parts.push_back(GetString(STR_GRID_PLANT_SITE_TOWNS, info.town_opposition / 10));
	if (parts.empty()) return GetString(STR_GRID_PLANT_SITE_ANYWHERE);
	std::string text = parts[0];
	for (size_t i = 1; i < parts.size(); i++) text = GetString(STR_GRID_PLANT_SITE_AND, text, parts[i]);
	return text;
}

/**
 * Money per MWh with two decimals, in the currency of the game (grid prices per MWh are a few pounds
 * in a game started in 1950, which whole pounds would round away).
 * @param money Money per MWh (fixed point).
 * @return The text, e.g. "£2.55/MWh".
 */
std::string GridFormatMoneyPerMWh(Fix money)
{
	const CurrencySpec &spec = GetCurrency();
	const int64_t hundredths = (money * spec.rate * 100 + (money >= 0 ? FIX_HALF : -FIX_HALF)) / FIX_ONE;
	return GetString(STR_GRID_MONEY_PER_MWH, spec.symbol_pos.Test(CurrencySymbolPosition::Prefix) ? spec.prefix : std::string{},
		hundredths, 2, spec.symbol_pos.Test(CurrencySymbolPosition::Suffix) ? spec.suffix : std::string{});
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
