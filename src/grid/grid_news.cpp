/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_news.cpp News, alerts and key figures of the local company's grid.
 *
 * The simulation reports its events here; this module decides what the player is told:
 * - Faults (line trips, load shedding, collapses) are collected per day. The first day with
 *   faults after 30 quiet days is reported at once; faults in a grid that keeps failing are
 *   reported in one summary at the end of the month.
 * - Storms are reported only when they cover one of the local company's lines.
 * - A town whose reliability falls below 99, 95, 90, 75 or 50 % gets an alert with the likely
 *   reason; all towns of one month share one news item.
 * - The regulator warns once a month when the energy not supplied of the running month already
 *   exceeds what is left of its yearly budget, or the frequency events of the rolling 12 months
 *   exceed the standard.
 * - The price cap clawback is announced when it starts and when the cap changes, then at most
 *   once a quarter while it lasts.
 *
 * The key figures head the grid overview window: reliability, spare capacity, money, CO2 and
 * the regulator's verdict at a glance.
 *
 * Everything here only reads the grid state and lives on the client (not saved): it never
 * changes the simulation, and each client reports its own company.
 */

#include "../stdafx.h"
#include "../core/format.hpp"
#include "../company_base.h"
#include "../company_func.h"
#include "../console_func.h"
#include "../console_internal.h"
#include "../map_func.h"
#include "../news_func.h"
#include "../settings_type.h"
#include "../strings_func.h"
#include "../subsidy_base.h"
#include "../town.h"
#include "../timer/timer.h"
#include "../timer/timer_game_calendar.h"
#include "../timer/timer_game_economy.h"
#include "grid.h"
#include "grid_base.h"
#include "grid_sim.h"
#include "grid_carbon.h"
#include "grid_console.h"
#include "grid_news.h"

#include "../table/strings.h"

#include "../safeguards.h"

GridNewsStats _grid_news_stats;

static constexpr int32_t GRID_NEWS_QUIET_DAYS = 30; ///< Days without faults of a kind after which the next one is reported at once.
static constexpr std::array<uint16_t, 5> GRID_NEWS_RELIABILITY_LEVELS = { 990, 950, 900, 750, 500 }; ///< Reliability alert thresholds, permille.
static constexpr uint16_t GRID_NEWS_RELIABILITY_RECOVERY = 20; ///< A town must recover this much (permille) above a threshold before it is alerted again.

/** Faults of one kind, collected between reports. */
struct GridNewsFaults {
	uint day = 0; ///< Faults since the last daily report.
	int worst = 0; ///< Worst value of the day (loading in percent for trips, 1 for a collapse).
	TileIndex tile = INVALID_TILE; ///< Tile of the worst fault of the day.
	uint month = 0; ///< Faults this month (reported or not).
	uint unreported = 0; ///< Faults this month not reported at once.
	TileIndex month_tile = INVALID_TILE; ///< Tile of the worst fault of the month.
	int month_worst = 0; ///< Worst value of the month.
	int32_t last_date = INT32_MIN; ///< Economy date of the last day with faults.
};

/** State of the news module (client side). */
static struct {
	GridNewsFaults trips; ///< Line trips.
	GridNewsFaults frequency; ///< Load shedding and collapses (worst: 1 for a collapse).
	uint month_collapses = 0; ///< Collapses this month.
	std::map<TownID, uint8_t> town_level; ///< Reliability level last reported per town (index into the thresholds + 1; 0 = fine).
	int32_t regulator_warned_month = -1; ///< Month (year * 12 + month) of the last regulator warning.
	int32_t price_cap_month = -1; ///< Month (year * 12 + month) of the last price cap news.
	uint price_cap = 0; ///< Price cap of the last price cap news.
	bool price_cap_active = false; ///< Whether revenue was clawed back last month.
} _grid_news;

static constexpr int32_t GRID_NEWS_PRICE_CAP_MONTHS = 3; ///< Months between price cap news while the clawback lasts.

/** Reset the news state for a new game or before loading one. */
void GridNewsInitialize()
{
	_grid_news.trips = {};
	_grid_news.frequency = {};
	_grid_news.month_collapses = 0;
	_grid_news.town_level.clear();
	_grid_news.regulator_warned_month = -1;
	_grid_news.price_cap_month = -1;
	_grid_news.price_cap = 0;
	_grid_news.price_cap_active = false;
	_grid_news_stats = {};
}

/**
 * Record a fault for the daily report.
 * @param f Faults of the kind.
 * @param tile Tile of the fault.
 * @param value Severity (higher is worse).
 */
static void GridNewsRecord(GridNewsFaults &f, TileIndex tile, int value)
{
	if (f.day == 0 || value > f.worst) {
		f.worst = value;
		f.tile = tile;
	}
	if (f.month == 0 || value > f.month_worst) {
		f.month_worst = value;
		f.month_tile = tile;
	}
	f.day++;
	f.month++;
}

/**
 * A branch of the grid tripped.
 * @param owner Owner of the branch.
 * @param tile Substation at one end.
 * @param loading Loading in percent at the trip.
 */
void GridNewsOnTrip(Owner owner, TileIndex tile, int loading)
{
	if (owner != _local_company) return;
	_grid_news_stats.trips++;
	GridNewsRecord(_grid_news.trips, tile, loading);
}

/**
 * An island shed load or collapsed.
 * @param owner Owner of the island.
 * @param tile Substation of the island.
 * @param collapse True for a collapse, false for under-frequency load shedding.
 */
void GridNewsOnFrequencyEvent(Owner owner, TileIndex tile, bool collapse)
{
	if (owner != _local_company) return;
	_grid_news_stats.frequency_events++;
	if (collapse) _grid_news.month_collapses++;
	GridNewsRecord(_grid_news.frequency, tile, collapse ? 1 : 0);
}

/**
 * A storm starts; tell the player when it covers one of their lines.
 * @param tile Centre of the storm.
 * @param radius Radius in tiles.
 */
void GridNewsOnStorm(TileIndex tile, uint radius)
{
	_grid_news_stats.storms++;
	if (!Company::IsValidID(_local_company)) return;
	for (const GridSpan *s : GridSpan::Iterate()) {
		if (s->owner != _local_company) continue;
		if (DistanceMax(s->tile_a, tile) > radius && DistanceMax(s->tile_b, tile) > radius) continue;
		const Town *t = ClosestTownFromTile(tile, UINT_MAX);
		if (t == nullptr) return;
		AddTileNewsItem(GetEncodedString(STR_NEWS_GRID_STORM, t->index), NewsType::GridWeather, tile);
		_grid_news_stats.storm_items++;
		return;
	}
}

/**
 * A request or event is offered to a company; tell the player when it is theirs.
 * @param company Company of the offer.
 * @param title Title of the offer.
 * @param respond_by Last economy date to answer.
 * @param tile Location of the offer, or INVALID_TILE.
 */
void GridNewsOnContractOffer(CompanyID company, const std::string &title, int32_t respond_by, TileIndex tile)
{
	if (company != _local_company) return;
	_grid_news_stats.contract_items++;
	AddNewsItem(GetEncodedString(STR_NEWS_GRID_EVENT_OFFER, title, respond_by), NewsType::Economy, NewsStyle::Normal, {}, tile == INVALID_TILE ? NewsReference{} : NewsReference{tile});
}

/**
 * A company met or missed a contract; tell the player when it is theirs.
 * @param company Company of the contract.
 * @param title Title of the contract.
 * @param amount Reward or penalty.
 * @param met True when met.
 * @param tile Location of the contract, or INVALID_TILE.
 */
void GridNewsOnContractResult(CompanyID company, const std::string &title, Money amount, bool met, TileIndex tile)
{
	if (company != _local_company) return;
	_grid_news_stats.contract_items++;
	AddNewsItem(GetEncodedString(met ? STR_NEWS_GRID_EVENT_MET : STR_NEWS_GRID_EVENT_MISSED, title, company, amount), NewsType::Economy, NewsStyle::Normal, {}, tile == INVALID_TILE ? NewsReference{} : NewsReference{tile});
}

/**
 * A company is fined for coal plants without the retrofit of an emission standard.
 * @param company Company.
 * @param amount Fine.
 */
void GridNewsOnEmissionFine(CompanyID company, Money amount)
{
	if (company != _local_company) return;
	_grid_news_stats.contract_items++;
	AddNewsItem(GetEncodedString(STR_NEWS_GRID_EVENT_FINE, company, amount), NewsType::Economy, NewsStyle::Normal, {});
}

/**
 * A world event is announced (weather, fuel shock, emission standard).
 * @param text Headline.
 */
void GridNewsOnGridEvent(EncodedString &&text)
{
	_grid_news_stats.event_items++;
	AddNewsItem(std::move(text), NewsType::Economy, NewsStyle::Normal, {});
}

/**
 * Report the faults of the last day at once when the grid was quiet before.
 * @param f Faults of the kind.
 * @param trips True for line trips, false for frequency events.
 */
static void GridNewsReportDay(GridNewsFaults &f, bool trips)
{
	if (f.day == 0) return;
	const int32_t today = TimerGameEconomy::date.base();
	const bool quiet = f.last_date == INT32_MIN || today - f.last_date > GRID_NEWS_QUIET_DAYS;
	f.last_date = today;
	const Town *town = ClosestTownFromTile(f.tile, UINT_MAX);
	if (quiet && town != nullptr) {
		if (trips) {
			AddTileNewsItem(GetEncodedString(STR_NEWS_GRID_LINE_TRIPPED, f.day, town->index, f.worst), NewsType::GridFaults, f.tile);
		} else {
			AddTileNewsItem(GetEncodedString(f.worst > 0 ? STR_NEWS_GRID_COLLAPSE : STR_NEWS_GRID_UFLS, town->index), NewsType::GridFaults, f.tile);
		}
		_grid_news_stats.fault_items++;
	} else {
		f.unreported += f.day;
	}
	f.day = 0;
	f.worst = 0;
	f.tile = INVALID_TILE;
}

/** Daily report of the faults of the last day. */
static void GridNewsOnDay()
{
	GridNewsReportDay(_grid_news.trips, true);
	GridNewsReportDay(_grid_news.frequency, false);
}

/**
 * Warn once a month when the running month already breaks the regulator's standard: its energy not
 * supplied is beyond what is left of the yearly budget, or there were too many frequency events.
 */
static void GridNewsCheckRegulator()
{
	/* On the first day the towns may still hold the totals of the month that just ended. */
	if (!Company::IsValidID(_local_company) || TimerGameEconomy::ConvertDateToYMD(TimerGameEconomy::date).day == 1) return;
	/* The regulator does not assess a running tutorial. */
	if (GridTutorialRunning()) return;
	const int32_t year = TimerGameCalendar::year.base();
	const uint month = TimerGameCalendar::month;
	if (_grid_news.regulator_warned_month == year * 12 + static_cast<int32_t>(month)) return;

	bool supplies = false;
	for (const auto &[tid, ts] : _grid_towns) supplies |= ts.supplier == _local_company && Town::IsValidID(tid);
	if (!supplies) return;
	const GridCompanyState &cs = GridFindCompanyState(_local_company);
	GridRegulatorInput in;
	uint minutes = 0;
	GridRegulatorMeasure(cs, cs.cur_stats, in, minutes);
	in.revenue = FIX_ONE;
	in.saidi_target = GridRegulatorSaidiTarget(year, month);
	in.events_allowed = GridRegulatorEventsAllowed(year);
	in.fine_price = FIX_ONE;
	if (GridRegulatorAmount(in) <= 0) return;

	_grid_news.regulator_warned_month = year * 12 + static_cast<int32_t>(month);
	AddNewsItem(GetEncodedString(STR_NEWS_GRID_REGULATOR_WARNING, minutes, in.saidi_target, in.events, in.events_allowed), NewsType::GridAlerts, NewsStyle::Normal, {});
	_grid_news_stats.regulator_items++;
}

/**
 * The regulator clawed back revenue of the local company above the price cap (or not). Announced when
 * the clawback starts or the cap changes, then at most once a quarter while it lasts.
 * @param clawback Amount clawed back for the month that ended (0 = none).
 * @param avg_tariff Average tariff of that month in percent.
 * @param price_cap Price cap of the company in percent.
 */
void GridNewsOnPriceCap(Money clawback, uint avg_tariff, uint price_cap)
{
	if (clawback <= 0) {
		_grid_news.price_cap_active = false;
		return;
	}
	const int32_t now = TimerGameCalendar::year.base() * 12 + static_cast<int32_t>(TimerGameCalendar::month);
	const bool start = !_grid_news.price_cap_active || price_cap != _grid_news.price_cap;
	_grid_news.price_cap_active = true;
	if (!start && now - _grid_news.price_cap_month < GRID_NEWS_PRICE_CAP_MONTHS) return;
	_grid_news.price_cap_month = now;
	_grid_news.price_cap = price_cap;
	AddNewsItem(GetEncodedString(STR_NEWS_GRID_REGULATOR_PRICE_CAP, clawback, _local_company, avg_tariff, price_cap), NewsType::Economy, NewsStyle::Normal, {});
	_grid_news_stats.price_cap_items++;
}

/**
 * Reliability level of a town: the number of alert thresholds its reliability is below.
 * @param reliability Reliability in permille.
 * @return Level, 0 = fine.
 */
static uint8_t GridNewsReliabilityLevel(int reliability)
{
	uint8_t level = 0;
	for (uint16_t threshold : GRID_NEWS_RELIABILITY_LEVELS) {
		if (reliability < threshold) level++;
	}
	return level;
}

/**
 * Alert about towns whose reliability fell below a threshold last month, with the likely reason.
 * @param trips Line trips of the local company last month.
 * @param frequency Load shedding events and collapses of the local company last month.
 */
static void GridNewsCheckReliability(uint trips, uint frequency)
{
	uint count = 0;
	TownID worst = TownID::Invalid();
	int worst_reliability = 1000;
	for (const auto &[tid, ts] : _grid_towns) {
		if (ts.supplier != _local_company || !Town::IsValidID(tid)) {
			_grid_news.town_level.erase(tid);
			continue;
		}
		const uint8_t level = GridNewsReliabilityLevel(ts.last_reliability);
		/* A town seen for the first time (newly supplied, or after loading a game) starts as fine. */
		auto [it, inserted] = _grid_news.town_level.try_emplace(tid, 0);
		if (level > it->second) {
			it->second = level;
			count++;
			if (ts.last_reliability < worst_reliability || worst == TownID::Invalid()) {
				worst_reliability = ts.last_reliability;
				worst = tid;
			}
		} else {
			/* Recovered: only a clear recovery lowers the level, so a town near a threshold is not alerted every month. */
			it->second = std::min(it->second, GridNewsReliabilityLevel(ts.last_reliability - GRID_NEWS_RELIABILITY_RECOVERY));
		}
	}
	if (count == 0) return;

	StringID reason = frequency > 0 ? STR_NEWS_GRID_RELIABILITY_REASON_FREQUENCY : (trips > 0 ? STR_NEWS_GRID_RELIABILITY_REASON_TRIPS : STR_NEWS_GRID_RELIABILITY_REASON_CAPACITY);
	const Town *town = Town::Get(worst);
	if (count == 1) {
		AddNewsItem(GetEncodedString(STR_NEWS_GRID_RELIABILITY_DROP, worst, worst_reliability / 10, reason), NewsType::GridAlerts, NewsStyle::Normal, {}, town->xy, worst);
	} else {
		AddNewsItem(GetEncodedString(STR_NEWS_GRID_RELIABILITY_DROP_TOWNS, count, worst, worst_reliability / 10, reason), NewsType::GridAlerts, NewsStyle::Normal, {}, town->xy, worst);
	}
	_grid_news_stats.reliability_items++;
}

/** Monthly news: summary of the faults not reported at once, and reliability alerts. Runs after the towns closed the month. */
void GridNewsOnMonth()
{
	GridNewsOnDay();
	GridNewsFaults &tr = _grid_news.trips;
	GridNewsFaults &fr = _grid_news.frequency;
	if (Company::IsValidID(_local_company)) {
		if (tr.unreported + fr.unreported > 0) {
			TileIndex tile = fr.unreported > 0 && (fr.month_worst > 0 || tr.unreported == 0) ? fr.month_tile : tr.month_tile;
			const Town *town = ClosestTownFromTile(tile, UINT_MAX);
			if (town != nullptr) {
				AddTileNewsItem(GetEncodedString(STR_NEWS_GRID_FAULT_SUMMARY, tr.month, fr.month - _grid_news.month_collapses, _grid_news.month_collapses, town->index), NewsType::GridFaults, tile);
				_grid_news_stats.summary_items++;
			}
		}
		GridNewsCheckReliability(tr.month, fr.month);
	}
	for (GridNewsFaults *f : { &tr, &fr }) {
		f->month = 0;
		f->unreported = 0;
		f->month_worst = 0;
		f->month_tile = INVALID_TILE;
	}
	_grid_news.month_collapses = 0;
}

static const IntervalTimer<TimerGameEconomy> _grid_news_daily({TimerGameEconomy::Trigger::Day, TimerGameEconomy::Priority::None}, [](auto) {
	if (_game_mode != GameMode::Normal) return;
	GridNewsOnDay();
	GridNewsCheckRegulator();
});

/**
 * Key figures of a company's grid for the top of the overview window. Reads the state only.
 * @param company Company.
 * @param lines Output lines.
 */
void GridBuildKpiLines(CompanyID company, std::vector<std::string> &lines)
{
	const Company *c = Company::GetIfValid(company);
	if (c == nullptr) return;
	const GridCompanyState &cs = GridFindCompanyState(company);

	/* Supply: reliability over 12 months, and the firm (non weather dependent) capacity against the output of the last hour. */
	const uint reliability = GridGetCompanyScores(company).reliability;
	Fix firm = 0, firm_output = 0, output = 0;
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (p->owner != company) continue;
		output += std::max<Fix>(p->output, 0);
		if (p->kind == GridPlantKind::Wind || p->kind == GridPlantKind::Solar) continue;
		firm += p->GetCapacity();
		firm_output += std::max<Fix>(p->output, 0);
	}
	const StringID rel_str = reliability >= 990 ? STR_GRID_OVERVIEW_KPI_GOOD : (reliability >= 900 ? STR_GRID_OVERVIEW_KPI_FAIR : STR_GRID_OVERVIEW_KPI_BAD);
	const int spare = FixToInt(firm - firm_output);
	const int spare_pct = output > 0 ? static_cast<int>(FixToInt(FixDiv(firm - firm_output, output) * 100)) : 0;
	const StringID spare_str = output == 0 || spare_pct >= 15 ? STR_GRID_OVERVIEW_KPI_GOOD : (spare_pct >= 5 ? STR_GRID_OVERVIEW_KPI_FAIR : STR_GRID_OVERVIEW_KPI_BAD);
	lines.push_back(GetString(STR_GRID_OVERVIEW_KPI_SUPPLY, GetString(rel_str, GetString(STR_GRID_OVERVIEW_KPI_PERCENT, reliability, 1)),
		FixToInt(output), FixToInt(firm), GetString(spare_str, GetString(STR_GRID_OVERVIEW_KPI_MW, spare))));

	/* Money: cash, and the grid result (income minus costs) of this and last month. */
	Money month = 0, last = 0;
	for (uint i = 0; i < to_underlying(GridLedger::End); i++) {
		month -= cs.month_money[i];
		last -= cs.last_money[i];
	}
	lines.push_back(GetString(STR_GRID_OVERVIEW_KPI_MONEY, c->money, GetString(month >= 0 ? STR_GRID_OVERVIEW_KPI_GOOD : STR_GRID_OVERVIEW_KPI_BAD, GetString(STR_GRID_OVERVIEW_KPI_MONEY_VALUE, month)),
		GetString(last >= 0 ? STR_GRID_OVERVIEW_KPI_GOOD : STR_GRID_OVERVIEW_KPI_BAD, GetString(STR_GRID_OVERVIEW_KPI_MONEY_VALUE, last))));

	/* CO2 intensity of last month, the regulator's last verdict and the town most opposed to the grid. */
	std::string co2 = GetString(STR_GRID_OVERVIEW_KPI_NONE);
	if (cs.num_old_stats > 0) {
		const GridMonthStats &st = cs.old_stats[0];
		Fix gen = 0;
		for (Fix g : st.generation) gen += g;
		if (gen > 0) co2 = GetString(STR_GRID_OVERVIEW_KPI_CO2_VALUE, FixToInt(FixDiv(st.co2, gen) * 1000));
	}
	const StringID verdict = GridTutorialRunning() ? STR_GRID_OVERVIEW_KPI_REGULATOR_TUTORIAL : cs.regulator_verdict < 0 ? STR_GRID_OVERVIEW_KPI_REGULATOR_FINED : (cs.regulator_verdict > 0 ? STR_GRID_OVERVIEW_KPI_REGULATOR_REWARDED : STR_GRID_OVERVIEW_KPI_REGULATOR_NEUTRAL);
	TownID opposed = TownID::Invalid();
	uint opposition = 0;
	for (const auto &[tid, ts] : _grid_towns) {
		if (ts.supplier != company || !Town::IsValidID(tid)) continue;
		if (opposed == TownID::Invalid() || ts.opposition > opposition) {
			opposed = tid;
			opposition = ts.opposition;
		}
	}
	std::string opp = opposed == TownID::Invalid() ? GetString(STR_GRID_OVERVIEW_KPI_NONE) :
		GetString(opposition < 300 ? STR_GRID_OVERVIEW_KPI_GOOD : (opposition < 600 ? STR_GRID_OVERVIEW_KPI_FAIR : STR_GRID_OVERVIEW_KPI_BAD), GetString(STR_GRID_OVERVIEW_KPI_TOWN_PERCENT, opposed, opposition / 10));
	lines.push_back(GetString(STR_GRID_OVERVIEW_KPI_POLICY, co2, verdict, opp));
	lines.emplace_back();
}

/**
 * Console command 'gtd_news': print the news counters.
 * @param argv Arguments.
 * @return True.
 */
static bool ConGridNews(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Print the number of news items since the game started and the grid news counters. Usage: 'gtd_news'.");
		return true;
	}
	uint32_t total = 0;
	for (uint8_t t = 0; t < to_underlying(NewsType::End); t++) total += GetNewsAddedCount(static_cast<NewsType>(t));
	const GridNewsStats &s = _grid_news_stats;
	GridConsoleReport(fmt::format("GTD_NEWS date={} total={} grid_faults={} grid_weather={} grid_alerts={} economy={} general={} subsidies={} subsidy_pool={} subsidy_duration={}",
		TimerGameEconomy::date.base(), total, GetNewsAddedCount(NewsType::GridFaults), GetNewsAddedCount(NewsType::GridWeather), GetNewsAddedCount(NewsType::GridAlerts),
		GetNewsAddedCount(NewsType::Economy), GetNewsAddedCount(NewsType::General), GetNewsAddedCount(NewsType::Subsidies), Subsidy::GetNumItems(), _settings_game.difficulty.subsidy_duration)
		+ fmt::format(" trips={} frequency_events={} fault_items={} summary_items={} storms={} storm_items={} reliability_items={} regulator_items={} contract_items={} event_items={} price_cap_items={}",
		s.trips, s.frequency_events, s.fault_items, s.summary_items, s.storms, s.storm_items, s.reliability_items, s.regulator_items, s.contract_items, s.event_items, s.price_cap_items));
	return true;
}

/** Register the console commands of the grid news. */
void GridNewsRegisterConsoleCommands()
{
	IConsole::CmdRegister("gtd_news", ConGridNews);
}
