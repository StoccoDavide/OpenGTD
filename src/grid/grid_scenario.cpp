/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_scenario.cpp Scenarios: the tutorials (goal driven state machines with Story Book pages) and the weak region.
 *
 * Scenarios are created on a generated map by the console command 'gtd_scenario' and saved as
 * savegames. The tutorial state is part of the grid state and advances inside the game loop.
 * Goals and story pages are created at run time (never stored in the shipped scenario files),
 * exactly like a game script would do it, through the deity commands.
 */

#include "../stdafx.h"
#include "../core/format.hpp"
#include "../company_base.h"
#include "../company_func.h"
#include "../core/backup_type.hpp"
#include "../command_func.h"
#include "../goal_cmd.h"
#include "../goal_base.h"
#include "../story_cmd.h"
#include "../story_base.h"
#include "../industry.h"
#include "../town.h"
#include "../object_base.h"
#include "../tile_map.h"
#include "../news_func.h"
#include "../viewport_func.h"
#include "../strings_func.h"
#include "../timer/timer_game_economy.h"
#include "grid.h"
#include "grid_cmd.h"
#include "grid_sim.h"
#include "grid_console.h"
#include "grid_planner.h"
#include "grid_planner_cmd.h"

#include "../table/strings.h"

#include "../safeguards.h"

static constexpr uint16_t TUTORIAL_GOAL_PENDING = 0xFFFF; ///< The goal (and story page) of the current step still has to be created.
static constexpr uint16_t TUTORIAL_GOAL_NONE = 0xFFFE; ///< The current step runs without a goal entry.

static constexpr uint GRID_STABILITY_MAX_GAIN = 30; ///< Stability tutorial: highest governor gain (MW/Hz) accepted as retuned.
static constexpr uint GRID_STABILITY_MAX_DELAY = 2; ///< Stability tutorial: longest governor delay (0.1 s) accepted as retuned.
static constexpr int32_t GRID_STABILITY_DAYS = 30; ///< Stability tutorial: days without a frequency event to finish.
static constexpr uint16_t GRID_ECONOMY_HIGH_TARIFF = 150; ///< Economy tutorial: tariff to reach in the first step.
static constexpr uint GRID_ECONOMY_MAX_PYLONS = 2; ///< Economy tutorial: pylons allowed near the second town.
static constexpr int32_t GRID_RESERVE_DAYS = 2; ///< First tutorial, reserve step: days of full supply while the power station is out.
static constexpr uint16_t GRID_RESERVE_OUTAGE_HOURS = 24 * 30; ///< First tutorial, reserve step: repair time of the failed unit when the step starts.
static constexpr uint16_t GRID_RESERVE_MIN_HOURS = 24; ///< First tutorial, reserve step: the unit stays out at least this long until the step is done.

/** Which scenario objects the texts of a step refer to (their string parameters). */
enum class GridTutorialParams : uint8_t {
	None, ///< No parameters.
	Town, ///< The scenario town.
	Industry, ///< The scenario power station.
	TownIndustry, ///< The scenario town, then the power station.
	Town2, ///< The second town.
	TownTown2, ///< The scenario town, then the second town.
	Retune, ///< Stability tutorial: power station, gain and delay limits.
};

/** One step of a tutorial. */
struct GridTutorialStep {
	StringID goal; ///< Short goal text (Goals list, news).
	StringID title; ///< Title of the step's story page.
	StringID text; ///< Explanation on the step's story page.
	GridTutorialParams params; ///< Parameters of goal and text.
	bool (*done)(CompanyID c); ///< Whether the step is fulfilled.
	void (*start)(CompanyID c) = nullptr; ///< Called when the step starts (optional).
	void (*hour)(CompanyID c) = nullptr; ///< Called every hour while the step is the current one (optional).
	void (*finish)(CompanyID c) = nullptr; ///< Called when the step is done (optional).
};

/** A tutorial: introduction, steps and closing page. */
struct GridTutorialDef {
	GridScenario scenario; ///< Scenario this definition belongs to.
	StringID intro_title; ///< Title of the introduction page.
	StringID intro_text; ///< Text of the introduction page.
	GridTutorialParams intro_params; ///< Parameters of the introduction text.
	std::span<const GridTutorialStep> steps; ///< The steps.
	StringID done_title; ///< Title of the closing page.
	StringID done_text; ///< Text of the closing page (parameter: the scenario town).
};

/** A frequency event (collapse or load shedding) of the scenario company happened in the current hour. Reset every hour; never saved. */
static bool _grid_scenario_event_this_hour = false;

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
	TileIndex best = INVALID_TILE;
	for (const Object *o : Object::Iterate()) {
		if (o->type != OBJECT_SUBSTATION || GetTileOwner(o->location.tile) != c) continue;
		uint d = DistanceMax(o->location.tile, tile);
		if (d <= radius && (best == INVALID_TILE || d < DistanceMax(best, tile))) best = o->location.tile;
	}
	return best;
}

/**
 * The thermal plant of the scenario power station, when the company runs it.
 * @param c Company.
 * @return The plant or nullptr.
 */
static const GridPlant *ScenarioPlant(CompanyID c)
{
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (p->kind == GridPlantKind::Thermal && p->industry == _grid_state.tutorial_station && p->owner == c) return p;
	}
	return nullptr;
}

/**
 * The thermal plant of the scenario power station, for changing its outage state.
 * @param c Company running it.
 * @return The plant or nullptr.
 */
static GridPlant *ScenarioPlantMutable(CompanyID c)
{
	for (GridPlant *p : GridPlant::Iterate()) {
		if (p->kind == GridPlantKind::Thermal && p->industry == _grid_state.tutorial_station && p->owner == c) return p;
	}
	return nullptr;
}

/**
 * Grid state of a town of the scenario.
 * @param town Town.
 * @return The state or nullptr.
 */
static const GridTownState *ScenarioTownState(TownID town)
{
	auto it = _grid_towns.find(town);
	return it == _grid_towns.end() ? nullptr : &it->second;
}

/* ---------- Tutorial 1: first grid ---------- */

static bool TownSubstationDone(CompanyID c)
{
	const Town *town = Town::GetIfValid(_grid_state.tutorial_town);
	return town == nullptr || FindCompanySubstation(c, town->xy, GRID_TOWN_CONNECT_RADIUS) != INVALID_TILE;
}

static bool PlantSubstationDone(CompanyID c)
{
	return ScenarioPlant(c) != nullptr;
}

static bool TownSuppliedDone(CompanyID c)
{
	const GridTownState *ts = ScenarioTownState(_grid_state.tutorial_town);
	return ts != nullptr && ts->supplier == c && ts->served > 0;
}

static bool TariffChangedDone(CompanyID c)
{
	return GridFindCompanyState(c).tariff != 100;
}

static bool ReliableMonthDone(CompanyID c)
{
	/* A full month with reliable supply after the step started. */
	const GridTownState *ts = ScenarioTownState(_grid_state.tutorial_town);
	return ts != nullptr && ts->supplier == c && ts->last_reliability >= 980 && TimerGameEconomy::date.base() > _grid_state.tutorial_since + 31;
}

static bool WindProducingDone(CompanyID c)
{
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (p->kind == GridPlantKind::Wind && p->owner == c && p->output > 0) return true;
	}
	return false;
}

/**
 * Reserve step: the power station's unit fails on purpose (a scripted forced outage).
 * @param c Company playing.
 */
static void ReserveStart(CompanyID c)
{
	GridPlant *p = ScenarioPlantMutable(c);
	if (p == nullptr) return;
	p->outage_hours = std::max(p->outage_hours, GRID_RESERVE_OUTAGE_HOURS);
	p->outage_planned = false;
}

/**
 * Reserve step, every hour: the unit stays out until the step is done, and every hour the town
 * is not fully supplied restarts the count of days.
 * @param c Company playing.
 */
static void ReserveHour(CompanyID c)
{
	GridPlant *p = ScenarioPlantMutable(c);
	if (p != nullptr) p->outage_hours = std::max(p->outage_hours, GRID_RESERVE_MIN_HOURS);
	const GridTownState *ts = ScenarioTownState(_grid_state.tutorial_town);
	if (ts == nullptr || ts->supplier != c || ts->demand <= 0 || ts->served * 100 < ts->demand * 99) _grid_state.tutorial_since = TimerGameEconomy::date.base();
}

/**
 * Whether the company owns firm capacity besides the map power stations: a plant that does not
 * depend on the weather, or storage.
 * @param c Company.
 * @return True when it has such a plant.
 */
static bool HasOwnReserve(CompanyID c)
{
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (p->owner == c && !p->IsIndustryPlant() && p->kind != GridPlantKind::Wind && p->kind != GridPlantKind::Solar) return true;
	}
	return false;
}

/**
 * Reserve step: the company built reserve, and the town was fully supplied for
 * #GRID_RESERVE_DAYS days while the station was out.
 * @param c Company playing.
 * @return True when done.
 */
static bool ReserveDone(CompanyID c)
{
	return HasOwnReserve(c) && TimerGameEconomy::date.base() > _grid_state.tutorial_since + GRID_RESERVE_DAYS;
}

/**
 * Reserve step done: the power station is repaired within the hour.
 * @param c Company playing.
 */
static void ReserveFinish(CompanyID c)
{
	GridPlant *p = ScenarioPlantMutable(c);
	if (p != nullptr && !p->outage_planned) p->outage_hours = std::min<uint16_t>(p->outage_hours, 1);
}

static constexpr uint8_t GRID_TUTORIAL1_RESERVE_STEP = 6; ///< First tutorial: index of the reserve step.

/** Steps of the first tutorial. */
static const GridTutorialStep _tutorial_first_steps[] = {
	{ STR_GRID_TUTORIAL1_GOAL_TOWN_SUBSTATION, STR_GRID_TUTORIAL1_TITLE_TOWN_SUBSTATION, STR_GRID_TUTORIAL1_TEXT_TOWN_SUBSTATION, GridTutorialParams::Town, TownSubstationDone },
	{ STR_GRID_TUTORIAL1_GOAL_PLANT_SUBSTATION, STR_GRID_TUTORIAL1_TITLE_PLANT_SUBSTATION, STR_GRID_TUTORIAL1_TEXT_PLANT_SUBSTATION, GridTutorialParams::Industry, PlantSubstationDone },
	{ STR_GRID_TUTORIAL1_GOAL_CONNECT, STR_GRID_TUTORIAL1_TITLE_CONNECT, STR_GRID_TUTORIAL1_TEXT_CONNECT, GridTutorialParams::Town, TownSuppliedDone },
	{ STR_GRID_TUTORIAL1_GOAL_TARIFF, STR_GRID_TUTORIAL1_TITLE_TARIFF, STR_GRID_TUTORIAL1_TEXT_TARIFF, GridTutorialParams::None, TariffChangedDone },
	{ STR_GRID_TUTORIAL1_GOAL_RELIABLE, STR_GRID_TUTORIAL1_TITLE_RELIABLE, STR_GRID_TUTORIAL1_TEXT_RELIABLE, GridTutorialParams::Town, ReliableMonthDone },
	{ STR_GRID_TUTORIAL1_GOAL_WIND, STR_GRID_TUTORIAL1_TITLE_WIND, STR_GRID_TUTORIAL1_TEXT_WIND, GridTutorialParams::None, WindProducingDone },
	{ STR_GRID_TUTORIAL1_GOAL_RESERVE, STR_GRID_TUTORIAL1_TITLE_RESERVE, STR_GRID_TUTORIAL1_TEXT_RESERVE, GridTutorialParams::TownIndustry, ReserveDone, ReserveStart, ReserveHour, ReserveFinish },
};

/* ---------- Tutorial 2: stability and governors ---------- */

static bool FrequencyEventDone(CompanyID)
{
	return _grid_scenario_event_this_hour;
}

static bool GovernorsRetunedDone(CompanyID c)
{
	const GridPlant *p = ScenarioPlant(c);
	return p != nullptr && p->gov_gain <= FixFromInt(GRID_STABILITY_MAX_GAIN) && p->gov_delay <= GRID_STABILITY_MAX_DELAY;
}

static bool StableDaysDone(CompanyID c)
{
	/* GridScenarioOnFrequencyEvent restarts the period at every event. */
	return TownSuppliedDone(c) && TimerGameEconomy::date.base() > _grid_state.tutorial_since + GRID_STABILITY_DAYS;
}

/** Steps of the stability tutorial. */
static const GridTutorialStep _tutorial_stability_steps[] = {
	{ STR_GRID_TUTORIAL2_GOAL_WATCH, STR_GRID_TUTORIAL2_TITLE_WATCH, STR_GRID_TUTORIAL2_TEXT_WATCH, GridTutorialParams::Town, FrequencyEventDone },
	{ STR_GRID_TUTORIAL2_GOAL_RETUNE, STR_GRID_TUTORIAL2_TITLE_RETUNE, STR_GRID_TUTORIAL2_TEXT_RETUNE, GridTutorialParams::Retune, GovernorsRetunedDone },
	{ STR_GRID_TUTORIAL2_GOAL_STABLE, STR_GRID_TUTORIAL2_TITLE_STABLE, STR_GRID_TUTORIAL2_TEXT_STABLE, GridTutorialParams::Town, StableDaysDone },
};

/* ---------- Tutorial 3: economy and public opinion ---------- */

static bool TariffHighDone(CompanyID c)
{
	return GridFindCompanyState(c).tariff >= GRID_ECONOMY_HIGH_TARIFF;
}

static bool PriceOppositionDone(CompanyID)
{
	const GridTownState *ts = ScenarioTownState(_grid_state.tutorial_town);
	return ts != nullptr && ts->opp_price > 0;
}

static bool TariffNormalDone(CompanyID c)
{
	return GridFindCompanyState(c).tariff <= 100;
}

static bool AcceptedLineDone(CompanyID c)
{
	const Town *town = Town::GetIfValid(_grid_state.tutorial_town2);
	if (town == nullptr) return true;
	const GridTownState *ts = ScenarioTownState(town->index);
	if (ts == nullptr || ts->supplier != c || ts->served <= 0) return false;
	uint pylons = 0;
	uint radius = GridTownConcernRadius(town);
	for (const Object *o : Object::Iterate()) {
		if (o->type == OBJECT_PYLON && DistanceMax(o->location.tile, town->xy) <= radius) pylons++;
	}
	return pylons <= GRID_ECONOMY_MAX_PYLONS;
}

/** Steps of the economy tutorial. */
static const GridTutorialStep _tutorial_economy_steps[] = {
	{ STR_GRID_TUTORIAL3_GOAL_TARIFF_UP, STR_GRID_TUTORIAL3_TITLE_TARIFF_UP, STR_GRID_TUTORIAL3_TEXT_TARIFF_UP, GridTutorialParams::Town, TariffHighDone },
	{ STR_GRID_TUTORIAL3_GOAL_OPPOSITION, STR_GRID_TUTORIAL3_TITLE_OPPOSITION, STR_GRID_TUTORIAL3_TEXT_OPPOSITION, GridTutorialParams::Town, PriceOppositionDone },
	{ STR_GRID_TUTORIAL3_GOAL_TARIFF_DOWN, STR_GRID_TUTORIAL3_TITLE_TARIFF_DOWN, STR_GRID_TUTORIAL3_TEXT_TARIFF_DOWN, GridTutorialParams::Town, TariffNormalDone },
	{ STR_GRID_TUTORIAL3_GOAL_ACCEPTED, STR_GRID_TUTORIAL3_TITLE_ACCEPTED, STR_GRID_TUTORIAL3_TEXT_ACCEPTED, GridTutorialParams::Town2, AcceptedLineDone },
};

/** All scenarios with story pages. The weak region only has an introduction. */
static const GridTutorialDef _tutorials[] = {
	{ GridScenario::Tutorial, STR_GRID_TUTORIAL1_INTRO_TITLE, STR_GRID_TUTORIAL1_INTRO, GridTutorialParams::TownIndustry, _tutorial_first_steps, STR_GRID_TUTORIAL1_DONE_TITLE, STR_GRID_TUTORIAL1_DONE },
	{ GridScenario::WeakRegion, STR_GRID_WEAK_INTRO_TITLE, STR_GRID_WEAK_INTRO, GridTutorialParams::TownIndustry, {}, INVALID_STRING_ID, INVALID_STRING_ID },
	{ GridScenario::TutorialStability, STR_GRID_TUTORIAL2_INTRO_TITLE, STR_GRID_TUTORIAL2_INTRO, GridTutorialParams::TownIndustry, _tutorial_stability_steps, STR_GRID_TUTORIAL2_DONE_TITLE, STR_GRID_TUTORIAL2_DONE },
	{ GridScenario::TutorialEconomy, STR_GRID_TUTORIAL3_INTRO_TITLE, STR_GRID_TUTORIAL3_INTRO, GridTutorialParams::TownTown2, _tutorial_economy_steps, STR_GRID_TUTORIAL3_DONE_TITLE, STR_GRID_TUTORIAL3_DONE },
};

/**
 * The definition of the running scenario.
 * @return The definition or nullptr.
 */
static const GridTutorialDef *GridCurrentTutorial()
{
	for (const GridTutorialDef &def : _tutorials) {
		if (def.scenario == _grid_state.scenario) return &def;
	}
	return nullptr;
}

/**
 * Number of steps of the running tutorial.
 * @return Number of steps (0 without a tutorial).
 */
uint GridTutorialStepCount()
{
	const GridTutorialDef *def = GridCurrentTutorial();
	return def == nullptr ? 0 : static_cast<uint>(def->steps.size());
}

/**
 * Whether a tutorial runs and is not finished yet. Tutorials are predictable: no random unit
 * failures or storms, and the regulator does not assess the company (DECISIONS 85).
 * Derived from the saved scenario state only, so it is the same on every client.
 * @return True while a tutorial with goals is in progress.
 */
bool GridTutorialRunning()
{
	switch (_grid_state.scenario) {
		case GridScenario::Tutorial:
		case GridScenario::TutorialStability:
		case GridScenario::TutorialEconomy:
			return _grid_state.tutorial_step < GridTutorialStepCount();
		default:
			return false;
	}
}

/** Most parameters a tutorial string takes (the news of a step includes the goal through {STRING4}). */
static constexpr size_t GRID_TUTORIAL_MAX_PARAMS = 4;

/**
 * Get the parameters of a tutorial string: the scenario objects it refers to.
 * @param params Parameters it takes.
 * @return The parameters.
 */
static std::vector<StringParameter> GridTutorialParameters(GridTutorialParams params)
{
	const GridGlobalState &g = _grid_state;
	switch (params) {
		case GridTutorialParams::Town: return {g.tutorial_town};
		case GridTutorialParams::Industry: return {g.tutorial_station};
		case GridTutorialParams::TownIndustry: return {g.tutorial_town, g.tutorial_station};
		case GridTutorialParams::Town2: return {g.tutorial_town2};
		case GridTutorialParams::TownTown2: return {g.tutorial_town, g.tutorial_town2};
		case GridTutorialParams::Retune: return {g.tutorial_station, GRID_STABILITY_MAX_GAIN, GRID_STABILITY_MAX_DELAY / 10, GRID_STABILITY_MAX_DELAY % 10};
		default: return {};
	}
}

/**
 * Format a tutorial string with the scenario objects it refers to.
 * @param str String.
 * @param params Parameters it takes.
 * @return The encoded string.
 */
static EncodedString GridTutorialText(StringID str, GridTutorialParams params)
{
	return GetEncodedStringWithArgs(str, GridTutorialParameters(params));
}

/**
 * Create a story page for the company and show it, as a game script would.
 * Must be called with _current_company == OWNER_DEITY.
 * @param c Company the page is for.
 * @param title Title.
 * @param text Body text.
 * @param params What the step refers to; adds a button that scrolls the map there.
 * @param goal Goal to show on the page, or GoalID::Invalid().
 */
static void GridTutorialStoryPage(CompanyID c, EncodedString title, EncodedString text, GridTutorialParams params, GoalID goal)
{
	auto [ret, page] = Command<Commands::CreateStoryPage>::Do(DoCommandFlag::Execute, c, title);
	if (ret.Failed()) return;
	Command<Commands::CreateStoryPageElement>::Do(DoCommandFlag::Execute, TileIndex{}, page, StoryPageElementType::Text, 0, text);
	if (goal != GoalID::Invalid()) Command<Commands::CreateStoryPageElement>::Do(DoCommandFlag::Execute, TileIndex{}, page, StoryPageElementType::Goal, goal.base(), EncodedString{});

	const Town *town = Town::GetIfValid(params == GridTutorialParams::Town2 ? _grid_state.tutorial_town2 : _grid_state.tutorial_town);
	const Industry *ind = Industry::GetIfValid(_grid_state.tutorial_station);
	if ((params == GridTutorialParams::Industry || params == GridTutorialParams::Retune || params == GridTutorialParams::TownIndustry) && ind != nullptr) {
		Command<Commands::CreateStoryPageElement>::Do(DoCommandFlag::Execute, ind->location.tile, page, StoryPageElementType::Location, 0, GetEncodedString(STR_GRID_TUTORIAL_SHOW_INDUSTRY, ind->index));
	}
	if (params != GridTutorialParams::None && params != GridTutorialParams::Industry && params != GridTutorialParams::Retune && town != nullptr) {
		Command<Commands::CreateStoryPageElement>::Do(DoCommandFlag::Execute, town->xy, page, StoryPageElementType::Location, 0, GetEncodedString(STR_GRID_TUTORIAL_SHOW_TOWN, town->index));
	}
	Command<Commands::ShowStoryPage>::Do(DoCommandFlag::Execute, page);
}

/**
 * Create the goal and the story page of the current tutorial step.
 * @param c Company playing.
 * @param def Tutorial.
 */
static void GridTutorialStartStep(CompanyID c, const GridTutorialDef &def)
{
	GridGlobalState &g = _grid_state;
	if (g.tutorial_step >= def.steps.size()) return;
	const GridTutorialStep &step = def.steps[g.tutorial_step];

	GoalType type = GoalType::None;
	GoalTypeID dest = 0;
	switch (step.params) {
		case GridTutorialParams::Town:
		case GridTutorialParams::TownIndustry:
		case GridTutorialParams::TownTown2:
			if (Town::IsValidID(g.tutorial_town)) { type = GoalType::Town; dest = g.tutorial_town.base(); }
			break;
		case GridTutorialParams::Town2:
			if (Town::IsValidID(g.tutorial_town2)) { type = GoalType::Town; dest = g.tutorial_town2.base(); }
			break;
		case GridTutorialParams::Industry:
		case GridTutorialParams::Retune:
			if (Industry::IsValidID(g.tutorial_station)) { type = GoalType::Industry; dest = g.tutorial_station.base(); }
			break;
		default: break;
	}

	uint count = static_cast<uint>(def.steps.size());

	Backup<CompanyID> cur_company(_current_company, OWNER_DEITY);
	auto [ret, goal] = Command<Commands::CreateGoal>::Do(DoCommandFlag::Execute, c, type, dest, GridTutorialText(step.goal, step.params));
	g.tutorial_goal = ret.Succeeded() ? goal.base() : TUTORIAL_GOAL_NONE;
	GridTutorialStoryPage(c, GetEncodedString(STR_GRID_TUTORIAL_STEP_TITLE, g.tutorial_step + 1, count, step.title), GridTutorialText(step.text, step.params), step.params, ret.Succeeded() ? goal : GoalID::Invalid());
	cur_company.Restore();

	g.tutorial_since = TimerGameEconomy::date.base();
	if (step.start != nullptr) step.start(c);
	/* The goal goes into the news as a string id with its parameters, so each client shows it in its own language. */
	std::vector<StringParameter> news_params = {g.tutorial_step + 1, count, step.goal};
	for (StringParameter &param : GridTutorialParameters(step.params)) news_params.push_back(std::move(param));
	news_params.resize(3 + GRID_TUTORIAL_MAX_PARAMS, StringParameter{uint64_t{0}});
	AddNewsItem(GetEncodedStringWithArgs(STR_NEWS_GRID_TUTORIAL_STEP, news_params), NewsType::General, NewsStyle::Normal, {}, {}, {});
}

/** Hourly scenario logic. */
void GridScenarioHour()
{
	GridGlobalState &g = _grid_state;
	const GridTutorialDef *def = GridCurrentTutorial();
	if (def == nullptr) return;
	const Company *c = GridScenarioCompany();
	if (c == nullptr) return;

	if (g.tutorial_goal == TUTORIAL_GOAL_PENDING) {
		if (g.tutorial_step == 0) {
			/* First hour of the scenario: the introduction. */
			Backup<CompanyID> cur_company(_current_company, OWNER_DEITY);
			GridTutorialStoryPage(c->index, GridTutorialText(def->intro_title, GridTutorialParams::None), GridTutorialText(def->intro_text, def->intro_params), def->intro_params, GoalID::Invalid());
			cur_company.Restore();
			/* Client side only: show the player where the scenario takes place. */
			const Town *town = Town::GetIfValid(g.tutorial_town);
			if (town != nullptr && c->index == _local_company) ScrollMainWindowToTile(town->xy, true);
		}
		if (g.tutorial_step < def->steps.size()) {
			GridTutorialStartStep(c->index, *def);
		} else {
			g.tutorial_goal = TUTORIAL_GOAL_NONE;
		}
		return;
	}
	if (g.tutorial_step >= def->steps.size()) return;

	const GridTutorialStep &step = def->steps[g.tutorial_step];
	if (step.hour != nullptr) step.hour(c->index);
	if (!step.done(c->index)) return;
	if (step.finish != nullptr) step.finish(c->index);

	Backup<CompanyID> cur_company(_current_company, OWNER_DEITY);
	if (Goal::IsValidID(GoalID(g.tutorial_goal))) Command<Commands::SetGoalCompleted>::Do(DoCommandFlag::Execute, GoalID(g.tutorial_goal), true);
	cur_company.Restore();

	g.tutorial_step++;
	g.tutorial_goal = TUTORIAL_GOAL_NONE;
	g.tutorial_since = TimerGameEconomy::date.base();
	_grid_stats.tutorial_steps_done++;
	if (g.tutorial_step >= def->steps.size()) {
		Backup<CompanyID> deity(_current_company, OWNER_DEITY);
		GridTutorialStoryPage(c->index, GridTutorialText(def->done_title, GridTutorialParams::None), GridTutorialText(def->done_text, GridTutorialParams::Town), GridTutorialParams::None, GoalID::Invalid());
		deity.Restore();
		AddNewsItem(GetEncodedString(STR_NEWS_GRID_TUTORIAL_DONE), NewsType::General, NewsStyle::Normal, {}, {}, {});
	} else {
		GridTutorialStartStep(c->index, *def);
	}
}

/**
 * A frequency event (collapse or under-frequency load shedding) happened in an island.
 * Called from the hourly simulation, so it is part of the deterministic game state.
 * @param owner Owner of the island.
 */
void GridScenarioOnFrequencyEvent(Owner owner)
{
	const Company *c = GridScenarioCompany();
	if (c == nullptr || owner != c->index || _grid_state.scenario != GridScenario::TutorialStability) return;
	_grid_scenario_event_this_hour = true;
	/* The stable period of the last step starts again. */
	if (_grid_state.tutorial_step == 2) _grid_state.tutorial_since = TimerGameEconomy::date.base();
}

/**
 * Reset the scenario part of the grid state before setting up a scenario.
 * @param scenario Scenario.
 * @param town Scenario town.
 * @param station Scenario power station.
 */
static void GridScenarioStart(GridScenario scenario, const Town *town, const Industry *station)
{
	GridGlobalState &g = _grid_state;
	g.scenario = scenario;
	g.tutorial_step = 0;
	g.tutorial_goal = TUTORIAL_GOAL_PENDING;
	g.tutorial_town = town->index;
	g.tutorial_station = station->index;
	g.tutorial_town2 = TownID::Invalid();
	g.tutorial_since = TimerGameEconomy::date.base();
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
	GridScenarioStart(GridScenario::Tutorial, best_town, best_ind);
	GridConsoleReport(fmt::format("GTD_SCENARIO tutorial town={} station={} distance={}", best_town->index.base(), best_ind->index.base(), DistanceMax(best_ind->location.tile, best_town->xy)));
	return {};
}

/**
 * Build the grid of a remote region: a substation at the power station, one in the town, a line
 * between them, wind turbines and a battery in the town.
 * @param c Company building.
 * @param station Power station.
 * @param town Town.
 * @param[out] s1 Substation at the power station.
 * @param[out] s2 Substation in the town.
 * @param renewables Number of wind turbines to build (plus one battery when not zero).
 * @return Empty string on success, else the failure reason.
 */
static std::string GridBuildRegion(CompanyID c, const Industry *station, const Town *town, TileIndex &s1, TileIndex &s2, int renewables)
{
	Backup<CompanyID> cur_company(_current_company, c);
	Company::Get(c)->money = std::max<Money>(Company::Get(c)->money, 2000000);
	std::string result;
	s1 = GridConsoleBuildNear(TileAddXY(station->location.tile, station->location.w / 2, station->location.h / 2), OBJECT_SUBSTATION, 6);
	s2 = GridConsoleBuildNear(town->xy, OBJECT_SUBSTATION, 8);
	if (s1 == INVALID_TILE || s2 == INVALID_TILE) {
		result = "no substation sites";
	} else {
		result = GridConsoleConnect(s1, s2);
	}
	if (result.empty() && renewables > 0) {
		/* Wind farm and a small battery in the remote region. */
		for (int i = 0; i < renewables; i++) GridConsoleBuildNear(TileAddWrap(s2, 3, i * 2 - 3) != INVALID_TILE ? TileAddWrap(s2, 3, i * 2 - 3) : s2, OBJECT_WIND_TURBINE, 3);
		GridConsoleBuildNear(s2, OBJECT_BATTERY, 4);
	}
	cur_company.Restore();
	return result;
}

/**
 * Set up a region with badly tuned governors: a town fed by one line from a power station.
 * @param scenario WeakRegion (the longest distance up to 70 tiles) or TutorialStability (about 30 tiles).
 * @return Empty string on success, else the failure reason.
 */
static std::string GridSetupUnstableRegion(GridScenario scenario)
{
	const Company *c = Company::GetIfValid(_local_company);
	if (c == nullptr) return "no local company";
	bool weak = scenario == GridScenario::WeakRegion;

	const Town *town = nullptr;
	const Industry *station = nullptr;
	int best = INT_MAX;
	for (const Industry *ind : Industry::Iterate()) {
		if (!GridIsPowerStation(ind)) continue;
		for (const Town *t : Town::Iterate()) {
			uint d = DistanceMax(ind->location.tile, t->xy);
			if (d > 70 || t->cache.population < 400 || (!weak && (d < 20 || d > 45))) continue;
			int score = weak ? -static_cast<int>(d) : std::abs(static_cast<int>(d) - 30);
			if (score < best) {
				best = score;
				town = t;
				station = ind;
			}
		}
	}
	if (town == nullptr || (weak && DistanceMax(station->location.tile, town->xy) < 35)) return "no suitable remote town";

	TileIndex s1, s2;
	std::string result = GridBuildRegion(c->index, station, town, s1, s2, weak ? 4 : 2);
	if (!result.empty()) return result;

	GridScenarioStart(scenario, town, station);
	_grid_state.weak_governor = 1;
	if (weak) AddNewsItem(GetEncodedString(STR_NEWS_GRID_WEAK_REGION, town->index), NewsType::General, NewsStyle::Normal, {}, town->index, {});
	GridConsoleReport(fmt::format("GTD_SCENARIO {} town={} station={} line_length={} s1={} s2={} town_xy={} station_tile={}", weak ? "weak" : "stability", town->index.base(), station->index.base(), DistanceMax(s1, s2), s1.base(), s2.base(), town->xy.base(), station->location.tile.base()));
	return {};
}

/**
 * Set up the economy tutorial: a power station supplying a town, and a second town to connect.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridSetupEconomy()
{
	const Company *c = Company::GetIfValid(_local_company);
	if (c == nullptr) return "no local company";

	const Town *town = nullptr;
	const Town *town2 = nullptr;
	const Industry *station = nullptr;
	uint best = UINT_MAX;
	for (const Industry *ind : Industry::Iterate()) {
		if (!GridIsPowerStation(ind)) continue;
		for (const Town *t : Town::Iterate()) {
			uint d = DistanceMax(ind->location.tile, t->xy);
			if (d < 10 || d > 40 || t->cache.population < 250) continue;
			for (const Town *t2 : Town::Iterate()) {
				uint d2 = DistanceMax(ind->location.tile, t2->xy);
				if (t2 == t || d2 < 12 || d2 > 60 || t2->cache.population < 150 || DistanceMax(t->xy, t2->xy) < 20) continue;
				uint score = static_cast<uint>(std::abs(static_cast<int>(d) - 20) + std::abs(static_cast<int>(d2) - 30));
				if (score < best) {
					best = score;
					town = t;
					town2 = t2;
					station = ind;
				}
			}
		}
	}
	if (town == nullptr) return "no power station with two towns nearby";

	TileIndex s1, s2;
	std::string result = GridBuildRegion(c->index, station, town, s1, s2, 0);
	if (!result.empty()) return result;

	GridScenarioStart(GridScenario::TutorialEconomy, town, station);
	_grid_state.tutorial_town2 = town2->index;
	GridConsoleReport(fmt::format("GTD_SCENARIO economy town={} town2={} station={} s1={} s2={}", town->index.base(), town2->index.base(), station->index.base(), s1.base(), s2.base()));
	return {};
}

/**
 * Apply scenario specific settings to plants that the topology just created.
 * Called every hour after the topology rebuild.
 */
void GridScenarioTopology()
{
	_grid_scenario_event_this_hour = false;
	if (_grid_state.weak_governor == 0) return;
	if (_grid_state.scenario != GridScenario::WeakRegion && _grid_state.scenario != GridScenario::TutorialStability) return;
	/* The region starts with aggressive, slow governors on its power station; the tutorial uses
	 * milder (but still unstable) values, so that retuning them needs fewer clicks. */
	bool weak = _grid_state.scenario == GridScenario::WeakRegion;
	for (GridPlant *p : GridPlant::Iterate()) {
		if (p->kind == GridPlantKind::Thermal && p->industry == _grid_state.tutorial_station && Company::IsValidID(p->owner)) {
			p->gov_gain = FixFromInt(weak ? 300 : 100);
			p->gov_delay = weak ? 12 : 8;
			_grid_state.weak_governor = 0;
		}
	}
}

/**
 * Create a scenario on the current map.
 * @param name "tutorial", "stability", "economy" or "weak".
 * @return Empty string on success, else the failure reason.
 */
std::string GridCreateScenario(std::string_view name)
{
	std::string result;
	if (name == "tutorial") {
		result = GridSetupTutorial();
	} else if (name == "stability") {
		result = GridSetupUnstableRegion(GridScenario::TutorialStability);
	} else if (name == "economy") {
		result = GridSetupEconomy();
	} else if (name == "weak") {
		result = GridSetupUnstableRegion(GridScenario::WeakRegion);
	} else {
		return "unknown scenario";
	}
	/* The player starts with the maximum loan as cash, whatever the test helpers that built the region gave (decision 75). */
	Company *c = Company::GetIfValid(_local_company);
	if (result.empty() && c != nullptr) {
		c->current_loan = c->GetMaxLoan();
		c->money = c->current_loan;
	}
	return result;
}

/**
 * Play the current tutorial step like a player would, through the command system (test helper).
 * The first tutorial is played completely at once; the others act on the current step only, so
 * they are called repeatedly (for example monthly).
 * @return Empty string on success, else the failure reason.
 */
std::string GridTutorialAutoplay()
{
	const GridGlobalState &g = _grid_state;
	const Town *town = Town::GetIfValid(g.tutorial_town);
	const Industry *ind = Industry::GetIfValid(g.tutorial_station);
	if (town == nullptr || ind == nullptr || !Company::IsValidID(_local_company)) return "no tutorial";

	Backup<CompanyID> cur_company(_current_company, _local_company);
	GridGiveTestMoney(_local_company);
	std::string result;
	TileIndex station_centre = TileAddXY(ind->location.tile, ind->location.w / 2, ind->location.h / 2);
	switch (g.scenario) {
		case GridScenario::Tutorial: {
			/* Already played: a substation of ours supplies the town. In the reserve step, a gas turbine next to it. */
			TileIndex town_sub = FindCompanySubstation(_local_company, town->xy, GRID_TOWN_CONNECT_RADIUS);
			if (town_sub != INVALID_TILE) {
				if (g.tutorial_step == GRID_TUTORIAL1_RESERVE_STEP && !HasOwnReserve(_local_company) && GridConsoleBuildNear(town_sub, OBJECT_GAS_OCGT, 5) == INVALID_TILE) result = "no gas turbine site";
				break;
			}
			TileIndex s2 = GridConsoleBuildNear(town->xy, OBJECT_SUBSTATION, 8);
			TileIndex s1 = GridConsoleBuildNear(station_centre, OBJECT_SUBSTATION, 6);
			if (s1 == INVALID_TILE || s2 == INVALID_TILE) {
				result = "no substation site";
				break;
			}
			result = GridConsoleConnect(s1, s2);
			if (result.empty() && GridConsoleBuildNear(TileAddWrap(s2, 3, 3) != INVALID_TILE ? TileAddWrap(s2, 3, 3) : s2, OBJECT_WIND_TURBINE, 3) == INVALID_TILE) result = "no wind site";
			if (result.empty() && Command<Commands::SetGridTariff>::Do(DoCommandFlag::Execute, 110).Failed()) result = "tariff refused";
			break;
		}

		case GridScenario::TutorialStability:
			/* Step 0 waits for a frequency event; afterwards the governors are retuned. */
			if (g.tutorial_step >= 1) {
				TileIndex s1 = FindCompanySubstation(_local_company, station_centre, GRID_PLANT_CONNECT_RADIUS + 4);
				if (s1 == INVALID_TILE || Command<Commands::SetGovernor>::Do(DoCommandFlag::Execute, s1, 30, 2).Failed()) result = "governor refused";
			}
			break;

		case GridScenario::TutorialEconomy:
			if (g.tutorial_step == 0) {
				if (Command<Commands::SetGridTariff>::Do(DoCommandFlag::Execute, GRID_ECONOMY_HIGH_TARIFF).Failed()) result = "tariff refused";
			} else if (g.tutorial_step == 2) {
				if (Command<Commands::SetGridTariff>::Do(DoCommandFlag::Execute, 100).Failed()) result = "tariff refused";
			} else if (g.tutorial_step == 3) {
				const Town *town2 = Town::GetIfValid(g.tutorial_town2);
				TileIndex s1 = FindCompanySubstation(_local_company, station_centre, GRID_PLANT_CONNECT_RADIUS + 4);
				TileIndex s2 = town2 == nullptr ? INVALID_TILE : GridConsoleBuildNear(town2->xy, OBJECT_SUBSTATION, 8);
				if (s1 == INVALID_TILE || s2 == INVALID_TILE) {
					result = "no substation site";
				} else if (Command<Commands::BuildPowerRoute>::Do(DoCommandFlag::Execute, s1, s2, GridRouteProfile::Accepted, GridLineType::Standard).Failed()) {
					result = "accepted route failed";
				}
			}
			break;

		default:
			result = "no tutorial";
			break;
	}
	cur_company.Restore();
	return result;
}
