/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_events.h Requests, contracts and events with a choice: the mid-game decisions of a power company. */

#ifndef GRID_EVENTS_H
#define GRID_EVENTS_H

#include "../command_type.h"
#include "../company_type.h"
#include "../economy_type.h"
#include "../tile_type.h"
#include "grid_fixed.h"

struct GridPlant;

/** Kinds of requests and events; the values are saved, so only append. */
enum class GridEventKind : uint8_t {
	ConnectTown, ///< Contract: connect an unsupplied town to the grid by a deadline.
	IndustryLoad, ///< Contract: supply an industry's power demand by a deadline.
	TownReliability, ///< Contract: keep a town at 99 % reliability for 12 months.
	RenewableSubsidy, ///< Contract: build wind or solar capacity by a deadline (subsidy, half paid in advance).
	Interconnector, ///< Contract: build or upgrade an interconnector for a neighbouring utility.
	ColdSnap, ///< Event: a cold snap raises demand; choice: put repair crews on standby.
	HeatWave, ///< Event: a heat wave raises demand; choice: put repair crews on standby.
	FuelShock, ///< Event: a fuel price shock; choice: buy a fixed-price fuel hedge.
	StormSeason, ///< Event: storm season ahead; choice: pay for vegetation management and patrols.
	EmissionStandard, ///< Event: a new emission standard for coal plants; choice: retrofit now or risk a fine.
	End, ///< End marker.
};

/** State of a request or event of one company; the values are saved, so only append. */
enum class GridEventStatus : uint8_t {
	Offered, ///< Waiting for the company's answer.
	Active, ///< Accepted and running until its deadline.
	Fulfilled, ///< Finished: the contract was met (reward paid) or the chosen option ran out.
	Failed, ///< Finished: the contract was missed (penalty charged).
	Declined, ///< Declined by the company (no cost).
	Expired, ///< Not answered in time (treated as declined, no cost).
	Deferred, ///< Emission standard declined: a fine follows at the deadline if coal plants still run.
	End, ///< End marker.
};

/** One request or event offered to one company. */
struct GridEvent {
	uint16_t id = 0; ///< Unique number (for the command and the window).
	GridEventKind kind = GridEventKind::ConnectTown; ///< Kind.
	GridEventStatus status = GridEventStatus::Offered; ///< State.
	CompanyID company = CompanyID::Invalid(); ///< Company it is offered to.
	uint32_t target = UINT32_MAX; ///< Town, industry, fuel or tile, depending on the kind.
	int32_t offered = 0; ///< Economy date of the offer.
	int32_t respond_by = 0; ///< Last economy date to answer; later the offer expires.
	int32_t deadline = 0; ///< Economy date the contract or the chosen option ends.
	int32_t months = 0; ///< Duration in months from the acceptance (0 = fixed deadline).
	Money reward = 0; ///< Paid when the contract is met.
	Money penalty = 0; ///< Charged when the contract is missed (or the deferred fine).
	Money cost = 0; ///< Paid when accepting (negative: an advance paid to the company).
	int32_t amount = 0; ///< Requirement: MW, reliability in permille, interconnector level, ...
	int32_t baseline = 0; ///< Value of the requirement when accepted (e.g. renewable MW already built).
	uint16_t progress = 0; ///< Months of the requirement met so far.
	uint16_t goal = UINT16_MAX; ///< Goal of the accepted contract (UINT16_MAX = none).

	/**
	 * Whether this is still open (offered, running or waiting for a deferred fine).
	 * @return True when not finished.
	 */
	bool IsOpen() const { return this->status == GridEventStatus::Offered || this->status == GridEventStatus::Active || this->status == GridEventStatus::Deferred; }
};

/** Per-company pacing of the offers. */
struct GridEventsCompany {
	int32_t grid_since = 0; ///< Economy date the company first ran a grid that supplies a town (0 = not yet).
	int32_t next_offer = 0; ///< Economy date of the next regular offer.
	uint16_t offers = 0; ///< Offers made to the company so far (all kinds).
};

/** Global state of the events: world events (weather, fuel, rules) and the event random generator. */
struct GridEventsState {
	std::array<uint32_t, 2> random_state = { 0x5EED1E75, 0x0C0FFEE5 }; ///< State of the events' own random generator.
	uint16_t next_id = 1; ///< Number of the next event.
	GridEventKind weather = GridEventKind::End; ///< Cold snap or heat wave announced or running (End = none).
	int32_t weather_start = 0; ///< Economy date the demand spike starts.
	int32_t weather_end = 0; ///< Economy date the demand spike ends (exclusive).
	uint16_t weather_permille = 1000; ///< Demand during the spike, permille of normal.
	uint8_t fuel_step = 0; ///< Historic fuel shocks announced so far.
	uint8_t shock_fuel = 0; ///< Fuel of the current shock (#GridFuel; 0 = none).
	int32_t shock_start = 0; ///< Economy date the fuel shock starts.
	int32_t shock_end = 0; ///< Economy date the fuel shock ends (exclusive).
	uint16_t shock_permille = 1000; ///< Fuel price during the shock, permille of normal.
	uint8_t emission_step = 0; ///< Emission standards announced so far.
};

extern GridEventsState _grid_events_state;
extern std::vector<GridEvent> _grid_events;
extern std::map<CompanyID, GridEventsCompany> _grid_events_companies;

void GridEventsInitialize();
void GridEventsOnMonth();
bool GridEventsEnabled();
Fix GridEventsAdjustDemand(Fix curve);
Fix GridEventsAdjustFuelCost(const GridPlant *p, Fix cost);
bool GridEventsStormHardened(Owner owner);
uint64_t GridEventsHash(uint64_t h);
void GridEventsRegisterConsoleCommands();
GridEvent *GridFindEvent(uint16_t id);
std::string GridEventTitle(const GridEvent &e);
std::string GridEventDetail(const GridEvent &e);
std::string GridEventStatusText(const GridEvent &e);
TileIndex GridEventTile(const GridEvent &e);

CommandCost CmdGridEventRespond(DoCommandFlags flags, uint16_t id, bool accept);

DEF_CMD_TRAIT(Commands::GridEventRespond, CmdGridEventRespond, CommandFlags({}), CommandType::OtherManagement)

/* grid_events_gui.cpp */
void ShowGridContractsWindow();

#endif /* GRID_EVENTS_H */
