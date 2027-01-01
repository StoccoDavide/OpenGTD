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
#include "../company_base.h"
#include "../company_func.h"
#include "../economy_func.h"
#include "../object_base.h"
#include "../tile_map.h"
#include "../strings_func.h"
#include "../window_func.h"
#include "../timer/timer.h"
#include "../timer/timer_game_economy.h"
#include "grid.h"
#include "grid_sim.h"
#include "grid_prices.h"

#include "../table/strings.h"

#include "../safeguards.h"

std::map<CompanyID, GridCompanyState> _grid_companies; ///< Per company grid ledger.

static constexpr Fix GRID_MWH_PER_TONNE = FixFromInt(300); ///< Electrical energy from one tonne of fuel.

/**
 * Base money unit including inflation: one pound at the start of the game.
 * @return Money unit in fixed point.
 */
static Fix GridMoneyUnit()
{
	/* Price::BuildObject starts at 40; scale it so the unit follows inflation. */
	return FixFromRatio(GetPrice(Price::BuildObject, 1, nullptr), 40);
}

/**
 * Game money of a real world amount, as fixed point (for running costs and sales).
 * @param real_pounds Amount in 2020s pounds.
 * @return Game money in fixed point, including inflation.
 */
Fix GridRealPriceFix(int64_t real_pounds)
{
	return GridMoneyUnit() * real_pounds / GRID_PRICE_SCALE_DIV;
}

/**
 * Game money of a real world capital cost (for construction).
 * @param real_pounds Amount in 2020s pounds.
 * @return Game money including inflation and the construction cost setting.
 */
Money GridRealPrice(int64_t real_pounds)
{
	/* Price::BuildObject starts at 40 per pound. */
	return GetPrice(Price::BuildObject, 1, nullptr) * real_pounds / static_cast<Money>(40 * GRID_PRICE_SCALE_DIV);
}

/**
 * Fuel cost of one MWh of electricity from a coal plant.
 * @return Real 2020s pounds per MWh (fixed point, not scaled).
 */
Fix GridCoalCostPerMWh()
{
	/* Pounds per tonne / (GJ per tonne / 3.6 GJ per MWh * efficiency). */
	return FixFromRatio(GRID_REAL_COAL_PER_TONNE * 3600 * 1000, GRID_COAL_MJ_PER_KG * 1000 * GRID_THERMAL_EFFICIENCY_PERMILLE);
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
	return GridRealPriceFix(GRID_REAL_TARIFF_PER_MWH) * percent / 100;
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
		/* Market coal for the energy not covered by delivered fuel. */
		Fix mwh = FixMul(bought, GRID_MWH_PER_TONNE);
		cs.pending[to_underlying(GridLedger::Fuel)] += FixMul(mwh, FixMul(GridCoalCostPerMWh(), GridMoneyUnit()) / GRID_PRICE_SCALE_DIV);
	}
	/* Variable (non fuel) operation and maintenance of the plant. */
	cs.pending[to_underlying(GridLedger::Maintenance)] += FixMul(mw, GridRealPriceFix(GRID_REAL_THERMAL_VARIABLE_OM_PER_MWH));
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
	GridGetCompanyState(owner).pending[to_underlying(GridLedger::Penalties)] += FixMul(unserved, GridRealPriceFix(GRID_REAL_PENALTY_PER_MWH));
}

/**
 * Monthly maintenance cost of one structure or plant.
 * @param type Object type of the structure.
 * @return Cost in money units (fixed point).
 */
static Fix GridMonthlyMaintenance(ObjectType type)
{
	int64_t permille = 0;
	switch (type) {
		case OBJECT_PYLON: permille = GRID_OM_LINE_PERMILLE; break;
		case OBJECT_SUBSTATION: permille = GRID_OM_SUBSTATION_PERMILLE; break;
		case OBJECT_WIND_TURBINE: permille = GRID_OM_WIND_PERMILLE; break;
		case OBJECT_SOLAR_FARM: permille = GRID_OM_SOLAR_PERMILLE; break;
		case OBJECT_BATTERY: permille = GRID_OM_BATTERY_PERMILLE; break;
		default: return 0;
	}
	/* Annual O&M as a share of the capital cost, charged monthly. */
	return GridMoneyUnit() * (GridGetStructureRealCost(type) * permille) / (GRID_PRICE_SCALE_DIV * 1000 * 12);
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
		GridGetCompanyState(s->owner).pending[to_underlying(GridLedger::Maintenance)] += GridMoneyUnit() * (GRID_REAL_LINE_PER_TILE * GRID_OM_LINE_PERMILLE * s->GetLength()) / (GRID_PRICE_SCALE_DIV * 1000 * 12);
	}
	for (const GridPlant *p : GridPlant::Iterate()) {
		/* Fixed O&M of the thermal plants a company operates, by capacity. */
		if (p->kind != GridPlantKind::Thermal || !Company::IsValidID(p->owner)) continue;
		GridGetCompanyState(p->owner).pending[to_underlying(GridLedger::Maintenance)] += FixMul(p->GetCapacity(), GridRealPriceFix(GRID_REAL_THERMAL_FIXED_OM_PER_MW_YEAR)) / 12;
	}
	GridSettle();

	for (auto it = _grid_companies.begin(); it != _grid_companies.end();) {
		if (!Company::IsValidID(it->first)) {
			it = _grid_companies.erase(it);
			continue;
		}
		GridCompanyState &cs = it->second;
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
