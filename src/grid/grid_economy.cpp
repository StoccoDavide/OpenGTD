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
#include "../debug.h"
#include "../window_func.h"
#include "../timer/timer.h"
#include "../timer/timer_game_economy.h"
#include "../timer/timer_game_calendar.h"
#include "../cargotype.h"
#include "../map_func.h"
#include "grid.h"
#include "grid_sim.h"
#include "grid_events.h"
#include "grid_carbon.h"
#include "grid_line_types.h"
#include "grid_interconnector.h"
#include "grid_prices.h"
#include "grid_plant_types.h"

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
 * Interpolate a column of the fuel year table.
 * @param year Calendar year.
 * @param column Column of a row.
 * @return Value times 1000.
 */
static int64_t GridFuelYearValue(int32_t year, uint16_t GridFuelYear::*column)
{
	const GridFuelYear *lo = &_grid_fuel_years[0];
	const GridFuelYear *hi = lo;
	for (const GridFuelYear &fy : _grid_fuel_years) {
		if (fy.year <= year) lo = &fy;
		hi = &fy;
		if (fy.year >= year) break;
	}
	int64_t span = hi->year - lo->year;
	int64_t t = span > 0 ? Clamp<int64_t>(year - lo->year, 0, span) : 0;
	int64_t a = lo->*column;
	int64_t b = hi->*column;
	return span > 0 ? a * 1000 + (b - a) * 1000 * t / span : a * 1000;
}

/**
 * Net efficiency of the average new steam (coal or oil) plant in a year.
 * @param year Calendar year.
 * @return Permille.
 */
uint GridSteamEfficiency(int32_t year)
{
	return static_cast<uint>(GridFuelYearValue(year, &GridFuelYear::efficiency_permille) / 1000);
}

/**
 * Market fuel cost of one MWh of electricity in a year (real prices, reference money).
 * @param fuel Fuel.
 * @param year Calendar year.
 * @param efficiency_permille Net efficiency of the plant, or 0 for the average new steam plant of the year.
 * @return 2020s pounds per MWh (fixed point, not deflated); 0 without fuel.
 */
Fix GridFuelCostPerMWh(GridFuel fuel, int32_t year, uint efficiency_permille)
{
	uint16_t GridFuelYear::*column;
	switch (fuel) {
		case GridFuel::Coal: column = &GridFuelYear::coal_index; break;
		case GridFuel::Oil: column = &GridFuelYear::oil_index; break;
		case GridFuel::Gas: column = &GridFuelYear::gas_index; break;
		case GridFuel::Uranium: column = &GridFuelYear::uranium_index; break;
		default: return 0;
	}
	int64_t index = GridFuelYearValue(year, column); // percent * 1000
	int64_t eff = efficiency_permille == 0 ? GridFuelYearValue(year, &GridFuelYear::efficiency_permille) : efficiency_permille * 1000; // permille * 1000
	size_t f = static_cast<size_t>(fuel);
	/* Pounds per tonne / (GJ per tonne / 3.6 GJ per MWh * efficiency), with index / 100000 and eff / 1000000:
	 * price * index * 36 / (GJ * eff). The common factor 1000 is left out so that the numerator times
	 * FIX_ONE stays within int64 for every fuel (nuclear fuel overflowed to a negative cost). */
	return FixFromRatio(GRID_FUEL_PRICE_PER_TONNE[f] * index * 36, GRID_FUEL_GJ_PER_TONNE[f] * eff);
}

/**
 * Net efficiency of a fuel burning plant. Map power stations and player-built steam plants (coal,
 * oil) have the efficiency of the average new steam plant of the year (capped by the technology's
 * value of the plant table); gas turbines and nuclear plants have the value of the plant table.
 * @param p Plant.
 * @return Permille, 0 without fuel.
 */
uint GridPlantEfficiency(const GridPlant *p)
{
	if (p->IsIndustryPlant()) {
		const GridPlantTypeInfo &info = GetGridPlantTypeInfo(p->type);
		if (info.fuel == GridFuel::None || info.efficiency == 0) return 0;
		return GridSteamEfficiency(TimerGameCalendar::year.base());
	}
	return GridPlantTypeEfficiency(p->type, TimerGameCalendar::year.base());
}

/**
 * Net efficiency of a new player-built plant of a technology in a year: coal and oil plants are
 * capped by the average new steam plant of the year, the others have the value of the plant table.
 * @param type Technology.
 * @param year Calendar year.
 * @return Permille, 0 without fuel.
 */
uint GridPlantTypeEfficiency(GridPlantType type, int32_t year)
{
	const GridPlantTypeInfo &info = GetGridPlantTypeInfo(type);
	if (info.fuel == GridFuel::None || info.efficiency == 0) return 0;
	if (info.fuel == GridFuel::Coal || info.fuel == GridFuel::Oil) return std::min<uint>(GridSteamEfficiency(year), info.efficiency);
	return info.efficiency;
}

/**
 * Whether an industry producing a cargo lies within the local fuel distance of a tile.
 * @param tile Tile of the plant.
 * @param cargo Cargo label (coal or oil).
 * @param self Industry to ignore (the power station itself), or nullptr.
 * @return True when a mine or well is close.
 */
static bool GridLocalFuelNear(TileIndex tile, CargoLabel cargo, const Industry *self)
{
	CargoType ct = GetCargoTypeByLabel(cargo);
	if (!IsValidCargoType(ct)) return false;
	for (const Industry *ind : Industry::Iterate()) {
		if (ind == self || DistanceMax(ind->location.tile, tile) > GRID_LOCAL_FUEL_RADIUS) continue;
		for (const auto &pc : ind->produced) {
			if (pc.cargo == ct) return true;
		}
	}
	return false;
}

/**
 * Market fuel cost of a fuel burning plant per MWh, with the local discount near a coal mine (coal)
 * or oil well (oil). Map power stations burn whichever of coal and oil is cheaper for them. This is
 * also the plant's marginal cost in the merit order.
 * @param p Plant.
 * @return Game money per MWh (fixed point, including inflation); 0 for plants without fuel.
 */
Fix GridPlantFuelCost(const GridPlant *p)
{
	int32_t year = TimerGameCalendar::year.base();
	uint eff = GridPlantEfficiency(p);
	if (eff == 0) return 0;
	Fix best;
	if (p->IsIndustryPlant()) {
		best = GridFuelCostPerMWh(GridFuel::Coal, year);
		const Industry *station = Industry::GetIfValid(p->industry);
		if (station != nullptr) {
			if (GridLocalFuelNear(station->location.tile, CT_COAL, station)) best = std::min(best, best * GRID_LOCAL_FUEL_PERCENT / 100);
			if (GridLocalFuelNear(station->location.tile, CT_OIL, station)) best = std::min(best, GridFuelCostPerMWh(GridFuel::Oil, year) * GRID_LOCAL_FUEL_PERCENT / 100);
		}
	} else {
		GridFuel fuel = GetGridPlantTypeInfo(p->type).fuel;
		best = GridFuelCostPerMWh(fuel, year, eff);
		if ((fuel == GridFuel::Coal && GridLocalFuelNear(p->tile, CT_COAL, nullptr)) || (fuel == GridFuel::Oil && GridLocalFuelNear(p->tile, CT_OIL, nullptr))) {
			best = best * GRID_LOCAL_FUEL_PERCENT / 100;
		}
	}
	return GridEventsAdjustFuelCost(p, FixMul(best, GridMoneyUnit()) / GRID_PRICE_DEFLATOR);
}

static constexpr uint GRID_TAKEOVER_NEW_SHARE = 500; ///< Price of a new map power station (permille of a new coal plant of the same capacity).
static constexpr uint GRID_TAKEOVER_LIFE_YEARS = 40; ///< Book life of a map power station in years (straight line depreciation).
static constexpr uint GRID_TAKEOVER_MIN_SHARE = 250; ///< Lowest book value (permille of the price when new): old stations still have a value.

/**
 * Distance from a tile to the nearest tile of an industry.
 * @param ind Industry.
 * @param tile Tile.
 * @return Distance (Chebyshev) in tiles.
 */
static uint GridDistanceToIndustry(const Industry *ind, TileIndex tile)
{
	const TileArea &a = ind->location;
	int x = Clamp<int>(TileX(tile), TileX(a.tile), TileX(a.tile) + a.w - 1);
	int y = Clamp<int>(TileY(tile), TileY(a.tile), TileY(a.tile) + a.h - 1);
	return DistanceMax(tile, TileXY(x, y));
}

/**
 * Purchase price of a map power station: its book value, half the price of a new coal plant of
 * the same capacity when new, written off over #GRID_TAKEOVER_LIFE_YEARS down to a quarter of that.
 * @param ind Power station industry.
 * @return Price (game money including inflation and the construction cost setting).
 */
Money GridStationTakeoverPrice(const Industry *ind)
{
	Fix capacity = FixFromInt(40) * std::max<int>(1, ind->prod_level / 16);
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (p->IsIndustryPlant() && p->industry == ind->index) capacity = p->GetCapacity();
	}
	const uint coal_mw = std::max<uint>(1, GetGridPlantTypeInfo(GridPlantType::Coal).capacity);
	int64_t age = std::max<int64_t>(0, (TimerGameCalendar::date - ind->construction_date).base() / 365);
	int64_t share = std::max<int64_t>(GRID_TAKEOVER_MIN_SHARE, 1000 - 1000 * age / GRID_TAKEOVER_LIFE_YEARS);
	return GridPlantBuildCost(GridPlantType::Coal) * FixToInt(capacity) / coal_mw * GRID_TAKEOVER_NEW_SHARE / 1000 * share / 1000;
}

/**
 * Price of the map power stations a new substation would take over: stations within reach of the
 * tile that no substation (of any company) reaches yet. Uses the saved game state only (decision 68).
 * @param tile Tile of the new substation.
 * @return Total purchase price.
 */
Money GridSubstationTakeoverPrice(TileIndex tile)
{
	Money total = 0;
	for (const Industry *ind : Industry::Iterate()) {
		if (!GridIsPowerStation(ind) || GridDistanceToIndustry(ind, tile) > GRID_PLANT_CONNECT_RADIUS) continue;
		bool reached = false;
		for (const Object *o : Object::Iterate()) {
			if (o->type == OBJECT_SUBSTATION && GridDistanceToIndustry(ind, o->location.tile) <= GRID_PLANT_CONNECT_RADIUS) {
				reached = true;
				break;
			}
		}
		if (!reached) total += GridStationTakeoverPrice(ind);
	}
	return total;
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
 * Standard electricity price (tariff 100 % of the price table, historic scale), the reference for
 * the carbon price and the regulator.
 * @return Money per MWh (fixed point, including inflation).
 */
Fix GridReferencePrice()
{
	return GridRunningPrice(GridPriceItem::Tariff);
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
 * Get the ledger of a company for reading, without creating one (windows and other read-only paths).
 * @param c Company.
 * @return The ledger, or an empty default ledger when the company has none.
 */
const GridCompanyState &GridFindCompanyState(CompanyID c)
{
	static const GridCompanyState empty{};
	auto it = _grid_companies.find(c);
	return it == _grid_companies.end() ? empty : it->second;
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
	GridCompanyState &cs = GridGetCompanyState(owner);
	cs.pending[to_underlying(GridLedger::Penalties)] += FixMul(unserved, GridRunningPrice(GridPriceItem::Penalty));
	/* The regulator judges the energy not supplied (DECISIONS 86). */
	cs.cur_stats.unserved += unserved;
}

/**
 * Monthly maintenance cost of one structure or plant.
 * @param type Object type of the structure.
 * @return Cost in money units (fixed point).
 */
static Fix GridMonthlyMaintenance(ObjectType type)
{
	switch (type) {
		case OBJECT_PYLON: return GridMonthlyOM(GridPriceItem::Pylon);
		case OBJECT_SUBSTATION: return GridMonthlyOM(GridPriceItem::Substation);
		default: return GridPlantMonthlyMaintenance(type); // power plants (wind, solar and battery from the price table), 0 for others
	}
}

/** Finance window category of each ledger entry, so the finances read naturally (see DECISIONS.md). */
static constexpr ExpensesType GRID_LEDGER_EXPENSES[] = {
	ExpensesType::TrainRevenue, // Sales, shown as "Electricity Sales".
	ExpensesType::TrainRun, // Fuel, shown as "Fuel".
	ExpensesType::Property, // Maintenance, shown as "Infrastructure".
	ExpensesType::RoadVehRun, // Penalties, shown as "Blackout Penalties".
	ExpensesType::AircraftRun, // Carbon price, shown as "Carbon Price".
	ExpensesType::ShipRun, // Regulator fines and bonuses, shown as "Regulator".
	ExpensesType::RoadVehRevenue, // Requests and events, shown as "Contracts".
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

/**
 * Sample the tariff of every company once a day, for the monthly average tariff. Customers and
 * the regulator judge the price by that average, so a tariff lowered just for the first day of
 * the month does not hide a high price.
 */
static void GridSampleTariffs()
{
	for (auto &[cid, cs] : _grid_companies) {
		if (!Company::IsValidID(cid) || cs.tariff_days == UINT8_MAX) continue;
		cs.tariff_sum += cs.tariff;
		cs.tariff_days++;
	}
}

/**
 * Average tariff of the current month so far.
 * @param cs Grid state of the company.
 * @return Tariff in percent; the tariff in force when no day was sampled yet.
 */
uint GridCompanyMonthTariff(const GridCompanyState &cs)
{
	return cs.tariff_days > 0 ? cs.tariff_sum / cs.tariff_days : cs.tariff;
}

static const IntervalTimer<TimerGameEconomy> _grid_daily({TimerGameEconomy::Trigger::Day, TimerGameEconomy::Priority::None}, [](auto) {
	GridSampleTariffs();
	GridSettle();
});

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
		/* Fixed O&M of the map power stations a company operates, by capacity (player-built plants pay the O&M of the plant table as structures). */
		if (!p->IsIndustryPlant() || !Company::IsValidID(p->owner)) continue;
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
		cs.cur_stats.costs = 0;
		for (uint i = 0; i < to_underlying(GridLedger::End); i++) {
			if (i != to_underlying(GridLedger::Sales)) cs.cur_stats.costs += cs.month_money[i];
		}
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
		cs.avg_tariff = static_cast<uint16_t>(GridCompanyMonthTariff(cs));
		cs.tariff_sum = 0;
		cs.tariff_days = 0;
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
 * Projection of a tariff from last month's sales: the demand at that price, the monthly sales and the
 * margin after fuel and carbon, the clawback above the price cap, the growth of the supplied towns and
 * the level the price opposition moves to. Reads the state only (DECISIONS 88).
 * @param company Company.
 * @param tariff Tariff in percent.
 * @return The projection.
 */
GridTariffPreview GridPreviewTariff(CompanyID company, uint tariff)
{
	const GridCompanyState &cs = GridFindCompanyState(company);
	GridTariffPreview pv;
	pv.demand_permille = GridTariffDemandPermille(tariff);
	/* Last month's energy was sold at its average tariff; at another tariff the customers buy more or less. */
	const uint base = std::max(1u, GridTariffDemandPermille(cs.avg_tariff));
	const Fix energy = cs.last_energy * pv.demand_permille / base;
	const Fix reference = FixMul(energy, GridReferencePrice());
	pv.sales = static_cast<Money>(FixToInt(reference * tariff / 100));
	const uint cap = GridCompanyPriceCap(company, TimerGameCalendar::year.base());
	pv.clawback = static_cast<Money>(FixToInt(GridRegulatorPriceCapAmount(reference, tariff, cap)));
	const Money variable = cs.last_money[to_underlying(GridLedger::Fuel)] + cs.last_money[to_underlying(GridLedger::Carbon)];
	pv.margin = pv.sales - pv.clawback - variable * pv.demand_permille / base;
	pv.growth_factor = GridTownGrowthFactorAt(1000, tariff);
	pv.opposition = GridPriceOppositionTarget(tariff);
	return pv;
}

/**
 * Overview lines about the company's grid economy.
 * @param company Company.
 * @param lines Output.
 */
void GridBuildEconomyLines(CompanyID company, std::vector<std::string> &lines)
{
	const GridCompanyState &cs = GridFindCompanyState(company);
	lines.push_back(GetString(STR_GRID_OVERVIEW_TARIFF, cs.tariff, GridFormatSmallMoney(GridGetTariff(company))));
	lines.push_back(GetString(STR_GRID_OVERVIEW_TARIFF_DEMAND, GridTariffDemandPermille(cs.tariff) / 10, cs.avg_tariff));
	/* What the tariff buttons would do, before the player presses them (DECISIONS 88). */
	if (cs.last_energy > 0) {
		lines.push_back(GetString(STR_GRID_OVERVIEW_TARIFF_PREVIEW_HEADER));
		for (int step : { -10, 0, 10 }) {
			int tariff = static_cast<int>(cs.tariff) + step;
			if (tariff < 50 || tariff > 300) continue;
			GridTariffPreview pv = GridPreviewTariff(company, static_cast<uint>(tariff));
			std::string clawback = pv.clawback > 0 ? GetString(STR_GRID_OVERVIEW_TARIFF_PREVIEW_CLAWBACK, pv.clawback) : std::string{};
			lines.push_back(GetString(step == 0 ? STR_GRID_OVERVIEW_TARIFF_PREVIEW_NOW : STR_GRID_OVERVIEW_TARIFF_PREVIEW, tariff, pv.demand_permille / 10, pv.sales, clawback, pv.margin,
				100000 / std::max(1u, pv.growth_factor), pv.opposition / 10));
		}
	}
	lines.push_back(GetString(STR_GRID_OVERVIEW_ENERGY, FixToInt(cs.month_energy), FixToInt(cs.last_energy)));
	static const StringID names[] = { STR_GRID_LEDGER_SALES, STR_GRID_LEDGER_FUEL, STR_GRID_LEDGER_MAINTENANCE, STR_GRID_LEDGER_PENALTIES, STR_GRID_LEDGER_CARBON, STR_GRID_LEDGER_REGULATOR, STR_GRID_LEDGER_CONTRACTS };
	static_assert(std::size(names) == to_underlying(GridLedger::End));
	for (uint i = 0; i < to_underlying(GridLedger::End); i++) {
		lines.push_back(GetString(STR_GRID_OVERVIEW_LEDGER, names[i], -cs.month_money[i], -cs.last_money[i]));
	}
}
