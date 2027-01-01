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
	uint64_t dynamic_runs = 0; ///< Swing simulations run.
	uint64_t ufls = 0; ///< Under-frequency load shedding events.
	uint64_t collapses = 0; ///< Island collapses caused by instability.
	uint64_t tutorial_steps_done = 0; ///< Tutorial steps completed.
	Fix fuel_delivered = 0; ///< Fuel delivered by vehicles to power stations with a grid plant (tonnes).
	Fix fuel_from_stock = 0; ///< Fuel burnt from delivered stock (tonnes).
	Fix fuel_bought = 0; ///< Fuel bought on the market (tonnes).
};

/** Dynamic stability of a bus after the last event (GUI only). */
struct GridBusStability {
	Fix angle_dev = 0; ///< Largest angle swing relative to the centre of inertia (rad).
	Fix damping = FIX_ONE; ///< Damping ratio estimate of the island.
	Fix nadir = 0; ///< Lowest frequency deviation (Hz).
	bool unstable = false; ///< The island lost stability.
};

/** Summary of the last dynamic event (GUI only). */
struct GridDynamicEvent {
	TileIndex tile = INVALID_TILE; ///< A bus of the affected island.
	Fix nadir = 0; ///< Lowest frequency deviation (Hz).
	Fix zenith = 0; ///< Highest frequency deviation (Hz).
	Fix damping = FIX_ONE; ///< Damping ratio estimate.
	bool unstable = false; ///< The island collapsed.
	bool ufls = false; ///< Load shedding was triggered.
	std::vector<Fix> trace; ///< Sampled frequency deviation (Hz), every 0.5 s.
};

extern std::map<TileIndex, GridBusStability> _grid_stability;
extern GridDynamicEvent _grid_last_event;
extern GridSimStats _grid_stats;

struct Industry;
struct Town;

/* grid_sim.cpp */
extern uint _grid_test_demand_scale;
extern uint _grid_test_rating_divisor;
extern bool _grid_test_hour_log;
void GridSimInitialize();
void GridSimMarkTopologyDirty();
void GridRunHour(uint hour);
Fix GridDemandCurve(uint hour);
Fix GridSolarCurve(uint hour);
Fix GridTownPeakDemand(const Town *town);
bool GridIsPowerStation(const Industry *ind);
bool GridGetBusHour(TileIndex tile, Fix &load, Fix &served, Fix &gen);
std::vector<GridPlantID> GridGetBusPlants(TileIndex tile);
void GridSimForgetPlant(GridPlantID id);
std::vector<TownID> GridGetBusTowns(TileIndex tile);
void GridBuildStructureLines(TileIndex tile, std::vector<std::string> &lines);

/* grid_economy.cpp */
Fix GridMoneyUnit();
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
int GridTownServiceLevel(const Town *t);
uint16_t GridAdjustTownGrowthRate(const Town *t, uint16_t rate);
CommandCost GridCheckOpposition(TileIndex tile, uint &extra);
uint GridTownConcernRadius(const Town *t);
void GridBuildTownLines(const Town *t, std::vector<std::string> &lines);
void GridOnIndustryMonth(Industry *ind, int powered);

/* grid_scenario.cpp */
void GridScenarioHour();
void GridScenarioTopology();
void GridScenarioOnFrequencyEvent(Owner owner);
std::string GridCreateScenario(std::string_view name);
std::string GridTutorialAutoplay();
uint GridTutorialStepCount();

/* grid_weather.cpp */
Fix GridWindFactor();
Fix GridSunFactor();
uint GridWeatherHour();
void GridStartStorm(TileIndex tile, uint8_t radius, uint16_t hours);

#endif /* GRID_SIM_H */
