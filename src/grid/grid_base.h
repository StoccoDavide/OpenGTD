/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_base.h Persistent power grid entities: line spans and plants. */

#ifndef GRID_BASE_H
#define GRID_BASE_H

#include "../core/pool_type.hpp"
#include "../company_type.h"
#include "../tile_type.h"
#include "../industry_type.h"
#include "../town_type.h"
#include "../economy_type.h"
#include "grid_type.h"
#include "grid_fixed.h"

using GridSpanPool = Pool<GridSpan, GridSpanID, 64>;
extern GridSpanPool _grid_span_pool;

/** One overhead line span between two grid structures (pylons or substations). */
struct GridSpan : GridSpanPool::PoolItem<&_grid_span_pool> {
	TileIndex tile_a = INVALID_TILE; ///< First end (structure tile).
	TileIndex tile_b = INVALID_TILE; ///< Second end (structure tile).
	Owner owner = INVALID_OWNER; ///< Owner of the span.
	GridSpanFlags flags{}; ///< State flags.
	uint16_t reclose_hours = 0; ///< Hours until an automatic reclose after a trip.
	int16_t phase_shift = 0; ///< Phase shift in milliradians (only with #GridSpanFlag::PhaseShifter).
	Fix temperature = 0; ///< Conductor heating, 0 = ambient, #FIX_ONE = trip limit.
	Fix flow = 0; ///< Last computed active power flow from a to b in MW.
	GridLineType line_type = GridLineType::Standard; ///< Type of the line (saved from GridLineTypes; older spans are standard).

	GridSpan(GridSpanID index) : GridSpanPool::PoolItem<&_grid_span_pool>(index) {}
	GridSpan(GridSpanID index, TileIndex a, TileIndex b, Owner owner, GridLineType line_type = GridLineType::Standard) :
		GridSpanPool::PoolItem<&_grid_span_pool>(index), tile_a(a), tile_b(b), owner(owner), line_type(line_type) {}

	uint GetLength() const;
	bool IsInService() const { return !this->flags.Test(GridSpanFlag::Tripped); }

	/**
	 * Get the other end of this span.
	 * @param tile One end.
	 * @return The other end.
	 */
	TileIndex GetOtherEnd(TileIndex tile) const { return tile == this->tile_a ? this->tile_b : this->tile_a; }
	/**
	 * Whether this span ends at the given tile.
	 * @param tile Tile to test.
	 * @return True when tile is one of the ends.
	 */
	bool Touches(TileIndex tile) const { return tile == this->tile_a || tile == this->tile_b; }
};

using GridPlantPool = Pool<GridPlant, GridPlantID, 64>;
extern GridPlantPool _grid_plant_pool;

/** A generator or storage unit connected to the grid. */
struct GridPlant : GridPlantPool::PoolItem<&_grid_plant_pool> {
	GridPlantKind kind = GridPlantKind::Thermal; ///< Kind of plant (simulation class and statistics bucket).
	GridPlantType type = GridPlantType::IndustryThermal; ///< Technology of the plant (see grid_plant_types.h).
	Owner owner = INVALID_OWNER; ///< Owner (company whose grid it feeds).
	TileIndex tile = INVALID_TILE; ///< Object tile (renewables, batteries) or industry location (thermal).
	IndustryID industry = IndustryID::Invalid(); ///< Industry of a thermal plant.
	Fix fuel = 0; ///< Fuel stock in tonnes (thermal).
	Fix soc = 0; ///< State of charge in MWh (battery, pumped hydro) or water left today in MWh (hydro).
	Fix output = 0; ///< Output of the last hour in MW (negative = charging).
	Fix gov_gain = 0; ///< Governor gain in MW per Hz of frequency deviation (thermal).
	uint8_t gov_delay = 0; ///< Governor delay in tenths of a second (thermal).
	uint16_t outage_hours = 0; ///< Hours until a unit out of service (forced outage or maintenance) is back; 0 = all units available.
	bool outage_planned = false; ///< The unit out of service is in planned maintenance (not a forced outage).
	int32_t maint_year = 0; ///< Economy year of the last planned maintenance (0 = not known yet, set at the next grid hour).

	GridPlant(GridPlantID index) : GridPlantPool::PoolItem<&_grid_plant_pool>(index) {}
	GridPlant(GridPlantID index, GridPlantKind kind, Owner owner, TileIndex tile, IndustryID industry) :
		GridPlantPool::PoolItem<&_grid_plant_pool>(index), kind(kind), owner(owner), tile(tile), industry(industry) {}

	Fix GetCapacity() const;
	Fix GetEnergyCapacity() const;

	/**
	 * Whether this plant is a power station industry of the map (not built by a player).
	 * @return True for taken over power station industries.
	 */
	bool IsIndustryPlant() const { return this->type == GridPlantType::IndustryThermal; }
};

/** Per-town grid statistics. */
struct GridTownState {
	CompanyID supplier = INVALID_OWNER; ///< Company whose substation serves the town, or INVALID_OWNER.
	Fix demand = 0; ///< Demand in the last hour (MW).
	Fix served = 0; ///< Served load in the last hour (MW).
	Fix month_demand = 0; ///< Energy demanded this month (MWh).
	Fix month_served = 0; ///< Energy served this month (MWh).
	uint16_t month_blackout_hours = 0; ///< Hours with less than 90% served this month.
	uint16_t last_reliability = 1000; ///< Served energy share of the last month, permille.
	uint16_t last_blackout_hours = 0; ///< Blackout hours of the last month.
	uint16_t opposition = 0; ///< Public opposition, permille.
	uint16_t opp_pylons = 0; ///< Opposition caused by nearby pylons and lines, permille.
	uint16_t opp_pollution = 0; ///< Opposition caused by pollution of nearby thermal plants, permille.
	uint16_t opp_blackouts = 0; ///< Opposition caused by blackouts, permille.
	uint16_t opp_price = 0; ///< Opposition caused by the electricity price, permille (smoothed over the months).
	uint8_t poor_months = 0; ///< Months in a row with very poor supply (the town declines after #GRID_TOWN_DECLINE_MONTHS).
	uint16_t goodwill = 0; ///< Goodwill earned by reliable and fairly priced supply, subtracted from the opposition (permille).
	uint16_t fund = 0; ///< Relief of a community fund still in effect, subtracted from the opposition (permille, fades monthly).
	uint8_t fund_cooldown = 0; ///< Months before the town accepts another community fund.
};

/** Scenario running in this game. */
enum class GridScenario : uint8_t {
	None, ///< Free play.
	Tutorial, ///< Tutorial with goals.
	WeakRegion, ///< Weak and unstable remote region.
	TutorialStability, ///< Tutorial "Stability and governors".
	TutorialEconomy, ///< Tutorial "Economy and public opinion".
};

/** Global grid state that must be saved for deterministic continuation. */
struct GridGlobalState {
	uint8_t last_hour = 0xFF; ///< Hour of the last grid step (0xFF = none yet).
	uint16_t wind = 400; ///< Wind speed in permille of the turbine rated speed.
	uint16_t cloud = 300; ///< Cloud cover in permille.
	uint16_t storm_hours = 0; ///< Remaining hours of the current storm (0 = no storm).
	TileIndex storm_tile = INVALID_TILE; ///< Centre of the current storm.
	uint8_t storm_radius = 0; ///< Radius of the current storm in tiles.
	std::array<uint32_t, 2> random_state = { 0x2545F491, 0x6C8E9CF5 }; ///< State of the grid's own random generator.
	GridScenario scenario = GridScenario::None; ///< Scenario of this game.
	uint8_t tutorial_step = 0; ///< Current tutorial step.
	uint16_t tutorial_goal = 0xFFFF; ///< Goal of the current tutorial step (0xFFFF = not created yet).
	TownID tutorial_town = TownID::Invalid(); ///< Town of the scenario.
	IndustryID tutorial_station = IndustryID::Invalid(); ///< Power station of the scenario.
	int32_t tutorial_since = 0; ///< Economy date the current step started.
	uint8_t weak_governor = 0; ///< Weak region: governor detuning still to be applied.
	TownID tutorial_town2 = TownID::Invalid(); ///< Second town of a tutorial (economy tutorial).
	uint8_t carbon_step = 0; ///< Number of CO2 targets announced so far.
	uint8_t carbon_news = 0; ///< Carbon price announcements made so far.
	uint8_t regulator_step = 0; ///< Reliability standards announced so far.
	std::array<uint8_t, 3> league_tables = { 0xFF, 0xFF, 0xFF }; ///< League tables of the sandbox scores (value, reliability, town growth); 0xFF = none.
};

uint32_t GridRandom(uint32_t limit);
bool GridChance(uint32_t a, uint32_t b);

/** Categories of the grid ledger. */
enum class GridLedger : uint8_t {
	Sales, ///< Electricity sales (negative = income).
	Fuel, ///< Bought fuel.
	Maintenance, ///< Maintenance of structures, lines and plants.
	Penalties, ///< Penalties for unserved demand.
	Carbon, ///< Carbon price of the CO2 emitted.
	Regulator, ///< Fines (positive) and bonuses (negative) of the reliability regulator.
	Contracts, ///< Rewards (negative), penalties and option prices (positive) of requests and events.
	End, ///< End marker.
};

/** Per-company grid economy. */
static constexpr uint GRID_STATS_MONTHS = 24; ///< Months of grid statistics kept per company.

/** Grid statistics of a company for one month. */
struct GridMonthStats {
	Fix demand = 0; ///< Energy demanded at the company's substations (MWh).
	Fix served = 0; ///< Energy served at the company's substations (MWh).
	std::array<Fix, to_underlying(GridPlantKind::End)> generation{}; ///< Energy generated per plant kind (MWh; batteries: discharged energy).
	Fix nadir = 0; ///< Lowest frequency deviation of the month's dynamic events (Hz, 0 = no event).
	Money income = 0; ///< Electricity sales.
	Money costs = 0; ///< Fuel, maintenance and penalties.
	uint32_t population = 0; ///< Population of the towns supplied at the end of the month.
	uint32_t houses = 0; ///< Houses of the towns supplied at the end of the month.
	Fix co2 = 0; ///< CO2 emitted by the company's plants (t).
	uint16_t saidi = 0; ///< Blackout minutes per supplied inhabitant (population weighted town blackout hours).
	uint16_t ufls = 0; ///< Under-frequency load shedding events.
	uint16_t collapses = 0; ///< Island collapses.
	Fix losses = 0; ///< Energy lost in the lines of the company's grid (MWh); bought as generation, so its cost is in the fuel.
	uint16_t unit_trips = 0; ///< Forced outages of the company's generating units.
	Fix unserved = 0; ///< Energy not supplied to connected towns (MWh, the energy the company compensates).
	Fix excused = 0; ///< Energy shed after single unit trips the grid covered (N-1), which the regulator excuses (MWh).
	uint16_t excused_events = 0; ///< Load shedding events after single unit trips the grid covered (N-1), excused by the regulator.
	Fix reserve = 0; ///< Firm capacity above the peak demand the capacity payment was paid for (MW).
	Money capacity_payment = 0; ///< Capacity payment for the reserve (booked as a regulator bonus).
	uint16_t tariff = 0; ///< Average tariff of the month in percent (0 = not recorded).
};

/** State of the supply licence of a company. */
enum class GridLicence : uint8_t {
	Held, ///< The company holds its licence.
	RevokedInsolvent, ///< Revoked: the company stayed insolvent.
	RevokedUnreliable, ///< Revoked: the supply stayed unreliable.
};

struct GridCompanyState {
	uint16_t tariff = 100; ///< Electricity tariff in percent of the standard price.
	uint32_t tariff_sum = 0; ///< Sum of the daily tariffs of this month (percent times days).
	uint8_t tariff_days = 0; ///< Days summed in #tariff_sum.
	uint16_t avg_tariff = 100; ///< Average tariff of the last month: customers and the regulator judge the price by it.
	uint8_t licence_strikes = 0; ///< Months the supply fell short of the licence standard (decays in good months).
	GridLicence licence = GridLicence::Held; ///< State of the supply licence.
	std::array<Fix, to_underlying(GridLedger::End)> pending{}; ///< Accumulated, not yet booked amounts (positive = cost).
	std::array<Money, to_underlying(GridLedger::End)> month_money{}; ///< Booked this month (positive = cost).
	std::array<Money, to_underlying(GridLedger::End)> last_money{}; ///< Booked last month.
	Fix month_energy = 0; ///< Energy sold this month (MWh).
	Fix last_energy = 0; ///< Energy sold last month (MWh).
	GridMonthStats cur_stats{}; ///< Statistics of the current month.
	std::array<GridMonthStats, GRID_STATS_MONTHS> old_stats{}; ///< Statistics of the past months, newest first.
	uint8_t num_old_stats = 0; ///< Number of valid entries in #old_stats.
	int8_t regulator_verdict = 0; ///< Last verdict of the regulator: -1 fined, 0 neutral or not evaluated, 1 rewarded.
	uint16_t carbon_goal = 0xFFFF; ///< Goal of the current CO2 target (0xFFFF = none).
	uint16_t tariff_months = 0; ///< Months summed in #tariff_months_sum since the last licence review.
	uint32_t tariff_months_sum = 0; ///< Sum of the monthly average tariffs since the last licence review (percent times months).
	uint8_t cap_cut = 0; ///< Cut of the price cap (percentage points) imposed at the last licence review for high prices.
};

/** Per-industry power supply statistics. */
struct GridIndustryState {
	Fix month_demand = 0; ///< Energy demanded this month (MWh).
	Fix month_served = 0; ///< Energy served this month (MWh).
	CompanyID supplier = INVALID_OWNER; ///< Company whose substation supplies the industry, or INVALID_OWNER.
	int16_t last_powered = -1; ///< Served energy share of the last month in permille, -1 = not connected.
	uint16_t power_factor = 1000; ///< Production factor caused by the power supply, permille.
};

extern std::map<TownID, GridTownState> _grid_towns;
extern std::map<IndustryID, GridIndustryState> _grid_industries;
extern std::map<CompanyID, GridCompanyState> _grid_companies;
extern GridGlobalState _grid_state;

#endif /* GRID_BASE_H */
