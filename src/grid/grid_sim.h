/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_sim.h Hourly grid simulation and the modules it calls. */

#ifndef GRID_SIM_H
#define GRID_SIM_H

#include "../industry_type.h"
#include "../cargo_type.h"
#include "../town_type.h"
#include "../command_type.h"
#include "grid_base.h"

/** Statistics of the simulation since the game was started or loaded (not saved). */
struct GridSimStats {
	uint64_t hours = 0; ///< Grid steps run.
	uint64_t trips = 0; ///< Line trips.
	uint64_t cascade_rounds = 0; ///< Extra protection rounds caused by trips.
	uint64_t storm_faults = 0; ///< Spans faulted by storms.
};
extern GridSimStats _grid_stats;

struct Industry;
struct Town;

/* grid_sim.cpp */
void GridSimInitialize();
void GridSimMarkTopologyDirty();
void GridRunHour(uint hour);
Fix GridDemandCurve(uint hour);
Fix GridSolarCurve(uint hour);
Fix GridTownPeakDemand(const Town *town);
bool GridIsPowerStation(const Industry *ind);
bool GridGetBusHour(TileIndex tile, Fix &load, Fix &served, Fix &gen);
std::vector<GridPlantID> GridGetBusPlants(TileIndex tile);
std::vector<TownID> GridGetBusTowns(TileIndex tile);
void GridBuildStructureLines(TileIndex tile, std::vector<std::string> &lines);

/* grid_economy.cpp */
void GridConsumeFuel(GridPlant *p, Fix mw);
void GridAccountBusHour(uint32_t bus, Owner owner, Fix served);
void GridOnMonthEconomy();
void GridAccountUnserved(Owner owner, Fix unserved);
Fix GridGetTariff(CompanyID c);
GridCompanyState &GridGetCompanyState(CompanyID c);
void GridBuildEconomyLines(CompanyID company, std::vector<std::string> &lines);
void GridOnFuelDelivered(Industry *ind, CargoType cargo, uint amount);

/* grid_society.cpp */
void GridOnMonthSociety();
uint GridTownGrowthFactor(const Town *t);
uint16_t GridAdjustTownGrowthRate(const Town *t, uint16_t rate);
CommandCost GridCheckOpposition(TileIndex tile, uint &extra);
void GridBuildTownLines(const Town *t, std::vector<std::string> &lines);
void GridOnIndustryMonth(Industry *ind, int powered);

/* grid_weather.cpp */
Fix GridWindFactor();
Fix GridSunFactor();
uint GridWeatherHour();
void GridStartStorm(TileIndex tile, uint8_t radius, uint16_t hours);

#endif /* GRID_SIM_H */
