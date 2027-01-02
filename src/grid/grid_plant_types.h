/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_plant_types.h Technologies of power plants: the single table of their data, siting rules, costs and dispatch. */

#ifndef GRID_PLANT_TYPES_H
#define GRID_PLANT_TYPES_H

#include "../command_type.h"
#include "../economy_type.h"
#include "../object_type.h"
#include "../strings_type.h"
#include "../tile_type.h"
#include "grid_base.h"
#include "grid_prices.h"

/** Data of one plant technology. All numbers of all technologies are in #_grid_plant_types. */
struct GridPlantTypeInfo {
	GridPlantType type; ///< The technology (index check of the table).
	GridPlantKind kind; ///< Simulation class: Thermal = synchronous machine with governor, Battery = storage.
	ObjectType object; ///< Object type built by the player, or #INVALID_OBJECT_TYPE (industry).
	StringID name; ///< Name.
	std::string_view console_name; ///< Name used by console commands.
	uint16_t capacity; ///< Rated power in MW.
	uint8_t min_stable; ///< Minimum stable output in percent of the capacity (enforced for baseload plants, minimum flow for hydro).
	uint8_t ramp; ///< Maximum increase of the output per hour in percent of the capacity (0 = unlimited).
	GridFuel fuel; ///< Fuel.
	uint16_t efficiency; ///< Thermal efficiency (fuel to electricity), or round trip efficiency of storage, in permille.
	uint16_t co2; ///< Direct CO2 emissions in kg per MWh of electricity.
	uint32_t capex; ///< Build cost per MW in 1950 pounds (2020s reference / #GRID_PRICE_DEFLATOR; inflation applies).
	uint32_t om; ///< Fixed operation and maintenance per MW and year in 1950 pounds (0: from the price table).
	uint8_t energy_hours; ///< Storage: energy in hours at full power; hydro: water per day in hours at full power.
	int32_t first_year; ///< First calendar year it can be built.
	int32_t last_year; ///< Last calendar year it can be built.
	uint8_t water_radius; ///< Needs a water tile (sea, lake, river, canal) within this distance (0 = no need).
	uint8_t river_radius; ///< Needs a river tile within this distance (0 = no need).
	uint8_t head; ///< Needs a height difference of this many levels ...
	uint8_t head_radius; ///< ... within this distance (0 = no need).
	uint16_t town_opposition; ///< Extra public opposition (permille) near towns when building it, see #GridCheckPlantBuild.
	uint16_t structure_opposition; ///< Lasting opposition (permille) of a town with this plant in its concern radius.
	bool baseload; ///< Must run at least its minimum stable output once started (nuclear).
};

const GridPlantTypeInfo &GetGridPlantTypeInfo(GridPlantType type);
GridPlantType GridPlantTypeForObject(ObjectType object);
GridPlantType GridPlantTypeFromLegacyKind(GridPlantKind kind);
GridPlantType GridPlantTypeFromName(std::string_view name);
StringID GridFuelName(GridFuel fuel);
GridPriceItem GridPlantPriceItem(GridPlantType type);

bool GridPlantYearRulesApply();
bool GridIsPlantTypeAvailable(GridPlantType type);
Money GridPlantBuildCost(GridPlantType type);
uint GridPlantLearningFactor(GridPlantType type, int32_t year);
Fix GridPlantDefaultGovernorGain(GridPlantType type);

static constexpr uint8_t GRID_DEFAULT_GOV_DELAY = 2; ///< Default governor delay of a new plant in tenths of a second.
Fix GridPlantMonthlyMaintenance(ObjectType object);
Fix GridPlantEnergyCapacity(GridPlantType type);
uint GridPlantStructureOpposition(ObjectType object);

/** Decision figures of a technology in the current year, for the plant picker and the plant windows (read only). */
struct GridPlantTypeFigures {
	bool available; ///< It can be built this year.
	Money build_cost; ///< Build cost now (inflation, construction cost setting, learning curve).
	Money fixed_om; ///< Fixed operation and maintenance per year.
	uint efficiency; ///< Net efficiency (fuel to electricity, or round trip of storage) in permille, 0 for none.
	Fix fuel; ///< Fuel per MWh at the market price (no local discount).
	Fix carbon; ///< Carbon price of the direct CO2 per MWh.
	Fix variable_om; ///< Variable (non fuel) O&M per MWh of fuel burning plants.
	uint load_factor; ///< Load factor assumed for the levelised cost, permille.
	uint interest; ///< Interest rate of the levelised cost, percent (the company's loan interest).
	Fix lcoe; ///< Levelised cost per MWh (0 for storage).

	/**
	 * Running cost of one MWh: fuel, carbon and variable O&M.
	 * @return Money per MWh.
	 */
	Fix Running() const { return this->fuel + this->carbon + this->variable_om; }
};

static constexpr uint GRID_LCOE_LIFE_YEARS = 25; ///< Book life of the levelised cost (the convention of BALANCE.md).

GridPlantTypeFigures GridGetPlantTypeFigures(GridPlantType type);
uint GridPlantTypeLoadFactor(GridPlantType type);
std::string GridPlantTypeSitingSummary(GridPlantType type);
std::string GridFormatMoneyPerMWh(Fix money);

CommandCost GridCheckPlantSiting(TileIndex tile, GridPlantType type);
CommandCost GridCheckPlantBuild(TileIndex tile, ObjectType object, uint &extra);

/* grid_plants.cpp */
/** Reliability of a technology (DECISIONS 72). */
struct GridOutageData {
	uint16_t forced_permille; ///< Forced outage rate: share of the running time a unit is out after a failure, permille (0 = never fails).
	uint16_t repair_hours; ///< Mean repair time of a forced outage in hours.
	uint8_t maintenance_days; ///< Days of planned maintenance per year.
};
const GridOutageData &GridPlantTypeOutageData(GridPlantType type);
/** A generating unit that failed (forced outage) in this hour. */
struct GridUnitTrip {
	GridPlantID plant; ///< The plant of the unit.
	Fix mw; ///< Output of the unit when it failed (MW).
};
bool GridPlantHasOutages(const GridPlant *p);
Fix GridPlantUnitSize(const GridPlant *p);
Fix GridPlantAvailableCapacity(const GridPlant *p);
bool GridPlantMaintenanceOverdue(const GridPlant *p, int32_t year);
uint GridPlantMaintenanceDays(const GridPlant *p);
std::vector<GridUnitTrip> GridPlantsForcedOutages(int32_t year);
void GridPlantStartMaintenance(GridPlant *p, int32_t year);
void GridPlantBuildOutageLines(const GridPlant *p, std::vector<std::string> &lines);
void GridPlantSetupNew(GridPlant *p);
Fix GridPlantCO2PerMWh(const GridPlant *p);
Fix GridPlantTypeCO2PerMWh(GridPlantType type);
bool GridPlantPollutes(const GridPlant *p);
void GridPlantBurnFuel(GridPlant *p, Fix mw);
void GridPlantsBeginHour(uint hour);
void GridPlantAfterHour(GridPlant *p);
Fix GridDispatchPlants(const std::vector<GridPlant *> &plants, Fix load, uint hour, Fix link = 0, Fix price = 0, Fix *trade = nullptr);
std::string GridPlantSummaryLine(const GridPlant *p);
void GridPlantBuildDetailLines(const GridPlant *p, std::vector<std::string> &lines);

#endif /* GRID_PLANT_TYPES_H */
