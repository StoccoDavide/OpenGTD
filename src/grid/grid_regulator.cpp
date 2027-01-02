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
#include "../timer/timer_game_economy.h"
#include "../network/network.h"
#include "../company_cmd.h"
#include "../debug.h"
#include "../window_func.h"
#include "grid.h"
#include "grid_sim.h"
#include "grid_carbon.h"
#include "grid_prices.h"
#include "grid_news.h"
#include "grid_demand.h"
#include "grid_plant_types.h"
#include "../industry.h"
#include "../settings_type.h"

#include "../table/strings.h"

#include "../safeguards.h"

/** Node of the reliability standards. */
struct GridRegulatorNode {
	int32_t year; ///< Year (January) the standard applies from.
	uint16_t saidi; ///< Allowed customer minutes lost per customer over 12 months (interpolated towards the next node).
	uint8_t events; ///< Allowed frequency events (load shedding and collapses not excused) over 12 months.
	uint16_t price_cap; ///< Highest average tariff (percent of the standard price) the regulator tolerates.
};

/**
 * Reliability standards and price caps over the years. The minutes are a yearly budget, judged over
 * a rolling 12 months (the British regulator's interruption incentive uses about 60 minutes a year
 * today). The cap falls like a RPI-X price control and is low enough that the highest tariff is not
 * the most profitable one once lost demand, town growth and opposition count (DECISIONS 86 and 88).
 */
static const GridRegulatorNode _grid_regulator_nodes[] = {
	{ 1950, 1440, 12, 150 },
	{ 1970, 600, 8, 145 },
	{ 1990, 240, 4, 140 },
	{ 2010, 90, 2, 135 },
	{ 2030, 60, 1, 130 },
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
 * Allowed customer minutes lost per customer over 12 months.
 * @param year Calendar year.
 * @param month Month (0 to 11).
 * @return Minutes per year.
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
 * Allowed frequency events over 12 months (events excused after a covered unit trip do not count).
 * @param year Calendar year.
 * @return Number of load shedding events and collapses allowed.
 */
uint GridRegulatorEventsAllowed(int32_t year)
{
	return _grid_regulator_nodes[GridRegulatorNodeIndex(year)].events;
}

/**
 * Price cap of the regulator.
 * @param year Calendar year.
 * @return Highest tolerated average tariff in percent of the standard price.
 */
uint GridRegulatorPriceCap(int32_t year)
{
	return _grid_regulator_nodes[GridRegulatorNodeIndex(year)].price_cap;
}

static constexpr uint GRID_REGULATOR_ENS_FINE = 2; ///< Fine per MWh not supplied beyond the budget, in multiples of the compensation per MWh (a share of the value of lost load).
static constexpr uint GRID_REGULATOR_BONUS = 30; ///< Bonus (permille of revenue) for a month without energy not supplied, times the unused share of the yearly budget.
static constexpr uint GRID_REGULATOR_FINE_MAX = 500; ///< Highest reliability fine of a month (permille of revenue).
static constexpr uint GRID_REGULATOR_PRICE_CAP_PENALTY = 200; ///< Surcharge (permille) on the revenue clawed back above the price cap.
static constexpr uint GRID_LICENCE_RELIABILITY = 800; ///< Served share of demand (permille) below which a month counts against the licence.
static constexpr uint8_t GRID_LICENCE_WARN_STRIKES = 6; ///< Months against the licence at which the regulator warns.
static constexpr uint8_t GRID_LICENCE_REVOKE_STRIKES = 12; ///< Months against the licence at which the regulator revokes it.
static constexpr int32_t GRID_LICENCE_REVIEW_YEARS = 10; ///< The licence is reviewed in January of every year divisible by this.
static constexpr uint GRID_LICENCE_REVIEW_MONTHS = 24; ///< Months of prices a licence review needs (a younger company is not reviewed yet).
static constexpr uint GRID_LICENCE_FAIR_TARIFF = 110; ///< Average tariff (percent) up to which a licence review does not cut the price cap.
static constexpr uint GRID_LICENCE_CAP_CUT_MAX = 30; ///< Largest cut of the price cap (percentage points) at a licence review.
static constexpr int32_t GRID_CAPACITY_PAYMENT_YEAR = 1990; ///< First year of the capacity payment for firm reserve.
static constexpr uint GRID_CAPACITY_RESERVE_SHARE = 200; ///< Reserve paid for at least up to this share of the peak demand (permille); more when the largest unit is larger.
static constexpr int64_t GRID_MINUTES_PER_YEAR = 365 * 24 * 60; ///< Minutes of a year.

/**
 * Regulator fine or bonus of a month: energy not supplied beyond the yearly budget of the standard is
 * fined per MWh; a month without any energy not supplied earns a bonus for the budget left unused.
 * @param in What the regulator measured.
 * @return Net amount (positive = fine, negative = bonus), fixed point money.
 */
Fix GridRegulatorAmount(const GridRegulatorInput &in)
{
	if (in.revenue <= 0) return 0;
	/* The yearly budget of energy not supplied: the standard's minutes as a share of the year's demand. */
	const Fix budget = std::max<Fix>(0, in.year_demand) * in.saidi_target / GRID_MINUTES_PER_YEAR;
	const Fix left = std::max<Fix>(0, budget - in.ens_before);
	if (in.ens_month > 0) {
		/* Too many frequency events: all energy not supplied this month is fined; else the part beyond the budget. */
		const Fix fined = in.events > in.events_allowed ? in.ens_month : std::max<Fix>(0, in.ens_month - left);
		if (fined <= 0) return 0;
		return std::min(FixMul(fined, in.fine_price), in.revenue * GRID_REGULATOR_FINE_MAX / 1000);
	}
	if (in.events > in.events_allowed || budget <= 0) return 0;
	return -FixMul(in.revenue * GRID_REGULATOR_BONUS / 1000, FixDiv(left, budget));
}

/**
 * Revenue the regulator claws back when the average tariff of a month is above the price cap.
 * @param revenue Revenue of the month at the standard tariff (money, fixed point).
 * @param avg_tariff Average tariff of the month in percent.
 * @param price_cap Price cap in percent.
 * @return The excess revenue plus a surcharge (fixed point money, 0 at or below the cap).
 */
Fix GridRegulatorPriceCapAmount(Fix revenue, uint avg_tariff, uint price_cap)
{
	if (revenue <= 0 || avg_tariff <= price_cap) return 0;
	return revenue * static_cast<int64_t>(avg_tariff - price_cap) * (1000 + GRID_REGULATOR_PRICE_CAP_PENALTY) / (100 * 1000);
}

/**
 * Whether a company may still act on its grid.
 * @param company Company.
 * @return Success, or an error when the regulator revoked its supply licence.
 */
CommandCost GridCheckLicence(CompanyID company)
{
	if (GridFindCompanyState(company).licence != GridLicence::Held) return CommandCost(STR_ERROR_GRID_LICENCE_REVOKED);
	return CommandCost();
}

/**
 * The regulator revokes the supply licence of a company: the end of the game for that company.
 * The decision is game state (the same on every client). In single player the local company's game
 * ends with the end of game chart and its grid commands are refused afterwards; other companies are
 * removed like bankrupt companies.
 * @param company Company.
 * @param reason Why the licence is revoked.
 */
void GridRevokeLicence(CompanyID company, GridLicence reason)
{
	Company *c = Company::GetIfValid(company);
	if (c == nullptr || reason == GridLicence::Held) return;
	GridCompanyState &cs = GridGetCompanyState(company);
	if (cs.licence != GridLicence::Held) return;
	cs.licence = reason;
	Debug(Facility::Grid, Severity::Info, "GTD_LICENCE revoked company={} reason={} money={} loan={} strikes={} date={}",
		company.base(), reason == GridLicence::RevokedInsolvent ? "insolvent" : "unreliable", c->money, c->current_loan, cs.licence_strikes, TimerGameEconomy::date.base());

	auto cni = std::make_unique<CompanyNewsInformation>(STR_NEWS_GRID_LICENCE_REVOKED_TITLE, c);
	EncodedString headline = GetEncodedString(reason == GridLicence::RevokedInsolvent ? STR_NEWS_GRID_LICENCE_REVOKED_INSOLVENT : STR_NEWS_GRID_LICENCE_REVOKED_UNRELIABLE, cni->company_name);
	AddCompanyNewsItem(std::move(headline), std::move(cni));
	InvalidateWindowClassesData(WindowClass::GridOverview);

	if (!_networking && company == _local_company) {
		/* Single player: the game is over; show why, the last year and the final score. */
		ShowGridGameOver(reason);
		return;
	}
	/* Other companies are removed like bankrupt ones; in multiplayer only the server posts the command. */
	if (!_networking || _network_server) {
		Command<Commands::CompanyControl>::Post(CompanyCtrlAction::Delete, company, CompanyRemoveReason::Bankrupt, ClientID::Invalid);
	}
}

/**
 * Monthly licence check of a company: months with a poor supply count against the licence, good months
 * slowly clear the record. The regulator warns half way and revokes the licence at the limit.
 * @param cid Company.
 * @param cs Its grid state.
 * @param st Statistics of the month that ended.
 * @return True when the licence must be revoked.
 */
static bool GridCheckLicenceMonth(CompanyID cid, GridCompanyState &cs, const GridMonthStats &st)
{
	if (cs.licence != GridLicence::Held) return false;
	/* The energy not supplied is the energy the company compensates its towns for: like the blackout
	 * penalty, a town substation not yet connected to generation is not a breach. */
	if (st.served <= 0) return false;
	Fix penalty_price = GridRunningPrice(GridPriceItem::Penalty);
	Fix compensated = FixFromInt(cs.month_money[to_underlying(GridLedger::Penalties)]) + cs.pending[to_underlying(GridLedger::Penalties)];
	Fix unserved = penalty_price > 0 ? std::max<Fix>(0, FixDiv(compensated, penalty_price)) : 0;
	uint reliability = static_cast<uint>(std::min<int64_t>(1000, FixToInt(FixDiv(st.served, st.served + unserved) * 1000)));
	if (reliability >= GRID_LICENCE_RELIABILITY) {
		if (cs.licence_strikes > 0) cs.licence_strikes--;
		return false;
	}
	cs.licence_strikes++;
	if (cs.licence_strikes == GRID_LICENCE_WARN_STRIKES) Debug(Facility::Grid, Severity::Info, "GTD_LICENCE warning company={} strikes={} reliability={}", cid.base(), cs.licence_strikes, reliability);
	if (cs.licence_strikes == GRID_LICENCE_WARN_STRIKES && cid == _local_company) {
		AddNewsItem(GetEncodedString(STR_NEWS_GRID_LICENCE_WARNING, cid, GRID_LICENCE_RELIABILITY / 10, cs.licence_strikes, GRID_LICENCE_REVOKE_STRIKES - cs.licence_strikes),
			NewsType::Economy, NewsStyle::Normal, {});
	}
	return cs.licence_strikes >= GRID_LICENCE_REVOKE_STRIKES;
}

/**
 * Population of the towns a company supplies.
 * @param company Company.
 * @return Inhabitants.
 */
static uint64_t GridCompanyPopulation(CompanyID company)
{
	uint64_t population = 0;
	for (const auto &[tid, ts] : _grid_towns) {
		if (ts.supplier != company) continue;
		const Town *t = Town::GetIfValid(tid);
		if (t != nullptr) population += t->cache.population;
	}
	return population;
}

/**
 * Energy not supplied in a month that the regulator counts: the energy the company compensated its
 * towns for, less the energy shed after single unit trips its reserve covered.
 * @param st Statistics of the month.
 * @return MWh.
 */
static Fix GridRegulatorEns(const GridMonthStats &st)
{
	return std::max<Fix>(0, st.unserved - st.excused);
}

/**
 * Frequency events of a month that the regulator counts (events after covered unit trips are excused).
 * @param st Statistics of the month.
 * @return Events.
 */
static uint GridRegulatorEvents(const GridMonthStats &st)
{
	uint events = st.ufls + st.collapses;
	return events > st.excused_events ? events - st.excused_events : 0;
}

/**
 * Measure a company over the rolling 12 months that end with a month: demand, energy not supplied and
 * frequency events (DECISIONS 86).
 * @param cs Grid state of the company.
 * @param month Statistics of the last month of the window (the current or the month that just ended);
 *              the 11 months before it are the newest of the company's past statistics.
 * @param[out] in Measured values (revenue, targets and price are not set).
 * @param[out] minutes Customer minutes lost per customer over the window, scaled to a year.
 */
void GridRegulatorMeasure(const GridCompanyState &cs, const GridMonthStats &month, GridRegulatorInput &in, uint &minutes)
{
	Fix demand = month.demand;
	in.ens_month = GridRegulatorEns(month);
	in.ens_before = 0;
	in.events = GridRegulatorEvents(month);
	uint months = 1;
	for (uint i = 0; i < std::min<uint>(11, cs.num_old_stats); i++) {
		const GridMonthStats &st = cs.old_stats[i];
		demand += st.demand;
		in.ens_before += GridRegulatorEns(st);
		in.events += GridRegulatorEvents(st);
		months++;
	}
	in.year_demand = demand * 12 / months;
	minutes = in.year_demand > 0 ? static_cast<uint>(std::min<int64_t>(UINT16_MAX, (in.ens_before + in.ens_month) * 12 / months * GRID_MINUTES_PER_YEAR / in.year_demand)) : 0;
}

/**
 * Price cap of a company: the regulator's cap, less the cut of its last licence review.
 * @param company Company.
 * @param year Calendar year.
 * @return Highest tolerated average tariff in percent.
 */
uint GridCompanyPriceCap(CompanyID company, int32_t year)
{
	uint cap = GridRegulatorPriceCap(year);
	uint cut = GridFindCompanyState(company).cap_cut;
	return std::max(100u, cap > cut ? cap - cut : 0u);
}

/**
 * Firm reserve of a company for the capacity payment: its dispatchable plants and batteries that reach
 * a customer, above the year's peak demand of the towns and industries it supplies. The payment covers
 * the reserve up to the larger of its largest unit (N-1) and a fifth of the peak (DECISIONS 87).
 * @param company Company.
 * @param[out] peak Year's peak demand (MW).
 * @param[out] firm Firm capacity (MW).
 * @param[out] paid Reserve the payment is for (MW).
 * @return Reserve above the peak (MW, 0 when short).
 */
Fix GridCapacityReserve(CompanyID company, Fix &peak, Fix &firm, Fix &paid)
{
	const uint climate = std::min<uint>(to_underlying(_settings_game.game_creation.landscape), GRID_DEMAND_CLIMATES - 1);
	const int32_t year = TimerGameCalendar::year.base();
	Fix factor = 0;
	for (uint m = 0; m < 12; m++) factor = std::max(factor, GridDemandDailyPeakAt(year, m, climate));
	peak = 0;
	for (const auto &[tid, ts] : _grid_towns) {
		const Town *t = Town::GetIfValid(tid);
		if (t != nullptr && ts.supplier == company) peak += FixMul(GridTownPeakDemand(t), factor);
	}
	for (const auto &[iid, is] : _grid_industries) {
		const Industry *ind = Industry::GetIfValid(iid);
		if (ind != nullptr && is.supplier == company) peak += GridIndustryDemandNow(ind);
	}
	firm = 0;
	Fix largest = 0;
	std::set<TileIndex> reach = GridSubstationsReachingLoad();
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (p->owner != company || (p->kind != GridPlantKind::Thermal && p->kind != GridPlantKind::Battery)) continue;
		if (GridPlantIsStranded(p, &reach)) continue;
		firm += p->GetCapacity();
		if (GridPlantHasOutages(p)) largest = std::max(largest, GridPlantUnitSize(p));
	}
	const Fix reserve = std::max<Fix>(0, firm - peak);
	paid = peak > 0 ? std::min(reserve, std::max(largest, peak * GRID_CAPACITY_RESERVE_SHARE / 1000)) : 0;
	return reserve;
}

/**
 * Licence review in January of every tenth year: a company that kept a high average tariff since the
 * last review gets its licence renewed with a lower price cap until the next review (DECISIONS 88).
 * @param cid Company.
 * @param cs Its grid state.
 */
static void GridLicenceReview(CompanyID cid, GridCompanyState &cs)
{
	if (cs.licence != GridLicence::Held || cs.tariff_months < GRID_LICENCE_REVIEW_MONTHS) return;
	const uint avg = cs.tariff_months_sum / cs.tariff_months;
	const uint cut = avg > GRID_LICENCE_FAIR_TARIFF ? std::min(GRID_LICENCE_CAP_CUT_MAX, (avg - GRID_LICENCE_FAIR_TARIFF) / 2) : 0;
	cs.cap_cut = static_cast<uint8_t>(cut);
	Debug(Facility::Grid, Severity::Info, "GTD_LICENCE review company={} months={} avg_tariff={} cap_cut={}", cid.base(), cs.tariff_months, avg, cut);
	if (cid == _local_company) {
		EncodedString text = cut > 0 ? GetEncodedString(STR_NEWS_GRID_LICENCE_REVIEW_CUT, cid, avg, cs.tariff_months / 12, cut) : GetEncodedString(STR_NEWS_GRID_LICENCE_REVIEW_OK, cid, avg, cs.tariff_months / 12);
		AddNewsItem(std::move(text), NewsType::Economy, NewsStyle::Normal, {});
	}
	cs.tariff_months = 0;
	cs.tariff_months_sum = 0;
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
		AddNewsItem(GetEncodedString(STR_NEWS_GRID_REGULATOR_STANDARD, GridRegulatorSaidiTarget(year, month), GridRegulatorEventsAllowed(year), GridRegulatorPriceCap(year)), NewsType::Economy, NewsStyle::Normal, {});
	}

	const Fix fine_price = GridRunningPrice(GridPriceItem::Penalty) * GRID_REGULATOR_ENS_FINE;
	std::vector<CompanyID> revoke;
	for (auto &[cid, cs] : _grid_companies) {
		if (!Company::IsValidID(cid)) continue;
		GridMonthStats &st = cs.cur_stats;
		/* A running tutorial is not assessed: no price control, licence check, fine or bonus (DECISIONS 85). */
		if (GridTutorialRunning()) {
			cs.regulator_verdict = 0;
			continue;
		}
		Fix revenue = FixMul(st.served, GridReferencePrice());

		/* Price control: revenue above the price cap is clawed back, with a surcharge. */
		const uint price_cap = GridCompanyPriceCap(cid, eval_year);
		const uint avg_tariff = GridCompanyMonthTariff(cs);
		st.tariff = static_cast<uint16_t>(avg_tariff);
		Fix clawback = GridRegulatorPriceCapAmount(revenue, avg_tariff, price_cap);
		if (clawback > 0) cs.pending[to_underlying(GridLedger::Regulator)] += clawback;
		if (cid == _local_company) GridNewsOnPriceCap(static_cast<Money>(FixToInt(clawback)), avg_tariff, price_cap);

		/* Licence review: the prices since the last review. */
		if (st.served > 0 && cs.tariff_months < UINT16_MAX) {
			cs.tariff_months++;
			cs.tariff_months_sum += avg_tariff;
		}
		if (month == 0 && year % GRID_LICENCE_REVIEW_YEARS == 0) GridLicenceReview(cid, cs);

		/* Capacity payment for firm reserve above the peak. */
		if (eval_year >= GRID_CAPACITY_PAYMENT_YEAR) {
			Fix peak, firm, paid;
			GridCapacityReserve(cid, peak, firm, paid);
			st.reserve = paid;
			Fix payment = FixMul(paid, GridRunningPrice(GridPriceItem::CapacityPayment)) / 12;
			st.capacity_payment = static_cast<Money>(FixToInt(payment));
			cs.pending[to_underlying(GridLedger::Regulator)] -= payment;
		}

		/* Revoking may remove the company and its ledger, so it waits until the loop is done. */
		if (GridCheckLicenceMonth(cid, cs, st)) revoke.push_back(cid);
		GridRegulatorInput in;
		uint minutes = 0;
		GridRegulatorMeasure(cs, st, in, minutes);
		st.saidi = static_cast<uint16_t>(st.demand > 0 ? std::min<int64_t>(UINT16_MAX, GridRegulatorEns(st) * (GRID_MINUTES_PER_YEAR / 12) / st.demand) : 0);
		if (GridCompanyPopulation(cid) == 0) {
			cs.regulator_verdict = 0;
			continue;
		}
		in.revenue = revenue;
		in.saidi_target = saidi_target;
		in.events_allowed = events_allowed;
		in.fine_price = fine_price;
		Fix amount = GridRegulatorAmount(in);
		cs.pending[to_underlying(GridLedger::Regulator)] += amount;
		int8_t verdict = amount > 0 ? -1 : (amount < 0 ? 1 : 0);
		if (verdict != cs.regulator_verdict && verdict != 0 && cid == _local_company) {
			AddNewsItem(GetEncodedString(verdict < 0 ? STR_NEWS_GRID_REGULATOR_FINE : STR_NEWS_GRID_REGULATOR_BONUS, cid, static_cast<Money>(FixToInt(FixAbs(amount))), minutes, saidi_target, in.events, events_allowed),
				NewsType::Economy, NewsStyle::Normal, {});
		}
		cs.regulator_verdict = verdict;
	}
	for (CompanyID cid : revoke) GridRevokeLicence(cid, GridLicence::RevokedUnreliable);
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
	if (GridTutorialRunning()) lines.push_back(GetString(STR_GRID_OVERVIEW_REGULATOR_TUTORIAL));
	const GridCompanyState &cs = GridFindCompanyState(company);
	const uint cap = GridCompanyPriceCap(company, year);
	lines.push_back(GetString(STR_GRID_OVERVIEW_PRICE_CAP, cap, cs.avg_tariff));
	if (cs.cap_cut > 0) lines.push_back(GetString(STR_GRID_OVERVIEW_PRICE_CAP_CUT, cs.cap_cut));
	if (cs.tariff_months > 0) {
		lines.push_back(GetString(STR_GRID_OVERVIEW_LICENCE_REVIEW, (year / GRID_LICENCE_REVIEW_YEARS + 1) * GRID_LICENCE_REVIEW_YEARS, cs.tariff_months_sum / cs.tariff_months, GRID_LICENCE_FAIR_TARIFF));
	}
	switch (cs.licence) {
		case GridLicence::Held:
			if (cs.licence_strikes == 0) {
				lines.push_back(GetString(STR_GRID_OVERVIEW_LICENCE_OK));
			} else {
				lines.push_back(GetString(STR_GRID_OVERVIEW_LICENCE_STRIKES, cs.licence_strikes, GRID_LICENCE_REVOKE_STRIKES, GRID_LICENCE_RELIABILITY / 10));
			}
			break;
		case GridLicence::RevokedInsolvent: lines.push_back(GetString(STR_GRID_OVERVIEW_LICENCE_REVOKED_INSOLVENT)); break;
		case GridLicence::RevokedUnreliable: lines.push_back(GetString(STR_GRID_OVERVIEW_LICENCE_REVOKED_UNRELIABLE)); break;
	}
	if (cs.num_old_stats == 0) return;
	const GridMonthStats &st = cs.old_stats[0];
	GridRegulatorInput in;
	uint minutes = 0;
	/* The window of the last evaluation: last month and the 11 before it. */
	GridCompanyState shifted = cs;
	std::move(shifted.old_stats.begin() + 1, shifted.old_stats.end(), shifted.old_stats.begin());
	shifted.num_old_stats = static_cast<uint8_t>(cs.num_old_stats - 1);
	GridRegulatorMeasure(shifted, st, in, minutes);
	Money amount = cs.last_money[to_underlying(GridLedger::Regulator)] + st.capacity_payment;
	StringID verdict = amount > 0 ? STR_GRID_OVERVIEW_REGULATOR_FINED : (amount < 0 ? STR_GRID_OVERVIEW_REGULATOR_REWARDED : STR_GRID_OVERVIEW_REGULATOR_NEUTRAL);
	lines.push_back(GetString(STR_GRID_OVERVIEW_REGULATOR_LAST, minutes, in.events, FixToInt(st.excused), st.excused_events, verdict, amount > 0 ? amount : -amount));
	if (st.capacity_payment > 0) lines.push_back(GetString(STR_GRID_OVERVIEW_CAPACITY_PAYMENT, st.capacity_payment, FixToInt(st.reserve)));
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

/**
 * Months against the licence standard at which the regulator revokes the licence (for the overview).
 * @return Number of strikes.
 */
uint GridLicenceRevokeStrikes()
{
	return GRID_LICENCE_REVOKE_STRIKES;
}
