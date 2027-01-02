/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_plants.cpp Operation of power plants: merit order dispatch, ramps, hydro water, storage, fuel.
 *
 * Runs inside the game loop with fixed point integers only (deterministic on all clients).
 */

#include "../stdafx.h"
#include "../company_base.h"
#include "../strings_func.h"
#include "grid_sim.h"
#include "grid_plant_types.h"
#include "grid_carbon.h"
#include "../timer/timer_game_economy.h"

#include "../table/strings.h"

#include "../safeguards.h"

static constexpr uint GRID_PEAK_FIRST_HOUR = 17; ///< First hour of the evening peak (storage and hydro before thermal).
static constexpr uint GRID_PEAK_LAST_HOUR = 21; ///< Last hour of the evening peak.
static constexpr uint GRID_NIGHT_LAST_HOUR = 5; ///< Storage charges from spare thermal capacity up to this hour.

/** Output of every plant in the previous hour (derived each hour from the saved outputs, not saved). */
static std::map<GridPlantID, Fix> _grid_prev_output;

/** Reliability of a technology (DECISIONS 72). */
struct GridOutageData {
	uint16_t forced_permille; ///< Forced outage rate: share of the running time a unit is out after a failure, permille (0 = never fails).
	uint16_t repair_hours; ///< Mean repair time of a forced outage in hours.
	uint8_t maintenance_days; ///< Days of planned maintenance per year.
};

/**
 * Forced outage rates, repair times and planned maintenance per technology, in the order of #GridPlantType.
 * Typical values of the NERC GADS and UK availability statistics: coal and oil steam units about 4-6 %
 * forced outage rate with repairs of days and three to four weeks of yearly overhaul (shortened here to
 * two); gas turbines 2-4 % with short repairs; nuclear about 4 % with repairs of a week and a refuelling
 * outage of a month; hydro about 2 %. Wind, solar and batteries are many small units whose failures
 * average out, so they have none here.
 */
static const GridOutageData _grid_outage_data[] = {
	/* forced repair maintenance */
	{ 40,  72, 14 }, // IndustryThermal (per 40 MW unit)
	{  0,   0,  0 }, // Wind
	{  0,   0,  0 }, // Solar
	{  0,   0,  0 }, // Battery
	{ 40,  72, 14 }, // Coal
	{ 40,  48, 10 }, // Oil
	{ 30,  24,  5 }, // GasOCGT
	{ 30,  72, 10 }, // GasCCGT
	{ 20,  48,  7 }, // Hydro
	{ 40, 168, 28 }, // Nuclear
	{  0,   0,  0 }, // PumpedHydro
};
static_assert(std::size(_grid_outage_data) == to_underlying(GridPlantType::End));

static constexpr uint GRID_INDUSTRY_UNIT_MW = 40; ///< Size of one unit of a map power station (see GridPlant::GetCapacity).

/**
 * Whether a plant can have outages (forced or planned).
 * @param p Plant.
 * @return True for synchronous generators with an outage rate.
 */
bool GridPlantHasOutages(const GridPlant *p)
{
	return p->kind == GridPlantKind::Thermal && _grid_outage_data[to_underlying(p->type)].forced_permille > 0;
}

/**
 * Size of the unit that an outage takes out of service: a map power station has several units of
 * #GRID_INDUSTRY_UNIT_MW, a player-built plant is one unit.
 * @param p Plant.
 * @return MW.
 */
Fix GridPlantUnitSize(const GridPlant *p)
{
	Fix cap = p->GetCapacity();
	return p->IsIndustryPlant() ? std::min<Fix>(cap, FixFromInt(GRID_INDUSTRY_UNIT_MW)) : cap;
}

/**
 * Capacity that can run this hour: the capacity minus the unit in an outage, if any.
 * @param p Plant.
 * @return MW.
 */
Fix GridPlantAvailableCapacity(const GridPlant *p)
{
	Fix cap = p->GetCapacity();
	if (p->outage_hours == 0) return cap;
	return std::max<Fix>(0, cap - GridPlantUnitSize(p));
}

/**
 * Whether the planned maintenance of a plant is overdue: it had none in the last or the current year.
 * An overdue plant fails twice as often.
 * @param p Plant.
 * @param year Current economy year.
 * @return True when overdue.
 */
bool GridPlantMaintenanceOverdue(const GridPlant *p, int32_t year)
{
	return GridPlantHasOutages(p) && p->maint_year != 0 && p->maint_year < year - 1;
}

/**
 * Days of planned maintenance of a plant per year.
 * @param p Plant.
 * @return Days (0 = none).
 */
uint GridPlantMaintenanceDays(const GridPlant *p)
{
	return GridPlantHasOutages(p) ? _grid_outage_data[to_underlying(p->type)].maintenance_days : 0;
}

/**
 * Start of a grid hour: count down the outages, and let running units fail at random (forced outages).
 * Uses the grid's random generator (saved), only for units that ran in the previous hour.
 * @param year Current economy year.
 * @return The units that failed this hour, with the output they had.
 */
std::vector<GridUnitTrip> GridPlantsForcedOutages(int32_t year)
{
	std::vector<GridUnitTrip> trips;
	for (GridPlant *p : GridPlant::Iterate()) {
		if (!GridPlantHasOutages(p)) continue;
		if (p->maint_year == 0) p->maint_year = year;
		if (p->outage_hours > 0) {
			p->outage_hours--;
			if (p->outage_hours == 0) p->outage_planned = false;
			/* A map power station keeps running with its other units; only one unit is out at a time. */
			continue;
		}
		if (p->output <= 0 || !Company::IsValidID(p->owner) || !_grid_test_outages) continue;
		const GridOutageData &d = _grid_outage_data[to_underlying(p->type)];
		/* Mean running hours between failures for a forced outage rate f and a repair time r: r (1 - f) / f. */
		uint32_t mtbf = std::max<uint32_t>(1, d.repair_hours * (1000 - d.forced_permille) / d.forced_permille);
		if (GridPlantMaintenanceOverdue(p, year)) mtbf = std::max<uint32_t>(1, mtbf / 2);
		uint units = 1;
		if (p->IsIndustryPlant()) units = static_cast<uint>(std::max<int64_t>(1, FixToInt(p->GetCapacity()) / GRID_INDUSTRY_UNIT_MW));
		/* A running tutorial has no random failures (its reserve step fails the unit on purpose); the draw still happens, so the random sequence stays the same. */
		if (!GridChance(units, mtbf) || GridTutorialRunning()) continue;
		p->outage_hours = static_cast<uint16_t>(d.repair_hours / 2 + GridRandom(d.repair_hours + 1));
		p->outage_planned = false;
		Fix unit = GridPlantUnitSize(p);
		Fix cap = p->GetCapacity();
		/* The failed unit carried its share of the plant's output. */
		trips.push_back({ p->index, cap > 0 ? FixMul(p->output, FixDiv(unit, cap)) : p->output });
	}
	return trips;
}

/**
 * Take a plant out for its yearly planned maintenance.
 * @param p Plant, not in an outage.
 * @param year Current economy year.
 */
void GridPlantStartMaintenance(GridPlant *p, int32_t year)
{
	p->outage_hours = static_cast<uint16_t>(GridPlantMaintenanceDays(p) * GRID_HOURS_PER_DAY);
	p->outage_planned = true;
	p->maint_year = year;
}

/**
 * Initialise the operating state of a newly built plant: storage half full, hydro reservoir full,
 * default governor of synchronous machines (30 MW/Hz per 80 MW, as the map power stations).
 * @param p The plant; kind and type must be set.
 */
void GridPlantSetupNew(GridPlant *p)
{
	const GridPlantTypeInfo &info = GetGridPlantTypeInfo(p->type);
	if (info.kind == GridPlantKind::Battery) p->soc = GridPlantEnergyCapacity(p->type) / 2;
	if (p->type == GridPlantType::Hydro) p->soc = GridPlantEnergyCapacity(p->type);
	if (info.kind == GridPlantKind::Thermal) {
		p->gov_gain = GridPlantDefaultGovernorGain(p->type);
		p->gov_delay = GRID_DEFAULT_GOV_DELAY;
	}
}

/**
 * Direct CO2 emissions of a plant (for the CO2 accounting).
 * @param p Plant.
 * @return Tonnes of CO2 per MWh of electricity, fixed point.
 */
Fix GridPlantCO2PerMWh(const GridPlant *p)
{
	return GridPlantTypeCO2PerMWh(p->type);
}

/**
 * Direct CO2 emissions of a technology.
 * @param type Technology.
 * @return Tonnes of CO2 per MWh of electricity, fixed point.
 */
Fix GridPlantTypeCO2PerMWh(GridPlantType type)
{
	return FixFromRatio(GetGridPlantTypeInfo(type).co2, 1000);
}

/**
 * Whether a plant pollutes the air of nearby towns when running (public opposition).
 * @param p Plant.
 * @return True for fuel burning plants.
 */
bool GridPlantPollutes(const GridPlant *p)
{
	return p->kind == GridPlantKind::Thermal && GetGridPlantTypeInfo(p->type).co2 > 0;
}

/**
 * Buy the fuel of one hour of a player-built plant on the fuel market (same price as its merit
 * order cost), and pay the variable (non fuel) O&M of its generation.
 * @param p Plant.
 * @param mw Output during the hour.
 */
void GridPlantBurnFuel(GridPlant *p, Fix mw)
{
	const GridPlantTypeInfo &info = GetGridPlantTypeInfo(p->type);
	if (mw <= 0 || info.fuel == GridFuel::None || !Company::IsValidID(p->owner)) return;
	GridCompanyState &cs = GridGetCompanyState(p->owner);
	cs.pending[to_underlying(GridLedger::Fuel)] += FixMul(mw, GridPlantFuelCost(p));
	cs.pending[to_underlying(GridLedger::Maintenance)] += FixMul(mw, GridRunningPrice(GridPriceItem::ThermalVariableOM));
}

/**
 * Start of a grid hour: remember the outputs of the last hour (ramps) and refill the hydro
 * reservoirs at the start of the day.
 * @param hour Hour of the day.
 */
void GridPlantsBeginHour(uint hour)
{
	_grid_prev_output.clear();
	for (GridPlant *p : GridPlant::Iterate()) {
		_grid_prev_output[p->index] = p->output;
		if (hour == 0 && p->type == GridPlantType::Hydro) p->soc = GridPlantEnergyCapacity(p->type);
	}
}

/**
 * End of a grid hour: update storage and hydro water. Fuel is booked by the caller.
 * @param p Plant.
 */
void GridPlantAfterHour(GridPlant *p)
{
	if (p->kind == GridPlantKind::Battery) {
		/* Charging loses energy (round trip efficiency). */
		Fix eff = GetGridPlantTypeInfo(p->type).efficiency;
		p->soc = Clamp<Fix>(p->soc - (p->output > 0 ? p->output : p->output * eff / 1000), 0, p->GetEnergyCapacity());
	} else if (p->type == GridPlantType::Hydro) {
		p->soc = std::max<Fix>(0, p->soc - std::max<Fix>(0, p->output));
	}
}

/** Dispatch state of one plant within an hour. */
struct GridDispatchUnit {
	GridPlant *p; ///< The plant.
	Fix upper = 0; ///< Maximum output this hour (MW).
	Fix must = 0; ///< Minimum output this hour (MW).
	Fix cost = 0; ///< Marginal cost (pounds per MWh).
	Fix out = 0; ///< Assigned output.
};

/**
 * Give a block of power to a group of units in proportion to their headroom (upper - must).
 * The rounding follows the original proportional dispatch, so a group of plants without a minimum
 * output is dispatched exactly as before the merit order existed.
 * @param group Units of the group (their out must be their must-run part).
 * @param use Power to give above the must-run parts.
 */
static void GridShareInGroup(std::vector<GridDispatchUnit *> &group, Fix use)
{
	Fix upper = 0, must = 0;
	for (const GridDispatchUnit *u : group) {
		upper += u->upper;
		must += u->must;
	}
	Fix head = upper - must;
	if (head <= 0) return;
	for (GridDispatchUnit *u : group) {
		if (must == 0) {
			u->out = FixMul(u->upper, FixDiv(use, upper));
		} else {
			u->out = u->must + FixMul(u->upper - u->must, FixDiv(use, head));
		}
	}
}

/**
 * Dispatch the plants of one island for one hour and set their outputs.
 *
 * Order: must-run output (baseload minimum, hydro minimum flow), then wind and solar, then (in the
 * evening peak) hydro and storage, then fuel burning plants by marginal cost (cheapest first;
 * plants of equal cost share in proportion to availability), then (outside the peak) hydro and
 * storage. Surplus of must-run and renewable output, and at night spare capacity of the cheapest
 * fuel burning plants, charges storage; whatever cannot be used is curtailed. Plants ramp up and
 * down by at most their ramp rate per hour.
 *
 * The interconnectors of the island are a source at the market price in the merit order: they
 * import before every fuel burning plant that is dearer than the market, and import whatever is
 * still missing at the end rather than shed load. Without import, they export the renewable and
 * must-run surplus that no storage takes, then spare capacity of the plants cheaper than the market.
 * @param plants Plants of the island, in pool order.
 * @param load Demand of the island (MW).
 * @param hour Hour of the day.
 * @param link Interconnector capacity of the island (MW).
 * @param price Market price of the hour (money per MWh, fixed point), used when \p link is positive.
 * @param[out] trade Net interconnector flow (MW, positive = import), when not nullptr.
 * @return The served load (MW).
 */
Fix GridDispatchPlants(const std::vector<GridPlant *> &plants, Fix load, uint hour, Fix link, Fix price, Fix *trade)
{
	bool peak = hour >= GRID_PEAK_FIRST_HOUR && hour <= GRID_PEAK_LAST_HOUR;
	bool night = hour <= GRID_NIGHT_LAST_HOUR;

	std::vector<GridDispatchUnit> units;
	units.reserve(plants.size());
	Fix renewable = 0, storage = 0, charge_room = 0, must = 0;
	for (GridPlant *p : plants) {
		const GridPlantTypeInfo &info = GetGridPlantTypeInfo(p->type);
		GridDispatchUnit u{p};
		/* A unit in an outage is not available. */
		Fix cap = GridPlantAvailableCapacity(p);
		auto it = _grid_prev_output.find(p->index);
		Fix prev = it == _grid_prev_output.end() ? 0 : std::max<Fix>(0, it->second);
		switch (p->kind) {
			case GridPlantKind::Wind: u.upper = FixMul(cap, GridWindFactor()); renewable += u.upper; break;
			case GridPlantKind::Solar: u.upper = FixMul(FixMul(cap, GridSolarCurve(hour)), GridSunFactor()); renewable += u.upper; break;
			case GridPlantKind::Battery:
				u.upper = std::min(cap, p->soc);
				storage += u.upper;
				charge_room += std::min(cap, p->GetEnergyCapacity() - p->soc);
				break;
			default:
				if (p->type == GridPlantType::Hydro) {
					u.upper = std::min(cap, p->soc);
					u.must = std::min(u.upper, cap * info.min_stable / 100);
				} else {
					u.upper = info.ramp == 0 ? cap : std::min(cap, prev + cap * info.ramp / 100);
					/* A running plant ramps down at most its ramp rate per hour; baseload never goes below its minimum. */
					Fix down = info.ramp == 0 ? 0 : prev - cap * info.ramp / 100;
					Fix floor = info.baseload ? cap * info.min_stable / 100 : 0;
					u.must = std::min(u.upper, std::max(floor, down));
					u.cost = GridPlantMarginalCost(p);
				}
				must += u.must;
				break;
		}
		u.out = u.must;
		units.push_back(u);
	}

	/* Must-run output, then renewables. */
	Fix rest = load;
	Fix must_used = std::min(must, rest);
	rest -= must_used;
	Fix must_surplus = must - must_used;
	Fix use_renewable = std::min(renewable, rest);
	rest -= use_renewable;
	Fix surplus = renewable - use_renewable;

	/* Hydro above its minimum flow, and storage: before thermal in the evening peak, after it otherwise. */
	std::vector<GridDispatchUnit *> hydro;
	for (GridDispatchUnit &u : units) {
		if (u.p->type == GridPlantType::Hydro) hydro.push_back(&u);
	}
	Fix use_storage = 0;
	auto use_flexible = [&]() {
		Fix head = 0;
		for (const GridDispatchUnit *u : hydro) head += u->upper - u->out;
		Fix use_hydro = std::min(head, rest);
		if (use_hydro > 0) {
			for (GridDispatchUnit *u : hydro) {
				u->out += FixMul(u->upper - u->out, FixDiv(use_hydro, head));
			}
			rest -= use_hydro;
		}
		Fix extra = std::min(storage - use_storage, rest);
		use_storage += extra;
		rest -= extra;
	};
	/* Fuel burning plants by marginal cost; equal costs form a group sharing proportionally. */
	std::vector<Fix> costs;
	for (const GridDispatchUnit &u : units) {
		if (u.p->kind == GridPlantKind::Thermal && u.p->type != GridPlantType::Hydro) costs.push_back(u.cost);
	}
	std::sort(costs.begin(), costs.end());
	costs.erase(std::unique(costs.begin(), costs.end()), costs.end());
	std::vector<std::vector<GridDispatchUnit *>> groups;
	for (Fix c : costs) {
		std::vector<GridDispatchUnit *> &g = groups.emplace_back();
		for (GridDispatchUnit &u : units) {
			if (u.p->kind == GridPlantKind::Thermal && u.p->type != GridPlantType::Hydro && u.cost == c) g.push_back(&u);
		}
	}
	std::vector<Fix> group_use(groups.size(), 0);
	auto use_group = [&](size_t i) {
		Fix head = 0;
		for (const GridDispatchUnit *u : groups[i]) head += u->upper - u->must;
		group_use[i] = std::min(head, rest);
		rest -= group_use[i];
	};

	/* Merit order of the fuel burning groups and the import (-1): the import goes before the first group dearer than the market. */
	std::vector<int> order;
	bool import_placed = link <= 0;
	for (size_t i = 0; i < groups.size(); i++) {
		if (!import_placed && costs[i] > price) {
			order.push_back(-1);
			import_placed = true;
		}
		order.push_back(static_cast<int>(i));
	}
	if (!import_placed) order.push_back(-1);
	Fix use_import = 0;
	auto use_block = [&](int k) {
		if (k >= 0) {
			use_group(k);
		} else {
			use_import = std::min(link, rest);
			rest -= use_import;
		}
	};

	/* In the peak, the cheapest plants stay on before storage when they cannot restart quickly
	 * (ramp limited player-built plants); storage then shaves the peak above them. Map power
	 * stations have no ramp limit, so their islands dispatch as before. */
	size_t first = 0;
	if (peak) {
		bool slow = false;
		if (!groups.empty()) {
			for (const GridDispatchUnit *u : groups[0]) {
				if (GetGridPlantTypeInfo(u->p->type).ramp != 0) slow = true;
			}
		}
		if (slow) {
			/* Up to and including the cheapest group (and a cheaper import before it). */
			while (first < order.size()) {
				int k = order[first++];
				use_block(k);
				if (k == 0) break;
			}
		}
		use_flexible();
	}
	for (size_t i = first; i < order.size(); i++) use_block(order[i]);

	if (!peak) use_flexible();
	/* Import rather than shed load. */
	if (rest > 0 && link > use_import) {
		Fix extra = std::min(link - use_import, rest);
		use_import += extra;
		rest -= extra;
	}
	Fix supplied = load - rest;

	/* Charging: surplus must-run and renewable output first, at night spare thermal capacity. */
	Fix use_charge = std::min(charge_room, must_surplus + surplus);
	Fix charge_from_must = std::min(must_surplus, use_charge);
	Fix charge_from_renewable = use_charge - charge_from_must;
	if (night && !groups.empty()) {
		/* Only the cheapest plants charge storage: pumping with expensive fuel makes no sense. */
		for (size_t i = 0; i < 1 && use_charge < charge_room; i++) {
			Fix head = 0;
			for (const GridDispatchUnit *u : groups[i]) head += u->upper - u->must;
			Fix extra = std::min(charge_room - use_charge, head - group_use[i]);
			group_use[i] += extra;
			use_charge += extra;
		}
	}

	/* Export when not importing: surplus that no storage takes, then spare capacity cheaper than the market. */
	Fix export_renewable = 0, export_must = 0, use_export = 0;
	if (link > 0 && use_import == 0) {
		Fix room = link;
		export_renewable = std::min(room, surplus - charge_from_renewable);
		room -= export_renewable;
		export_must = std::min(room, must_surplus - charge_from_must);
		room -= export_must;
		for (size_t i = 0; i < groups.size() && room > 0 && costs[i] < price; i++) {
			Fix head = 0;
			for (const GridDispatchUnit *u : groups[i]) head += u->upper - u->must;
			Fix extra = std::min(room, head - group_use[i]);
			group_use[i] += extra;
			room -= extra;
		}
		use_export = link - room;
	}
	if (trade != nullptr) *trade = use_import - use_export;

	for (size_t i = 0; i < groups.size(); i++) GridShareInGroup(groups[i], group_use[i]);

	/* Must-run output that can neither serve load, charge storage nor be exported is reduced. */
	if (must_surplus > charge_from_must + export_must && must > 0) {
		Fix keep = must - (must_surplus - charge_from_must - export_must);
		for (GridDispatchUnit &u : units) {
			if (u.must > 0) u.out -= u.must - FixMul(u.must, FixDiv(keep, must));
		}
	}

	for (GridDispatchUnit &u : units) {
		switch (u.p->kind) {
			case GridPlantKind::Wind:
			case GridPlantKind::Solar:
				u.out = renewable > 0 ? FixMul(u.upper, FixDiv(use_renewable + charge_from_renewable + export_renewable, renewable)) : 0;
				break;
			case GridPlantKind::Battery: {
				Fix room = std::min(u.p->GetCapacity(), u.p->GetEnergyCapacity() - u.p->soc);
				u.out = storage > 0 ? FixMul(u.upper, FixDiv(use_storage, storage)) : 0;
				if (charge_room > 0) u.out -= FixMul(room, FixDiv(use_charge, charge_room));
				break;
			}
			default: break;
		}
		u.p->output = u.out;
	}
	return supplied;
}

/**
 * Lines about the outages of a plant (structure windows).
 * @param p Plant.
 * @param lines Output lines.
 */
void GridPlantBuildOutageLines(const GridPlant *p, std::vector<std::string> &lines)
{
	if (!GridPlantHasOutages(p)) return;
	if (p->outage_hours > 0) {
		uint days = (p->outage_hours + GRID_HOURS_PER_DAY - 1) / GRID_HOURS_PER_DAY;
		lines.push_back(GetString(p->outage_planned ? STR_GRID_PLANT_OUTAGE_PLANNED : STR_GRID_PLANT_OUTAGE_FORCED, FixToInt(GridPlantUnitSize(p)), days));
	}
	const GridOutageData &d = _grid_outage_data[to_underlying(p->type)];
	lines.push_back(GetString(STR_GRID_PLANT_RELIABILITY, d.forced_permille / 10, d.forced_permille % 10, d.maintenance_days));
	if (GridPlantMaintenanceOverdue(p, TimerGameEconomy::year.base())) lines.push_back(GetString(STR_GRID_PLANT_MAINTENANCE_OVERDUE));
}

/**
 * One line describing a player-built plant at a substation.
 * @param p Plant.
 * @return The line.
 */
std::string GridPlantSummaryLine(const GridPlant *p)
{
	const GridPlantTypeInfo &info = GetGridPlantTypeInfo(p->type);
	if (info.kind == GridPlantKind::Battery || p->type == GridPlantType::Hydro) {
		return GetString(STR_GRID_PLANT_SUMMARY_STORAGE, info.name, FixToInt(p->output), FixToInt(p->GetCapacity()), FixToInt(p->soc), FixToInt(p->GetEnergyCapacity()));
	}
	return GetString(STR_GRID_PLANT_SUMMARY, info.name, FixToInt(p->output), FixToInt(p->GetCapacity()));
}

/**
 * Detail lines of a player-built plant for its structure window.
 * @param p Plant.
 * @param lines Output lines.
 */
void GridPlantBuildDetailLines(const GridPlant *p, std::vector<std::string> &lines)
{
	const GridPlantTypeInfo &info = GetGridPlantTypeInfo(p->type);
	lines.push_back(GridPlantSummaryLine(p));
	if (info.fuel != GridFuel::None) {
		Fix cost = GridPlantFuelCost(p);
		lines.push_back(GetString(STR_GRID_PLANT_DETAIL_FUEL, GridFuelName(info.fuel), GridPlantEfficiency(p) / 10, GridFormatSmallMoney(cost)));
	}
	lines.push_back(GetString(STR_GRID_PLANT_DETAIL_OPERATION, info.min_stable, info.ramp == 0 ? 100 : info.ramp, info.co2));
	if (info.kind == GridPlantKind::Thermal) {
		lines.push_back(GetString(STR_GRID_PLANT_DETAIL_GOVERNOR, FixToInt(p->gov_gain), p->gov_delay / 10, p->gov_delay % 10));
	}
	GridPlantBuildOutageLines(p, lines);
	lines.push_back(GetString(STR_GRID_PLANT_DETAIL_MAINTENANCE, static_cast<Money>(FixToInt(GridPlantMonthlyMaintenance(info.object) * 12))));
}
