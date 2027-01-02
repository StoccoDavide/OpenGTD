/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_sim.cpp Hourly power grid simulation: topology, demand, dispatch, DC flow, heating, trips and cascades.
 *
 * Everything here runs inside the game loop and only uses fixed point integers,
 * so all clients compute identical results.
 */

#include "../stdafx.h"
#include "../core/pool_func.hpp"
#include "../map_func.h"
#include "../tile_map.h"
#include "../object_map.h"
#include "../object_base.h"
#include "../industry.h"
#include "../town.h"
#include "../company_base.h"
#include "../news_func.h"
#include "../company_func.h"
#include "../strings_func.h"
#include "../window_func.h"
#include "../timer/timer.h"
#include "../timer/timer_game_tick.h"
#include "../timer/timer_game_economy.h"
#include "../timer/timer_game_calendar.h"
#include "../debug.h"
#include "../settings_type.h"
#include "grid.h"
#include "grid_base.h"
#include "grid_flow.h"
#include "grid_dynamics.h"
#include "grid_sim.h"
#include "grid_events.h"
#include "grid_gui.h"
#include "grid_line_types.h"
#include "grid_interconnector.h"
#include "grid_plant_types.h"
#include "grid_demand.h"
#include "grid_carbon.h"
#include "grid_news.h"

#include "../table/strings.h"

#include "../safeguards.h"

GridPlantPool _grid_plant_pool("GridPlant");
INSTANTIATE_POOL_METHODS(GridPlant)

std::map<TownID, GridTownState> _grid_towns; ///< Per town grid statistics.
std::map<IndustryID, GridIndustryState> _grid_industries; ///< Per industry grid statistics.
GridGlobalState _grid_state; ///< Saved global grid state.

static constexpr IndustryType GRID_POWER_STATION_TYPE = 1; ///< The original power station industry type.

/** Solar output per hour of the day, permille of the capacity on a clear day. */
static const uint16_t _grid_solar_curve[GRID_HOURS_PER_DAY] = {
	0, 0, 0, 0, 0, 0, 50, 200, 400, 600, 780, 900,
	950, 900, 780, 600, 400, 200, 50, 0, 0, 0, 0, 0,
};

/**
 * Demand curve factor of an hour at the current date (demand by era, see grid_demand.cpp).
 * @param hour Hour of the day.
 * @return Factor in fixed point (1.0 = peak demand per inhabitant in 1950).
 */
Fix GridDemandCurve(uint hour)
{
	return GridEventsAdjustDemand(GridDemandCurveNow(hour));
}

/**
 * Solar availability of an hour on a clear day.
 * @param hour Hour of the day.
 * @return Factor in fixed point.
 */
Fix GridSolarCurve(uint hour)
{
	return FixFromRatio(_grid_solar_curve[hour % GRID_HOURS_PER_DAY], 1000);
}

/**
 * Power capacity of a plant.
 * @return Capacity in MW.
 */
Fix GridPlant::GetCapacity() const
{
	if (this->IsIndustryPlant()) {
		const Industry *ind = Industry::GetIfValid(this->industry);
		if (ind == nullptr) return 0;
		/* Bigger power stations (by production level) have more units. */
		return FixFromInt(40) * std::max<int>(1, ind->prod_level / 16);
	}
	return FixFromInt(GetGridPlantTypeInfo(this->type).capacity);
}

/**
 * Energy capacity of a storage plant.
 * @return Capacity in MWh (0 for generators).
 */
Fix GridPlant::GetEnergyCapacity() const
{
	return this->IsIndustryPlant() ? 0 : GridPlantEnergyCapacity(this->type);
}

/**
 * Whether an industry is a thermal power station.
 * @param ind Industry.
 * @return True for power stations.
 */
bool GridIsPowerStation(const Industry *ind)
{
	return ind != nullptr && ind->type == GRID_POWER_STATION_TYPE;
}

/* ---------- Topology ---------- */

/** One electrical branch: a chain of spans between two buses. */
struct GridTopoBranch {
	uint32_t bus_a = 0; ///< First bus.
	uint32_t bus_b = 0; ///< Second bus.
	uint32_t length = 0; ///< Total length in tiles.
	uint64_t reactance = 0; ///< Sum of length times the reactance per tile (permille of a standard line) of the spans.
	Fix rating = 0; ///< Lowest thermal limit of the spans in MW.
	std::vector<std::pair<GridSpanID, bool>> spans; ///< Spans and whether they point from bus_a to bus_b.
	int32_t phase_shift = 0; ///< Phase shift of the branch in milliradians.
	uint64_t loss_coeff = 0; ///< Sum of the loss coefficients of the spans (#GridLineLossCoefficient): losses in MW are this times the flow squared, over #GRID_LOSS_COEFF_SCALE.
};

/** Electrical topology derived from the structures and spans. Not saved; rebuilt when dirty. */
struct GridTopology {
	std::vector<TileIndex> bus_tiles; ///< Tile of each bus.
	std::vector<Owner> bus_owner; ///< Owner of each bus.
	std::map<TileIndex, uint32_t> bus_of_tile; ///< Bus index of a structure tile.
	std::vector<GridTopoBranch> branches; ///< All branches.
	std::vector<std::vector<GridPlantID>> bus_plants; ///< Plants per bus.
	std::vector<std::vector<TownID>> bus_towns; ///< Towns per bus.
	std::vector<std::vector<IndustryID>> bus_industries; ///< Industry loads per bus.
	bool valid = false; ///< Whether this topology is up to date.
};

static GridTopology _grid_topo; ///< Cached topology.
static bool _grid_topo_dirty = true; ///< Topology must be rebuilt.

/** Mark the topology for rebuilding at the next grid step. */
void GridSimMarkTopologyDirty()
{
	_grid_topo_dirty = true;
}

/**
 * Find the closest substation of an owner (or of any owner) to a tile.
 * @param tile Tile.
 * @param radius Maximum distance (DistanceMax).
 * @param owner Owner filter or INVALID_OWNER for any owner.
 * @return The substation tile or INVALID_TILE.
 */
static TileIndex FindClosestSubstation(TileIndex tile, uint radius, Owner owner)
{
	TileIndex best = INVALID_TILE;
	uint best_dist = UINT_MAX;
	for (TileIndex sub : _grid_topo.bus_tiles) {
		if (GetGridStructureType(sub) != OBJECT_SUBSTATION) continue;
		if (owner != INVALID_OWNER && GetTileOwner(sub) != owner) continue;
		uint d = DistanceMax(tile, sub);
		if (d <= radius && (d < best_dist || (d == best_dist && sub < best))) {
			best = sub;
			best_dist = d;
		}
	}
	return best;
}

/**
 * Distance from a tile to the nearest tile of an industry.
 * @param ind Industry.
 * @param tile Tile.
 * @return Distance.
 */
static uint DistanceToIndustry(const Industry *ind, TileIndex tile)
{
	const TileArea &a = ind->location;
	int x = Clamp<int>(TileX(tile), TileX(a.tile), TileX(a.tile) + a.w - 1);
	int y = Clamp<int>(TileY(tile), TileY(a.tile), TileY(a.tile) + a.h - 1);
	return DistanceMax(tile, TileXY(x, y));
}

/**
 * Closest substation of any owner to a town centre, from the saved game state only (object pool order, lowest tile on ties),
 * exactly as the topology attaches towns.
 * @param tile Town centre.
 * @param subs All substation tiles, in object pool order.
 * @return The substation tile or INVALID_TILE.
 */
static TileIndex GridFindTownSubstation(TileIndex tile, const std::vector<TileIndex> &subs)
{
	TileIndex best = INVALID_TILE;
	uint best_dist = UINT_MAX;
	for (TileIndex s : subs) {
		uint d = DistanceMax(tile, s);
		if (d <= GRID_TOWN_CONNECT_RADIUS && (d < best_dist || (d == best_dist && s < best))) {
			best = s;
			best_dist = d;
		}
	}
	return best;
}

/**
 * Substations that reach a customer: their lines (in service or tripped) connect them, through any
 * pylons and substations, to a substation that serves a town or an industry, or that has an
 * interconnector. Computed from the saved game state only, so commands can use it (DECISIONS 68).
 * Tripped lines count: a plant does not move to another substation while a line is open.
 * @return The substation tiles.
 */
std::set<TileIndex> GridSubstationsReachingLoad()
{
	/* Connected groups of structures, by their spans. */
	std::map<TileIndex, TileIndex> parent;
	auto find = [&](TileIndex t) {
		auto it = parent.find(t);
		if (it == parent.end()) return t;
		TileIndex root = t;
		while (true) {
			auto r = parent.find(root);
			if (r == parent.end() || r->second == root) break;
			root = r->second;
		}
		return root;
	};
	for (const GridSpan *s : GridSpan::Iterate()) {
		TileIndex a = find(s->tile_a), b = find(s->tile_b);
		if (a == b) continue;
		/* The larger tile joins the smaller one: the groups do not depend on the pool order of the spans. */
		if (a < b) std::swap(a, b);
		parent[a] = b;
		if (!parent.contains(b)) parent[b] = b;
	}

	std::vector<TileIndex> subs;
	for (const Object *o : Object::Iterate()) {
		if (o->type == OBJECT_SUBSTATION) subs.push_back(o->location.tile);
	}

	std::set<TileIndex> with_load;
	for (const Town *town : Town::Iterate()) {
		TileIndex s = GridFindTownSubstation(town->xy, subs);
		if (s != INVALID_TILE) with_load.insert(find(s));
	}
	for (const Industry *ind : Industry::Iterate()) {
		if (GridIsPowerStation(ind)) continue;
		TileIndex best = INVALID_TILE;
		uint best_dist = UINT_MAX;
		for (TileIndex s : subs) {
			uint d = DistanceToIndustry(ind, s);
			if (d <= GRID_INDUSTRY_CONNECT_RADIUS && (d < best_dist || (d == best_dist && s < best))) {
				best_dist = d;
				best = s;
			}
		}
		if (best != INVALID_TILE) with_load.insert(find(best));
	}
	for (const auto &[tile, ic] : _grid_interconnectors) with_load.insert(find(tile));

	std::set<TileIndex> result;
	for (TileIndex s : subs) {
		if (with_load.contains(find(s))) result.insert(s);
	}
	return result;
}

/**
 * Substation a plant is connected to. Only uses the saved game state (not the cached topology),
 * so commands can use it: substations are visited in object pool order, like the buses of the topology.
 * Among the substations in range, one whose lines reach a customer (#GridSubstationsReachingLoad) is
 * preferred over a closer one without; only when none in range reaches a customer does the plant join
 * the closest, and it is then stranded (#GridPlantIsStranded).
 * A power station industry connects to such a substation of any company, but stays with its
 * owner as long as that owner has a substation in range; other plants connect to a substation of their owner.
 * @param p Plant; a power station industry plant must have a valid industry.
 * @param reach Substations reaching a customer, or nullptr to compute them.
 * @return The substation tile or INVALID_TILE.
 */
TileIndex GridFindPlantSubstation(const GridPlant *p, const std::set<TileIndex> *reach)
{
	std::set<TileIndex> own_reach;
	if (reach == nullptr) {
		own_reach = GridSubstationsReachingLoad();
		reach = &own_reach;
	}
	const Industry *ind = p->IsIndustryPlant() ? Industry::Get(p->industry) : nullptr;
	/* Best candidate of an owner (or any owner): a substation reaching a customer first, then the closest. */
	auto best_of = [&](Owner owner) {
		TileIndex sub = INVALID_TILE;
		uint best = UINT_MAX;
		bool best_reaches = false;
		for (const Object *o : Object::Iterate()) {
			if (o->type != OBJECT_SUBSTATION) continue;
			TileIndex s = o->location.tile;
			if (owner != INVALID_OWNER && GetTileOwner(s) != owner) continue;
			uint d = ind != nullptr ? DistanceToIndustry(ind, s) : DistanceMax(p->tile, s);
			if (d > GRID_PLANT_CONNECT_RADIUS) continue;
			bool reaches = reach->contains(s);
			if (sub == INVALID_TILE || (reaches && !best_reaches) || (reaches == best_reaches && (d < best || (d == best && s < sub)))) {
				best = d;
				sub = s;
				best_reaches = reaches;
			}
		}
		return sub;
	};
	TileIndex sub = best_of(ind != nullptr ? INVALID_OWNER : p->owner);
	if (ind != nullptr && sub != INVALID_TILE && p->owner != INVALID_OWNER && p->owner != GetTileOwner(sub)) {
		TileIndex own = best_of(p->owner);
		if (own != INVALID_TILE) return own;
	}
	return sub;
}

/**
 * Whether a plant is stranded: it joins a substation, but no line connects that substation to any
 * customer (town, industry or interconnector). A stranded plant produces nothing and is not available capacity.
 * Uses the saved game state only.
 * @param p Plant.
 * @param reach Substations reaching a customer, or nullptr to compute them.
 * @return True when stranded (false when it has no substation at all, or when its substation reaches a customer).
 */
bool GridPlantIsStranded(const GridPlant *p, const std::set<TileIndex> *reach)
{
	std::set<TileIndex> own_reach;
	if (reach == nullptr) {
		own_reach = GridSubstationsReachingLoad();
		reach = &own_reach;
	}
	if (p->IsIndustryPlant() && !Industry::IsValidID(p->industry)) return false;
	TileIndex sub = GridFindPlantSubstation(p, reach);
	return sub != INVALID_TILE && !reach->contains(sub);
}

/** Rebuild the electrical topology, plant ownership and load attachments. */
static void GridRebuildTopology()
{
	GridTopology &t = _grid_topo;
	t = {};

	/* Degree of every structure. */
	std::map<TileIndex, std::vector<GridSpan *>> adjacency;
	for (GridSpan *s : GridSpan::Iterate()) {
		adjacency[s->tile_a].push_back(s);
		adjacency[s->tile_b].push_back(s);
	}

	/* Buses: all substations, and pylons that are not simple pass-through pylons. Object pool order is deterministic. */
	for (const Object *o : Object::Iterate()) {
		if (o->type != OBJECT_SUBSTATION && o->type != OBJECT_PYLON) continue;
		TileIndex tile = o->location.tile;
		if (o->type == OBJECT_PYLON) {
			auto it = adjacency.find(tile);
			size_t degree = it == adjacency.end() ? 0 : it->second.size();
			if (degree == 2 || degree == 0) continue;
		}
		t.bus_of_tile[tile] = static_cast<uint32_t>(t.bus_tiles.size());
		t.bus_tiles.push_back(tile);
		t.bus_owner.push_back(GetTileOwner(tile));
	}

	/* Branches: walk from every bus along each span through pass-through pylons. */
	std::set<GridSpanID> used;
	for (uint32_t bus = 0; bus < t.bus_tiles.size(); bus++) {
		TileIndex start = t.bus_tiles[bus];
		auto it = adjacency.find(start);
		if (it == adjacency.end()) continue;
		for (GridSpan *first : it->second) {
			if (used.contains(first->index)) continue;
			GridTopoBranch br{};
			br.bus_a = bus;
			TileIndex prev = start;
			GridSpan *cur = first;
			uint32_t end_bus = UINT32_MAX;
			while (cur != nullptr) {
				used.insert(cur->index);
				br.spans.emplace_back(cur->index, cur->tile_a == prev);
				br.length += cur->GetLength();
				br.reactance += static_cast<uint64_t>(cur->GetLength()) * GetGridLineTypeSpec(cur->line_type).reactance;
				br.loss_coeff += GridLineLossCoefficient(cur->line_type, cur->GetLength());
				Fix rating = GridLineTypeRating(cur->line_type);
				br.rating = br.spans.size() == 1 ? rating : std::min(br.rating, rating);
				if (cur->flags.Test(GridSpanFlag::PhaseShifter)) br.phase_shift += (cur->tile_a == prev) ? cur->phase_shift : -cur->phase_shift;
				TileIndex next = cur->GetOtherEnd(prev);
				auto bit = t.bus_of_tile.find(next);
				if (bit != t.bus_of_tile.end()) {
					end_bus = bit->second;
					break;
				}
				/* Pass-through pylon: continue with its other span. */
				GridSpan *following = nullptr;
				for (GridSpan *s : adjacency[next]) {
					if (s != cur && !used.contains(s->index)) following = s;
				}
				prev = next;
				cur = following;
			}
			if (end_bus == UINT32_MAX || end_bus == bus) continue; // dangling chain or loop back to the same bus
			br.bus_b = end_bus;
			t.branches.push_back(std::move(br));
		}
	}

	t.bus_plants.resize(t.bus_tiles.size());
	t.bus_towns.resize(t.bus_tiles.size());
	t.bus_industries.resize(t.bus_tiles.size());

	/* Thermal plants: one per power station industry; owned by the company of the closest substation. */
	std::set<IndustryID> have_plant;
	for (GridPlant *p : GridPlant::Iterate()) {
		if (!p->IsIndustryPlant()) continue;
		if (!Industry::IsValidID(p->industry) || !GridIsPowerStation(Industry::Get(p->industry)) || have_plant.contains(p->industry)) {
			delete p;
			continue;
		}
		have_plant.insert(p->industry);
	}
	for (const Industry *ind : Industry::Iterate()) {
		if (!GridIsPowerStation(ind) || have_plant.contains(ind->index)) continue;
		if (!GridPlant::CanAllocateItem()) break;
		GridPlant *p = GridPlant::Create(GridPlantKind::Thermal, INVALID_OWNER, ind->location.tile, ind->index);
		/* Default governor: about 5% droop of a 80 MW plant, 0.2 s delay. */
		p->gov_gain = FixFromInt(30);
		p->gov_delay = 2;
	}

	std::set<TileIndex> reach = GridSubstationsReachingLoad();
	for (GridPlant *p : GridPlant::Iterate()) {
		TileIndex sub = GridFindPlantSubstation(p, &reach);
		/* Without a substation in range nobody runs (and pays for) the power station. */
		if (p->IsIndustryPlant()) p->owner = sub != INVALID_TILE ? GetTileOwner(sub) : INVALID_OWNER;
		if (sub != INVALID_TILE) t.bus_plants[t.bus_of_tile[sub]].push_back(p->index);
	}

	/* Towns: served by the closest substation within range of the centre. */
	for (const Town *town : Town::Iterate()) {
		TileIndex sub = FindClosestSubstation(town->xy, GRID_TOWN_CONNECT_RADIUS, INVALID_OWNER);
		GridTownState &ts = _grid_towns[town->index];
		ts.supplier = sub != INVALID_TILE ? GetTileOwner(sub) : INVALID_OWNER;
		if (sub != INVALID_TILE) t.bus_towns[t.bus_of_tile[sub]].push_back(town->index);
	}
	/* Forget towns that no longer exist. */
	for (auto it = _grid_towns.begin(); it != _grid_towns.end();) {
		it = Town::IsValidID(it->first) ? std::next(it) : _grid_towns.erase(it);
	}

	/* Other industries are loads, supplied by the closest substation in range. */
	for (const Industry *ind : Industry::Iterate()) {
		if (GridIsPowerStation(ind)) continue;
		TileIndex best = INVALID_TILE;
		uint best_dist = UINT_MAX;
		for (TileIndex s : t.bus_tiles) {
			if (GetGridStructureType(s) != OBJECT_SUBSTATION) continue;
			uint d = DistanceToIndustry(ind, s);
			if (d <= GRID_INDUSTRY_CONNECT_RADIUS && (d < best_dist || (d == best_dist && s < best))) {
				best_dist = d;
				best = s;
			}
		}
		_grid_industries[ind->index].supplier = best != INVALID_TILE ? GetTileOwner(best) : INVALID_OWNER;
		if (best != INVALID_TILE) t.bus_industries[t.bus_of_tile[best]].push_back(ind->index);
	}

	t.valid = true;
	_grid_topo_dirty = false;
}

/* ---------- Hourly step ---------- */

/**
 * Peak demand of a town.
 * @param town Town.
 * @return Peak demand in MW (10 kW per inhabitant at the standard price; the supplier's tariff scales it).
 */
Fix GridTownPeakDemand(const Town *town)
{
	auto it = _grid_towns.find(town->index);
	uint price = it == _grid_towns.end() ? 1000 : GridCustomerDemandPermille(it->second.supplier);
	return FixFromRatio(static_cast<int64_t>(town->cache.population) * _grid_test_demand_scale * price, 100 * 1000);
}

/** Test-only demand multiplier set by the 'gtd_demand_scale' console command (not saved, not for multiplayer). */
uint _grid_test_demand_scale = 1;
/** Test-only line rating divisor set by the 'gtd_rating_divisor' console command (not saved, not for multiplayer). */
uint _grid_test_rating_divisor = 1;
/** Test-only switch of the forced outages, 'gtd_outages' console command (not saved, not for multiplayer). */
bool _grid_test_outages = true;

static constexpr Fix GRID_SUSCEPTANCE_PER_TILE = FixFromInt(20000); ///< Susceptance of one tile of line in MW/rad (divided by length).
static constexpr Fix GRID_HEAT_TRIP = FixFromRatio(115, 100); ///< Heating level that trips a line.
static constexpr Fix GRID_INSTANT_TRIP = FixFromRatio(150, 100); ///< Loading that trips a line immediately.
static constexpr uint16_t GRID_RECLOSE_HOURS = 6; ///< Hours a tripped line stays open.

/** Results of one hour per bus. */
struct GridBusHour {
	Fix load = 0; ///< Demand (MW).
	Fix served = 0; ///< Served demand (MW).
	Fix gen = 0; ///< Generation (MW, negative for charging storage).
	Fix loss = 0; ///< Line losses assigned to the bus (half of each of its branches), estimated from the flows of the previous hour (MW).
	Fix loss_served = 0; ///< Part of #loss covered by generation (MW).
};

/**
 * I^2 R losses of a branch.
 * @param coeff Loss coefficient of the branch (#GridTopoBranch::loss_coeff).
 * @param flow Flow in MW.
 * @return Losses in MW (at most half the flow).
 */
static Fix GridBranchLoss(uint64_t coeff, Fix flow)
{
	if (coeff == 0 || flow == 0) return 0;
	Fix a = FixAbs(flow);
	/* Flow squared in fixed point, divided by 1000 so that the product with the coefficient fits. */
	uint64_t p2 = static_cast<uint64_t>(FixMul(a, a)) / 1000;
	if (p2 != 0 && coeff > UINT64_MAX / p2) return a / 2;
	Fix loss = static_cast<Fix>(p2 * coeff / (GRID_LOSS_COEFF_SCALE / 1000));
	return std::min(loss, a / 2);
}

static std::vector<GridBusHour> _grid_bus_hour; ///< Results of the last hour per bus.

/**
 * Dispatch all plants of one island and compute the served load.
 * @param buses Buses of the island.
 * @param hour Hour of the day.
 * @param injections Output injections per bus (generation - served load).
 */
static void GridDispatchHourIsland(const std::vector<uint32_t> &buses, uint hour, std::vector<Fix> &injections)
{
	const GridTopology &t = _grid_topo;
	Fix load = 0, link = 0, loss = 0;
	std::vector<GridPlant *> plants;
	for (uint32_t b : buses) {
		load += _grid_bus_hour[b].load;
		loss += _grid_bus_hour[b].loss;
		link += GridInterconnectorCapacityAt(t.bus_tiles[b], t.bus_owner[b]);
		for (GridPlantID id : t.bus_plants[b]) plants.push_back(GridPlant::Get(id));
	}

	/* Merit order dispatch of the island with its interconnectors as a source at the market price; sets the output of every plant. */
	Fix price = link > 0 ? GridMarketPrice(hour) : 0;
	Fix trade = 0;
	/* The line losses are generated like load; customers get what is left once they are covered. */
	Fix supplied = GridDispatchPlants(plants, load + loss, hour, link, price, &trade);
	Fix loss_supplied = std::min(loss, supplied);
	Fix customers = supplied - loss_supplied;

	/* Served load and generation per bus. */
	for (uint32_t b : buses) {
		GridBusHour &bh = _grid_bus_hour[b];
		bh.served = load > 0 ? FixMul(bh.load, FixDiv(customers, load)) : 0;
		bh.loss_served = loss > 0 ? FixMul(bh.loss, FixDiv(loss_supplied, loss)) : 0;
		bh.gen = 0;
		for (GridPlantID id : t.bus_plants[b]) bh.gen += GridPlant::Get(id)->output;
		/* Interconnectors share the trade in proportion to their capacity. */
		Fix cap = link > 0 ? GridInterconnectorCapacityAt(t.bus_tiles[b], t.bus_owner[b]) : 0;
		if (cap > 0) {
			Fix flow = FixMul(trade, FixDiv(cap, link));
			GridInterconnectorSetFlow(t.bus_tiles[b], flow, price, GridImportPrice(price, trade, load));
			bh.gen += flow;
		}
	}

	/* Exact balance: rounding remainder goes to the bus with the largest generation (lowest index on ties). */
	Fix sum = 0;
	uint32_t slack = buses.front();
	for (uint32_t b : buses) {
		injections[b] = _grid_bus_hour[b].gen - _grid_bus_hour[b].served - _grid_bus_hour[b].loss_served;
		sum += injections[b];
		if (_grid_bus_hour[b].gen > _grid_bus_hour[slack].gen) slack = b;
	}
	if (sum != 0) {
		/* Put the mismatch on the served load of the slack bus when it has no generation, else on generation. */
		if (_grid_bus_hour[slack].gen != 0) {
			_grid_bus_hour[slack].gen -= sum;
		} else {
			_grid_bus_hour[slack].served += sum;
		}
		injections[slack] -= sum;
	}
}

/**
 * Convert the topology into solver branches.
 * @return Branches with current service state.
 */
static std::vector<GridFlowBranch> GridMakeFlowBranches()
{
	std::vector<GridFlowBranch> result;
	for (const GridTopoBranch &br : _grid_topo.branches) {
		GridFlowBranch fb{};
		fb.from = br.bus_a;
		fb.to = br.bus_b;
		/* Series reactances add up; a standard line gives GRID_SUSCEPTANCE_PER_TILE / length exactly. */
		fb.susceptance = GRID_SUSCEPTANCE_PER_TILE * 1000 / static_cast<Fix>(std::max<uint64_t>(1, br.reactance));
		fb.phase_shift = FixFromRatio(br.phase_shift, 1000);
		fb.rating = br.rating;
		fb.in_service = true;
		for (auto [id, forward] : br.spans) {
			if (!GridSpan::Get(id)->IsInService()) fb.in_service = false;
		}
		result.push_back(fb);
	}
	return result;
}

/**
 * Trip a branch: open all its spans.
 * @param index Branch index.
 * @param loading Loading in percent at the trip.
 */
static void GridTripBranch(size_t index, int loading)
{
	const GridTopoBranch &br = _grid_topo.branches[index];
	for (auto [id, forward] : br.spans) {
		GridSpan *s = GridSpan::Get(id);
		s->flags.Set(GridSpanFlag::Tripped);
		s->reclose_hours = GRID_RECLOSE_HOURS;
		s->flow = 0;
	}
	TileIndex tile = _grid_topo.bus_tiles[br.bus_a];
	Owner owner = _grid_topo.bus_owner[br.bus_a];
	Debug(Facility::Grid, Severity::Debug1, "trip branch {} at tile {} loading {}%", index, tile.base(), loading);
	GridNewsOnTrip(owner, tile, loading);
	_grid_stats.trips++;
}

GridSimStats _grid_stats; ///< Statistics of the simulation (not saved, for tests and GUI).

/** Angles and islands of the last call to #GridSolveAll; only copied into #_grid_probe, never read by the simulation. */
static struct {
	std::vector<Fix> theta; ///< Angle per bus (rad).
	std::vector<Fix> injection; ///< Net injection per bus (MW) used by the solve.
	std::vector<uint32_t> island_of_bus; ///< Island index per bus.
	std::vector<uint32_t> slacks; ///< Slack bus per island.
} _grid_last_solve;

GridProbeState _grid_probe; ///< Read-only copy of the last hour's electrical solution (GUI and tests only).

/**
 * Find the probe data of a bus.
 * @param tile Structure tile.
 * @return The bus or nullptr when the tile is not a bus.
 */
const GridProbeBus *GridProbeState::FindBus(TileIndex tile) const
{
	auto it = this->bus_of_tile.find(tile);
	return it == this->bus_of_tile.end() ? nullptr : &this->buses[it->second];
}

/**
 * Find the branch that contains a span.
 * @param span Span.
 * @return The branch or nullptr.
 */
const GridProbeBranch *GridProbeState::FindBranchOfSpan(GridSpanID span) const
{
	for (const GridProbeBranch &br : this->branches) {
		if (std::find(br.spans.begin(), br.spans.end(), span) != br.spans.end()) return &br;
	}
	return nullptr;
}

/**
 * Copy the final electrical solution of the hour into #_grid_probe for the GUI and tests.
 * Reads simulation results only, so it cannot influence the game state.
 * @param branches Solver branches of the final solve.
 * @param flows Flows of the final solve.
 */
static void GridRecordProbe(const std::vector<GridFlowBranch> &branches, const std::vector<Fix> &flows)
{
	const GridTopology &t = _grid_topo;
	GridProbeState &p = _grid_probe;
	p = {};
	uint32_t n = static_cast<uint32_t>(t.bus_tiles.size());
	if (_grid_last_solve.theta.size() != n || _grid_last_solve.injection.size() != n || _grid_last_solve.island_of_bus.size() != n) return;
	p.bus_of_tile = t.bus_of_tile;
	p.islands.resize(_grid_last_solve.slacks.size());
	for (size_t i = 0; i < p.islands.size(); i++) p.islands[i].slack = _grid_last_solve.slacks[i];
	p.buses.resize(n);
	for (uint32_t b = 0; b < n; b++) {
		GridProbeBus &pb = p.buses[b];
		pb.tile = t.bus_tiles[b];
		pb.owner = t.bus_owner[b];
		pb.island = _grid_last_solve.island_of_bus[b];
		pb.theta = _grid_last_solve.theta[b];
		pb.injection = _grid_last_solve.injection[b];
		pb.load = _grid_bus_hour[b].load;
		pb.served = _grid_bus_hour[b].served;
		pb.gen = _grid_bus_hour[b].gen;
		pb.loss = _grid_bus_hour[b].loss_served;
		pb.plants = t.bus_plants[b];
		GridProbeIsland &pi = p.islands[pb.island];
		pi.num_buses++;
		pi.load += pb.load;
		pi.served += pb.served;
		pi.gen += pb.gen;
		pi.loss += pb.loss;
	}
	p.branches.resize(t.branches.size());
	for (size_t i = 0; i < t.branches.size() && i < branches.size(); i++) {
		GridProbeBranch &pb = p.branches[i];
		const GridTopoBranch &br = t.branches[i];
		pb.bus_a = br.bus_a;
		pb.bus_b = br.bus_b;
		pb.length = br.length;
		pb.susceptance = branches[i].susceptance;
		pb.phase_shift = branches[i].phase_shift;
		pb.rating = branches[i].rating;
		pb.flow = i < flows.size() ? flows[i] : 0;
		pb.in_service = branches[i].in_service;
		pb.loss = pb.in_service ? GridBranchLoss(br.loss_coeff, pb.flow) : 0;
		for (auto [id, forward] : br.spans) {
			pb.spans.push_back(id);
			pb.temperature = std::max(pb.temperature, GridSpan::Get(id)->temperature);
		}
	}
	p.hour = _grid_stats.hours + 1;
}

/**
 * Solve the flows of the whole grid for the current service state and dispatch.
 * @param hour Hour of the day.
 * @param branches Solver branches (service state must be current).
 * @param flows Output flows per branch.
 */
static void GridSolveAll(uint hour, const std::vector<GridFlowBranch> &branches, std::vector<Fix> &flows)
{
	uint32_t n = static_cast<uint32_t>(_grid_topo.bus_tiles.size());
	std::vector<Fix> injections(n, 0);
	std::vector<Fix> theta(n, 0);
	flows.assign(branches.size(), 0);
	_grid_last_solve = {};
	_grid_last_solve.island_of_bus.assign(n, 0);

	for (const std::vector<uint32_t> &island : GridFindIslands(n, branches)) {
		GridDispatchHourIsland(island, hour, injections);
		uint32_t slack = island.front();
		for (uint32_t b : island) {
			if (_grid_bus_hour[b].gen > _grid_bus_hour[slack].gen) slack = b;
			_grid_last_solve.island_of_bus[b] = static_cast<uint32_t>(_grid_last_solve.slacks.size());
		}
		_grid_last_solve.slacks.push_back(slack);
		if (island.size() < 2) continue;
		GridFlowSolver solver;
		if (!solver.Factorize(island, branches, slack)) continue;
		solver.Solve(injections, theta);
	}
	_grid_last_solve.theta = theta;
	_grid_last_solve.injection = injections;
	for (size_t i = 0; i < branches.size(); i++) {
		if (branches[i].in_service) flows[i] = GridBranchFlow(branches[i], theta);
	}
}

std::map<TileIndex, GridBusStability> _grid_stability; ///< Stability of buses after the last dynamic event (GUI only, derived).
GridDynamicEvent _grid_last_event; ///< Summary of the last dynamic event (GUI only, derived).

static constexpr Fix GRID_UFLS_HZ = FixFromRatio(-8, 10); ///< Under-frequency load shedding threshold in Hz.

/**
 * Inertia constant of a thermal plant.
 * @param cap Capacity in MW.
 * @return M in MW s^2/rad (H = 4 s on a 50 Hz system).
 */
static Fix GridPlantInertia(Fix cap)
{
	return cap * 8 / 314;
}

/**
 * Simulate the swing dynamics of every island that saw a disturbance in this hour and apply the
 * consequences: under-frequency load shedding, or a collapse of an unstable island.
 * @param hour Hour of the day.
 * @param pre_branches Branches of the network before the disturbance.
 * @param faulted Branches opened during this hour.
 * @param pre_hour Bus results of the first solve of the hour (pre-fault dispatch).
 * @param pre_output Plant outputs of the first solve of the hour.
 * @param unit_trips Generating units that failed at the start of the hour: bus and the output they had (MW).
 */
static void GridRunDynamics(uint hour, const std::vector<GridFlowBranch> &pre_branches, const std::vector<bool> &faulted,
		const std::vector<GridBusHour> &pre_hour, const std::vector<std::pair<GridPlantID, Fix>> &pre_output, const std::vector<std::pair<uint32_t, Fix>> &unit_trips)
{
	const GridTopology &t = _grid_topo;
	uint32_t n = static_cast<uint32_t>(t.bus_tiles.size());
	if (n == 0 || pre_hour.size() != n) return;
	std::map<GridPlantID, Fix> output(pre_output.begin(), pre_output.end());
	Fix prev_curve = GridDemandCurve((hour + GRID_HOURS_PER_DAY - 1) % GRID_HOURS_PER_DAY);
	Fix curve = GridDemandCurve(hour);

	for (const std::vector<uint32_t> &island : GridFindIslands(n, pre_branches)) {
		/* Local numbering. */
		std::map<uint32_t, int> local;
		for (uint32_t b : island) local[b] = static_cast<int>(local.size());

		std::vector<GridDynBranch> dbr;
		bool fault = false;
		for (size_t i = 0; i < pre_branches.size(); i++) {
			const GridFlowBranch &fb = pre_branches[i];
			if (!fb.in_service || !local.contains(fb.from)) continue;
			GridDynBranch db;
			db.from = local[fb.from];
			db.to = local[fb.to];
			db.b = fb.susceptance;
			db.trip_at_start = faulted[i];
			if (faulted[i]) fault = true;
			dbr.push_back(db);
		}

		std::vector<GridDynMachine> machines;
		std::vector<Fix> load_after(island.size(), 0), load_before(island.size(), 0);
		Fix total_load = 0, ramp = 0, lost = 0;
		for (uint32_t b : island) {
			int lb = local[b];
			Fix inverter = 0;
			for (GridPlantID id : t.bus_plants[b]) {
				const GridPlant *p = GridPlant::Get(id);
				Fix out = output.contains(id) ? output[id] : 0;
				if (p->kind == GridPlantKind::Thermal) {
					/* Units in an outage have stopped: no inertia, no governor. */
					Fix cap = GridPlantAvailableCapacity(p);
					if (cap <= 0) continue;
					GridDynMachine m;
					m.bus = lb;
					m.M = GridPlantInertia(cap);
					m.D = cap * 2 / 314; // damper windings: 2 per unit
					m.Pm0 = out;
					m.Pref = out;
					m.Pmax = cap;
					m.K = FixDiv(p->gov_gain, FIX_TWO_PI);
					m.T = FixFromRatio(1, 2);
					m.delay_steps = p->gov_delay * 5; // tenths of a second at h = 0.02 s
					machines.push_back(m);
				} else {
					inverter += out;
				}
			}
			/* The line losses are a load too. */
			Fix served = pre_hour[b].served;
			Fix loss = pre_hour[b].loss_served;
			load_after[lb] = served + loss - inverter;
			/* Secondary control (AGC) and the scheduled dispatch follow the hourly change of the demand;
			 * only the unforeseen part, a quarter of it, is a sudden step for the governors (DECISIONS 72). */
			Fix scheduled = curve > 0 ? FixMul(served, FixDiv(prev_curve, curve)) : served;
			Fix before = served - (served - scheduled) / 4;
			load_before[lb] = before + loss - inverter;
			/* A failed unit fed the load until the start of the hour. */
			for (const auto &[bus, mw] : unit_trips) {
				if (bus != b) continue;
				load_before[lb] -= mw;
				lost += mw;
			}
			Fix link = GridInterconnectorCapacityAt(t.bus_tiles[b], t.bus_owner[b]);
			if (link > 0) {
				/* The neighbouring grid is a strong frequency reference: a machine with a large inertia and
				 * a stiff governor, limited to the capacity of the link in both directions. A machine
				 * can only produce, so it runs at capacity plus the import against a fixed extra load of
				 * the capacity at the same bus. */
				auto ic = _grid_interconnectors.find(t.bus_tiles[b]);
				Fix flow = ic != _grid_interconnectors.end() ? ic->second.pre_flow : 0;
				GridDynMachine m;
				m.bus = lb;
				m.M = link * 3;
				m.D = link / 2;
				m.Pm0 = link + flow;
				m.Pref = m.Pm0;
				m.Pmax = link * 2;
				m.K = FixDiv(link * 5, FIX_TWO_PI);
				m.T = FixFromRatio(1, 5);
				m.delay_steps = 0;
				machines.push_back(m);
				load_after[lb] += link;
				load_before[lb] += link;
			}
			total_load += served;
			ramp += served - before;
		}
		if (machines.empty()) continue;
		/* Disturbances: line faults and trips, failed units, and a fast change of the demand (8 % of the load in the hour). */
		bool big_ramp = total_load > 0 && FixAbs(ramp) * 4 * 100 > total_load * 8;
		if (!fault && !big_ramp && lost <= 0) continue;

		/* The machines were dispatched for the load after the ramp; before it they carried the earlier load. */
		Fix net_before = 0, net_after = 0;
		for (size_t i = 0; i < island.size(); i++) {
			net_before += load_before[i];
			net_after += load_after[i];
		}
		if (net_after > 0 && net_before > 0 && net_before != net_after) {
			Fix scale = FixDiv(net_before, net_after);
			for (GridDynMachine &m : machines) {
				m.Pm0 = FixMul(m.Pm0, scale);
				m.Pref = m.Pm0;
				m.Pmax = std::max(m.Pmax, m.Pm0);
			}
		}

		GridDynConfig cfg;
		cfg.h = FixFromRatio(2, 100);
		cfg.steps = 750;
		cfg.record_every = 25;
		cfg.load_damping = total_load * 3 / 628;
		GridDynResult res = GridSimulateDynamics(static_cast<int>(island.size()), dbr, machines, load_before, load_after, cfg);
		_grid_stats.dynamic_runs++;
		if (res.unstable) {
			Fix max_w = 0;
			for (Fix w : res.max_abs_w) max_w = std::max(max_w, w);
			Debug(Facility::Grid, Severity::Debug1, "unstable island: buses={} machines={} branches={} fault={} nadir={} zenith={} damping={} max_w={} steps={}",
				island.size(), machines.size(), dbr.size(), fault, FixToInt(res.nadir * 1000), FixToInt(res.zenith * 1000), FixToInt(res.damping_ratio_estimate * 1000), FixToInt(max_w * 1000), res.steps_done);
		}

		/* Consequences on the served load of this hour. */
		bool ufls = res.nadir < GRID_UFLS_HZ;
		/* Shedding after a unit trip that the rest of the island covered (its load was served after the trip, N-1)
		 * is excused by the regulator (DECISIONS 86). */
		bool covered = ufls && !res.unstable && !fault && lost > 0;
		Fix shed = 0;
		if (res.unstable || ufls) {
			for (uint32_t b : island) {
				GridBusHour &bh = _grid_bus_hour[b];
				covered &= pre_hour[b].served >= pre_hour[b].load;
				shed += res.unstable ? bh.served : bh.served - bh.served * 8 / 10;
				bh.served = res.unstable ? 0 : bh.served * 8 / 10;
			}
			if (res.unstable) _grid_stats.collapses++; else _grid_stats.ufls++;
			Owner owner = t.bus_owner[island.front()];
			GridScenarioOnFrequencyEvent(owner);
			GridNewsOnFrequencyEvent(owner, t.bus_tiles[island.front()], res.unstable);
		}

		/* Information for the stability overlay and windows. */
		for (uint32_t b : island) {
			GridBusStability &st = _grid_stability[t.bus_tiles[b]];
			st.angle_dev = res.max_angle_dev[local[b]];
			st.damping = res.damping_ratio_estimate;
			st.nadir = res.nadir;
			st.unstable = res.unstable;
		}
		Owner island_owner = t.bus_owner[island.front()];
		if (Company::IsValidID(island_owner)) {
			GridMonthStats &ms = GridGetCompanyState(island_owner).cur_stats;
			ms.nadir = std::min(ms.nadir, res.nadir);
			if (res.unstable) {
				ms.collapses++;
			} else if (ufls) {
				ms.ufls++;
			}
			if (covered) {
				ms.excused_events++;
				ms.excused += shed;
			}
		}
		_grid_last_event = { t.bus_tiles[island.front()], res.nadir, res.zenith, res.damping_ratio_estimate, res.unstable, ufls, res.coi_freq_dev };
	}
}

/**
 * Whether the current month is in the low-demand season, when plants do their planned maintenance:
 * its daily peak demand is not above the average of the daily peaks of the twelve months of the year.
 * @return True in the maintenance season.
 */
static bool GridIsMaintenanceSeason()
{
	uint climate = std::min<uint>(to_underlying(_settings_game.game_creation.landscape), GRID_DEMAND_CLIMATES - 1);
	int32_t year = TimerGameCalendar::year.base();
	Fix sum = 0;
	for (uint m = 0; m < 12; m++) sum += GridDemandDailyPeakAt(year, m, climate);
	return GridDemandDailyPeakAt(year, TimerGameCalendar::month, climate) * 12 <= sum;
}

/**
 * Start the planned maintenance of plants, once a day in the low-demand season: in every island, the
 * plant whose maintenance is longest due goes out when the rest of the island's dispatchable capacity
 * (and interconnectors) still covers today's peak demand with a 10 % margin. A plant that never gets a
 * window (no spare capacity) becomes overdue and fails twice as often (DECISIONS 72).
 * @param branches Solver branches in their current service state.
 * @param year Current economy year.
 */
static void GridPlanMaintenance(const std::vector<GridFlowBranch> &branches, int32_t year)
{
	if (!GridIsMaintenanceSeason()) return;
	const GridTopology &t = _grid_topo;
	uint32_t n = static_cast<uint32_t>(t.bus_tiles.size());
	Fix peak_factor = GridDemandDailyPeakNow();
	for (const std::vector<uint32_t> &island : GridFindIslands(n, branches)) {
		Fix peak = 0, firm = 0;
		GridPlant *candidate = nullptr;
		for (uint32_t b : island) {
			for (TownID tid : t.bus_towns[b]) {
				const Town *town = Town::GetIfValid(tid);
				if (town != nullptr) peak += FixMul(GridTownPeakDemand(town), peak_factor);
			}
			for (IndustryID iid : t.bus_industries[b]) {
				const Industry *ind = Industry::GetIfValid(iid);
				if (ind != nullptr) peak += GridIndustryDemandNow(ind);
			}
			firm += GridInterconnectorCapacityAt(t.bus_tiles[b], t.bus_owner[b]);
			for (GridPlantID id : t.bus_plants[b]) {
				GridPlant *p = GridPlant::Get(id);
				if (p->kind != GridPlantKind::Thermal) continue;
				firm += GridPlantAvailableCapacity(p);
				if (!GridPlantHasOutages(p) || p->outage_hours > 0 || p->maint_year >= year || !Company::IsValidID(p->owner)) continue;
				if (candidate == nullptr || p->maint_year < candidate->maint_year || (p->maint_year == candidate->maint_year && p->index < candidate->index)) candidate = p;
			}
		}
		if (candidate == nullptr) continue;
		if ((firm - GridPlantUnitSize(candidate)) * 100 < peak * 110) continue;
		GridPlantStartMaintenance(candidate, year);
		Debug(Facility::Grid, Severity::Debug1, "maintenance of plant {} for {} days", candidate->index.base(), GridPlantMaintenanceDays(candidate));
	}
}

/**
 * Let generating units fail (forced outages) at the start of the hour, count them and tell the owner.
 * @param[out] unit_trips Bus and output of every unit that failed.
 */
static void GridForcedOutages(std::vector<std::pair<uint32_t, Fix>> &unit_trips)
{
	const GridTopology &t = _grid_topo;
	std::vector<GridUnitTrip> trips = GridPlantsForcedOutages(TimerGameEconomy::year.base());
	if (trips.empty()) return;
	std::map<GridPlantID, uint32_t> bus_of_plant;
	for (uint32_t b = 0; b < t.bus_plants.size(); b++) {
		for (GridPlantID id : t.bus_plants[b]) bus_of_plant[id] = b;
	}
	for (const GridUnitTrip &trip : trips) {
		const GridPlant *p = GridPlant::Get(trip.plant);
		_grid_stats.unit_trips++;
		if (Company::IsValidID(p->owner)) GridGetCompanyState(p->owner).cur_stats.unit_trips++;
		auto it = bus_of_plant.find(trip.plant);
		if (it != bus_of_plant.end()) unit_trips.emplace_back(it->second, trip.mw);
		Debug(Facility::Grid, Severity::Debug1, "unit of plant {} failed: {} MW for {} hours", trip.plant.base(), FixToInt(trip.mw), p->outage_hours);
		if (p->owner == _local_company) {
			const Town *town = ClosestTownFromTile(p->tile, UINT_MAX);
			if (town != nullptr) {
				AddTileNewsItem(GetEncodedString(STR_NEWS_GRID_UNIT_FAILED, town->index, FixToInt(GridPlantUnitSize(p)), (p->outage_hours + GRID_HOURS_PER_DAY - 1) / GRID_HOURS_PER_DAY), NewsType::Accident, p->tile);
			}
		}
	}
}

/** Test-only hourly log switched on by the 'gtd_hourlog' console command (not saved; it only prints). */
bool _grid_test_hour_log = false;

/**
 * Print one line about the hour that was just simulated: weather, availability and output of
 * the renewables and batteries of all companies, load and line state (for headless tests).
 * Values are in kW (MW * 1000).
 * @param hour Hour of the day.
 */
static void GridLogHour(uint hour)
{
	Fix solar_avail = 0, solar_out = 0, wind_avail = 0, wind_out = 0, batt_out = 0, soc = 0, thermal_out = 0, fuel = 0;
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (!Company::IsValidID(p->owner)) continue;
		switch (p->kind) {
			/* Availability as in the dispatch (GridDispatchPlants). */
			case GridPlantKind::Solar: solar_avail += FixMul(FixMul(p->GetCapacity(), GridSolarCurve(hour)), GridSunFactor()); solar_out += p->output; break;
			case GridPlantKind::Wind: wind_avail += FixMul(p->GetCapacity(), GridWindFactor()); wind_out += p->output; break;
			case GridPlantKind::Battery: batt_out += p->output; soc += p->soc; break;
			case GridPlantKind::Thermal: thermal_out += p->output; fuel += p->fuel; break;
			default: break;
		}
	}
	Fix load = 0, served = 0;
	for (const GridBusHour &bh : _grid_bus_hour) {
		load += bh.load;
		served += bh.served;
	}
	uint tripped = 0;
	for (const GridSpan *s : GridSpan::Iterate()) {
		if (!s->IsInService()) tripped++;
	}
	auto kw = [](Fix v) { return FixToInt(v * 1000); };
	Debug(Facility::Grid, Severity::Info, "GTD_HOUR date={} month={} hour={} wind={} cloud={} storm_h={} solar_avail={} solar_out={} wind_avail={} wind_out={} batt_out={} soc={} thermal_out={} fuel={} load={} served={} spans={} tripped={} storm_faults={}",
		TimerGameEconomy::date.base(), TimerGameEconomy::month % 12, hour, _grid_state.wind, _grid_state.cloud, _grid_state.storm_hours,
		kw(solar_avail), kw(solar_out), kw(wind_avail), kw(wind_out), kw(batt_out), kw(soc), kw(thermal_out), kw(fuel), kw(load), kw(served),
		GridSpan::GetNumItems(), tripped, _grid_stats.storm_faults);
}

/**
 * Run one grid hour: demand, dispatch, flows, heating, protection and cascades.
 * @param hour Hour of the day.
 */
void GridRunHour(uint hour)
{
	/* Rebuild every hour so the result only depends on the current game state; a client that
	 * just loaded the game computes exactly what a running server computes. */
	GridRebuildTopology();
	GridScenarioTopology();
	const GridTopology &t = _grid_topo;
	std::set<GridSpanID> in_service_before;
	for (const GridSpan *sp : GridSpan::Iterate()) {
		if (sp->IsInService()) in_service_before.insert(sp->index);
	}
	GridWeatherHour();
	uint32_t n = static_cast<uint32_t>(t.bus_tiles.size());

	/* Reclose lines whose protection timer expired; cool down tripped lines. */
	for (GridSpan *s : GridSpan::Iterate()) {
		if (s->IsInService()) continue;
		s->temperature = s->temperature * 3 / 4;
		if (s->reclose_hours > 0) s->reclose_hours--;
		if (s->reclose_hours == 0) s->flags.Reset(GridSpanFlag::Tripped);
	}

	/* Demand per bus. */
	_grid_bus_hour.assign(n, {});
	Fix curve = GridDemandCurve(hour);
	for (uint32_t b = 0; b < n; b++) {
		for (TownID tid : t.bus_towns[b]) {
			const Town *town = Town::GetIfValid(tid);
			if (town != nullptr) _grid_bus_hour[b].load += FixMul(GridTownPeakDemand(town), curve);
		}
		for (IndustryID iid : t.bus_industries[b]) {
			const Industry *ind = Industry::GetIfValid(iid);
			if (ind != nullptr) _grid_bus_hour[b].load += GridIndustryDemandNow(ind);
		}
	}
	/* Line losses, estimated from the flows of the previous hour (saved on the spans), half at each end of a branch. */
	for (const GridTopoBranch &br : t.branches) {
		bool in_service = true;
		for (auto [id, forward] : br.spans) in_service &= GridSpan::Get(id)->IsInService();
		if (!in_service || br.spans.empty()) continue;
		Fix loss = GridBranchLoss(br.loss_coeff, GridSpan::Get(br.spans.front().first)->flow);
		_grid_bus_hour[br.bus_a].loss += loss / 2;
		_grid_bus_hour[br.bus_b].loss += loss - loss / 2;
	}
	GridPlantsBeginHour(hour);
	/* Forced outages of units that ran in the last hour; a failure is a disturbance for the frequency dynamics. */
	std::vector<std::pair<uint32_t, Fix>> unit_trips;
	GridForcedOutages(unit_trips);
	for (GridPlant *p : GridPlant::Iterate()) p->output = 0;
	for (auto &[tile, ic] : _grid_interconnectors) ic.flow = 0;

	/* Protection loop: instantaneous trips cascade within the hour. */
	std::vector<GridFlowBranch> branches = GridMakeFlowBranches();
	/* Branches that were in service before this hour's storm faults; they are the pre-fault network of the dynamics. */
	std::vector<GridFlowBranch> pre_branches = branches;
	std::vector<bool> faulted(branches.size(), false);
	for (size_t i = 0; i < branches.size(); i++) {
		if (branches[i].in_service) continue;
		bool all_before = true;
		for (auto [id, forward] : t.branches[i].spans) {
			if (!in_service_before.contains(id)) all_before = false;
		}
		if (all_before) {
			pre_branches[i].in_service = true;
			faulted[i] = true;
		}
	}
	if (hour == 0) GridPlanMaintenance(branches, TimerGameEconomy::year.base());
	std::vector<GridBusHour> pre_hour;
	std::vector<std::pair<GridPlantID, Fix>> pre_output;
	std::vector<Fix> flows;
	for (uint round = 0; round < 16; round++) {
		GridSolveAll(hour, branches, flows);
		if (round == 0) {
			pre_hour = _grid_bus_hour;
			for (const GridPlant *p : GridPlant::Iterate()) pre_output.emplace_back(p->index, p->output);
			for (auto &[tile, ic] : _grid_interconnectors) ic.pre_flow = ic.flow;
		}
		bool tripped = false;
		for (size_t i = 0; i < branches.size(); i++) {
			if (!branches[i].in_service) continue;
			if (FixAbs(flows[i]) > FixMul(branches[i].rating, GRID_INSTANT_TRIP)) {
				GridTripBranch(i, static_cast<int>(FixToInt(FixDiv(FixAbs(flows[i]), branches[i].rating) * 100)));
				branches[i].in_service = false;
				faulted[i] = true;
				tripped = true;
			}
		}
		if (!tripped) break;
		_grid_stats.cascade_rounds++;
	}

	/* Store flows on the spans and update conductor heating; sustained overloads trip at the end of the hour. */
	for (size_t i = 0; i < branches.size(); i++) {
		const GridTopoBranch &br = t.branches[i];
		Fix ratio = FixDiv(FixAbs(flows[i]), branches[i].rating);
		bool trip = false;
		for (auto [id, forward] : br.spans) {
			GridSpan *s = GridSpan::Get(id);
			if (!s->IsInService()) continue;
			s->flow = forward ? flows[i] : -flows[i];
			/* First order heating towards loading squared. */
			s->temperature += (FixMul(ratio, ratio) - s->temperature) / 4;
			if (s->temperature >= GRID_HEAT_TRIP) trip = true;
		}
		if (trip && branches[i].in_service) GridTripBranch(i, static_cast<int>(FixToInt(ratio * 100)));
	}

	/* Frequency dynamics after faults and fast load changes. */
	GridRunDynamics(hour, pre_branches, faulted, pre_hour, pre_output, unit_trips);
	GridInterconnectorsAccountHour();
	GridRecordProbe(branches, flows);

	/* Storage state of charge, fuel use. */
	for (GridPlant *p : GridPlant::Iterate()) {
		/* Storage charge and hydro water (round trip efficiency of storage from the plant table). */
		GridPlantAfterHour(p);
		if (p->kind == GridPlantKind::Thermal && p->output > 0) {
			if (p->IsIndustryPlant()) {
				GridConsumeFuel(p, p->output);
			} else {
				GridPlantBurnFuel(p, p->output);
			}
		}
		if (p->output > 0 && Company::IsValidID(p->owner)) {
			GridGetCompanyState(p->owner).cur_stats.generation[to_underlying(p->kind)] += p->output;
			GridAccountEmissions(p, p->output);
		}
	}

	/* Islands with generation capacity (after this hour's trips). */
	std::vector<bool> island_has_gen(n, false);
	if (_grid_last_solve.island_of_bus.size() == n) {
		std::vector<bool> has(_grid_last_solve.slacks.size(), false);
		for (uint32_t b = 0; b < n; b++) {
			for (GridPlantID id : t.bus_plants[b]) {
				if (GridPlant::Get(id)->GetCapacity() > 0) has[_grid_last_solve.island_of_bus[b]] = true;
			}
		}
		for (uint32_t b = 0; b < n; b++) island_has_gen[b] = has[_grid_last_solve.island_of_bus[b]];
	}

	/* Town statistics. */
	for (uint32_t b = 0; b < n; b++) {
		const GridBusHour &bh = _grid_bus_hour[b];
		for (TownID tid : t.bus_towns[b]) {
			const Town *town = Town::GetIfValid(tid);
			if (town == nullptr) continue;
			GridTownState &ts = _grid_towns[tid];
			Fix demand = FixMul(GridTownPeakDemand(town), curve);
			Fix served = bh.load > 0 ? FixMul(demand, FixDiv(bh.served, bh.load)) : 0;
			ts.demand = demand;
			ts.served = served;
			ts.month_demand += demand;
			ts.month_served += served;
			if (served * 10 < demand * 9) ts.month_blackout_hours++;
			/* Compensation is owed once the town is connected to generation, or was served earlier this month. */
			if (island_has_gen[b] || ts.month_served > 0) GridAccountUnserved(ts.supplier, demand - served);
		}
		for (IndustryID iid : t.bus_industries[b]) {
			const Industry *ind = Industry::GetIfValid(iid);
			if (ind == nullptr) continue;
			GridIndustryState &is = _grid_industries[iid];
			Fix demand = GridIndustryDemandNow(ind);
			is.month_demand += demand;
			is.month_served += bh.load > 0 ? FixMul(demand, FixDiv(bh.served, bh.load)) : 0;
		}
		GridAccountBusHour(b, t.bus_owner[b], bh.served);
		if (Company::IsValidID(t.bus_owner[b])) GridGetCompanyState(t.bus_owner[b]).cur_stats.losses += bh.loss_served;
		if (Company::IsValidID(t.bus_owner[b]) && bh.load > 0) {
			GridMonthStats &st = GridGetCompanyState(t.bus_owner[b]).cur_stats;
			st.demand += bh.load;
			st.served += bh.served;
		}
	}

	_grid_stats.hours++;
	if (_grid_test_hour_log) GridLogHour(hour);
	GridScenarioHour();
	GridGuiOnStep();
}

/**
 * Served load and demand of a bus in the last hour.
 * @param tile Substation tile.
 * @param[out] load Demand.
 * @param[out] served Served load.
 * @param[out] gen Generation.
 * @return True if the tile is a bus.
 */
bool GridGetBusHour(TileIndex tile, Fix &load, Fix &served, Fix &gen)
{
	auto it = _grid_topo.bus_of_tile.find(tile);
	if (it == _grid_topo.bus_of_tile.end() || it->second >= _grid_bus_hour.size()) return false;
	const GridBusHour &bh = _grid_bus_hour[it->second];
	load = bh.load;
	served = bh.served;
	gen = bh.gen;
	return true;
}

/**
 * Plants attached to a substation.
 * @param tile Substation tile.
 * @return Plant ids.
 */
std::vector<GridPlantID> GridGetBusPlants(TileIndex tile)
{
	auto it = _grid_topo.bus_of_tile.find(tile);
	if (it == _grid_topo.bus_of_tile.end()) return {};
	std::vector<GridPlantID> plants;
	for (GridPlantID id : _grid_topo.bus_plants[it->second]) {
		if (GridPlant::IsValidID(id)) plants.push_back(id);
	}
	return plants;
}

/**
 * Detach a plant that is about to be deleted from the cached topology, so its id is not used
 * before the next topology rebuild (the id may be reused by a new plant at once).
 * @param id Plant id.
 */
void GridSimForgetPlant(GridPlantID id)
{
	for (auto &plants : _grid_topo.bus_plants) {
		plants.erase(std::remove(plants.begin(), plants.end(), id), plants.end());
	}
}

/**
 * Towns attached to a substation.
 * @param tile Substation tile.
 * @return Town ids.
 */
std::vector<TownID> GridGetBusTowns(TileIndex tile)
{
	auto it = _grid_topo.bus_of_tile.find(tile);
	if (it == _grid_topo.bus_of_tile.end()) return {};
	return _grid_topo.bus_towns[it->second];
}

/** Grid tick: run a grid step whenever the hour of the economy day changes. */
static void GridOnTick()
{
	if (_game_mode != GameMode::Normal) return;
	uint hour = TimerGameEconomy::date_fract * GRID_HOURS_PER_DAY / Ticks::DAY_TICKS;
	if (hour == _grid_state.last_hour) return;
	_grid_state.last_hour = static_cast<uint8_t>(hour);
	GridRunHour(hour);
}

static const IntervalTimer<TimerGameTick> _grid_tick({TimerGameTick::Priority::None, 1}, [](auto) { GridOnTick(); });

/** Monthly bookkeeping of the towns. */
static void GridOnMonth()
{
	for (auto &[tid, ts] : _grid_towns) {
		ts.last_reliability = ts.month_demand > 0 ? static_cast<uint16_t>(FixToInt(FixDiv(ts.month_served, ts.month_demand) * 1000)) : 1000;
		ts.last_blackout_hours = ts.month_blackout_hours;
		ts.month_demand = 0;
		ts.month_served = 0;
		ts.month_blackout_hours = 0;
	}
	GridOnMonthRegulator();
	GridOnMonthEconomy();
	GridOnMonthCarbon();
	GridOnMonthScores();
	GridOnMonthSociety();
	GridOnMonthIndustries();
	GridNewsOnMonth();
	GridEventsOnMonth();
	InvalidateWindowClassesData(WindowClass::GridOverview);
	InvalidateWindowClassesData(WindowClass::GridStatisticsGraph);
}

static const IntervalTimer<TimerGameEconomy> _grid_monthly({TimerGameEconomy::Trigger::Month, TimerGameEconomy::Priority::None}, [](auto) { GridOnMonth(); });

/** Reset the simulation state for a new game or before loading. */
void GridSimInitialize()
{
	_grid_topo = {};
	_grid_topo_dirty = true;
	_grid_test_demand_scale = 1;
	_grid_test_rating_divisor = 1;
	_grid_test_outages = true;
	_grid_bus_hour.clear();
	_grid_towns.clear();
	_grid_industries.clear();
	_grid_companies.clear();
	_grid_state = {};
	_grid_state.random_state[0] ^= _settings_game.game_creation.generation_seed;
	_grid_state.random_state[1] ^= _settings_game.game_creation.generation_seed * 2654435761U;
	_grid_stats = {};
	_grid_stability.clear();
	_grid_last_event = {};
	_grid_interconnectors.clear();
	_grid_probe = {};
}

/**
 * Overview lines about the losses, outages and stranded plants of a company.
 * @param company Company.
 * @param lines Output lines.
 */
void GridBuildRealismOverviewLines(CompanyID company, std::vector<std::string> &lines)
{
	const GridCompanyState &cs = GridFindCompanyState(company);
	if (cs.num_old_stats > 0) {
		const GridMonthStats &st = cs.old_stats[0];
		Fix sent = st.served + st.losses;
		uint permille = sent > 0 ? static_cast<uint>(FixToInt(FixDiv(st.losses, sent) * 1000)) : 0;
		lines.push_back(GetString(STR_GRID_OVERVIEW_LOSSES, FixToInt(st.losses), permille / 10, permille % 10, st.unit_trips));
	}
	Fix failed = 0, planned = 0, stranded = 0;
	bool any = false;
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (p->owner != company) continue;
		any = true;
		if (p->outage_hours > 0) (p->outage_planned ? planned : failed) += GridPlantUnitSize(p);
	}
	if (!any) return;
	if (failed > 0 || planned > 0) lines.push_back(GetString(STR_GRID_OVERVIEW_OUTAGES, FixToInt(failed), FixToInt(planned)));
	std::set<TileIndex> reach = GridSubstationsReachingLoad();
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (p->owner == company && GridPlantIsStranded(p, &reach)) stranded += p->GetCapacity();
	}
	if (stranded > 0) lines.push_back(GetString(STR_GRID_OVERVIEW_STRANDED, FixToInt(stranded)));
}

/**
 * Build the text lines describing a grid structure.
 * @param tile Structure tile.
 * @param lines Output lines.
 */
void GridBuildStructureLines(TileIndex tile, std::vector<std::string> &lines)
{
	ObjectType type = GetGridStructureType(tile);
	if (type == INVALID_OBJECT_TYPE) return;

	if (type == OBJECT_SUBSTATION || type == OBJECT_PYLON) {
		Fix load = 0, served = 0, gen = 0;
		if (GridGetBusHour(tile, load, served, gen)) {
			lines.push_back(GetString(STR_GRID_STRUCTURE_BUS, FixToInt(load), FixToInt(served), FixToInt(gen)));
		} else if (type == OBJECT_SUBSTATION) {
			lines.push_back(GetString(STR_GRID_STRUCTURE_NOT_BUS));
		}
		for (TownID tid : GridGetBusTowns(tile)) {
			auto it = _grid_towns.find(tid);
			if (it == _grid_towns.end()) continue;
			const GridTownState &ts = it->second;
			lines.push_back(GetString(STR_GRID_STRUCTURE_TOWN, tid, FixToInt(ts.served), FixToInt(ts.demand), ts.last_reliability / 10, ts.last_reliability % 10));
		}
		GridBuildInterconnectorLines(tile, lines);
		auto bit = _grid_topo.bus_of_tile.find(tile);
		if (bit != _grid_topo.bus_of_tile.end() && !_grid_topo.bus_industries[bit->second].empty()) {
			lines.push_back(GetString(STR_GRID_STRUCTURE_INDUSTRY_LOADS, _grid_topo.bus_industries[bit->second].size()));
		}
		std::vector<GridPlantID> bus_plants = GridGetBusPlants(tile);
		if (type == OBJECT_SUBSTATION && !bus_plants.empty() && !GridSubstationsReachingLoad().contains(tile)) {
			/* One line for the substation, not one per plant. */
			lines.push_back(GetString(STR_GRID_STRUCTURE_PLANT_STRANDED));
		}
		for (GridPlantID id : bus_plants) {
			const GridPlant *p = GridPlant::Get(id);
			if (p->type >= GridPlantType::Coal) {
				lines.push_back(GridPlantSummaryLine(p));
				continue;
			}
			switch (p->kind) {
				case GridPlantKind::Thermal:
					lines.push_back(GetString(STR_GRID_STRUCTURE_PLANT_THERMAL, p->industry, FixToInt(p->output), FixToInt(p->GetCapacity()), FixToInt(p->fuel), FixToInt(p->gov_gain), p->gov_delay / 10, p->gov_delay % 10));
					GridPlantBuildOutageLines(p, lines);
					break;
				case GridPlantKind::Wind:
					lines.push_back(GetString(STR_GRID_STRUCTURE_PLANT_WIND, FixToInt(p->output), FixToInt(p->GetCapacity())));
					break;
				case GridPlantKind::Solar:
					lines.push_back(GetString(STR_GRID_STRUCTURE_PLANT_SOLAR, FixToInt(p->output), FixToInt(p->GetCapacity())));
					break;
				case GridPlantKind::Battery:
					lines.push_back(GetString(STR_GRID_STRUCTURE_PLANT_BATTERY, FixToInt(p->output), FixToInt(p->soc), FixToInt(p->GetEnergyCapacity())));
					break;
				default: break;
			}
		}
		for (const GridSpan *s : GetGridSpansAt(tile)) {
			TileIndex other = s->GetOtherEnd(tile);
			std::string extra = GetString(STR_GRID_STRUCTURE_LINE_TYPE, GetGridLineTypeSpec(s->line_type).name);
			if (!s->IsInService()) {
				extra += GetString(STR_GRID_STRUCTURE_LINE_TRIPPED);
			} else if (s->flags.Test(GridSpanFlag::PhaseShifter)) {
				extra += GetString(STR_GRID_STRUCTURE_LINE_PST, s->phase_shift);
			}
			Fix flow = s->tile_a == tile ? s->flow : -s->flow;
			lines.push_back(GetString(STR_GRID_STRUCTURE_LINE, TileX(other), TileY(other), FixToInt(flow), GridGetSpanLoadingPercent(s), extra));
		}
		return;
	}

	/* Plants built as objects. */
	std::set<TileIndex> reach = GridSubstationsReachingLoad();
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (p->tile != tile || p->IsIndustryPlant()) continue;
		if (FindClosestSubstation(tile, GRID_PLANT_CONNECT_RADIUS, p->owner) == INVALID_TILE) {
			lines.push_back(GetString(STR_GRID_STRUCTURE_PLANT_UNCONNECTED, GRID_PLANT_CONNECT_RADIUS));
		} else if (GridPlantIsStranded(p, &reach)) {
			lines.push_back(GetString(STR_GRID_STRUCTURE_PLANT_STRANDED));
		}
		if (p->type >= GridPlantType::Coal) {
			GridPlantBuildDetailLines(p, lines);
			continue;
		}
		switch (p->kind) {
			case GridPlantKind::Wind: lines.push_back(GetString(STR_GRID_STRUCTURE_PLANT_WIND, FixToInt(p->output), FixToInt(p->GetCapacity()))); break;
			case GridPlantKind::Solar: lines.push_back(GetString(STR_GRID_STRUCTURE_PLANT_SOLAR, FixToInt(p->output), FixToInt(p->GetCapacity()))); break;
			case GridPlantKind::Battery: lines.push_back(GetString(STR_GRID_STRUCTURE_PLANT_BATTERY, FixToInt(p->output), FixToInt(p->soc), FixToInt(p->GetEnergyCapacity()))); break;
			default: break;
		}
	}
}
