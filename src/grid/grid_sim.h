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
	uint64_t unit_trips = 0; ///< Forced outages of generating units.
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

/** Electrical state of one bus after the last grid hour (GUI and tests only; derived, not saved, never read by the simulation). */
struct GridProbeBus {
	TileIndex tile = INVALID_TILE; ///< Structure tile of the bus.
	Owner owner = INVALID_OWNER; ///< Owner of the bus.
	uint32_t island = 0; ///< Index into #GridProbeState::islands.
	Fix theta = 0; ///< Voltage phase angle in rad, relative to the reference (slack) bus of the island.
	Fix load = 0; ///< Demand (MW).
	Fix served = 0; ///< Served demand (MW).
	Fix gen = 0; ///< Generation (MW, negative when storage charges).
	Fix injection = 0; ///< Net injection (generation - served - losses) in the flow solve (MW); load shedding after a disturbance is not included.
	Fix loss = 0; ///< Line losses drawn at this bus (half of each of its branches, estimated from the previous hour) (MW).
	std::vector<GridPlantID> plants; ///< Plants connected to this bus.
};

/** Electrical state of one branch (chain of spans between two buses) after the last grid hour (GUI and tests only). */
struct GridProbeBranch {
	uint32_t bus_a = 0; ///< First bus (index into #GridProbeState::buses).
	uint32_t bus_b = 0; ///< Second bus.
	uint32_t length = 0; ///< Length in tiles.
	Fix susceptance = 0; ///< Susceptance in MW/rad.
	Fix phase_shift = 0; ///< Phase shift in rad.
	Fix rating = 0; ///< Thermal limit in MW.
	Fix flow = 0; ///< Flow from bus_a to bus_b in MW, as solved: susceptance * (theta_a - theta_b - phase_shift).
	Fix temperature = 0; ///< Highest conductor heating of its spans (1.0 = heating of a line at its rating).
	bool in_service = false; ///< Whether the branch was in service in the final solve of the hour.
	Fix loss = 0; ///< I^2 R losses at the solved flow (MW).
	std::vector<GridSpanID> spans; ///< Spans of the branch, from bus_a to bus_b.
};

/** Summary of one electrical island after the last grid hour (GUI and tests only). */
struct GridProbeIsland {
	uint32_t slack = 0; ///< Reference (slack) bus of the island, angle 0.
	uint32_t num_buses = 0; ///< Number of buses.
	Fix load = 0; ///< Total demand (MW).
	Fix served = 0; ///< Total served demand (MW).
	Fix gen = 0; ///< Total generation (MW).
	Fix loss = 0; ///< Total line losses (MW).
};

/** Read-only copy of the last hour's electrical solution, for the probe tool, the phase overlay and tests. */
struct GridProbeState {
	std::vector<GridProbeBus> buses; ///< All buses.
	std::vector<GridProbeBranch> branches; ///< All branches.
	std::vector<GridProbeIsland> islands; ///< All islands.
	std::map<TileIndex, uint32_t> bus_of_tile; ///< Bus index of a structure tile.
	uint64_t hour = 0; ///< Value of #GridSimStats::hours when this was recorded (0 = nothing yet).

	const GridProbeBus *FindBus(TileIndex tile) const;
	const GridProbeBranch *FindBranchOfSpan(GridSpanID span) const;
};

extern GridProbeState _grid_probe;
extern std::map<TileIndex, GridBusStability> _grid_stability;
extern GridDynamicEvent _grid_last_event;
extern GridSimStats _grid_stats;

struct Industry;
struct Town;

/* grid_sim.cpp */
extern uint _grid_test_demand_scale;
extern uint _grid_test_rating_divisor;
extern bool _grid_test_outages;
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
TileIndex GridFindPlantSubstation(const GridPlant *p, const std::set<TileIndex> *reach = nullptr);
std::set<TileIndex> GridSubstationsReachingLoad();
bool GridPlantIsStranded(const GridPlant *p, const std::set<TileIndex> *reach = nullptr);
std::vector<TownID> GridGetBusTowns(TileIndex tile);
void GridBuildStructureLines(TileIndex tile, std::vector<std::string> &lines);
void GridBuildRealismOverviewLines(CompanyID company, std::vector<std::string> &lines);

/* grid_economy.cpp */
Fix GridMoneyUnit();
void GridConsumeFuel(GridPlant *p, Fix mw);
void GridAccountBusHour(uint32_t bus, Owner owner, Fix served);
void GridOnMonthEconomy();
void GridAccountUnserved(Owner owner, Fix unserved);
Fix GridGetTariff(CompanyID c);
Fix GridReferencePrice();
GridCompanyState &GridGetCompanyState(CompanyID c);
const GridCompanyState &GridFindCompanyState(CompanyID c);
void GridBuildEconomyLines(CompanyID company, std::vector<std::string> &lines);
void GridOnFuelDelivered(Industry *ind, CargoType cargo, uint amount);
uint GridCompanyMonthTariff(const GridCompanyState &cs);

/** Projection of a tariff for the overview (DECISIONS 88). */
struct GridTariffPreview {
	uint demand_permille = 1000; ///< Demand at the tariff, permille of the demand at the standard price.
	Money sales = 0; ///< Monthly sales at the tariff.
	Money clawback = 0; ///< Monthly clawback above the price cap.
	Money margin = 0; ///< Monthly sales less clawback, fuel and carbon.
	uint growth_factor = 1000; ///< Growth factor of a reliably supplied town (permille of the growth interval).
	uint opposition = 0; ///< Level the price opposition moves to (permille).
};
GridTariffPreview GridPreviewTariff(CompanyID company, uint tariff);
Money GridStationTakeoverPrice(const Industry *ind);
Money GridSubstationTakeoverPrice(TileIndex tile);

/* grid_society.cpp */
void GridOnMonthSociety();
uint GridTownGrowthFactor(const Town *t);
uint GridTownGrowthFactorAt(uint reliability, uint tariff);
uint GridPriceOppositionTarget(uint tariff);
Money GridCommunityFundCost(const Town *t);
int GridTownServiceLevel(const Town *t);
uint16_t GridAdjustTownGrowthRate(const Town *t, uint16_t rate);
CommandCost GridCheckOpposition(TileIndex tile, uint &extra);
uint GridTownConcernRadius(const Town *t);
void GridBuildTownLines(const Town *t, std::vector<std::string> &lines);
uint GridTariffDemandPermille(uint tariff);
uint GridCustomerDemandPermille(CompanyID supplier);

/* grid.cpp */
std::string GridFormatSmallMoney(Fix amount);
std::string GridFormatDamping(Fix damping, bool unstable);

/* grid_scenario.cpp */
void GridScenarioHour();
void GridScenarioTopology();
void GridScenarioOnFrequencyEvent(Owner owner);
std::string GridCreateScenario(std::string_view name);
std::string GridTutorialAutoplay();
uint GridTutorialStepCount();
bool GridTutorialRunning();

/* grid_weather.cpp */
Fix GridWindFactor();
Fix GridSunFactor();
uint GridWeatherHour();
void GridStartStorm(TileIndex tile, uint8_t radius, uint16_t hours);

#endif /* GRID_SIM_H */
