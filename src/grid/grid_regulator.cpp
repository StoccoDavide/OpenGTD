/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_regulator.cpp The reliability regulator and the sandbox scores.
 *
 * Every month the regulator measures each company that supplies towns: blackout minutes per
 * supplied inhabitant (like SAIDI, from the population weighted blackout hours of its towns)
 * and the frequency events (under-frequency load shedding and collapses). A company worse
 * than the standard is fined, a better one gets a bonus, both in proportion to its revenue
 * and booked in the ledger category "Regulator". The standards tighten over the decades.
 *
 * The sandbox scores (company value, reliability and growth of the supplied towns) are shown
 * in the grid overview and in three league tables.
 */

#include "../stdafx.h"
#include "../company_base.h"
#include "../company_func.h"
#include "../command_func.h"
#include "../core/backup_type.hpp"
#include "../league_base.h"
#include "../league_cmd.h"
#include "../news_func.h"
#include "../town.h"
#include "../strings_func.h"
#include "../timer/timer_game_calendar.h"
#include "grid.h"
#include "grid_sim.h"
#include "grid_carbon.h"

#include "../table/strings.h"

#include "../safeguards.h"

/** Node of the reliability standards. */
struct GridRegulatorNode {
	int32_t year; ///< Year (January) the standard applies from.
	uint16_t saidi; ///< Allowed blackout minutes per supplied inhabitant and month (interpolated towards the next node).
	uint8_t events; ///< Allowed frequency events (load shedding and collapses) per month.
};

/** Reliability standards over the years. */
static const GridRegulatorNode _grid_regulator_nodes[] = {
	{ 1950, 240, 3 },
	{ 1970, 120, 2 },
	{ 1990, 60, 1 },
	{ 2010, 20, 0 },
	{ 2030, 10, 0 },
};

/**
 * Index of the standard in force in a year.
 * @param year Calendar year.
 * @return Index of the last node at or before the year (0 before the first).
 */
static uint GridRegulatorNodeIndex(int32_t year)
{
	uint index = 0;
	for (uint i = 0; i < std::size(_grid_regulator_nodes); i++) {
		if (year >= _grid_regulator_nodes[i].year) index = i;
	}
	return index;
}

/**
 * Allowed blackout minutes per supplied inhabitant in a month.
 * @param year Calendar year.
 * @param month Month (0 to 11).
 * @return Minutes.
 */
uint GridRegulatorSaidiTarget(int32_t year, uint month)
{
	const int64_t t = static_cast<int64_t>(year) * 12 + std::min(month, 11u);
	if (t <= static_cast<int64_t>(_grid_regulator_nodes[0].year) * 12) return _grid_regulator_nodes[0].saidi;
	for (size_t i = 1; i < std::size(_grid_regulator_nodes); i++) {
		const int64_t tb = static_cast<int64_t>(_grid_regulator_nodes[i].year) * 12;
		if (t >= tb) continue;
		const int64_t ta = static_cast<int64_t>(_grid_regulator_nodes[i - 1].year) * 12;
		const int64_t a = _grid_regulator_nodes[i - 1].saidi;
		const int64_t b = _grid_regulator_nodes[i].saidi;
		return static_cast<uint>(a + (b - a) * (t - ta) / (tb - ta));
	}
	return _grid_regulator_nodes[std::size(_grid_regulator_nodes) - 1].saidi;
}

/**
 * Allowed frequency events per month.
 * @param year Calendar year.
 * @return Number of load shedding events and collapses allowed.
 */
uint GridRegulatorEventsAllowed(int32_t year)
{
	return _grid_regulator_nodes[GridRegulatorNodeIndex(year)].events;
}

static constexpr uint GRID_REGULATOR_SAIDI_FINE = 100; ///< Fine (permille of revenue) when the blackout minutes are twice the standard or worse (proportional below).
static constexpr uint GRID_REGULATOR_SAIDI_BONUS = 40; ///< Bonus (permille of revenue) without blackouts (proportional up to the standard).
static constexpr uint GRID_REGULATOR_EVENT_FINE = 30; ///< Fine (permille of revenue) per frequency event over the standard.
static constexpr uint GRID_REGULATOR_EVENT_FINE_MAX = 5; ///< At most this many events are fined.
static constexpr uint GRID_REGULATOR_EVENT_BONUS = 10; ///< Bonus (permille of revenue) for a month without frequency events.

/**
 * Regulator fine or bonus of a month.
 * @param revenue Revenue of the month at the standard tariff (money, fixed point).
 * @param saidi Blackout minutes per supplied inhabitant.
 * @param saidi_target Allowed blackout minutes.
 * @param events Frequency events (load shedding and collapses).
 * @param events_allowed Allowed frequency events.
 * @return Net amount (positive = fine, negative = bonus), fixed point money.
 */
Fix GridRegulatorAmount(Fix revenue, uint saidi, uint saidi_target, uint events, uint events_allowed)
{
	if (revenue <= 0) return 0;
	int64_t permille = 0; // positive = fine
	uint target = std::max(1u, saidi_target);
	if (saidi > target) {
		permille += static_cast<int64_t>(GRID_REGULATOR_SAIDI_FINE) * std::min(target, saidi - target) / target;
	} else {
		permille -= static_cast<int64_t>(GRID_REGULATOR_SAIDI_BONUS) * (target - saidi) / target;
	}
	if (events > events_allowed) {
		permille += static_cast<int64_t>(GRID_REGULATOR_EVENT_FINE) * std::min(GRID_REGULATOR_EVENT_FINE_MAX, events - events_allowed);
	} else if (events == 0) {
		permille -= GRID_REGULATOR_EVENT_BONUS;
	}
	return revenue * permille / 1000;
}

/**
 * Population weighted blackout minutes of the towns a company supplies in the last month.
 * @param company Company.
 * @param[out] population Population of the supplied towns.
 * @return Blackout minutes per supplied inhabitant.
 */
static uint GridCompanySaidi(CompanyID company, uint64_t &population)
{
	population = 0;
	uint64_t minutes = 0;
	for (const auto &[tid, ts] : _grid_towns) {
		if (ts.supplier != company) continue;
		const Town *t = Town::GetIfValid(tid);
		if (t == nullptr) continue;
		population += t->cache.population;
		minutes += static_cast<uint64_t>(ts.last_blackout_hours) * 60 * t->cache.population;
	}
	return population > 0 ? static_cast<uint>(std::min<uint64_t>(UINT16_MAX, minutes / population)) : 0;
}

/** Monthly evaluation of the reliability regulator; runs after the towns closed the month and before the ledger closes. */
void GridOnMonthRegulator()
{
	const int32_t year = TimerGameCalendar::year.base();
	const uint month = TimerGameCalendar::month;
	/* The month being evaluated is the one that just ended. */
	const int32_t eval_year = month == 0 ? year - 1 : year;
	const uint eval_month = month == 0 ? 11 : month - 1;
	const uint saidi_target = GridRegulatorSaidiTarget(eval_year, eval_month);
	const uint events_allowed = GridRegulatorEventsAllowed(eval_year);

	/* Announce the standards when they change. */
	uint node = GridRegulatorNodeIndex(year) + 1;
	if (node > _grid_state.regulator_step) {
		_grid_state.regulator_step = static_cast<uint8_t>(node);
		AddNewsItem(GetEncodedString(STR_NEWS_GRID_REGULATOR_STANDARD, GridRegulatorSaidiTarget(year, month), GridRegulatorEventsAllowed(year)), NewsType::Economy, NewsStyle::Normal, {});
	}

	for (auto &[cid, cs] : _grid_companies) {
		if (!Company::IsValidID(cid)) continue;
		uint64_t population = 0;
		uint saidi = GridCompanySaidi(cid, population);
		GridMonthStats &st = cs.cur_stats;
		st.saidi = static_cast<uint16_t>(saidi);
		if (population == 0) {
			cs.regulator_verdict = 0;
			continue;
		}
		uint events = st.ufls + st.collapses;
		Fix revenue = FixMul(st.served, GridReferencePrice());
		Fix amount = GridRegulatorAmount(revenue, saidi, saidi_target, events, events_allowed);
		cs.pending[to_underlying(GridLedger::Regulator)] += amount;
		int8_t verdict = amount > 0 ? -1 : (amount < 0 ? 1 : 0);
		if (verdict != cs.regulator_verdict && verdict != 0 && cid == _local_company) {
			AddNewsItem(GetEncodedString(verdict < 0 ? STR_NEWS_GRID_REGULATOR_FINE : STR_NEWS_GRID_REGULATOR_BONUS, cid, static_cast<Money>(FixToInt(FixAbs(amount))), saidi, saidi_target, events, events_allowed),
				NewsType::Economy, NewsStyle::Normal, {});
		}
		cs.regulator_verdict = verdict;
	}
}

/**
 * Overview lines about the regulator's last evaluation.
 * @param company Company.
 * @param lines Output.
 */
void GridBuildRegulatorLines(CompanyID company, std::vector<std::string> &lines)
{
	const int32_t year = TimerGameCalendar::year.base();
	lines.push_back(GetString(STR_GRID_OVERVIEW_REGULATOR_STANDARD, GridRegulatorSaidiTarget(year, TimerGameCalendar::month), GridRegulatorEventsAllowed(year)));
	const GridCompanyState &cs = GridFindCompanyState(company);
	if (cs.num_old_stats == 0) return;
	const GridMonthStats &st = cs.old_stats[0];
	Money amount = cs.last_money[to_underlying(GridLedger::Regulator)];
	StringID verdict = amount > 0 ? STR_GRID_OVERVIEW_REGULATOR_FINED : (amount < 0 ? STR_GRID_OVERVIEW_REGULATOR_REWARDED : STR_GRID_OVERVIEW_REGULATOR_NEUTRAL);
	lines.push_back(GetString(STR_GRID_OVERVIEW_REGULATOR_LAST, st.saidi, st.ufls + st.collapses, verdict, amount > 0 ? amount : -amount));
}

/* ---------- Sandbox scores ---------- */

/**
 * Sandbox scores of a company.
 * @param company Company.
 * @return The scores.
 */
GridCompanyScores GridGetCompanyScores(CompanyID company)
{
	GridCompanyScores sc;
	const Company *c = Company::GetIfValid(company);
	if (c == nullptr) return sc;
	sc.value = CalculateCompanyValue(c);
	auto it = _grid_companies.find(company);
	if (it == _grid_companies.end()) return sc;
	const GridCompanyState &cs = it->second;
	Fix demand = 0, served = 0;
	for (uint i = 0; i < std::min<uint>(12, cs.num_old_stats); i++) {
		demand += cs.old_stats[i].demand;
		served += cs.old_stats[i].served;
	}
	sc.reliability = demand > 0 ? static_cast<uint>(std::min<int64_t>(1000, FixToInt(FixDiv(served, demand) * 1000))) : 1000;
	if (cs.num_old_stats > 0) {
		sc.population = cs.old_stats[0].population;
		uint oldest = std::min<uint>(12, cs.num_old_stats - 1);
		sc.growth = static_cast<int32_t>(cs.old_stats[0].population) - static_cast<int32_t>(cs.old_stats[oldest].population);
	}
	return sc;
}

/** The three league tables of the sandbox scores. */
enum class GridLeague : uint8_t {
	Value, ///< Company value.
	Reliability, ///< Reliability over 12 months.
	Growth, ///< Growth of the supplied population over 12 months.
	End, ///< End marker.
};

/**
 * Update or create the element of a company in a league table.
 * @param table League table.
 * @param c Company.
 * @param rating Sort value.
 * @param text Text of the element.
 * @param score Score text.
 */
static void GridUpdateLeagueElement(LeagueTableID table, CompanyID c, int64_t rating, const std::string &text, const std::string &score)
{
	for (const LeagueTableElement *e : LeagueTableElement::Iterate()) {
		if (e->table != table || e->company != c) continue;
		Command<Commands::UpdateLeagueTableElementScore>::Do(DoCommandFlag::Execute, e->index, rating, GetEncodedString(STR_JUST_RAW_STRING, score));
		Command<Commands::UpdateLeagueTableElementData>::Do(DoCommandFlag::Execute, e->index, c, GetEncodedString(STR_JUST_RAW_STRING, text), LinkType::Company, c.base());
		return;
	}
	Command<Commands::CreateLeagueTableElement>::Do(DoCommandFlag::Execute, table, rating, c, GetEncodedString(STR_JUST_RAW_STRING, text), GetEncodedString(STR_JUST_RAW_STRING, score), LinkType::Company, c.base());
}

/** Monthly update of the sandbox score league tables. */
void GridOnMonthScores()
{
	Backup<CompanyID> cur_company(_current_company, OWNER_DEITY);
	static const StringID titles[] = { STR_GRID_LEAGUE_VALUE_TITLE, STR_GRID_LEAGUE_RELIABILITY_TITLE, STR_GRID_LEAGUE_GROWTH_TITLE };
	static const StringID headers[] = { STR_GRID_LEAGUE_VALUE_HEADER, STR_GRID_LEAGUE_RELIABILITY_HEADER, STR_GRID_LEAGUE_GROWTH_HEADER };
	std::array<LeagueTableID, to_underlying(GridLeague::End)> tables;
	for (uint i = 0; i < to_underlying(GridLeague::End); i++) {
		uint8_t &id = _grid_state.league_tables[i];
		if (id == 0xFF || !LeagueTable::IsValidID(LeagueTableID(id))) {
			auto [ret, table] = Command<Commands::CreateLeagueTable>::Do(DoCommandFlag::Execute, GetEncodedString(STR_JUST_RAW_STRING, GetString(titles[i])),
				GetEncodedString(STR_JUST_RAW_STRING, GetString(headers[i])), EncodedString{});
			id = ret.Succeeded() ? table.base() : 0xFF;
		}
		tables[i] = id == 0xFF ? LeagueTableID::Invalid() : LeagueTableID(id);
	}
	for (const Company *c : Company::Iterate()) {
		GridCompanyScores sc = GridGetCompanyScores(c->index);
		std::string name = GetString(STR_COMPANY_NAME, c->index);
		if (tables[0] != LeagueTableID::Invalid()) GridUpdateLeagueElement(tables[0], c->index, sc.value, name, GetString(STR_JUST_CURRENCY_LONG, sc.value));
		if (tables[1] != LeagueTableID::Invalid()) GridUpdateLeagueElement(tables[1], c->index, sc.reliability, name, GetString(STR_GRID_LEAGUE_RELIABILITY_SCORE, sc.reliability / 10, sc.reliability % 10));
		if (tables[2] != LeagueTableID::Invalid()) GridUpdateLeagueElement(tables[2], c->index, sc.growth, name, GetString(STR_GRID_LEAGUE_GROWTH_SCORE, sc.growth, sc.population));
	}
	cur_company.Restore();
}

/**
 * Overview lines with the sandbox scores.
 * @param company Company.
 * @param lines Output.
 */
void GridBuildScoreLines(CompanyID company, std::vector<std::string> &lines)
{
	GridCompanyScores sc = GridGetCompanyScores(company);
	lines.push_back(GetString(STR_GRID_OVERVIEW_SCORES, sc.value, sc.reliability / 10, sc.reliability % 10, sc.population, sc.growth));
}
