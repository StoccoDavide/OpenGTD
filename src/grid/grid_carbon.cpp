/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_carbon.cpp Decarbonisation: CO2 of the generation, the carbon price and CO2 targets.
 *
 * Every hour the CO2 of each plant's generation (intensity of its kind times energy) is added
 * to the owner's monthly statistics, and from 2005 the carbon price of that CO2 is booked in
 * the ledger category "Carbon price". From 1990 governments announce CO2 intensity targets;
 * each company gets a goal, which is checked at the deadline.
 */

#include "../stdafx.h"
#include "../tile_map.h"
#include "../object_base.h"
#include "../company_base.h"
#include "../company_func.h"
#include "../command_func.h"
#include "../core/backup_type.hpp"
#include "../goal_base.h"
#include "../goal_cmd.h"
#include "../news_func.h"
#include "../strings_func.h"
#include "../timer/timer_game_calendar.h"
#include "grid.h"
#include "grid_sim.h"
#include "grid_carbon.h"

#include "grid_plant_types.h"

#include "../table/strings.h"

#include "../safeguards.h"

/**
 * CO2 intensity of the generation of a plant: the direct CO2 of its technology in the plant table
 * (coal and the map power stations 950 kg/MWh, oil 800, gas turbine 650, combined cycle 380; none
 * for nuclear, hydro, renewables and storage).
 * @param p Plant.
 * @return CO2 in tonnes per MWh generated.
 */
Fix GridPlantCO2Intensity(const GridPlant *p)
{
	return GridPlantCO2PerMWh(p);
}

/**
 * Whether a plant kind only stores energy; its output is not counted as generation for the CO2 intensity.
 * Batteries and pumped hydro are of the storage kind.
 * @param kind Plant kind.
 * @return True for storage.
 */
bool GridPlantIsStorage(GridPlantKind kind)
{
	return kind == GridPlantKind::Battery;
}

/**
 * Whether a plant only stores energy (batteries, pumped hydro).
 * @param p Plant.
 * @return True for storage.
 */
bool GridPlantIsStorage(const GridPlant *p)
{
	return GridPlantIsStorage(GetGridPlantTypeInfo(p->type).kind);
}

/** Node of the carbon price table. */
struct GridCarbonPriceNode {
	int32_t year; ///< Year (January).
	uint16_t permille; ///< Price of one tonne of CO2 in permille of the standard electricity price of one MWh.
};

/** Carbon price over the years; none before the first node. */
static const GridCarbonPriceNode _grid_carbon_price[] = {
	{ 2005, 200 },
	{ 2007, 40 },
	{ 2012, 80 },
	{ 2018, 200 },
	{ 2022, 560 },
	{ 2030, 800 },
	{ 2040, 1040 },
	{ 2050, 1280 },
};

/**
 * Carbon price in a month.
 * @param year Calendar year.
 * @param month Month (0 to 11).
 * @return Price of a tonne of CO2 in permille of the standard price of a MWh of electricity (0 before 2005).
 */
uint GridCarbonPricePermille(int32_t year, uint month)
{
	const int64_t t = static_cast<int64_t>(year) * 12 + std::min(month, 11u);
	if (t < static_cast<int64_t>(_grid_carbon_price[0].year) * 12) return 0;
	for (size_t i = 1; i < std::size(_grid_carbon_price); i++) {
		const int64_t tb = static_cast<int64_t>(_grid_carbon_price[i].year) * 12;
		if (t >= tb) continue;
		const int64_t ta = static_cast<int64_t>(_grid_carbon_price[i - 1].year) * 12;
		const int64_t a = _grid_carbon_price[i - 1].permille;
		const int64_t b = _grid_carbon_price[i].permille;
		return static_cast<uint>(a + (b - a) * (t - ta) / (tb - ta));
	}
	return _grid_carbon_price[std::size(_grid_carbon_price) - 1].permille;
}

/**
 * Current carbon price.
 * @return Money per tonne of CO2 (fixed point).
 */
Fix GridCarbonPrice()
{
	return FixMul(GridReferencePrice(), FixFromRatio(GridCarbonPricePermille(TimerGameCalendar::year.base(), TimerGameCalendar::month), 1000));
}

/**
 * Marginal cost of a plant per MWh in the merit order: its fuel (#GridPlantFuelCost) plus the
 * carbon price of its direct CO2 (decision 68), so that from 2005 gas moves ahead of coal as the
 * carbon price rises.
 * @param p Plant.
 * @return Money per MWh (fixed point).
 */
Fix GridPlantMarginalCost(const GridPlant *p)
{
	Fix cost = GridPlantFuelCost(p);
	if (GridPlantIsStorage(p)) return cost;
	Fix intensity = GridPlantCO2Intensity(p);
	if (intensity <= 0) return cost;
	return cost + FixMul(intensity, GridCarbonPrice());
}

/** CO2 intensity targets announced over the years. */
static const GridCarbonTarget _grid_carbon_targets[] = {
	{ 1990, 2005, 800 },
	{ 2005, 2020, 550 },
	{ 2020, 2035, 250 },
	{ 2035, 2050, 50 },
};

/**
 * Get a CO2 target.
 * @param index Index of the target.
 * @return The target or nullptr.
 */
const GridCarbonTarget *GridCarbonTargetAt(uint index)
{
	return index < std::size(_grid_carbon_targets) ? &_grid_carbon_targets[index] : nullptr;
}

/**
 * The CO2 target that is announced and not yet checked.
 * @return The target or nullptr.
 */
const GridCarbonTarget *GridCurrentCarbonTarget()
{
	if ((_grid_state.carbon_step & 1) == 0) return nullptr;
	return GridCarbonTargetAt(_grid_state.carbon_step / 2);
}

/**
 * Account the CO2 of one hour of generation of a plant and its carbon price.
 * @param p Plant with a valid owner.
 * @param mwh Energy generated in the hour (MWh).
 */
void GridAccountEmissions(const GridPlant *p, Fix mwh)
{
	Fix intensity = GridPlantIsStorage(p) ? 0 : GridPlantCO2Intensity(p);
	if (intensity <= 0 || mwh <= 0) return;
	Fix co2 = FixMul(mwh, intensity);
	GridCompanyState &cs = GridGetCompanyState(p->owner);
	cs.cur_stats.co2 += co2;
	Fix price = GridCarbonPrice();
	if (price > 0) cs.pending[to_underlying(GridLedger::Carbon)] += FixMul(co2, price);
}

/**
 * CO2 and generation of a company over its last closed months.
 * @param cs Company grid state.
 * @param months Number of months.
 * @param[out] co2 CO2 emitted (t).
 * @param[out] generation Energy generated, without storage (MWh).
 * @return True when the company generated energy in these months.
 */
bool GridCompanyCarbonIntensity(const GridCompanyState &cs, uint months, Fix &co2, Fix &generation)
{
	co2 = 0;
	generation = 0;
	for (uint i = 0; i < std::min<uint>(months, cs.num_old_stats); i++) {
		const GridMonthStats &st = cs.old_stats[i];
		co2 += st.co2;
		for (uint k = 0; k < to_underlying(GridPlantKind::End); k++) {
			if (!GridPlantIsStorage(static_cast<GridPlantKind>(k))) generation += st.generation[k];
		}
	}
	return generation > 0;
}

/**
 * CO2 intensity of a company over the last 12 months.
 * @param cs Company grid state.
 * @return Intensity in kg per MWh, or -1 without generation.
 */
static int GridCompanyIntensityKg(const GridCompanyState &cs)
{
	Fix co2, gen;
	if (!GridCompanyCarbonIntensity(cs, 12, co2, gen)) return -1;
	return static_cast<int>(FixToInt(FixDiv(co2, gen) * 1000));
}

/**
 * Whether a company really runs a grid: it owns grid structures or lines. Only those companies get
 * CO2 goals (a ledger entry alone, e.g. created by a window, does not count).
 * @param c Company.
 * @return True when the company owns a grid structure or a line.
 */
static bool GridCompanyHasGrid(CompanyID c)
{
	for (const GridSpan *s : GridSpan::Iterate()) {
		if (s->owner == c) return true;
	}
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (p->owner == c) return true;
	}
	for (const Object *o : Object::Iterate()) {
		if (IsGridObjectType(o->type) && GetTileOwner(o->location.tile) == c) return true;
	}
	return false;
}

/**
 * Create the goal of the current CO2 target for a company.
 * @param c Company.
 * @param cs Its grid state.
 * @param target Target.
 */
static void GridCreateCarbonGoal(CompanyID c, GridCompanyState &cs, const GridCarbonTarget &target)
{
	Backup<CompanyID> cur_company(_current_company, OWNER_DEITY);
	if (cs.carbon_goal != 0xFFFF && Goal::IsValidID(GoalID(cs.carbon_goal))) Command<Commands::RemoveGoal>::Do(DoCommandFlag::Execute, GoalID(cs.carbon_goal));
	auto [ret, goal] = Command<Commands::CreateGoal>::Do(DoCommandFlag::Execute, c, GoalType::None, 0, GetEncodedString(STR_GRID_CARBON_GOAL, target.intensity, target.deadline));
	cs.carbon_goal = ret.Succeeded() ? goal.base() : 0xFFFF;
	cur_company.Restore();
}

/**
 * Set the progress text of a company's CO2 goal.
 * @param cs Company grid state.
 * @param text Progress text.
 */
static void GridSetCarbonGoalProgress(const GridCompanyState &cs, const EncodedString &text)
{
	if (cs.carbon_goal == 0xFFFF || !Goal::IsValidID(GoalID(cs.carbon_goal))) return;
	Backup<CompanyID> cur_company(_current_company, OWNER_DEITY);
	Command<Commands::SetGoalProgress>::Do(DoCommandFlag::Execute, GoalID(cs.carbon_goal), text);
	cur_company.Restore();
}

/** Monthly decarbonisation: carbon price news, CO2 targets and their goals. */
void GridOnMonthCarbon()
{
	const int32_t year = TimerGameCalendar::year.base();
	GridGlobalState &g = _grid_state;

	/* The carbon price starts. */
	if (g.carbon_news == 0 && GridCarbonPricePermille(year, TimerGameCalendar::month) > 0) {
		g.carbon_news = 1;
		AddNewsItem(GetEncodedString(STR_NEWS_GRID_CARBON_PRICE_START, static_cast<Money>(FixToInt(GridCarbonPrice() * 100))), NewsType::Economy, NewsStyle::Normal, {});
	}

	/* Announce and check the CO2 targets; a game started late skips targets that have already passed. */
	for (;;) {
		const GridCarbonTarget *target = GridCarbonTargetAt(g.carbon_step / 2);
		if (target == nullptr) break;
		if ((g.carbon_step & 1) == 0) {
			if (year < target->announce) break;
			if (year >= target->deadline) {
				g.carbon_step += 2;
				continue;
			}
			g.carbon_step++;
			AddNewsItem(GetEncodedString(STR_NEWS_GRID_CARBON_TARGET, target->intensity, target->deadline), NewsType::Economy, NewsStyle::Normal, {});
			for (auto &[cid, cs] : _grid_companies) {
				if (Company::IsValidID(cid) && GridCompanyHasGrid(cid)) GridCreateCarbonGoal(cid, cs, *target);
			}
			break;
		}
		if (year < target->deadline) break;
		/* Deadline: check the last 12 months of every company. */
		for (auto &[cid, cs] : _grid_companies) {
			if (!Company::IsValidID(cid) || !GridCompanyHasGrid(cid)) continue;
			int kg = GridCompanyIntensityKg(cs);
			bool met = kg <= static_cast<int>(target->intensity);
			if (met && cs.carbon_goal != 0xFFFF && Goal::IsValidID(GoalID(cs.carbon_goal))) {
				Backup<CompanyID> cur_company(_current_company, OWNER_DEITY);
				Command<Commands::SetGoalCompleted>::Do(DoCommandFlag::Execute, GoalID(cs.carbon_goal), true);
				cur_company.Restore();
			}
			GridSetCarbonGoalProgress(cs, GetEncodedString(met ? STR_GRID_CARBON_GOAL_MET : STR_GRID_CARBON_GOAL_MISSED, std::max(kg, 0)));
			if (cid == _local_company) {
				AddNewsItem(GetEncodedString(met ? STR_NEWS_GRID_CARBON_TARGET_MET : STR_NEWS_GRID_CARBON_TARGET_MISSED, cid, target->intensity, std::max(kg, 0)), NewsType::Economy, NewsStyle::Normal, {});
			}
		}
		g.carbon_step++;
	}

	/* Companies without a goal for the current target get one; progress of all goals. */
	const GridCarbonTarget *current = GridCurrentCarbonTarget();
	if (current == nullptr) return;
	for (auto &[cid, cs] : _grid_companies) {
		if (!Company::IsValidID(cid) || !GridCompanyHasGrid(cid)) continue;
		if (cs.carbon_goal == 0xFFFF || !Goal::IsValidID(GoalID(cs.carbon_goal))) GridCreateCarbonGoal(cid, cs, *current);
		int kg = GridCompanyIntensityKg(cs);
		GridSetCarbonGoalProgress(cs, kg < 0 ? GetEncodedString(STR_GRID_CARBON_GOAL_NO_GENERATION) : GetEncodedString(STR_GRID_CARBON_GOAL_PROGRESS, kg));
	}
}

/**
 * Overview lines about the company's CO2, the carbon price and the current CO2 target.
 * @param company Company.
 * @param lines Output.
 */
void GridBuildCarbonLines(CompanyID company, std::vector<std::string> &lines)
{
	const GridCompanyState &cs = GridFindCompanyState(company);
	Fix last = cs.num_old_stats > 0 ? cs.old_stats[0].co2 : 0;
	int kg = GridCompanyIntensityKg(cs);
	lines.push_back(GetString(STR_GRID_OVERVIEW_CARBON, FixToInt(cs.cur_stats.co2), FixToInt(last), std::max(kg, 0)));
	Fix price = GridCarbonPrice();
	if (price > 0) {
		lines.push_back(GetString(STR_GRID_OVERVIEW_CARBON_PRICE, static_cast<Money>(FixToInt(price * 100)), -cs.month_money[to_underlying(GridLedger::Carbon)]));
	} else {
		lines.push_back(GetString(STR_GRID_OVERVIEW_CARBON_PRICE_NONE, _grid_carbon_price[0].year));
	}
	const GridCarbonTarget *target = GridCurrentCarbonTarget();
	if (target != nullptr) {
		lines.push_back(GetString(STR_GRID_OVERVIEW_CARBON_TARGET, target->intensity, target->deadline));
	} else if (const GridCarbonTarget *next = GridCarbonTargetAt(_grid_state.carbon_step / 2); next != nullptr) {
		lines.push_back(GetString(STR_GRID_OVERVIEW_CARBON_TARGET_NONE, next->announce));
	}
}
