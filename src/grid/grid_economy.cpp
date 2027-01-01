/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_economy.cpp Money flows of the power grid: electricity sales, fuel, maintenance and blackout penalties.
 *
 * Amounts are accumulated hourly in fixed point per company and settled daily into
 * the company finances (sales as revenue, fuel and penalties as running costs,
 * maintenance as infrastructure); the per-category ledger is shown in the grid window.
 * Prices are the real world reference prices of grid_prices.h, scaled by one factor.
 */

#include "../stdafx.h"
#include "../industry.h"
#include "../town.h"
#include "../company_base.h"
#include "../company_func.h"
#include "../economy_func.h"
#include "../object_base.h"
#include "../tile_map.h"
#include "../strings_func.h"
#include "../window_func.h"
#include "../timer/timer.h"
#include "../timer/timer_game_economy.h"
#include "../timer/timer_game_calendar.h"
#include "../cargotype.h"
#include "../map_func.h"
#include "grid.h"
#include "grid_sim.h"
#include "grid_line_types.h"
#include "grid_interconnector.h"
#include "grid_prices.h"

#include "../table/strings.h"

#include "../safeguards.h"

std::map<CompanyID, GridCompanyState> _grid_companies; ///< Per company grid ledger.

static constexpr Fix GRID_MWH_PER_TONNE = FixFromInt(300); ///< Electrical energy from one tonne of fuel.

/**
 * Base money unit including inflation: one pound at the start of the game.
 * @return Money unit in fixed point.
 */
Fix GridMoneyUnit()
{
	/* Price::BuildObject starts at 40; scale it so the unit follows inflation. */
	return FixFromRatio(GetPrice(Price::BuildObject, 1, nullptr), 40);
}

/**
 * Game capital cost of an item of the price table (for construction).
 * @param item Item.
 * @param units Number of units.
 * @return Game money including inflation and the construction cost setting.
 */
Money GridCapitalPrice(GridPriceItem item, int64_t units)
{
	/* Price::BuildObject starts at 40 per pound. */
	return GetPrice(Price::BuildObject, 1, nullptr) * (GridPriceReal(item) * units) / static_cast<Money>(40 * GRID_PRICE_DEFLATOR);
}

/**
 * Game price of a running item of the price table (tariff, penalty, O&M rates).
 * @param item Item.
 * @return Game money in fixed point, including inflation.
 */
Fix GridRunningPrice(GridPriceItem item)
{
	return GridMoneyUnit() * GridPriceReal(item) / GRID_PRICE_DEFLATOR;
}

/**
 * Monthly operation and maintenance of a capital item: its annual O&M share, charged monthly.
 * @param item Item.
 * @param units Number of units.
 * @return Game money in fixed point, including inflation.
 */
Fix GridMonthlyOM(GridPriceItem item, int64_t units)
{
	const GridPriceSpec &spec = _grid_price_table[static_cast<size_t>(item)];
	return GridMoneyUnit() * (spec.real_2020s * spec.om_permille * units) / (GRID_PRICE_DEFLATOR * 1000 * 12);
}

/**
 * Market fuel cost of one MWh of electricity in a year (real prices, reference money).
 * @param fuel Fuel.
 * @param year Calendar year.
 * @return 2020s pounds per MWh (fixed point, not deflated).
 */
Fix GridFuelCostPerMWh(GridFuel fuel, int32_t year)
{
	/* Interpolate price index and efficiency between the table years. */
	const GridFuelYear *lo = &_grid_fuel_years[0];
	const GridFuelYear *hi = lo;
	for (const GridFuelYear &fy : _grid_fuel_years) {
		if (fy.year <= year) lo = &fy;
		hi = &fy;
		if (fy.year >= year) break;
	}
	int64_t span = hi->year - lo->year;
	int64_t t = span > 0 ? Clamp<int64_t>(year - lo->year, 0, span) : 0;
	auto lerp = [&](int64_t a, int64_t b) { return span > 0 ? a * 1000 + (b - a) * 1000 * t / span : a * 1000; };
	int64_t index = fuel == GridFuel::Coal ? lerp(lo->coal_index, hi->coal_index) : lerp(lo->oil_index, hi->oil_index); // percent * 1000
	int64_t eff = lerp(lo->efficiency_permille, hi->efficiency_permille); // permille * 1000
	size_t f = static_cast<size_t>(fuel);
	/* Pounds per tonne / (GJ per tonne / 3.6 GJ per MWh * efficiency). */
	return FixFromRatio(GRID_FUEL_PRICE_PER_TONNE[f] * index * 36 * 1000, GRID_FUEL_GJ_PER_TONNE[f] * eff * 10 * 100);
}

/**
 * Market fuel cost of a thermal plant per MWh, with the local discount near a coal mine or oil well.
 * @param p Thermal plant.
 * @return Game money per MWh (fixed point, including inflation).
 */
Fix GridPlantFuelCost(const GridPlant *p)
{
	int32_t year = TimerGameCalendar::year.base();
	Fix coal = GridFuelCostPerMWh(GridFuel::Coal, year);
	Fix best = coal;
	const Industry *station = Industry::GetIfValid(p->industry);
	if (station != nullptr) {
		CargoType ct_coal = GetCargoTypeByLabel(CT_COAL);
		CargoType ct_oil = GetCargoTypeByLabel(CT_OIL);
		Fix oil = GridFuelCostPerMWh(GridFuel::Oil, year);
		for (const Industry *ind : Industry::Iterate()) {
			if (ind == station || DistanceManhattan(ind->location.tile, station->location.tile) > GRID_LOCAL_FUEL_RADIUS * 2) continue;
			if (DistanceMax(ind->location.tile, station->location.tile) > GRID_LOCAL_FUEL_RADIUS) continue;
			for (const auto &pc : ind->produced) {
				if (IsValidCargoType(ct_coal) && pc.cargo == ct_coal) best = std::min(best, coal * GRID_LOCAL_FUEL_PERCENT / 100);
				if (IsValidCargoType(ct_oil) && pc.cargo == ct_oil) best = std::min(best, oil * GRID_LOCAL_FUEL_PERCENT / 100);
			}
		}
	}
	return FixMul(best, GridMoneyUnit()) / GRID_PRICE_DEFLATOR;
}

/**
 * Electricity price per MWh of a company.
 * @param c Company.
 * @return Price in money units per MWh (fixed point).
 */
Fix GridGetTariff(CompanyID c)
{
	auto it = _grid_companies.find(c);
	uint16_t percent = it == _grid_companies.end() ? 100 : it->second.tariff;
	return GridRunningPrice(GridPriceItem::Tariff) * percent / 100;
}

/**
 * Get (or create) the ledger of a company.
 * @param c Company.
 * @return The ledger.
 */
GridCompanyState &GridGetCompanyState(CompanyID c)
{
	return _grid_companies[c];
}

/**
 * Burn fuel for one hour of thermal generation; missing fuel is bought on the market.
 * @param p Thermal plant.
 * @param mw Output during the hour.
 */
void GridConsumeFuel(GridPlant *p, Fix mw)
{
	Fix tonnes = FixDiv(mw, GRID_MWH_PER_TONNE);
	Fix from_stock = std::min(tonnes, p->fuel);
	p->fuel -= from_stock;
	Fix bought = tonnes - from_stock;
	if (!Company::IsValidID(p->owner)) return;
	GridCompanyState &cs = GridGetCompanyState(p->owner);
	if (bought > 0) {
		/* Market fuel for the energy not covered by delivered fuel. */
		Fix mwh = FixMul(bought, GRID_MWH_PER_TONNE);
		cs.pending[to_underlying(GridLedger::Fuel)] += FixMul(mwh, GridPlantFuelCost(p));
	}
	/* Variable (non fuel) operation and maintenance of the plant. */
	cs.pending[to_underlying(GridLedger::Maintenance)] += FixMul(mw, GridRunningPrice(GridPriceItem::ThermalVariableOM));
}

/**
 * Account the energy served at a bus for one hour.
 * @param bus Bus index.
 * @param owner Owner of the bus.
 * @param served Served load in MW during one hour.
 */
void GridAccountBusHour([[maybe_unused]] uint32_t bus, Owner owner, Fix served)
{
	if (!Company::IsValidID(owner) || served <= 0) return;
	GridCompanyState &cs = GridGetCompanyState(owner);
	cs.pending[to_underlying(GridLedger::Sales)] -= FixMul(served, GridGetTariff(owner));
	cs.month_energy += served;
}

/**
 * Account unserved demand of a supplied town for one hour.
 * @param owner Supplying company.
 * @param unserved Unserved load in MW during one hour.
 */
void GridAccountUnserved(Owner owner, Fix unserved)
{
	if (!Company::IsValidID(owner) || unserved <= 0) return;
	/* Regulated compensation per MWh not delivered (see grid_prices.h). */
	GridGetCompanyState(owner).pending[to_underlying(GridLedger::Penalties)] += FixMul(unserved, GridRunningPrice(GridPriceItem::Penalty));
}

/**
 * Monthly maintenance cost of one structure or plant.
 * @param type Object type of the structure.
 * @return Cost in money units (fixed point).
 */
static Fix GridMonthlyMaintenance(ObjectType type)
{
	if (!IsGridObjectType(type)) return 0;
	return GridMonthlyOM(GridGetStructurePriceItem(type));
}

/** Finance window category of each ledger entry, so the finances read naturally (see DECISIONS.md). */
static constexpr ExpensesType GRID_LEDGER_EXPENSES[] = {
	ExpensesType::TrainRevenue, // Sales, shown as "Electricity Sales".
	ExpensesType::TrainRun, // Fuel, shown as "Fuel".
	ExpensesType::Property, // Maintenance, shown as "Infrastructure".
	ExpensesType::RoadVehRun, // Penalties, shown as "Blackout Penalties".
};
static_assert(std::size(GRID_LEDGER_EXPENSES) == to_underlying(GridLedger::End));

/** Book the accumulated amounts of all companies (whole money units; fractions are carried). */
static void GridSettle()
{
	for (auto &[cid, cs] : _grid_companies) {
		if (!Company::IsValidID(cid)) continue;
		for (uint i = 0; i < to_underlying(GridLedger::End); i++) {
			Money amount = static_cast<Money>(cs.pending[i] >> FIX_FRAC_BITS); // floor
			if (amount == 0) continue;
			cs.pending[i] -= FixFromInt(amount);
			cs.month_money[i] += amount;
			SubtractMoneyFromCompany(cid, CommandCost(GRID_LEDGER_EXPENSES[i], amount));
		}
	}
	InvalidateWindowClassesData(WindowClass::GridOverview);
}

static const IntervalTimer<TimerGameEconomy> _grid_daily({TimerGameEconomy::Trigger::Day, TimerGameEconomy::Priority::None}, [](auto) { GridSettle(); });

/** Monthly economy of the grid: maintenance and closing the month's ledger. */
void GridOnMonthEconomy()
{
	for (const Object *o : Object::Iterate()) {
		if (!IsGridObjectType(o->type)) continue;
		Owner owner = GetTileOwner(o->location.tile);
		if (!Company::IsValidID(owner)) continue;
		GridGetCompanyState(owner).pending[to_underlying(GridLedger::Maintenance)] += GridMonthlyMaintenance(o->type);
	}
	for (const GridSpan *s : GridSpan::Iterate()) {
		if (!Company::IsValidID(s->owner)) continue;
		GridGetCompanyState(s->owner).pending[to_underlying(GridLedger::Maintenance)] += GridLineTypeMonthlyOM(s->line_type, s->GetLength())
			+ (s->flags.Test(GridSpanFlag::PhaseShifter) ? GridMonthlyOM(GridPriceItem::PhaseShifter) : 0);
	}
	for (const GridPlant *p : GridPlant::Iterate()) {
		/* Fixed O&M of the thermal plants a company operates, by capacity. */
		if (p->kind != GridPlantKind::Thermal || !Company::IsValidID(p->owner)) continue;
		GridGetCompanyState(p->owner).pending[to_underlying(GridLedger::Maintenance)] += FixMul(p->GetCapacity(), GridRunningPrice(GridPriceItem::ThermalFixedOM)) / 12;
	}
	for (auto &[cid, cs] : _grid_companies) {
		if (Company::IsValidID(cid)) cs.pending[to_underlying(GridLedger::Maintenance)] += GridInterconnectorsMaintenance(cid);
	}
	GridSettle();

	for (auto it = _grid_companies.begin(); it != _grid_companies.end();) {
		if (!Company::IsValidID(it->first)) {
			it = _grid_companies.erase(it);
			continue;
		}
		GridCompanyState &cs = it->second;
		/* Close the month of the statistics. */
		cs.cur_stats.income = -cs.month_money[to_underlying(GridLedger::Sales)];
		cs.cur_stats.costs = cs.month_money[to_underlying(GridLedger::Fuel)] + cs.month_money[to_underlying(GridLedger::Maintenance)] + cs.month_money[to_underlying(GridLedger::Penalties)];
		for (const auto &[tid, ts] : _grid_towns) {
			const Town *t = Town::GetIfValid(tid);
			if (t == nullptr || ts.supplier != it->first) continue;
			cs.cur_stats.population += t->cache.population;
			cs.cur_stats.houses += t->cache.num_houses;
		}
		std::move_backward(cs.old_stats.begin(), cs.old_stats.end() - 1, cs.old_stats.end());
		cs.old_stats[0] = cs.cur_stats;
		cs.cur_stats = {};
		cs.num_old_stats = static_cast<uint8_t>(std::min<uint>(cs.num_old_stats + 1, GRID_STATS_MONTHS));

		cs.last_money = cs.month_money;
		cs.month_money = {};
		cs.last_energy = cs.month_energy;
		cs.month_energy = 0;
		++it;
	}
}

/**
 * Fuel cargo delivered to an industry by a vehicle.
 * @param ind Receiving industry.
 * @param cargo Cargo type.
 * @param amount Amount in tonnes.
 */
void GridOnFuelDelivered(Industry *ind, [[maybe_unused]] CargoType cargo, uint amount)
{
	if (!GridIsPowerStation(ind)) return;
	for (GridPlant *p : GridPlant::Iterate()) {
		if (p->kind == GridPlantKind::Thermal && p->industry == ind->index) {
			p->fuel += FixFromInt(amount);
			return;
		}
	}
}

/**
 * Overview lines about the company's grid economy.
 * @param company Company.
 * @param lines Output.
 */
void GridBuildEconomyLines(CompanyID company, std::vector<std::string> &lines)
{
	GridCompanyState &cs = GridGetCompanyState(company);
	lines.push_back(GetString(STR_GRID_OVERVIEW_TARIFF, cs.tariff, static_cast<Money>(FixToInt(GridGetTariff(company) * 100))));
	lines.push_back(GetString(STR_GRID_OVERVIEW_ENERGY, FixToInt(cs.month_energy), FixToInt(cs.last_energy)));
	static const StringID names[] = { STR_GRID_LEDGER_SALES, STR_GRID_LEDGER_FUEL, STR_GRID_LEDGER_MAINTENANCE, STR_GRID_LEDGER_PENALTIES };
	for (uint i = 0; i < to_underlying(GridLedger::End); i++) {
		lines.push_back(GetString(STR_GRID_OVERVIEW_LEDGER, names[i], -cs.month_money[i], -cs.last_money[i]));
	}
}
