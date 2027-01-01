/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_economy.cpp Money flows of the power grid: electricity sales, fuel, maintenance and blackout penalties.
 *
 * Amounts are accumulated hourly in fixed point per company and settled daily
 * as "Other" income/expenses; the per-category ledger is shown in the grid window.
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
#include "../debug.h"
#include "../window_func.h"
#include "../timer/timer.h"
#include "../timer/timer_game_economy.h"
#include "grid.h"
#include "grid_sim.h"
#include "grid_line_types.h"
#include "grid_interconnector.h"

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
 * Electricity price per MWh of a company.
 * @param c Company.
 * @return Price in money units per MWh (fixed point).
 */
Fix GridGetTariff(CompanyID c)
{
	auto it = _grid_companies.find(c);
	uint16_t percent = it == _grid_companies.end() ? 100 : it->second.tariff;
	/* 1.5 pounds per MWh at the standard tariff. */
	return FixMul(GridMoneyUnit(), FixFromRatio(3 * percent, 200));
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
	_grid_stats.fuel_from_stock += from_stock;
	_grid_stats.fuel_bought += bought;
	if (bought > 0 && Company::IsValidID(p->owner)) {
		/* Market fuel costs 150 pounds per tonne. */
		GridGetCompanyState(p->owner).pending[to_underlying(GridLedger::Fuel)] += FixMul(bought, GridMoneyUnit() * 150);
	}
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
	/* Penalty of 3 pounds per MWh not delivered. */
	GridGetCompanyState(owner).pending[to_underlying(GridLedger::Penalties)] += FixMul(unserved, GridMoneyUnit() * 3);
}

/**
 * Monthly maintenance cost of one structure or plant.
 * @param type Object type of the structure.
 * @return Cost in money units (fixed point).
 */
static Fix GridMonthlyMaintenance(ObjectType type)
{
	switch (type) {
		case OBJECT_PYLON: return GridMoneyUnit() * 40;
		case OBJECT_SUBSTATION: return GridMoneyUnit() * 800;
		case OBJECT_WIND_TURBINE: return GridMoneyUnit() * 600;
		case OBJECT_SOLAR_FARM: return GridMoneyUnit() * 400;
		case OBJECT_BATTERY: return GridMoneyUnit() * 800;
		default: return 0;
	}
}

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
			SubtractMoneyFromCompany(cid, CommandCost(ExpensesType::Other, amount));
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
		if (Company::IsValidID(s->owner)) GridGetCompanyState(s->owner).pending[to_underlying(GridLedger::Maintenance)] += GridMoneyUnit() * GetGridLineTypeSpec(s->line_type).maintenance * static_cast<int>(s->GetLength());
	}
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (p->kind == GridPlantKind::Thermal && Company::IsValidID(p->owner)) GridGetCompanyState(p->owner).pending[to_underlying(GridLedger::Maintenance)] += GridMoneyUnit() * 2000;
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
			_grid_stats.fuel_delivered += FixFromInt(amount);
			Debug(Facility::Grid, Severity::Debug1, "fuel delivered: industry {} plant {} tonnes {} stock {}", ind->index.base(), p->index.base(), amount, FixToInt(p->fuel));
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
