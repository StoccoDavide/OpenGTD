/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid.cpp Power grid structures and line spans management. */

#include "../stdafx.h"
#include "../core/pool_func.hpp"
#include "../map_func.h"
#include "../object_map.h"
#include "../object_base.h"
#include "../economy_func.h"
#include "../viewport_func.h"
#include "../window_func.h"
#include "../command_func.h"
#include "../debug.h"
#include "../strings_func.h"
#include "../tile_map.h"
#include "../company_base.h"
#include "../company_func.h"
#include "../currency_func.h"
#include "../table/strings.h"
#include "grid.h"
#include "grid_base.h"
#include "grid_sim.h"
#include "grid_events.h"
#include "grid_line_types.h"
#include "grid_interconnector.h"
#include "grid_prices.h"
#include "grid_plant_types.h"
#include "grid_demand.h"
#include "grid_carbon.h"
#include "grid_news.h"

#include "../safeguards.h"

/**
 * Format a small amount of money, such as a price per MWh or per tonne, with two decimals in the
 * player's currency: whole pounds would show a 1950 tariff of about 1.50 as "1" (round 2 quick win).
 * @param amount Amount in pounds (fixed point).
 * @return The formatted amount.
 */
std::string GridFormatSmallMoney(Fix amount)
{
	const CurrencySpec &currency = GetCurrency();
	Fix scaled = amount * 100 * currency.rate;
	int64_t cents = FixToInt(scaled + (scaled < 0 ? -FIX_HALF : FIX_HALF));
	std::string result;
	if (cents < 0) result += '-';
	if (currency.symbol_pos.Test(CurrencySymbolPosition::Prefix)) result += currency.prefix;
	result += GetString(STR_GRID_DECIMAL_MONEY, std::abs(cents), 2);
	if (currency.symbol_pos.Test(CurrencySymbolPosition::Suffix)) result += currency.suffix;
	return result;
}

/**
 * Describe how the swing after a disturbance ended: its damping ratio, or that it grew (an unstable
 * run has no meaningful damping figure; "damping 100% UNSTABLE" read as a contradiction).
 * @param damping Estimated damping ratio.
 * @param unstable Whether the run lost stability.
 * @return The text.
 */
std::string GridFormatDamping(Fix damping, bool unstable)
{
	if (unstable) return GetString(STR_GRID_DAMPING_UNSTABLE);
	return GetString(STR_GRID_DAMPING, FixToInt(damping * 100));
}

GridSpanPool _grid_span_pool("GridSpan");
INSTANTIATE_POOL_METHODS(GridSpan)

/**
 * Distance metric used for span lengths: the larger of the axis distances.
 * @param a First tile.
 * @param b Second tile.
 * @return Length in tiles.
 */
uint GetGridSpanDistance(TileIndex a, TileIndex b)
{
	return DistanceMax(a, b);
}

/**
 * Length of a span in tiles.
 * @return Length, at least 1.
 */
uint GridSpan::GetLength() const
{
	return std::max(1u, GetGridSpanDistance(this->tile_a, this->tile_b));
}

/**
 * Build cost of a grid structure.
 * @param type Object type of the structure.
 * @return Cost.
 */
Money GridGetStructureBuildCost(ObjectType type)
{
	switch (type) {
		case OBJECT_PYLON:
		case OBJECT_SUBSTATION:
			return GridCapitalPrice(GridGetStructurePriceItem(type));
		default: {
			/* Power plants (wind, solar, battery and the player-built power stations): the picker shows the same price. */
			GridPlantType plant = GridPlantTypeForObject(type);
			if (plant == GridPlantType::End) NOT_REACHED();
			return GridPlantBuildCost(plant);
		}
	}
}

/**
 * Row of the price table of a grid structure.
 * @param type Object type of the structure.
 * @return The price item, #GridPriceItem::End for power stations (priced by the plant table).
 */
GridPriceItem GridGetStructurePriceItem(ObjectType type)
{
	switch (type) {
		case OBJECT_PYLON:        return GridPriceItem::Pylon;
		case OBJECT_SUBSTATION:   return GridPriceItem::Substation;
		default: {
			/* Power plants: wind, solar and battery are rows of the price table, the power stations are not. */
			GridPlantType plant = GridPlantTypeForObject(type);
			if (plant == GridPlantType::End) NOT_REACHED();
			return GridPlantPriceItem(plant);
		}
	}
}

/**
 * Demolition cost of a grid structure.
 * @param type Object type of the structure.
 * @return Cost.
 */
Money GridGetStructureClearCost(ObjectType type)
{
	return GridGetStructureBuildCost(type) / 10;
}

/**
 * Build cost of a line span.
 * @param length Length in tiles.
 * @param type Line type.
 * @return Cost.
 */
Money GridGetLineBuildCost(uint length, GridLineType type)
{
	return GridGetLineTypeBuildCost(type, length);
}

/**
 * Get the grid structure type on a tile.
 * @param tile Tile to look at.
 * @return The object type, or #INVALID_OBJECT_TYPE when there is no grid structure.
 */
ObjectType GetGridStructureType(TileIndex tile)
{
	if (!IsValidTile(tile) || !IsTileType(tile, TileType::Object)) return INVALID_OBJECT_TYPE;
	ObjectType type = GetObjectType(tile);
	return IsGridObjectType(type) ? type : INVALID_OBJECT_TYPE;
}

/**
 * Whether a tile holds a structure that lines can end at (pylon or substation).
 * @param tile Tile to look at.
 * @return True for pylons and substations.
 */
bool IsGridLineEndpoint(TileIndex tile)
{
	ObjectType type = GetGridStructureType(tile);
	return type == OBJECT_PYLON || type == OBJECT_SUBSTATION;
}

/**
 * Get all spans ending at a tile.
 * @param tile Structure tile.
 * @return The spans, in pool order.
 */
std::vector<GridSpan *> GetGridSpansAt(TileIndex tile)
{
	std::vector<GridSpan *> result;
	for (GridSpan *s : GridSpan::Iterate()) {
		if (s->Touches(tile)) result.push_back(s);
	}
	return result;
}

/**
 * Find the span between two structures.
 * @param a One end.
 * @param b Other end.
 * @return The span or nullptr.
 */
GridSpan *FindGridSpan(TileIndex a, TileIndex b)
{
	for (GridSpan *s : GridSpan::Iterate()) {
		if ((s->tile_a == a && s->tile_b == b) || (s->tile_a == b && s->tile_b == a)) return s;
	}
	return nullptr;
}

/**
 * Check whether a grid structure may be built.
 * @param tile Tile of the structure.
 * @param type Object type.
 * @return Success or an error.
 */
CommandCost GridCheckStructureBuild(TileIndex tile, ObjectType type)
{
	CommandCost ret = GridCheckLicence(_current_company);
	if (ret.Failed()) return ret;
	uint extra = 0;
	ret = GridCheckOpposition(tile, extra);
	if (ret.Failed()) return ret;
	/* Power plants: unlock year, water and height, opposition to the technology. */
	ret = GridCheckPlantBuild(tile, type, extra);
	if (ret.Failed()) return ret;
	/* Opposition makes permits and compensation more expensive. */
	CommandCost cost(ExpensesType::Construction, GridGetStructureBuildCost(type) * extra / 1000);
	/* A substation that reaches a map power station nobody runs yet buys it (decision 73). */
	if (type == OBJECT_SUBSTATION) cost.AddCost(GridSubstationTakeoverPrice(tile));
	return cost;
}

/**
 * Called after a grid structure has been built.
 * @param tile Tile of the structure.
 * @param type Object type.
 * @param owner Owner of the structure.
 */
void GridOnStructureBuilt(TileIndex tile, ObjectType type, Owner owner)
{
	GridPlantType plant = GridPlantTypeForObject(type);
	if (plant != GridPlantType::End && GridPlant::CanAllocateItem()) {
		GridPlant *p = GridPlant::Create(GetGridPlantTypeInfo(plant).kind, owner, tile, IndustryID::Invalid());
		p->type = plant;
		GridPlantSetupNew(p);
	}
	GridMarkTopologyDirty();
}

/**
 * Create the missing plants of power plant objects. Savegames from GridBase until before
 * GridSimulation have wind turbines, solar farms and batteries but no plants.
 */
void GridCreateMissingObjectPlants()
{
	std::set<TileIndex> have_plant;
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (!p->IsIndustryPlant()) have_plant.insert(p->tile);
	}
	for (const Object *o : Object::Iterate()) {
		TileIndex tile = o->location.tile;
		if (GridPlantTypeForObject(o->type) == GridPlantType::End || have_plant.contains(tile)) continue;
		GridOnStructureBuilt(tile, o->type, GetTileOwner(tile));
	}
}

/**
 * Called when a grid structure is removed (demolished, flooded or bankrupt owner).
 * Removes all spans ending at the structure.
 * @param tile Tile of the structure.
 * @param type Object type.
 */
void GridOnStructureRemoved(TileIndex tile, [[maybe_unused]] ObjectType type)
{
	for (GridSpan *s : GetGridSpansAt(tile)) delete s;
	GridInterconnectorsOnStructureRemoved(tile);
	for (GridPlant *p : GridPlant::Iterate()) {
		if (!p->IsIndustryPlant() && p->tile == tile) {
			GridSimForgetPlant(p->index);
			delete p;
		}
	}
	GridMarkTopologyDirty();
	MarkWholeScreenDirty();
}

/**
 * Transfer or remove grid ownership when a company is merged or goes bankrupt.
 * Structures themselves are handled by the object tile owner change.
 * @param old_owner Previous owner.
 * @param new_owner New owner, or #INVALID_OWNER to remove.
 */
void GridChangeOwner(Owner old_owner, Owner new_owner)
{
	for (GridSpan *s : GridSpan::Iterate()) {
		if (s->owner != old_owner) continue;
		if (new_owner == INVALID_OWNER) {
			delete s;
		} else {
			s->owner = new_owner;
		}
	}
	/* The ledger goes with the company; a new company reusing the id starts with a fresh one. */
	auto it = _grid_companies.find(old_owner);
	if (it != _grid_companies.end()) {
		if (new_owner != INVALID_OWNER) {
			GridCompanyState &ns = GridGetCompanyState(new_owner);
			for (uint i = 0; i < to_underlying(GridLedger::End); i++) ns.pending[i] += it->second.pending[i];
		}
		_grid_companies.erase(old_owner);
	}
	GridInterconnectorsChangeOwner(old_owner, new_owner);
	for (GridPlant *p : GridPlant::Iterate()) {
		if (p->owner != old_owner) continue;
		/* Plants built as objects are removed together with their objects; power station industries become unowned. */
		p->owner = new_owner;
	}
	GridMarkTopologyDirty();
}


/**
 * Loading of a span in percent of its rating.
 * @param s Span.
 * @return Loading in percent.
 */
int GridGetSpanLoadingPercent(const GridSpan *s)
{
	return static_cast<int>(FixToInt(FixDiv(FixAbs(s->flow), GridLineTypeRating(s->line_type)) * 100));
}

/**
 * Build the text lines of the grid overview for a company.
 * @param company Company to describe.
 * @param lines Output lines.
 * @param[out] sections When given, the section of each line (same length as \a lines).
 */
void GridBuildOverviewLines(CompanyID company, std::vector<std::string> &lines, std::vector<GridOverviewSection> *sections)
{
	/* Lines added since the last call belong to the given section. */
	auto section = [&](GridOverviewSection s) {
		if (sections != nullptr) sections->resize(lines.size(), s);
	};
	GridBuildKpiLines(company, lines);
	section(GridOverviewSection::Summary);
	uint counts[OBJECT_GRID_LAST - OBJECT_GRID_FIRST + 1] = {};
	for (const Object *o : Object::Iterate()) {
		if (!IsGridObjectType(o->type) || GetTileOwner(o->location.tile) != company) continue;
		counts[o->type - OBJECT_GRID_FIRST]++;
	}
	uint spans = 0, length = 0, tripped = 0;
	for (const GridSpan *s : GridSpan::Iterate()) {
		if (s->owner != company) continue;
		spans++;
		length += s->GetLength();
		if (!s->IsInService()) tripped++;
	}
	lines.push_back(GetString(STR_GRID_OVERVIEW_STRUCTURES, counts[OBJECT_SUBSTATION - OBJECT_GRID_FIRST], counts[OBJECT_PYLON - OBJECT_GRID_FIRST]));
	lines.push_back(GetString(STR_GRID_OVERVIEW_LINES, spans, length, tripped));
	lines.push_back(GetString(STR_GRID_OVERVIEW_PLANTS, counts[OBJECT_WIND_TURBINE - OBJECT_GRID_FIRST], counts[OBJECT_SOLAR_FARM - OBJECT_GRID_FIRST], counts[OBJECT_BATTERY - OBJECT_GRID_FIRST]));
	uint stations = 0;
	Fix station_mw = 0;
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (p->owner != company || p->type < GridPlantType::Coal) continue;
		stations++;
		station_mw += p->GetCapacity();
	}
	if (stations > 0) lines.push_back(GetString(STR_GRID_OVERVIEW_POWER_STATIONS, stations, FixToInt(station_mw)));
	GridBuildRealismOverviewLines(company, lines);
	lines.push_back(GetString(STR_GRID_OVERVIEW_WEATHER, _grid_state.wind / 10, _grid_state.cloud / 10,
		_grid_state.storm_hours > 0 ? GetString(STR_GRID_OVERVIEW_WEATHER_STORM, _grid_state.storm_hours) : std::string{}));
	lines.push_back(GetString(STR_GRID_OVERVIEW_DYNAMICS, _grid_stats.trips, _grid_stats.ufls, _grid_stats.collapses));
	if (_grid_last_event.tile != INVALID_TILE) {
		lines.push_back(GetString(STR_GRID_OVERVIEW_LAST_EVENT, FixToInt(_grid_last_event.nadir * 1000), FixToInt(_grid_last_event.zenith * 1000),
			GridFormatDamping(_grid_last_event.damping, _grid_last_event.unstable)));
	}
	bool has_interconnector = false;
	for (const auto &[tile, ic] : _grid_interconnectors) {
		if (ic.owner == company) has_interconnector = true;
	}
	section(GridOverviewSection::Supply);
	if (has_interconnector) {
		uint hour = _grid_state.last_hour < GRID_HOURS_PER_DAY ? _grid_state.last_hour : 0;
		lines.push_back(GetString(STR_GRID_OVERVIEW_MARKET, GridFormatSmallMoney(GridMarketPrice(hour)), GridFormatSmallMoney(GridThermalMarginalCost())));
	}
	section(GridOverviewSection::Money);
	GridBuildDemandLines(lines);
	section(GridOverviewSection::Supply);
	if (Company::IsValidID(company)) {
		GridBuildEconomyLines(company, lines);
		section(GridOverviewSection::Money);
		GridBuildCarbonLines(company, lines);
		section(GridOverviewSection::Environment);
		GridBuildRegulatorLines(company, lines);
		GridBuildScoreLines(company, lines);
	}
	section(GridOverviewSection::Regulator);
}

static bool _grid_topology_dirty = true; ///< The electrical topology must be rebuilt (not saved; derived data).

/** Mark the electrical topology as changed. */
void GridMarkTopologyDirty()
{
	_grid_topology_dirty = true;
	GridSimMarkTopologyDirty();
}

/** Reset all grid state for a new game. Pools are cleaned by the pool system. */
void InitializeGrid()
{
	_grid_topology_dirty = true;
	GridSimInitialize();
	GridNewsInitialize();
	GridEventsInitialize();
}

/**
 * Mix a value into a running FNV-1a hash.
 * @param h Hash state.
 * @param v Value.
 */
static void HashMix(uint64_t &h, uint64_t v)
{
	for (int i = 0; i < 8; i++) {
		h ^= (v >> (i * 8)) & 0xFF;
		h *= 0x100000001B3ULL;
	}
}

/**
 * Hash of all persistent grid state, used by tests for determinism and save/load checks.
 * @return The hash.
 */
uint64_t GridStateHash()
{
	uint64_t h = 0xCBF29CE484222325ULL;
	for (const GridSpan *s : GridSpan::Iterate()) {
		HashMix(h, s->index.base());
		HashMix(h, s->tile_a.base());
		HashMix(h, s->tile_b.base());
		HashMix(h, s->owner.base());
		HashMix(h, s->flags.base());
		HashMix(h, s->reclose_hours);
		HashMix(h, static_cast<uint64_t>(s->phase_shift));
		HashMix(h, static_cast<uint64_t>(s->temperature));
		HashMix(h, static_cast<uint64_t>(s->flow));
		HashMix(h, to_underlying(s->line_type));
	}
	for (const GridPlant *p : GridPlant::Iterate()) {
		HashMix(h, p->index.base());
		HashMix(h, to_underlying(p->kind));
		HashMix(h, to_underlying(p->type));
		HashMix(h, p->owner.base());
		HashMix(h, p->tile.base());
		HashMix(h, p->industry.base());
		HashMix(h, static_cast<uint64_t>(p->fuel));
		HashMix(h, static_cast<uint64_t>(p->soc));
		HashMix(h, static_cast<uint64_t>(p->output));
		HashMix(h, static_cast<uint64_t>(p->gov_gain));
		HashMix(h, p->gov_delay);
		HashMix(h, p->outage_hours);
		HashMix(h, p->outage_planned);
		HashMix(h, static_cast<uint64_t>(p->maint_year));
	}
	for (const auto &[tid, ts] : _grid_towns) {
		HashMix(h, tid.base());
		HashMix(h, ts.supplier.base());
		HashMix(h, static_cast<uint64_t>(ts.demand));
		HashMix(h, static_cast<uint64_t>(ts.served));
		HashMix(h, static_cast<uint64_t>(ts.month_demand));
		HashMix(h, static_cast<uint64_t>(ts.month_served));
		HashMix(h, ts.month_blackout_hours);
		HashMix(h, ts.last_reliability);
		HashMix(h, ts.opposition);
		HashMix(h, ts.opp_price);
		HashMix(h, ts.poor_months);
		HashMix(h, ts.goodwill);
		HashMix(h, ts.fund);
		HashMix(h, ts.fund_cooldown);
	}
	HashMix(h, _grid_state.last_hour);
	HashMix(h, _grid_state.wind);
	HashMix(h, _grid_state.cloud);
	HashMix(h, _grid_state.storm_hours);
	HashMix(h, _grid_state.storm_tile.base());
	HashMix(h, _grid_state.random_state[0]);
	HashMix(h, _grid_state.random_state[1]);
	HashMix(h, to_underlying(_grid_state.scenario));
	HashMix(h, _grid_state.tutorial_step);
	HashMix(h, _grid_state.tutorial_goal);
	HashMix(h, _grid_state.carbon_step);
	HashMix(h, _grid_state.carbon_news);
	HashMix(h, _grid_state.regulator_step);
	for (uint8_t v : _grid_state.league_tables) HashMix(h, v);
	for (const auto &[iid, is] : _grid_industries) {
		HashMix(h, iid.base());
		HashMix(h, static_cast<uint64_t>(is.month_demand));
		HashMix(h, static_cast<uint64_t>(is.month_served));
		HashMix(h, is.supplier.base());
		HashMix(h, static_cast<uint64_t>(is.last_powered));
		HashMix(h, is.power_factor);
	}
	for (const auto &[cid, cs] : _grid_companies) {
		HashMix(h, cid.base());
		HashMix(h, cs.tariff);
		HashMix(h, cs.tariff_sum);
		HashMix(h, cs.tariff_days);
		HashMix(h, cs.avg_tariff);
		HashMix(h, cs.licence_strikes);
		HashMix(h, to_underlying(cs.licence));
		for (Fix v : cs.pending) HashMix(h, static_cast<uint64_t>(v));
		for (Money v : cs.month_money) HashMix(h, static_cast<uint64_t>(v));
		HashMix(h, static_cast<uint64_t>(cs.month_energy));
		HashMix(h, cs.num_old_stats);
		HashMix(h, static_cast<uint64_t>(cs.regulator_verdict));
		HashMix(h, cs.carbon_goal);
		HashMix(h, cs.tariff_months);
		HashMix(h, cs.tariff_months_sum);
		HashMix(h, cs.cap_cut);
		for (Money v : cs.last_money) HashMix(h, static_cast<uint64_t>(v));
		for (uint i = 0; i <= cs.num_old_stats; i++) {
			const GridMonthStats &st = i == 0 ? cs.cur_stats : cs.old_stats[i - 1];
			HashMix(h, static_cast<uint64_t>(st.demand));
			HashMix(h, static_cast<uint64_t>(st.served));
			for (Fix v : st.generation) HashMix(h, static_cast<uint64_t>(v));
			HashMix(h, static_cast<uint64_t>(st.nadir));
			HashMix(h, static_cast<uint64_t>(st.income));
			HashMix(h, static_cast<uint64_t>(st.costs));
			HashMix(h, st.population);
			HashMix(h, st.houses);
			HashMix(h, static_cast<uint64_t>(st.co2));
			HashMix(h, st.saidi);
			HashMix(h, st.ufls);
			HashMix(h, static_cast<uint64_t>(st.losses));
			HashMix(h, st.unit_trips);
			HashMix(h, st.collapses);
			HashMix(h, static_cast<uint64_t>(st.unserved));
			HashMix(h, static_cast<uint64_t>(st.excused));
			HashMix(h, st.excused_events);
			HashMix(h, static_cast<uint64_t>(st.reserve));
			HashMix(h, static_cast<uint64_t>(st.capacity_payment));
			HashMix(h, st.tariff);
		}
	}
	for (const Object *o : Object::Iterate()) {
		if (!IsGridObjectType(o->type)) continue;
		HashMix(h, o->location.tile.base());
		HashMix(h, o->type);
	}
	for (const auto &[tile, ic] : _grid_interconnectors) {
		HashMix(h, tile.base());
		HashMix(h, ic.owner.base());
		HashMix(h, ic.level);
	}
	return GridEventsHash(h);
}
