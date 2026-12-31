/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_scenario.cpp Scenarios: the tutorial (a goal driven state machine) and the weak region.
 *
 * Scenarios are created on a generated map by the console command 'gtd_scenario' and saved as
 * savegames. The tutorial state is part of the grid state and advances inside the game loop.
 */

#include "../stdafx.h"
#include "../company_base.h"
#include "../company_func.h"
#include "../core/backup_type.hpp"
#include "../command_func.h"
#include "../goal_cmd.h"
#include "../goal_base.h"
#include "../industry.h"
#include "../town.h"
#include "../object_base.h"
#include "../tile_map.h"
#include "../news_func.h"
#include "../strings_func.h"
#include "../timer/timer_game_economy.h"
#include "grid.h"
#include "grid_sim.h"
#include "grid_console.h"

#include "../table/strings.h"

#include "../safeguards.h"

/** Goal texts of the tutorial steps. */
static const StringID _tutorial_goals[] = {
	STR_GRID_TUTORIAL_GOAL_TOWN_SUBSTATION,
	STR_GRID_TUTORIAL_GOAL_PLANT_SUBSTATION,
	STR_GRID_TUTORIAL_GOAL_CONNECT,
	STR_GRID_TUTORIAL_GOAL_RELIABLE,
	STR_GRID_TUTORIAL_GOAL_WIND,
};
static constexpr uint8_t TUTORIAL_STEPS = static_cast<uint8_t>(std::size(_tutorial_goals)); ///< Number of tutorial steps.

/**
 * The company playing the scenario (the first company).
 * @return Company or nullptr.
 */
static const Company *GridScenarioCompany()
{
	for (const Company *c : Company::Iterate()) return c;
	return nullptr;
}

/**
 * Whether the company has a substation within a radius of a tile.
 * @param c Company.
 * @param tile Tile.
 * @param radius Radius.
 * @return The substation tile or INVALID_TILE.
 */
static TileIndex FindCompanySubstation(CompanyID c, TileIndex tile, uint radius)
{
	for (const Object *o : Object::Iterate()) {
		if (o->type == OBJECT_SUBSTATION && GetTileOwner(o->location.tile) == c && DistanceMax(o->location.tile, tile) <= radius) return o->location.tile;
	}
	return INVALID_TILE;
}

/**
 * Create the goal of the current tutorial step.
 * @param c Company playing.
 */
static void GridTutorialCreateGoal(CompanyID c)
{
	GridGlobalState &g = _grid_state;
	if (g.tutorial_step >= TUTORIAL_STEPS) return;
	const Town *town = Town::GetIfValid(g.tutorial_town);
	const Industry *ind = Industry::GetIfValid(g.tutorial_station);
	if (town == nullptr || ind == nullptr) return;

	StringID str = _tutorial_goals[g.tutorial_step];
	EncodedString text;
	std::string plain;
	switch (g.tutorial_step) {
		case 1: text = GetEncodedString(str, ind->index); plain = GetString(str, ind->index); break;
		case 4: text = GetEncodedString(str); plain = GetString(str); break;
		default: text = GetEncodedString(str, town->index); plain = GetString(str, town->index); break;
	}
	GoalType type = g.tutorial_step == 1 ? GoalType::Industry : GoalType::Town;
	GoalTypeID dest = g.tutorial_step == 1 ? ind->index.base() : town->index.base();

	Backup<CompanyID> cur_company(_current_company, OWNER_DEITY);
	auto [ret, goal] = Command<Commands::CreateGoal>::Do(DoCommandFlag::Execute, c, type, dest, text);
	cur_company.Restore();
	g.tutorial_goal = ret.Succeeded() ? goal.base() : 0xFFFE; // 0xFFFE: step running without a goal entry
	AddNewsItem(GetEncodedString(STR_NEWS_GRID_TUTORIAL_STEP, g.tutorial_step + 1, TUTORIAL_STEPS, plain),
		NewsType::General, NewsStyle::Normal, {}, town->index, {});
}

/**
 * Whether the current tutorial step is fulfilled.
 * @param c Company playing.
 * @return True when done.
 */
static bool GridTutorialStepDone(CompanyID c)
{
	GridGlobalState &g = _grid_state;
	const Town *town = Town::GetIfValid(g.tutorial_town);
	const Industry *ind = Industry::GetIfValid(g.tutorial_station);
	if (town == nullptr || ind == nullptr) return true;
	auto it = _grid_towns.find(town->index);

	switch (g.tutorial_step) {
		case 0: return FindCompanySubstation(c, town->xy, GRID_TOWN_CONNECT_RADIUS) != INVALID_TILE;
		case 1:
			for (const GridPlant *p : GridPlant::Iterate()) {
				if (p->kind == GridPlantKind::Thermal && p->industry == ind->index && p->owner == c) return true;
			}
			return false;
		case 2: return it != _grid_towns.end() && it->second.supplier == c && it->second.served > 0;
		case 3:
			/* A full month with reliable supply after the town got connected. */
			return it != _grid_towns.end() && it->second.supplier == c && it->second.last_reliability >= 980 && TimerGameEconomy::date.base() > g.tutorial_since + 31;
		case 4:
			for (const GridPlant *p : GridPlant::Iterate()) {
				if (p->kind == GridPlantKind::Wind && p->owner == c && p->output > 0) return true;
			}
			return false;
		default: return true;
	}
}

/** Hourly scenario logic. */
void GridScenarioHour()
{
	GridGlobalState &g = _grid_state;
	if (g.scenario != GridScenario::Tutorial || g.tutorial_step >= TUTORIAL_STEPS) return;
	const Company *c = GridScenarioCompany();
	if (c == nullptr) return;

	if (g.tutorial_goal == 0xFFFF) {
		GridTutorialCreateGoal(c->index);
		g.tutorial_since = TimerGameEconomy::date.base();
		return;
	}
	if (!GridTutorialStepDone(c->index)) return;

	Backup<CompanyID> cur_company(_current_company, OWNER_DEITY);
	if (Goal::IsValidID(GoalID(g.tutorial_goal))) Command<Commands::SetGoalCompleted>::Do(DoCommandFlag::Execute, GoalID(g.tutorial_goal), true);
	cur_company.Restore();

	g.tutorial_step++;
	g.tutorial_goal = 0xFFFF;
	g.tutorial_since = TimerGameEconomy::date.base();
	_grid_stats.tutorial_steps_done++;
	if (g.tutorial_step >= TUTORIAL_STEPS) {
		AddNewsItem(GetEncodedString(STR_NEWS_GRID_TUTORIAL_DONE), NewsType::General, NewsStyle::Normal, {}, {}, {});
	} else {
		GridTutorialCreateGoal(c->index);
	}
}

/**
 * Set up the tutorial on the current map: pick a town with a power station nearby.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridSetupTutorial()
{
	const Town *best_town = nullptr;
	const Industry *best_ind = nullptr;
	uint best_score = UINT_MAX;
	for (const Industry *ind : Industry::Iterate()) {
		if (!GridIsPowerStation(ind)) continue;
		for (const Town *t : Town::Iterate()) {
			uint d = DistanceMax(ind->location.tile, t->xy);
			if (d < 15 || d > 45 || t->cache.population < 300) continue;
			/* Prefer a distance of about 25 tiles and a bigger town. */
			uint score = static_cast<uint>(std::abs(static_cast<int>(d) - 25)) * 100 + 100000 / std::max<uint>(1, t->cache.population);
			if (score < best_score) {
				best_score = score;
				best_town = t;
				best_ind = ind;
			}
		}
	}
	if (best_town == nullptr) return "no town with a power station 15-45 tiles away";
	_grid_state.scenario = GridScenario::Tutorial;
	_grid_state.tutorial_step = 0;
	_grid_state.tutorial_goal = 0xFFFF;
	_grid_state.tutorial_town = best_town->index;
	_grid_state.tutorial_station = best_ind->index;
	GridConsoleReport(fmt::format("GTD_SCENARIO tutorial town={} station={} distance={}", best_town->index.base(), best_ind->index.base(), DistanceMax(best_ind->location.tile, best_town->xy)));
	return {};
}

/**
 * Set up the weak region: a remote town cluster fed by one long line from a power station,
 * with wind turbines and badly tuned governors, so that ramps and faults destabilise it.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridSetupWeakRegion()
{
	const Company *c = Company::GetIfValid(_local_company);
	if (c == nullptr) return "no local company";

	/* The power station and town pair with the longest distance up to 70 tiles. */
	const Town *town = nullptr;
	const Industry *station = nullptr;
	uint best = 0;
	for (const Industry *ind : Industry::Iterate()) {
		if (!GridIsPowerStation(ind)) continue;
		for (const Town *t : Town::Iterate()) {
			uint d = DistanceMax(ind->location.tile, t->xy);
			if (d > 70 || t->cache.population < 400) continue;
			if (d > best) {
				best = d;
				town = t;
				station = ind;
			}
		}
	}
	if (town == nullptr || best < 35) return "no suitable remote town";

	Backup<CompanyID> cur_company(_current_company, c->index);
	Company::Get(c->index)->money = std::max<Money>(Company::Get(c->index)->money, 2000000);
	std::string result;
	TileIndex s1 = GridConsoleBuildNear(TileAddXY(station->location.tile, station->location.w / 2, station->location.h / 2), OBJECT_SUBSTATION, 6);
	TileIndex s2 = GridConsoleBuildNear(town->xy, OBJECT_SUBSTATION, 8);
	if (s1 == INVALID_TILE || s2 == INVALID_TILE) {
		result = "no substation sites";
	} else {
		result = GridConsoleConnect(s1, s2);
	}
	if (result.empty()) {
		/* Wind farm and a small battery in the remote region. */
		for (int i = 0; i < 4; i++) GridConsoleBuildNear(TileAddWrap(s2, 3, i * 2 - 3) != INVALID_TILE ? TileAddWrap(s2, 3, i * 2 - 3) : s2, OBJECT_WIND_TURBINE, 3);
		GridConsoleBuildNear(s2, OBJECT_BATTERY, 4);
	}
	cur_company.Restore();
	if (!result.empty()) return result;

	_grid_state.scenario = GridScenario::WeakRegion;
	_grid_state.tutorial_town = town->index;
	_grid_state.tutorial_station = station->index;
	_grid_state.weak_governor = 1;
	AddNewsItem(GetEncodedString(STR_NEWS_GRID_WEAK_REGION, town->index), NewsType::General, NewsStyle::Normal, {}, town->index, {});
	GridConsoleReport(fmt::format("GTD_SCENARIO weak town={} station={} line_length={} s1={} s2={} town_xy={} station_tile={}", town->index.base(), station->index.base(), DistanceMax(s1, s2), s1.base(), s2.base(), town->xy.base(), station->location.tile.base()));
	return {};
}

/**
 * Apply scenario specific settings to plants that the topology just created.
 * Called every hour after the topology rebuild.
 */
void GridScenarioTopology()
{
	if (_grid_state.scenario != GridScenario::WeakRegion || _grid_state.weak_governor == 0) return;
	/* The weak region starts with aggressive, slow governors on its power station. */
	for (GridPlant *p : GridPlant::Iterate()) {
		if (p->kind == GridPlantKind::Thermal && p->industry == _grid_state.tutorial_station && Company::IsValidID(p->owner)) {
			p->gov_gain = FixFromInt(300);
			p->gov_delay = 12;
			_grid_state.weak_governor = 0;
		}
	}
}

/**
 * Create a scenario on the current map.
 * @param name "tutorial" or "weak".
 * @return Empty string on success, else the failure reason.
 */
std::string GridCreateScenario(std::string_view name)
{
	if (name == "tutorial") return GridSetupTutorial();
	if (name == "weak") return GridSetupWeakRegion();
	return "unknown scenario";
}
