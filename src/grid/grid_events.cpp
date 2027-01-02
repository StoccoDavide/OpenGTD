/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_events.cpp Requests, contracts and events with a choice (see DECISIONS.md, decision 85).
 *
 * Every few game months a company that runs a grid gets an offer it must answer in the Contracts
 * window: a contract (connect a town, supply an industry, keep a town reliable, build subsidised
 * renewables, build an interconnector for a neighbour) with a deadline, a reward and a penalty, or
 * a choice in front of an event (cold snap or heat wave, fuel price shock, storm season, emission
 * standard). An offer changes nothing until it is accepted; an offer not answered in time lapses
 * like a declined one.
 *
 * Everything is game state: it is saved (chunk GEVT), changed only by the monthly and daily timers
 * and by #CmdGridEventRespond, and draws only from the events' own random generator, so the grid's
 * weather and outages do not change when events are on or off.
 */

#include "../stdafx.h"
#include "../company_base.h"
#include "../company_func.h"
#include "../command_func.h"
#include "../console_func.h"
#include "../console_internal.h"
#include "../core/string_consumer.hpp"
#include "../core/backup_type.hpp"
#include "../core/random_func.hpp"
#include "../goal_base.h"
#include "../goal_cmd.h"
#include "../industry.h"
#include "../map_func.h"
#include "../object_base.h"
#include "../openttd.h"
#include "../settings_type.h"
#include "../strings_func.h"
#include "../tile_map.h"
#include "../town.h"
#include "../window_func.h"
#include "../timer/timer.h"
#include "../timer/timer_game_calendar.h"
#include "../timer/timer_game_economy.h"
#include "grid.h"
#include "grid_sim.h"
#include "grid_console.h"
#include "grid_demand.h"
#include "grid_news.h"
#include "grid_events.h"
#include "grid_interconnector.h"
#include "grid_plant_types.h"
#include "grid_prices.h"

#include "../table/strings.h"

#include "../safeguards.h"

GridEventsState _grid_events_state;
std::vector<GridEvent> _grid_events;
std::map<CompanyID, GridEventsCompany> _grid_events_companies;

static constexpr int32_t GRID_EVENTS_RESPOND_DAYS = 60; ///< Days to answer an offer.
static constexpr int32_t GRID_EVENTS_FIRST_OFFER_DAYS = 120; ///< Earliest first offer after a company's grid first supplies a town (plus up to 60 days).
static constexpr int32_t GRID_EVENTS_INTERVAL_DAYS = 90; ///< Shortest interval between regular offers (plus up to 90 days, less for large grids).
static constexpr int32_t GRID_EVENTS_WORLD_GRACE_DAYS = 365; ///< World events (weather, standards) wait until a grid is this old.
static constexpr int32_t GRID_EVENTS_FUEL_CONTRACT_DAYS = 3 * 365; ///< A new company buys its fuel on long-term contracts: fuel shocks do not reach it before its grid is this old.
static constexpr uint GRID_EVENTS_MAX_OPEN = 4; ///< Open offers and contracts of a company at most; further regular offers wait.
static constexpr uint GRID_EVENTS_HISTORY = 12; ///< Finished events kept per company for the window.
static constexpr uint16_t GRID_EVENTS_SERVED = 900; ///< Served share (permille) that counts as "supplied" for the connection contracts.
static constexpr uint16_t GRID_EVENTS_RELIABLE = 990; ///< Monthly reliability (permille) of the reliability contract.
static constexpr uint16_t GRID_EVENTS_STANDBY_REPAIR_HOURS = 12; ///< Longest repair of a failed unit with standby crews.

/**
 * Draw from the events' own random generator (saved with the events, separate from the grid's
 * generator so that the weather and outages of a game do not depend on the events).
 * @param limit Exclusive upper bound.
 * @return Value in [0, limit).
 */
static uint32_t GridEventRandom(uint32_t limit)
{
	Randomizer r;
	r.state[0] = _grid_events_state.random_state[0];
	r.state[1] = _grid_events_state.random_state[1];
	uint32_t v = r.Next(limit);
	_grid_events_state.random_state[0] = r.state[0];
	_grid_events_state.random_state[1] = r.state[1];
	return v;
}

/** Reset all events for a new game or before loading one (older saves have no events). */
void GridEventsInitialize()
{
	_grid_events_state = {};
	_grid_events_state.random_state[0] ^= _settings_game.game_creation.generation_seed;
	_grid_events.clear();
	_grid_events_companies.clear();
}

/**
 * Whether new requests and events are made in this game: free play with the setting on (never in
 * the tutorials and scenarios, nor in the title game).
 * @return True when offers are made.
 */
bool GridEventsEnabled()
{
	return _settings_game.economy.grid_events && _grid_state.scenario == GridScenario::None && _game_mode == GameMode::Normal;
}

/**
 * Days of a number of months (for deadlines).
 * @param months Months.
 * @return Days.
 */
static int32_t GridEventsDays(int32_t months)
{
	return months * 365 / 12;
}

/**
 * Today's economy date as a number.
 * @return Date.
 */
static int32_t GridEventsToday()
{
	return TimerGameEconomy::date.base();
}

/**
 * Find an event by its number.
 * @param id Number.
 * @return The event, or nullptr.
 */
GridEvent *GridFindEvent(uint16_t id)
{
	for (GridEvent &e : _grid_events) {
		if (e.id == id) return &e;
	}
	return nullptr;
}

/**
 * Substations of a company.
 * @param c Company.
 * @return Their tiles.
 */
static std::vector<TileIndex> GridEventsSubstations(CompanyID c)
{
	std::vector<TileIndex> tiles;
	for (const Object *o : Object::Iterate()) {
		if (o->type == OBJECT_SUBSTATION && GetTileOwner(o->location.tile) == c) tiles.push_back(o->location.tile);
	}
	return tiles;
}

/**
 * Distance from a tile to the closest of some substations.
 * @param tiles Substations.
 * @param tile Tile.
 * @return Distance in tiles (UINT_MAX without substations).
 */
static uint GridEventsDistance(const std::vector<TileIndex> &tiles, TileIndex tile)
{
	uint best = UINT_MAX;
	for (TileIndex t : tiles) best = std::min(best, DistanceManhattan(t, tile));
	return best;
}

/**
 * Number of towns a company supplies.
 * @param c Company.
 * @return Towns.
 */
static uint GridEventsSuppliedTowns(CompanyID c)
{
	uint n = 0;
	for (const auto &[tid, ts] : _grid_towns) {
		if (ts.supplier == c && Town::IsValidID(tid)) n++;
	}
	return n;
}

/**
 * Whether a company runs a grid that can be offered requests: it owns a substation and supplies a town.
 * @param c Company.
 * @return True when it qualifies.
 */
static bool GridEventsQualifies(CompanyID c)
{
	if (!Company::IsValidID(c) || GridFindCompanyState(c).licence != GridLicence::Held) return false;
	if (GridEventsSuppliedTowns(c) == 0) return false;
	return !GridEventsSubstations(c).empty();
}

/**
 * Money scale of the offers of a company: its average monthly electricity sales over the last
 * year, at least the price of a substation (so small and new grids get worthwhile offers, and
 * the prices follow inflation).
 * @param c Company.
 * @return Money.
 */
static Money GridEventsBaseMoney(CompanyID c)
{
	const GridCompanyState &cs = GridFindCompanyState(c);
	Money income = 0;
	uint n = std::min<uint>(12, cs.num_old_stats);
	for (uint i = 0; i < n; i++) income += cs.old_stats[i].income;
	if (n > 0) income /= n;
	return std::max<Money>(GridGetStructureBuildCost(OBJECT_SUBSTATION), income);
}

/**
 * Capacity of a company's plants of some technologies.
 * @param c Company.
 * @param pred Which plants count.
 * @return Capacity in MW.
 */
template <typename T>
static int32_t GridEventsCapacity(CompanyID c, T pred)
{
	Fix mw = 0;
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (p->owner == c && pred(p)) mw += p->GetCapacity();
	}
	return static_cast<int32_t>(FixToInt(mw));
}

/**
 * Fuel of a plant for the fuel price shocks (map power stations burn coal).
 * @param p Plant.
 * @return Fuel.
 */
static GridFuel GridEventsPlantFuel(const GridPlant *p)
{
	return p->IsIndustryPlant() ? GridFuel::Coal : GetGridPlantTypeInfo(p->type).fuel;
}

/**
 * Whether a plant burns coal (for the emission standards).
 * @param p Plant.
 * @return True for coal plants and the map power stations.
 */
static bool GridEventsIsCoal(const GridPlant *p)
{
	return p->type == GridPlantType::Coal || p->type == GridPlantType::IndustryThermal;
}

/**
 * Wind and solar capacity of a company.
 * @param c Company.
 * @return MW.
 */
static int32_t GridEventsRenewableMW(CompanyID c)
{
	return GridEventsCapacity(c, [](const GridPlant *p) { return p->kind == GridPlantKind::Wind || p->kind == GridPlantKind::Solar; });
}

/**
 * Sum of the interconnector levels of a company.
 * @param c Company.
 * @return Levels.
 */
static int32_t GridEventsInterconnectorLevels(CompanyID c)
{
	int32_t levels = 0;
	for (const auto &[tile, ic] : _grid_interconnectors) {
		if (ic.owner == c) levels += ic.level;
	}
	return levels;
}

/**
 * Whether another open event of the company already concerns a target.
 * @param c Company.
 * @param kind Kind.
 * @param target Target.
 * @return True when taken.
 */
static bool GridEventsTargetTaken(CompanyID c, GridEventKind kind, uint32_t target)
{
	for (const GridEvent &e : _grid_events) {
		if (e.company != c || e.kind != kind || e.target != target) continue;
		/* Open, or offered less than a year ago: ask about something else. */
		if (e.IsOpen() || GridEventsToday() - e.offered < 365) return true;
	}
	return false;
}

/**
 * Whether the company has an open event of a kind.
 * @param c Company.
 * @param kind Kind.
 * @return True when there is one.
 */
static bool GridEventsHasOpen(CompanyID c, GridEventKind kind)
{
	for (const GridEvent &e : _grid_events) {
		if (e.company == c && e.kind == kind && e.IsOpen()) return true;
	}
	return false;
}

/**
 * Pick one of the first few candidates (sorted by preference).
 * @param candidates Candidates.
 * @return The chosen one.
 */
template <typename T>
static const T &GridEventsPick(const std::vector<T> &candidates)
{
	return candidates[GridEventRandom(static_cast<uint32_t>(std::min<size_t>(3, candidates.size())))];
}

/**
 * Fill a contract: connect an unsupplied town close to the grid.
 * @param c Company.
 * @param e Event to fill.
 * @return False when there is no such town.
 */
static bool GridEventsMakeConnectTown(CompanyID c, GridEvent &e)
{
	std::vector<TileIndex> subs = GridEventsSubstations(c);
	std::vector<std::pair<uint, TownID>> candidates;
	for (const Town *t : Town::Iterate()) {
		if (t->cache.population < 150) continue;
		auto it = _grid_towns.find(t->index);
		if (it != _grid_towns.end() && Company::IsValidID(it->second.supplier)) continue;
		uint d = GridEventsDistance(subs, t->xy);
		if (d > 64 || GridEventsTargetTaken(c, e.kind, t->index.base())) continue;
		candidates.emplace_back(d, t->index);
	}
	if (candidates.empty()) return false;
	std::sort(candidates.begin(), candidates.end());
	const auto &[d, town] = GridEventsPick(candidates);
	Money base = GridEventsBaseMoney(c);
	e.target = town.base();
	e.amount = GRID_EVENTS_SERVED;
	e.months = 12 + static_cast<int32_t>(GridEventRandom(7));
	e.reward = base * 2 + GridGetLineBuildCost(d) / 2;
	e.penalty = e.reward / 4;
	return true;
}

/**
 * Fill a contract: supply the power demand of an industry close to the grid.
 * @param c Company.
 * @param e Event to fill.
 * @return False when there is no such industry.
 */
static bool GridEventsMakeIndustryLoad(CompanyID c, GridEvent &e)
{
	std::vector<TileIndex> subs = GridEventsSubstations(c);
	std::vector<std::pair<uint, IndustryID>> candidates;
	for (const Industry *ind : Industry::Iterate()) {
		if (GridIsPowerStation(ind) || GridIndustryDemandNow(ind) < FIX_ONE) continue;
		auto it = _grid_industries.find(ind->index);
		if (it != _grid_industries.end() && it->second.supplier == c && it->second.last_powered >= GRID_EVENTS_SERVED) continue;
		uint d = GridEventsDistance(subs, ind->location.tile);
		if (d > 48 || GridEventsTargetTaken(c, e.kind, ind->index.base())) continue;
		candidates.emplace_back(d, ind->index);
	}
	if (candidates.empty()) return false;
	std::sort(candidates.begin(), candidates.end());
	const auto &[d, industry] = GridEventsPick(candidates);
	e.target = industry.base();
	e.amount = std::max<int32_t>(1, static_cast<int32_t>(FixToInt(GridIndustryDemandNow(Industry::Get(industry)))));
	e.months = 12 + static_cast<int32_t>(GridEventRandom(7));
	e.reward = GridEventsBaseMoney(c) * 3 + GridGetLineBuildCost(d) / 2;
	e.penalty = e.reward / 4;
	return true;
}

/**
 * Fill a contract: keep a supplied town reliable for a year.
 * @param c Company.
 * @param e Event to fill.
 * @return False when no town is reliable enough to ask.
 */
static bool GridEventsMakeTownReliability(CompanyID c, GridEvent &e)
{
	std::vector<std::pair<uint32_t, TownID>> candidates;
	for (const auto &[tid, ts] : _grid_towns) {
		const Town *t = Town::GetIfValid(tid);
		if (t == nullptr || ts.supplier != c || t->cache.population < 300 || ts.last_reliability < 950) continue;
		if (GridEventsTargetTaken(c, e.kind, tid.base())) continue;
		candidates.emplace_back(UINT32_MAX - t->cache.population, tid); // largest first
	}
	if (candidates.empty()) return false;
	std::sort(candidates.begin(), candidates.end());
	Money base = GridEventsBaseMoney(c);
	e.target = GridEventsPick(candidates).second.base();
	e.amount = GRID_EVENTS_RELIABLE;
	e.months = 12;
	e.reward = base * 3;
	e.penalty = base / 2;
	return true;
}

/**
 * Fill a contract: the government subsidises new wind or solar capacity, half in advance.
 * @param c Company.
 * @param e Event to fill.
 * @return False before wind or solar are available, or with a subsidy running.
 */
static bool GridEventsMakeRenewableSubsidy(CompanyID c, GridEvent &e)
{
	if (!GridIsPlantTypeAvailable(GridPlantType::Wind) && !GridIsPlantTypeAvailable(GridPlantType::Solar)) return false;
	if (GridEventsHasOpen(c, e.kind)) return false;
	int32_t firm = GridEventsCapacity(c, [](const GridPlant *p) { return p->kind == GridPlantKind::Thermal; });
	e.amount = std::max<int32_t>(10, (firm / 10 + 4) / 5 * 5);
	e.months = 24;
	const GridPlantTypeInfo &wind = GetGridPlantTypeInfo(GridPlantType::Wind);
	Money per_mw = GridPlantBuildCost(GridPlantType::Wind) / std::max<uint16_t>(1, wind.capacity);
	Money subsidy = per_mw * e.amount * 2 / 5;
	e.cost = -(subsidy / 2); // advance
	e.reward = subsidy - subsidy / 2;
	e.penalty = subsidy / 2 + subsidy / 20; // the advance plus 10 %
	return true;
}

/**
 * Fill a contract: a neighbouring utility pays for interconnector capacity.
 * @param c Company.
 * @param e Event to fill.
 * @return False without a substation near the map edge or room to upgrade.
 */
static bool GridEventsMakeInterconnector(CompanyID c, GridEvent &e)
{
	if (TimerGameCalendar::year.base() < 1960 || GridEventsHasOpen(c, e.kind)) return false;
	bool room = false;
	for (TileIndex t : GridEventsSubstations(c)) {
		if (DistanceFromEdge(t) > GRID_INTERCONNECTOR_EDGE_DISTANCE) continue;
		auto it = _grid_interconnectors.find(t);
		if (it == _grid_interconnectors.end() || it->second.level < GRID_INTERCONNECTOR_MAX_LEVEL) {
			room = true;
			e.target = t.base();
			break;
		}
	}
	if (!room) return false;
	e.amount = GridEventsInterconnectorLevels(c) + 1;
	e.months = 12;
	e.reward = GridInterconnectorBuildCost(0, 1) * 3 / 5 + GridEventsBaseMoney(c);
	e.penalty = e.reward / 4;
	return true;
}

/**
 * Fill an event: storm season ahead, pay for vegetation management and patrols.
 * @param c Company.
 * @param e Event to fill.
 * @return False outside the autumn or for a small grid.
 */
static bool GridEventsMakeStormSeason(CompanyID c, GridEvent &e)
{
	uint month = TimerGameEconomy::month;
	if (month != 8 && month != 9) return false; // September and October
	if (GridEventsHasOpen(c, e.kind)) return false;
	uint spans = 0;
	for (const GridSpan *s : GridSpan::Iterate()) {
		if (s->owner == c) spans++;
	}
	if (spans < 8) return false;
	e.months = 5;
	e.cost = std::max<Money>(GridEventsBaseMoney(c) / 5, GridGetLineBuildCost(1) * spans / 20);
	return true;
}

/**
 * Add a new offer to a company and tell it.
 * @param e The offer (kind, company and terms filled in).
 */
static void GridEventsAddOffer(GridEvent &e)
{
	const int32_t today = GridEventsToday();
	e.id = _grid_events_state.next_id++;
	if (_grid_events_state.next_id == 0) _grid_events_state.next_id = 1;
	e.status = GridEventStatus::Offered;
	e.offered = today;
	if (e.respond_by == 0) e.respond_by = today + GRID_EVENTS_RESPOND_DAYS;
	if (e.deadline == 0) e.deadline = e.respond_by + GridEventsDays(e.months);
	_grid_events.push_back(e);
	_grid_events_companies[e.company].offers++;
	GridNewsOnContractOffer(e.company, GridEventTitle(e), e.respond_by, GridEventTile(e));
	InvalidateWindowClassesData(WindowClass::GridContracts);
}

/**
 * Make a regular offer to a company: one of the contract kinds that has a target now.
 * @param c Company.
 * @param kind Kind to offer, or End for a random one.
 * @return True when an offer was made.
 */
static bool GridEventsOffer(CompanyID c, GridEventKind kind)
{
	static const GridEventKind regular[] = {
		GridEventKind::ConnectTown, GridEventKind::IndustryLoad, GridEventKind::TownReliability,
		GridEventKind::RenewableSubsidy, GridEventKind::Interconnector, GridEventKind::StormSeason,
	};
	std::vector<GridEventKind> order;
	if (kind != GridEventKind::End) {
		order.push_back(kind);
	} else {
		order.assign(std::begin(regular), std::end(regular));
	}
	/* Fill every kind that has a target now, then pick one of them at random. */
	std::vector<GridEvent> candidates;
	for (GridEventKind k : order) {
		GridEvent e;
		e.kind = k;
		e.company = c;
		bool ok = false;
		switch (k) {
			case GridEventKind::ConnectTown: ok = GridEventsMakeConnectTown(c, e); break;
			case GridEventKind::IndustryLoad: ok = GridEventsMakeIndustryLoad(c, e); break;
			case GridEventKind::TownReliability: ok = GridEventsMakeTownReliability(c, e); break;
			case GridEventKind::RenewableSubsidy: ok = GridEventsMakeRenewableSubsidy(c, e); break;
			case GridEventKind::Interconnector: ok = GridEventsMakeInterconnector(c, e); break;
			case GridEventKind::StormSeason: ok = GridEventsMakeStormSeason(c, e); break;
			default: break;
		}
		if (ok) candidates.push_back(e);
	}
	if (candidates.empty()) return false;
	GridEventsAddOffer(candidates[GridEventRandom(static_cast<uint32_t>(candidates.size()))]);
	return true;
}

/**
 * Book an amount of a company's contracts in the grid ledger (settled with the daily bookings).
 * @param c Company.
 * @param amount Amount; positive = cost, negative = income.
 */
static void GridEventsBook(CompanyID c, Money amount)
{
	if (amount == 0 || !Company::IsValidID(c)) return;
	GridGetCompanyState(c).pending[to_underlying(GridLedger::Contracts)] += FixFromInt(amount);
}

/**
 * Run a deity command for a goal.
 * @param f The command call.
 */
template <typename F>
static void GridEventsGoalCommand(F f)
{
	Backup<CompanyID> cur_company(_current_company, OWNER_DEITY);
	f();
	cur_company.Restore();
}

/**
 * Whether an event has a goal in the Goals list while it runs.
 * @param kind Kind.
 * @return True for the contracts.
 */
static bool GridEventsHasGoal(GridEventKind kind)
{
	return kind <= GridEventKind::Interconnector;
}

/**
 * Create the goal of an accepted contract.
 * @param e Contract.
 */
static void GridEventsCreateGoal(GridEvent &e)
{
	if (!GridEventsHasGoal(e.kind) || e.goal != UINT16_MAX) return;
	GoalType type = GoalType::None;
	GoalTypeID dest = 0;
	EncodedString text;
	switch (e.kind) {
		case GridEventKind::ConnectTown:
			type = GoalType::Town;
			dest = e.target;
			text = GetEncodedString(STR_GRID_EVENT_GOAL_CONNECT_TOWN, TownID(e.target), e.deadline);
			break;
		case GridEventKind::IndustryLoad:
			type = GoalType::Industry;
			dest = e.target;
			text = GetEncodedString(STR_GRID_EVENT_GOAL_INDUSTRY_LOAD, e.amount, IndustryID(e.target), e.deadline);
			break;
		case GridEventKind::TownReliability:
			type = GoalType::Town;
			dest = e.target;
			text = GetEncodedString(STR_GRID_EVENT_GOAL_TOWN_RELIABILITY, TownID(e.target), e.deadline);
			break;
		case GridEventKind::RenewableSubsidy:
			text = GetEncodedString(STR_GRID_EVENT_GOAL_RENEWABLE_SUBSIDY, e.amount, e.deadline);
			break;
		case GridEventKind::Interconnector:
			type = GoalType::Tile;
			dest = e.target;
			text = GetEncodedString(STR_GRID_EVENT_GOAL_INTERCONNECTOR, e.amount, e.deadline);
			break;
		default: return;
	}
	GridEventsGoalCommand([&]() {
		auto [ret, goal] = Command<Commands::CreateGoal>::Do(DoCommandFlag::Execute, e.company, type, dest, text);
		e.goal = ret.Succeeded() ? goal.base() : UINT16_MAX;
	});
}

/**
 * Set the progress text of a contract's goal.
 * @param e Contract.
 * @param text Progress.
 */
static void GridEventsGoalProgress(const GridEvent &e, const EncodedString &text)
{
	if (e.goal == UINT16_MAX || !Goal::IsValidID(GoalID(e.goal))) return;
	GridEventsGoalCommand([&]() { Command<Commands::SetGoalProgress>::Do(DoCommandFlag::Execute, GoalID(e.goal), text); });
}

/**
 * Finish an event.
 * @param e Event.
 * @param status Final state.
 */
static void GridEventsFinish(GridEvent &e, GridEventStatus status)
{
	if (e.status == GridEventStatus::Active || e.status == GridEventStatus::Deferred) {
		if (status == GridEventStatus::Fulfilled && e.reward != 0) GridEventsBook(e.company, -e.reward);
		if (status == GridEventStatus::Failed && e.penalty != 0) GridEventsBook(e.company, e.penalty);
		if (GridEventsHasGoal(e.kind) && (status == GridEventStatus::Fulfilled || status == GridEventStatus::Failed)) {
			GridNewsOnContractResult(e.company, GridEventTitle(e), status == GridEventStatus::Fulfilled ? e.reward : e.penalty, status == GridEventStatus::Fulfilled, GridEventTile(e));
		}
	}
	if (e.goal != UINT16_MAX && Goal::IsValidID(GoalID(e.goal))) {
		if (status == GridEventStatus::Fulfilled) {
			GridEventsGoalCommand([&]() { Command<Commands::SetGoalCompleted>::Do(DoCommandFlag::Execute, GoalID(e.goal), true); });
		} else {
			GridEventsGoalCommand([&]() { Command<Commands::RemoveGoal>::Do(DoCommandFlag::Execute, GoalID(e.goal)); });
			e.goal = UINT16_MAX;
		}
	}
	e.status = status;
	InvalidateWindowClassesData(WindowClass::GridContracts);
}

/**
 * Monthly check of an accepted contract: progress, success at the requirement, failure at the deadline.
 * @param e Contract.
 */
static void GridEventsCheckContract(GridEvent &e)
{
	const int32_t today = GridEventsToday();
	bool met = false;
	bool broken = false;
	switch (e.kind) {
		case GridEventKind::ConnectTown: {
			auto it = _grid_towns.find(TownID(e.target));
			if (!Town::IsValidID(TownID(e.target))) {
				broken = true; // the town is gone: nobody to pay
				break;
			}
			int served = it == _grid_towns.end() || it->second.supplier != e.company ? 0 : it->second.last_reliability;
			met = served >= e.amount;
			GridEventsGoalProgress(e, GetEncodedString(STR_GRID_EVENT_GOAL_PROGRESS_SERVED, served / 10));
			break;
		}
		case GridEventKind::IndustryLoad: {
			if (!Industry::IsValidID(IndustryID(e.target))) {
				broken = true;
				break;
			}
			auto it = _grid_industries.find(IndustryID(e.target));
			int served = it == _grid_industries.end() || it->second.supplier != e.company ? 0 : std::max<int>(0, it->second.last_powered);
			met = served >= static_cast<int>(GRID_EVENTS_SERVED);
			GridEventsGoalProgress(e, GetEncodedString(STR_GRID_EVENT_GOAL_PROGRESS_SERVED, served / 10));
			break;
		}
		case GridEventKind::TownReliability: {
			auto it = _grid_towns.find(TownID(e.target));
			if (!Town::IsValidID(TownID(e.target)) || it == _grid_towns.end() || it->second.supplier != e.company || it->second.last_reliability < e.amount) {
				GridEventsFinish(e, GridEventStatus::Failed);
				return;
			}
			e.progress++;
			met = e.progress >= e.months;
			GridEventsGoalProgress(e, GetEncodedString(STR_GRID_EVENT_GOAL_PROGRESS, e.progress, e.months));
			break;
		}
		case GridEventKind::RenewableSubsidy: {
			int32_t built = std::max<int32_t>(0, GridEventsRenewableMW(e.company) - e.baseline);
			met = built >= e.amount;
			GridEventsGoalProgress(e, GetEncodedString(STR_GRID_EVENT_GOAL_PROGRESS, std::min(built, e.amount), e.amount));
			break;
		}
		case GridEventKind::Interconnector: {
			int32_t levels = GridEventsInterconnectorLevels(e.company);
			met = levels >= e.amount;
			GridEventsGoalProgress(e, GetEncodedString(STR_GRID_EVENT_GOAL_PROGRESS, std::min(levels, e.amount), e.amount));
			break;
		}
		default: return;
	}
	if (broken) {
		GridEventsFinish(e, GridEventStatus::Expired);
	} else if (met) {
		GridEventsFinish(e, GridEventStatus::Fulfilled);
	} else if (today >= e.deadline) {
		GridEventsFinish(e, GridEventStatus::Failed);
	}
}

/**
 * Deadline of a deferred emission standard: fine the company for the coal capacity it still runs.
 * @param e Event.
 */
static void GridEventsCheckEmissionFine(GridEvent &e)
{
	int32_t coal = GridEventsCapacity(e.company, GridEventsIsCoal);
	if (coal <= 0 || e.amount <= 0) {
		e.penalty = 0;
		GridEventsFinish(e, GridEventStatus::Fulfilled);
		return;
	}
	e.penalty = e.penalty * std::min(coal, e.amount) / e.amount;
	GridNewsOnEmissionFine(e.company, e.penalty);
	GridEventsFinish(e, GridEventStatus::Failed);
}

/**
 * Companies that may get world event offers: qualifying grids at least a year old.
 * @return The companies.
 */
static std::vector<CompanyID> GridEventsWorldCompanies(bool forced = false, int32_t grace = GRID_EVENTS_WORLD_GRACE_DAYS)
{
	std::vector<CompanyID> list;
	const int32_t today = GridEventsToday();
	if (forced) {
		/* Tests: every company with a substation, also before its first town is supplied. */
		for (const Company *c : Company::Iterate()) {
			if (!GridEventsSubstations(c->index).empty()) list.push_back(c->index);
		}
		return list;
	}
	for (const auto &[cid, ec] : _grid_events_companies) {
		if (ec.grid_since != 0 && today - ec.grid_since >= grace && GridEventsQualifies(cid)) list.push_back(cid);
	}
	return list;
}

/**
 * Monthly chance of a cold snap (winter) or heat wave (summer), offering standby crews to every grid.
 * @param force Cold snap or heat wave to start now regardless of the season and the age of the grids (tests), or End.
 */
static void GridEventsWeather(GridEventKind force = GridEventKind::End)
{
	GridEventsState &g = _grid_events_state;
	if (g.weather != GridEventKind::End) return;
	const uint month = TimerGameEconomy::month;
	const int32_t year = TimerGameCalendar::year.base();
	GridEventKind kind;
	uint16_t permille;
	if (force == GridEventKind::ColdSnap || (force == GridEventKind::End && (month == 11 || month <= 1))) {
		if (force == GridEventKind::End && GridEventRandom(3) != 0) return;
		kind = GridEventKind::ColdSnap;
		permille = static_cast<uint16_t>(1150 + GridEventRandom(101));
	} else if (force == GridEventKind::HeatWave || (force == GridEventKind::End && month >= 5 && month <= 7 && year >= 1960)) {
		if (force == GridEventKind::End && GridEventRandom(4) != 0) return;
		kind = GridEventKind::HeatWave;
		/* Air conditioning makes summer peaks steeper in later eras. */
		permille = static_cast<uint16_t>((year < 1980 ? 1050 : 1100) + GridEventRandom(year < 1980 ? 51 : 101));
	} else {
		return;
	}
	std::vector<CompanyID> companies = GridEventsWorldCompanies(force != GridEventKind::End);
	if (companies.empty()) return;

	const int32_t today = GridEventsToday();
	g.weather = kind;
	g.weather_start = today + 5 + static_cast<int32_t>(GridEventRandom(5));
	g.weather_end = g.weather_start + 5 + static_cast<int32_t>(GridEventRandom(5));
	g.weather_permille = permille;
	GridNewsOnGridEvent(GetEncodedString(kind == GridEventKind::ColdSnap ? STR_NEWS_GRID_EVENT_COLD_SNAP : STR_NEWS_GRID_EVENT_HEAT_WAVE,
		(permille - 1000) / 10, g.weather_start, g.weather_end - g.weather_start));
	for (CompanyID c : companies) {
		GridEvent e;
		e.kind = kind;
		e.company = c;
		e.amount = permille;
		e.respond_by = g.weather_start;
		e.deadline = g.weather_end;
		e.cost = std::max<Money>(1, GridEventsBaseMoney(c) / 6);
		GridEventsAddOffer(e);
	}
}

/** A historic fuel price shock. */
struct GridFuelShock {
	int32_t year; ///< Calendar year of the announcement.
	uint8_t month; ///< Month of the announcement (0 = January); the shock starts a month later.
	GridFuel fuel; ///< Fuel.
	uint16_t permille; ///< Price during the shock, permille of normal.
	uint8_t months; ///< Duration.
};

/** The historic fuel shocks: the 1973 and 1979 oil crises, the 1984 coal miners' strike, the 2022 gas crisis. */
static const GridFuelShock _grid_fuel_shocks[] = {
	{ 1973, 9, GridFuel::Oil, 2000, 6 },
	{ 1979, 5, GridFuel::Oil, 1600, 8 },
	{ 1984, 2, GridFuel::Coal, 1400, 12 },
	{ 2022, 1, GridFuel::Gas, 2500, 9 },
};

/** Monthly check of the historic fuel shocks: announce, offer hedges, and end the shock. */
static void GridEventsFuelShocks()
{
	GridEventsState &g = _grid_events_state;
	const int32_t today = GridEventsToday();
	if (g.shock_fuel != 0 && today >= g.shock_end) g.shock_fuel = 0;
	const int32_t year = TimerGameCalendar::year.base();
	const int32_t month = year * 12 + TimerGameCalendar::month;
	while (g.fuel_step < std::size(_grid_fuel_shocks)) {
		const GridFuelShock &s = _grid_fuel_shocks[g.fuel_step];
		const int32_t at = s.year * 12 + s.month;
		if (month < at) return;
		g.fuel_step++;
		/* A game started later skips the shocks that are over; without any old enough grid the shock passes unnoticed. */
		if (month >= at + 1 + s.months || g.shock_fuel != 0) continue;
		std::vector<CompanyID> companies = GridEventsWorldCompanies(false, GRID_EVENTS_FUEL_CONTRACT_DAYS);
		if (companies.empty()) continue;
		g.shock_fuel = to_underlying(s.fuel);
		g.shock_start = today + 30;
		g.shock_end = g.shock_start + GridEventsDays(s.months);
		g.shock_permille = s.permille;
		GridNewsOnGridEvent(GetEncodedString(STR_NEWS_GRID_EVENT_FUEL_SHOCK, GridFuelName(s.fuel), GridFuelName(s.fuel), (s.permille - 1000) / 10, g.shock_start, s.months));
		for (CompanyID c : companies) {
			const GridFuel fuel = s.fuel;
			int32_t mw = GridEventsCapacity(c, [fuel](const GridPlant *p) { return GridEventsPlantFuel(p) == fuel; });
			int32_t all = GridEventsCapacity(c, [](const GridPlant *p) { return GridEventsPlantFuel(p) != GridFuel::None; });
			if (mw <= 0 || all <= 0) continue;
			/* Premium: about a third of the extra cost the shock would add to last month's fuel bill of this fuel. */
			Money bill = GridFindCompanyState(c).last_money[to_underlying(GridLedger::Fuel)] * mw / all;
			Money extra = bill * (s.permille - 1000) / 1000 * s.months;
			GridEvent e;
			e.kind = GridEventKind::FuelShock;
			e.company = c;
			e.target = to_underlying(s.fuel);
			e.amount = s.permille;
			e.respond_by = g.shock_start;
			e.deadline = g.shock_end;
			e.cost = std::max<Money>(GridEventsBaseMoney(c) / 10, extra / 3);
			GridEventsAddOffer(e);
		}
		return;
	}
}

/** A historic emission standard for coal plants. */
struct GridEmissionStandard {
	int32_t year; ///< Calendar year of the announcement (January).
	int32_t deadline; ///< Calendar year the standard applies (January).
};

/** Emission standards: clean air acts around 1970, acid rain rules around 1988, large combustion plant rules around 2001. */
static const GridEmissionStandard _grid_emission_standards[] = {
	{ 1970, 1976 },
	{ 1988, 1994 },
	{ 2001, 2008 },
};

/** Monthly check of the emission standards: announce and offer the retrofit. */
static void GridEventsEmissionStandards()
{
	GridEventsState &g = _grid_events_state;
	const int32_t year = TimerGameCalendar::year.base();
	while (g.emission_step < std::size(_grid_emission_standards)) {
		const GridEmissionStandard &s = _grid_emission_standards[g.emission_step];
		if (year < s.year) return;
		g.emission_step++;
		if (year >= s.deadline - 2) continue; // too late to be fair
		std::vector<CompanyID> companies = GridEventsWorldCompanies();
		if (companies.empty()) continue;
		GridNewsOnGridEvent(GetEncodedString(STR_NEWS_GRID_EVENT_EMISSION_STANDARD, s.deadline));
		const int32_t deadline = TimerGameEconomy::ConvertYMDToDate(TimerGameEconomy::Year{s.deadline}, 0, 1).base();
		for (CompanyID c : companies) {
			int32_t coal = GridEventsCapacity(c, GridEventsIsCoal);
			if (coal <= 0) continue;
			const GridPlantTypeInfo &info = GetGridPlantTypeInfo(GridPlantType::Coal);
			Money per_mw = GridPlantBuildCost(GridPlantType::Coal) / std::max<uint16_t>(1, info.capacity);
			GridEvent e;
			e.kind = GridEventKind::EmissionStandard;
			e.company = c;
			e.amount = coal;
			e.cost = per_mw * coal / 10;
			e.penalty = e.cost * 2;
			e.respond_by = GridEventsToday() + 90;
			e.deadline = deadline;
			GridEventsAddOffer(e);
		}
		return;
	}
}

/** Drop the finished events of a company beyond the history kept, and the events of companies that are gone. */
static void GridEventsPrune()
{
	std::map<CompanyID, uint> finished;
	for (auto it = _grid_events.rbegin(); it != _grid_events.rend(); ++it) {
		if (!it->IsOpen()) finished[it->company]++;
	}
	std::map<CompanyID, uint> seen;
	std::erase_if(_grid_events, [&](const GridEvent &e) {
		if (!Company::IsValidID(e.company)) return true;
		if (e.IsOpen()) return false;
		/* Oldest first in the vector: drop while more than the history are left. */
		uint n = seen[e.company]++;
		return finished[e.company] - n > GRID_EVENTS_HISTORY;
	});
	for (auto it = _grid_events_companies.begin(); it != _grid_events_companies.end();) {
		if (!Company::IsValidID(it->first)) {
			it = _grid_events_companies.erase(it);
		} else {
			++it;
		}
	}
}

/**
 * Number of open events of a company.
 * @param c Company.
 * @return Open offers, contracts and deferred fines.
 */
static uint GridEventsOpenCount(CompanyID c)
{
	uint n = 0;
	for (const GridEvent &e : _grid_events) {
		if (e.company == c && e.IsOpen()) n++;
	}
	return n;
}

/** Monthly update: contracts, world events and the regular offers. Called after the month's grid bookkeeping. */
void GridEventsOnMonth()
{
	GridEventsPrune();
	for (GridEvent &e : _grid_events) {
		if (e.status == GridEventStatus::Active) GridEventsCheckContract(e);
	}
	if (!GridEventsEnabled()) return;

	const int32_t today = GridEventsToday();
	for (const Company *c : Company::Iterate()) {
		if (!GridEventsQualifies(c->index)) continue;
		GridEventsCompany &ec = _grid_events_companies[c->index];
		if (ec.grid_since == 0) {
			ec.grid_since = today;
			ec.next_offer = today + GRID_EVENTS_FIRST_OFFER_DAYS + static_cast<int32_t>(GridEventRandom(61));
		}
	}

	GridEventsWeather();
	GridEventsFuelShocks();
	GridEventsEmissionStandards();

	for (auto &[cid, ec] : _grid_events_companies) {
		if (ec.grid_since == 0 || today < ec.next_offer || !GridEventsQualifies(cid)) continue;
		if (GridEventsOpenCount(cid) >= GRID_EVENTS_MAX_OPEN) continue;
		GridEventsOffer(cid, GridEventKind::End);
		/* Larger grids (more towns) get offers a little more often. */
		int32_t bonus = std::min<int32_t>(30, static_cast<int32_t>(GridEventsSuppliedTowns(cid)) * 5);
		ec.next_offer = today + GRID_EVENTS_INTERVAL_DAYS - bonus + static_cast<int32_t>(GridEventRandom(91));
	}
	InvalidateWindowClassesData(WindowClass::GridContracts);
}

/**
 * Whether a company has chosen an option that is in force today.
 * @param c Company.
 * @param kind Kind of the event.
 * @return The event, or nullptr.
 */
static const GridEvent *GridEventsActiveOption(Owner c, GridEventKind kind)
{
	const int32_t today = GridEventsToday();
	for (const GridEvent &e : _grid_events) {
		if (e.company == c && e.kind == kind && e.status == GridEventStatus::Active && today < e.deadline) return &e;
	}
	return nullptr;
}

/** Standby crews during a demand spike: planned maintenance is deferred and failed units come back within hours. */
static void GridEventsStandbyCrews()
{
	const GridEventsState &g = _grid_events_state;
	const int32_t today = GridEventsToday();
	if (g.weather == GridEventKind::End || today < g.weather_start || today >= g.weather_end) return;
	for (GridPlant *p : GridPlant::Iterate()) {
		if (p->outage_hours == 0 || GridEventsActiveOption(p->owner, g.weather) == nullptr) continue;
		if (p->outage_planned) {
			p->outage_hours = 0;
			p->outage_planned = false;
		} else {
			p->outage_hours = std::min(p->outage_hours, GRID_EVENTS_STANDBY_REPAIR_HOURS);
		}
	}
}

/** Daily update: lapse unanswered offers, end options and world events, apply standby crews, create goals. */
static void GridEventsOnDay()
{
	const int32_t today = GridEventsToday();
	GridEventsState &g = _grid_events_state;
	for (GridEvent &e : _grid_events) {
		switch (e.status) {
			case GridEventStatus::Offered:
				if (today > e.respond_by || (e.kind >= GridEventKind::ColdSnap && e.kind != GridEventKind::EmissionStandard && today >= e.respond_by)) {
					GridEventsFinish(e, e.kind == GridEventKind::EmissionStandard ? GridEventStatus::Deferred : GridEventStatus::Expired);
				}
				break;
			case GridEventStatus::Active:
				if (GridEventsHasGoal(e.kind)) {
					GridEventsCreateGoal(e);
				} else if (today >= e.deadline) {
					GridEventsFinish(e, GridEventStatus::Fulfilled);
				}
				break;
			case GridEventStatus::Deferred:
				if (today >= e.deadline) GridEventsCheckEmissionFine(e);
				break;
			default: break;
		}
	}
	if (g.weather != GridEventKind::End && today >= g.weather_end) g.weather = GridEventKind::End;
	GridEventsStandbyCrews();
}

static const IntervalTimer<TimerGameEconomy> _grid_events_daily({TimerGameEconomy::Trigger::Day, TimerGameEconomy::Priority::None}, [](auto) { GridEventsOnDay(); });

/**
 * Demand curve during a cold snap or heat wave.
 * @param curve Normal demand curve factor.
 * @return Factor with the spike (unchanged outside a spike).
 */
Fix GridEventsAdjustDemand(Fix curve)
{
	const GridEventsState &g = _grid_events_state;
	if (g.weather == GridEventKind::End) return curve;
	const int32_t today = GridEventsToday();
	if (today < g.weather_start || today >= g.weather_end) return curve;
	return curve * g.weather_permille / 1000;
}

/**
 * Fuel cost of a plant during a fuel price shock; a company with a hedge pays the normal price.
 * @param p Plant.
 * @param cost Normal fuel cost per MWh.
 * @return Cost with the shock.
 */
Fix GridEventsAdjustFuelCost(const GridPlant *p, Fix cost)
{
	const GridEventsState &g = _grid_events_state;
	if (g.shock_fuel == 0) return cost;
	const int32_t today = GridEventsToday();
	if (today < g.shock_start || today >= g.shock_end || to_underlying(GridEventsPlantFuel(p)) != g.shock_fuel) return cost;
	if (GridEventsActiveOption(p->owner, GridEventKind::FuelShock) != nullptr) return cost;
	/* Young companies still buy on their long-term fuel contracts. */
	auto it = _grid_events_companies.find(p->owner);
	if (it == _grid_events_companies.end() || it->second.grid_since == 0 || today - it->second.grid_since < GRID_EVENTS_FUEL_CONTRACT_DAYS) return cost;
	return cost * g.shock_permille / 1000;
}

/**
 * Whether a company paid for vegetation management this storm season (storm faults on its lines are halved).
 * @param owner Owner of a line.
 * @return True while the option is in force.
 */
bool GridEventsStormHardened(Owner owner)
{
	return !_grid_events.empty() && GridEventsActiveOption(owner, GridEventKind::StormSeason) != nullptr;
}

/**
 * Answer an offer.
 * @param flags Command flags.
 * @param id Number of the offer.
 * @param accept True to accept, false to decline.
 * @return Cost of accepting (negative for an advance), zero for declining.
 */
CommandCost CmdGridEventRespond(DoCommandFlags flags, uint16_t id, bool accept)
{
	GridEvent *e = GridFindEvent(id);
	if (e == nullptr || e->company != _current_company || e->status != GridEventStatus::Offered) return CommandCost(STR_ERROR_GRID_EVENT_NOT_OPEN);
	if (!accept) {
		if (flags.Test(DoCommandFlag::Execute)) GridEventsFinish(*e, e->kind == GridEventKind::EmissionStandard ? GridEventStatus::Deferred : GridEventStatus::Declined);
		return CommandCost();
	}
	CommandCost cost(ExpensesType::RoadVehRevenue, e->cost);
	if (flags.Test(DoCommandFlag::Execute)) {
		const int32_t today = GridEventsToday();
		if (e->months > 0 && GridEventsHasGoal(e->kind)) e->deadline = today + GridEventsDays(e->months);
		if (e->kind == GridEventKind::StormSeason) e->deadline = today + GridEventsDays(e->months);
		if (e->kind == GridEventKind::RenewableSubsidy) e->baseline = GridEventsRenewableMW(e->company);
		e->status = GridEventStatus::Active;
		GridGetCompanyState(e->company).month_money[to_underlying(GridLedger::Contracts)] += e->cost;
		InvalidateWindowClassesData(WindowClass::GridContracts);
		InvalidateWindowClassesData(WindowClass::GridOverview);
	}
	return cost;
}

/**
 * Title of an event.
 * @param e Event.
 * @return Text.
 */
std::string GridEventTitle(const GridEvent &e)
{
	switch (e.kind) {
		case GridEventKind::ConnectTown: return GetString(STR_GRID_EVENT_TITLE_CONNECT_TOWN, TownID(e.target));
		case GridEventKind::IndustryLoad: return GetString(STR_GRID_EVENT_TITLE_INDUSTRY_LOAD, IndustryID(e.target));
		case GridEventKind::TownReliability: return GetString(STR_GRID_EVENT_TITLE_TOWN_RELIABILITY, TownID(e.target));
		case GridEventKind::RenewableSubsidy: return GetString(STR_GRID_EVENT_TITLE_RENEWABLE_SUBSIDY);
		case GridEventKind::Interconnector: return GetString(STR_GRID_EVENT_TITLE_INTERCONNECTOR);
		case GridEventKind::ColdSnap: return GetString(STR_GRID_EVENT_TITLE_COLD_SNAP);
		case GridEventKind::HeatWave: return GetString(STR_GRID_EVENT_TITLE_HEAT_WAVE);
		case GridEventKind::FuelShock: return GetString(STR_GRID_EVENT_TITLE_FUEL_SHOCK, GridFuelName(static_cast<GridFuel>(e.target)));
		case GridEventKind::StormSeason: return GetString(STR_GRID_EVENT_TITLE_STORM_SEASON);
		case GridEventKind::EmissionStandard: return GetString(STR_GRID_EVENT_TITLE_EMISSION_STANDARD);
		default: return {};
	}
}

/**
 * Terms of an event.
 * @param e Event.
 * @return Text.
 */
std::string GridEventDetail(const GridEvent &e)
{
	switch (e.kind) {
		case GridEventKind::ConnectTown: {
			const Town *t = Town::GetIfValid(TownID(e.target));
			return GetString(STR_GRID_EVENT_DETAIL_CONNECT_TOWN, TownID(e.target), t == nullptr ? 0 : t->cache.population, e.months, e.reward, e.penalty);
		}
		case GridEventKind::IndustryLoad: return GetString(STR_GRID_EVENT_DETAIL_INDUSTRY_LOAD, IndustryID(e.target), e.amount, e.months, e.reward, e.penalty);
		case GridEventKind::TownReliability: return GetString(STR_GRID_EVENT_DETAIL_TOWN_RELIABILITY, TownID(e.target), e.months, e.reward, e.penalty);
		case GridEventKind::RenewableSubsidy: return GetString(STR_GRID_EVENT_DETAIL_RENEWABLE_SUBSIDY, e.amount, e.months, -e.cost, e.reward, e.penalty);
		case GridEventKind::Interconnector: return GetString(STR_GRID_EVENT_DETAIL_INTERCONNECTOR, e.reward, e.amount, e.months, e.penalty);
		case GridEventKind::ColdSnap:
		case GridEventKind::HeatWave: return GetString(STR_GRID_EVENT_DETAIL_WEATHER, (e.amount - 1000) / 10, e.respond_by, e.deadline, e.cost);
		case GridEventKind::FuelShock: return GetString(STR_GRID_EVENT_DETAIL_FUEL_SHOCK, GridFuelName(static_cast<GridFuel>(e.target)), (e.amount - 1000) / 10, e.respond_by, e.deadline, e.cost);
		case GridEventKind::StormSeason: return GetString(STR_GRID_EVENT_DETAIL_STORM_SEASON, e.cost, e.months);
		case GridEventKind::EmissionStandard: return GetString(STR_GRID_EVENT_DETAIL_EMISSION_STANDARD, e.deadline, e.amount, e.cost, e.penalty);
		default: return {};
	}
}

/**
 * State of an event in words.
 * @param e Event.
 * @return Text.
 */
std::string GridEventStatusText(const GridEvent &e)
{
	switch (e.status) {
		case GridEventStatus::Offered: return GetString(STR_GRID_EVENT_STATUS_OFFERED, e.respond_by);
		case GridEventStatus::Active:
			if (e.kind == GridEventKind::TownReliability) return GetString(STR_GRID_EVENT_STATUS_ACTIVE_PROGRESS, e.progress, e.months, e.deadline);
			return GetString(STR_GRID_EVENT_STATUS_ACTIVE, e.deadline);
		case GridEventStatus::Fulfilled: return GetString(STR_GRID_EVENT_STATUS_FULFILLED);
		case GridEventStatus::Failed: return GetString(STR_GRID_EVENT_STATUS_FAILED);
		case GridEventStatus::Declined: return GetString(STR_GRID_EVENT_STATUS_DECLINED);
		case GridEventStatus::Expired: return GetString(STR_GRID_EVENT_STATUS_EXPIRED);
		case GridEventStatus::Deferred: return GetString(STR_GRID_EVENT_STATUS_DEFERRED, e.deadline);
		default: return {};
	}
}

/**
 * Tile to show for an event.
 * @param e Event.
 * @return Tile, or INVALID_TILE.
 */
TileIndex GridEventTile(const GridEvent &e)
{
	switch (e.kind) {
		case GridEventKind::ConnectTown:
		case GridEventKind::TownReliability: {
			const Town *t = Town::GetIfValid(TownID(e.target));
			return t == nullptr ? INVALID_TILE : t->xy;
		}
		case GridEventKind::IndustryLoad: {
			const Industry *ind = Industry::GetIfValid(IndustryID(e.target));
			return ind == nullptr ? INVALID_TILE : ind->location.tile;
		}
		case GridEventKind::Interconnector: return e.target < Map::Size() ? TileIndex(e.target) : INVALID_TILE;
		default: return INVALID_TILE;
	}
}

/**
 * Mix the events into the grid state hash.
 * @param h Hash so far.
 * @return New hash.
 */
uint64_t GridEventsHash(uint64_t h)
{
	auto mix = [&h](uint64_t v) {
		for (int i = 0; i < 8; i++) {
			h ^= (v >> (i * 8)) & 0xFF;
			h *= 0x100000001B3ULL;
		}
	};
	const GridEventsState &g = _grid_events_state;
	mix(g.random_state[0]);
	mix(g.random_state[1]);
	mix(g.next_id);
	mix(to_underlying(g.weather));
	mix(static_cast<uint64_t>(g.weather_start));
	mix(static_cast<uint64_t>(g.weather_end));
	mix(g.weather_permille);
	mix(g.fuel_step);
	mix(g.shock_fuel);
	mix(static_cast<uint64_t>(g.shock_start));
	mix(static_cast<uint64_t>(g.shock_end));
	mix(g.shock_permille);
	mix(g.emission_step);
	for (const GridEvent &e : _grid_events) {
		mix(e.id);
		mix(to_underlying(e.kind));
		mix(to_underlying(e.status));
		mix(e.company.base());
		mix(e.target);
		mix(static_cast<uint64_t>(e.offered));
		mix(static_cast<uint64_t>(e.respond_by));
		mix(static_cast<uint64_t>(e.deadline));
		mix(static_cast<uint64_t>(e.months));
		mix(static_cast<uint64_t>(e.reward));
		mix(static_cast<uint64_t>(e.penalty));
		mix(static_cast<uint64_t>(e.cost));
		mix(static_cast<uint64_t>(e.amount));
		mix(static_cast<uint64_t>(e.baseline));
		mix(e.progress);
		mix(e.goal);
	}
	for (const auto &[cid, ec] : _grid_events_companies) {
		mix(cid.base());
		mix(static_cast<uint64_t>(ec.grid_since));
		mix(static_cast<uint64_t>(ec.next_offer));
		mix(ec.offers);
	}
	return h;
}

/* ---------- Test console commands ---------- */

/**
 * Report the events of the local company on the console.
 */
static void GridEventsReport()
{
	const CompanyID c = _local_company;
	uint offered = 0, active = 0, fulfilled = 0, failed = 0, declined = 0, expired = 0, deferred = 0;
	for (const GridEvent &e : _grid_events) {
		if (e.company != c) continue;
		switch (e.status) {
			case GridEventStatus::Offered: offered++; break;
			case GridEventStatus::Active: active++; break;
			case GridEventStatus::Fulfilled: fulfilled++; break;
			case GridEventStatus::Failed: failed++; break;
			case GridEventStatus::Declined: declined++; break;
			case GridEventStatus::Expired: expired++; break;
			case GridEventStatus::Deferred: deferred++; break;
			default: break;
		}
	}
	auto it = _grid_events_companies.find(c);
	uint offers = it == _grid_events_companies.end() ? 0 : it->second.offers;
	const GridCompanyState &cs = GridFindCompanyState(c);
	const Company *comp = Company::GetIfValid(c);
	GridConsoleReport(fmt::format("GTD_EVENTS date={} enabled={} offers={} offered={} active={} fulfilled={} failed={} declined={} expired={} deferred={} contracts_month={} contracts_last={} money={} weather={} shock={} demand_permille={}",
		GridEventsToday(), GridEventsEnabled() ? 1 : 0, offers, offered, active, fulfilled, failed, declined, expired, deferred,
		cs.month_money[to_underlying(GridLedger::Contracts)], cs.last_money[to_underlying(GridLedger::Contracts)], comp == nullptr ? Money(0) : comp->money,
		to_underlying(_grid_events_state.weather), _grid_events_state.shock_fuel, FixToInt(GridEventsAdjustDemand(FixFromInt(1000)))));
	for (const GridEvent &e : _grid_events) {
		if (e.company != c) continue;
		GridConsoleReport(fmt::format("GTD_EVENT id={} kind={} status={} target={} offered={} respond_by={} deadline={} reward={} penalty={} cost={} amount={} progress={} goal={}",
			e.id, to_underlying(e.kind), to_underlying(e.status), e.target, e.offered, e.respond_by, e.deadline, e.reward, e.penalty, e.cost, e.amount, e.progress, e.goal == UINT16_MAX ? -1 : static_cast<int>(e.goal)));
	}
}

/** @copydoc IConsoleCmdProc */
static bool ConGridEvents(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Report the requests and events of the local company, or open their window. Usage: 'gtd_events [window]'.");
		return true;
	}
	if (argv.size() > 1 && argv[1] == "window") {
		ShowGridContractsWindow();
		return true;
	}
	GridEventsReport();
	return true;
}

/**
 * Kind of an event from its console name.
 * @param name Name.
 * @return Kind, or End.
 */
static GridEventKind GridEventKindFromName(std::string_view name)
{
	static const std::pair<std::string_view, GridEventKind> names[] = {
		{ "connect", GridEventKind::ConnectTown }, { "industry", GridEventKind::IndustryLoad }, { "reliability", GridEventKind::TownReliability },
		{ "subsidy", GridEventKind::RenewableSubsidy }, { "interconnector", GridEventKind::Interconnector }, { "storm", GridEventKind::StormSeason },
	};
	for (const auto &[n, k] : names) {
		if (n == name) return k;
	}
	return GridEventKind::End;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridEventOffer(std::span<std::string_view> argv)
{
	if (argv.size() != 2) {
		IConsolePrint(CC_HELP, "Test only: offer a request to the local company now. Usage: 'gtd_event_offer connect|industry|reliability|subsidy|interconnector|storm'.");
		return true;
	}
	GridEventKind kind = GridEventKindFromName(argv[1]);
	if (kind == GridEventKind::End || !Company::IsValidID(_local_company)) return false;
	bool ok = GridEventsOffer(_local_company, kind);
	GridConsoleReport(fmt::format("GTD_EVENT_OFFER {} {}", argv[1], ok ? _grid_events.back().id : 0));
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridEventRespond(std::span<std::string_view> argv)
{
	if (argv.size() != 3) {
		IConsolePrint(CC_HELP, "Answer an offer of the local company through the command. Usage: 'gtd_event_respond <id>|last accept|decline'.");
		return true;
	}
	uint16_t id = 0;
	if (argv[1] == "last") {
		for (const GridEvent &e : _grid_events) {
			if (e.company == _local_company) id = e.id;
		}
	} else {
		auto v = ParseInteger<uint16_t>(argv[1]);
		if (!v.has_value()) return false;
		id = *v;
	}
	bool accept = argv[2] == "accept";
	const GridEvent *e = GridFindEvent(id);
	Money cost = e == nullptr ? Money(0) : e->cost;
	/* As from the window: the command is posted for the local company (scheduled scripts run as no company). */
	Backup<CompanyID> cur_company(_current_company, _local_company);
	bool ok = Command<Commands::GridEventRespond>::Post(id, accept);
	cur_company.Restore();
	GridConsoleReport(fmt::format("GTD_EVENT_RESPOND id={} {} {} cost={}", id, accept ? "accept" : "decline", ok ? "ok" : "refused", ok && accept ? cost : Money(0)));
	return true;
}

/**
 * Last event of the local company.
 * @return The event, or nullptr.
 */
static GridEvent *GridEventsLastOfLocal()
{
	GridEvent *last = nullptr;
	for (GridEvent &e : _grid_events) {
		if (e.company == _local_company) last = &e;
	}
	return last;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridEventWeather(std::span<std::string_view> argv)
{
	if (argv.size() != 2) {
		IConsolePrint(CC_HELP, "Test only: forecast a cold snap or heat wave now, offering standby crews to every grid. Usage: 'gtd_event_weather cold|heat'.");
		return true;
	}
	GridEventsWeather(argv[1] == "heat" ? GridEventKind::HeatWave : GridEventKind::ColdSnap);
	const GridEventsState &g = _grid_events_state;
	GridConsoleReport(fmt::format("GTD_EVENT_WEATHER kind={} start={} end={} permille={}", to_underlying(g.weather), g.weather_start, g.weather_end, g.weather_permille));
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridEventDeadline(std::span<std::string_view> argv)
{
	if (argv.size() != 2) {
		IConsolePrint(CC_HELP, "Test only: move the deadline of the last request of the local company to a number of days from today. Usage: 'gtd_event_deadline <days>'.");
		return true;
	}
	auto v = ParseInteger<int32_t>(argv[1]);
	GridEvent *e = GridEventsLastOfLocal();
	if (!v.has_value() || e == nullptr) return false;
	e->deadline = GridEventsToday() + *v;
	GridConsoleReport(fmt::format("GTD_EVENT_DEADLINE id={} deadline={}", e->id, e->deadline));
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridEventBuild(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Test only: build what the last 'connect' request of the local company needs: a substation in the town, connected to the closest own substation. Usage: 'gtd_event_build'.");
		return true;
	}
	GridEvent *e = GridEventsLastOfLocal();
	const Town *t = e == nullptr || e->kind != GridEventKind::ConnectTown ? nullptr : Town::GetIfValid(TownID(e->target));
	std::string result;
	if (t == nullptr) {
		result = "no connect request";
	} else {
		Backup<CompanyID> cur_company(_current_company, _local_company);
		std::vector<TileIndex> subs = GridEventsSubstations(_local_company);
		TileIndex from = INVALID_TILE;
		uint best = UINT_MAX;
		for (TileIndex tile : subs) {
			if (DistanceManhattan(tile, t->xy) < best) {
				best = DistanceManhattan(tile, t->xy);
				from = tile;
			}
		}
		TileIndex to = GridConsoleBuildNear(t->xy, OBJECT_SUBSTATION, 6);
		if (from == INVALID_TILE || to == INVALID_TILE) {
			result = "no substation site";
		} else {
			result = GridConsoleConnect(from, to);
		}
		cur_company.Restore();
	}
	GridConsoleReport(result.empty() ? "GTD_EVENT_BUILD PASS" : "GTD_EVENT_BUILD FAIL " + result);
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridEventsSelftest(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Test only: check the state rules of the requests with synthetic contracts. Usage: 'gtd_events_selftest'.");
		return true;
	}
	std::string err;
	const CompanyID c = _local_company;
	if (!Company::IsValidID(c)) {
		GridConsoleReport("GTD_EVENTS_SELFTEST FAIL no company");
		return true;
	}
	GridCompanyState &cs = GridGetCompanyState(c);
	const int32_t today = GridEventsToday();
	auto make = [&](GridEventKind kind, Money reward, Money penalty, Money cost) -> GridEvent & {
		GridEvent e;
		e.kind = kind;
		e.company = c;
		e.reward = reward;
		e.penalty = penalty;
		e.cost = cost;
		e.months = 12;
		e.amount = 1;
		e.target = 0;
		GridEventsAddOffer(e);
		return _grid_events.back();
	};
	auto respond = [&](GridEvent &e, bool accept) {
		Backup<CompanyID> cur_company(_current_company, c);
		CommandCost ret = Command<Commands::GridEventRespond>::Do(DoCommandFlag::Execute, e.id, accept);
		cur_company.Restore();
		return ret;
	};
	const Fix pending0 = cs.pending[to_underlying(GridLedger::Contracts)];
	const Money month0 = cs.month_money[to_underlying(GridLedger::Contracts)];
	const uint16_t offers0 = _grid_events_companies[c].offers;

	/* Declining costs nothing and closes the offer. */
	GridEvent &d = make(GridEventKind::Interconnector, 1000, 250, 0);
	uint16_t did = d.id;
	CommandCost r = respond(d, false);
	if (r.Failed() || r.GetCost() != 0 || GridFindEvent(did)->status != GridEventStatus::Declined) err = "decline";
	if (respond(*GridFindEvent(did), true).Succeeded()) err = "accept after decline";
	if (cs.pending[to_underlying(GridLedger::Contracts)] != pending0) err = "decline booked money";

	/* Fulfilling pays the reward. */
	GridEvent &f = make(GridEventKind::Interconnector, 1000, 250, 0);
	uint16_t fid = f.id;
	respond(f, true);
	GridEvent *fe = GridFindEvent(fid);
	if (fe->status != GridEventStatus::Active) err = "accept";
	fe->amount = GridEventsInterconnectorLevels(c); // already met
	GridEventsCheckContract(*fe);
	if (fe->status != GridEventStatus::Fulfilled) err = "fulfil";
	if (cs.pending[to_underlying(GridLedger::Contracts)] != pending0 - FixFromInt(1000)) err = "reward not booked";

	/* Missing the deadline charges the penalty. */
	GridEvent &m = make(GridEventKind::Interconnector, 1000, 250, 0);
	uint16_t mid = m.id;
	respond(m, true);
	GridEvent *me = GridFindEvent(mid);
	me->amount = GridEventsInterconnectorLevels(c) + 100;
	me->deadline = today;
	GridEventsCheckContract(*me);
	if (me->status != GridEventStatus::Failed) err = "fail";
	if (cs.pending[to_underlying(GridLedger::Contracts)] != pending0 - FixFromInt(1000) + FixFromInt(250)) err = "penalty not booked";

	/* An option costs its price when accepted. */
	GridEvent &o = make(GridEventKind::StormSeason, 0, 0, 300);
	r = respond(o, true);
	if (r.Failed() || r.GetCost() != 300 || !GridEventsStormHardened(c)) err = "option";

	/* Unanswered offers lapse at no cost. */
	GridEvent &x = make(GridEventKind::Interconnector, 1000, 250, 0);
	uint16_t xid = x.id;
	GridFindEvent(xid)->respond_by = today - 1;
	GridEventsOnDay();
	if (GridFindEvent(xid)->status != GridEventStatus::Expired) err = "expire";
	if (cs.pending[to_underlying(GridLedger::Contracts)] != pending0 - FixFromInt(1000) + FixFromInt(250)) err = "expiry booked money";

	/* The demand spike and the fuel shock, and the hedge that avoids the shock. */
	const GridEventsState saved = _grid_events_state;
	_grid_events_state.weather = GridEventKind::ColdSnap;
	_grid_events_state.weather_start = today;
	_grid_events_state.weather_end = today + 1;
	_grid_events_state.weather_permille = 1200;
	if (GridEventsAdjustDemand(FixFromInt(1000)) != FixFromInt(1200)) err = "demand spike";
	_grid_events_state.weather_start = today + 1;
	if (GridEventsAdjustDemand(FixFromInt(1000)) != FixFromInt(1000)) err = "demand before the spike";
	const GridEventsCompany saved_company = _grid_events_companies[c];
	_grid_events_companies[c].grid_since = today - GRID_EVENTS_FUEL_CONTRACT_DAYS - 1;
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (p->owner != c || GridEventsPlantFuel(p) == GridFuel::None) continue;
		_grid_events_companies[c].grid_since = today - 1;
		_grid_events_state.shock_fuel = to_underlying(GridEventsPlantFuel(p));
		_grid_events_state.shock_start = today;
		_grid_events_state.shock_end = today + 1;
		_grid_events_state.shock_permille = 2000;
		if (GridEventsAdjustFuelCost(p, FixFromInt(10)) != FixFromInt(10)) err = "fuel shock on a young company";
		_grid_events_companies[c].grid_since = today - GRID_EVENTS_FUEL_CONTRACT_DAYS - 1;
		_grid_events_state.shock_fuel = to_underlying(GridEventsPlantFuel(p));
		_grid_events_state.shock_start = today;
		_grid_events_state.shock_end = today + 1;
		_grid_events_state.shock_permille = 2000;
		if (GridEventsAdjustFuelCost(p, FixFromInt(10)) != FixFromInt(20)) err = "fuel shock";
		GridEvent &h = make(GridEventKind::FuelShock, 0, 0, 0);
		h.target = _grid_events_state.shock_fuel;
		h.deadline = today + 1;
		respond(h, true);
		if (GridEventsAdjustFuelCost(p, FixFromInt(10)) != FixFromInt(10)) err = "fuel hedge";
		break;
	}
	_grid_events_state = saved;
	_grid_events_companies[c] = saved_company;

	/* Remove the synthetic events and their bookings again. */
	std::erase_if(_grid_events, [&](const GridEvent &e) { return e.id >= did; });
	cs.pending[to_underlying(GridLedger::Contracts)] = pending0;
	cs.month_money[to_underlying(GridLedger::Contracts)] = month0;
	_grid_events_companies[c].offers = offers0;
	GridConsoleReport(err.empty() ? std::string("GTD_EVENTS_SELFTEST PASS") : fmt::format("GTD_EVENTS_SELFTEST FAIL {}", err));
	return true;
}

/** Register the console commands of the events. */
void GridEventsRegisterConsoleCommands()
{
	IConsole::CmdRegister("gtd_events", ConGridEvents);
	IConsole::CmdRegister("gtd_event_offer", ConGridEventOffer, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_event_respond", ConGridEventRespond, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_events_selftest", ConGridEventsSelftest, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_event_deadline", ConGridEventDeadline, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_event_weather", ConGridEventWeather, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_event_build", ConGridEventBuild, ConHookGridNoNetwork);
}
