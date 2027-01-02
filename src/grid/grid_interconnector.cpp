/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_interconnector.cpp Interconnectors to the neighbouring grids.
 * Market price, build command, bookkeeping and information. The dispatch and the swing dynamics use them in grid_sim.cpp.
 */

#include "../stdafx.h"
#include "../command_func.h"
#include "../company_base.h"
#include "../company_func.h"
#include "../economy_func.h"
#include "../map_func.h"
#include "../strings_func.h"
#include "../tile_map.h"
#include "../viewport_func.h"
#include "../window_func.h"
#include "../timer/timer_game_economy.h"
#include "../timer/timer_game_calendar.h"
#include "grid.h"
#include "grid_sim.h"
#include "grid_interconnector.h"
#include "grid_prices.h"
#include "grid_carbon.h"
#include "grid_plant_types.h"

#include "../table/strings.h"

#include "../safeguards.h"

std::map<TileIndex, GridInterconnector> _grid_interconnectors; ///< Interconnectors by substation tile.

static constexpr int64_t GRID_INTERCONNECTOR_FEE_PER_MW_YEAR = 20'000; ///< Capacity fee of the neighbouring grid per MW of interconnector and year (2020s pounds), like a transmission use-of-system charge.

/**
 * Transfer capacity of an interconnector.
 * @param level Upgrade level.
 * @return Capacity in MW (0 for level 0).
 */
Fix GridInterconnectorCapacity(uint8_t level)
{
	static const uint16_t capacity[] = { 0, 100, 250, 500 };
	return FixFromInt(capacity[std::min<uint>(level, GRID_INTERCONNECTOR_MAX_LEVEL)]);
}

/**
 * Build cost of upgrading an interconnector between two levels.
 * @param from_level Current level.
 * @param to_level Target level (higher than from_level).
 * @return Cost.
 * The price table row #GridPriceItem::InterconnectorMW, per MW of added transfer capacity.
 */
Money GridInterconnectorBuildCost(uint8_t from_level, uint8_t to_level)
{
	to_level = std::min<uint8_t>(to_level, GRID_INTERCONNECTOR_MAX_LEVEL);
	if (to_level <= from_level) return 0;
	return GridCapitalPrice(GridPriceItem::InterconnectorMW, FixToInt(GridInterconnectorCapacity(to_level) - GridInterconnectorCapacity(from_level)));
}

/**
 * Deterministic pseudo random number from a key (no game state involved).
 * @param key Key.
 * @return Hash value.
 */
static uint32_t GridMarketHash(uint32_t key)
{
	key ^= key >> 16;
	key *= 0x7FEB352D;
	key ^= key >> 15;
	key *= 0x846CA68B;
	key ^= key >> 16;
	return key;
}

/**
 * Market price of energy in the neighbouring grids. It follows the daily demand (cheap at night,
 * expensive in the evening peak), the seasons (expensive in winter), a slow change from year to
 * year and a daily variation. All parts are derived from the date, so no state is needed.
 * @param hour Hour of the day.
 * @return Price in money units per MWh (fixed point).
 */
Fix GridMarketPrice(uint hour)
{
	static const uint16_t daily[GRID_HOURS_PER_DAY] = {
		450, 420, 400, 400, 420, 480, 650, 850, 950, 950, 920, 900,
		900, 880, 870, 900, 1000, 1200, 1400, 1350, 1150, 900, 650, 520,
	};
	static const uint16_t season[12] = { 1200, 1150, 1050, 950, 900, 880, 920, 930, 950, 1050, 1150, 1200 };
	int64_t year = TimerGameEconomy::year.base();
	int64_t yearly = 850 + GridMarketHash(static_cast<uint32_t>(year) * 2654435761U) % 301; // 850..1150
	int64_t day = 900 + GridMarketHash(static_cast<uint32_t>(TimerGameEconomy::date.base()) ^ 0x5bd1e995U) % 201; // 900..1100
	/* 1.8 times the market fuel cost of a steam plant on an average day: above it at day, below it at night. */
	int64_t permille = static_cast<int64_t>(daily[hour % GRID_HOURS_PER_DAY]) * season[TimerGameEconomy::month % 12] / 1000 * yearly / 1000 * day / 1000;
	return FixMul(GridThermalMarginalCost(), FixFromRatio(permille * 18, 10000));
}

/**
 * Reference marginal cost of thermal generation: the market coal bought per MWh by the average new
 * steam plant of the year (fuel market of grid_prices.h, without local discount) plus, from 2005, the
 * carbon price of its CO2 (the neighbouring grids pay it too, decision 69). The market price of the
 * neighbouring grids follows it. The merit order uses the cost of each plant (#GridPlantMarginalCost).
 * @return Cost in money units per MWh (fixed point).
 */
Fix GridThermalMarginalCost()
{
	Fix fuel = FixMul(GridFuelCostPerMWh(GridFuel::Coal, TimerGameCalendar::year.base()), GridMoneyUnit()) / GRID_PRICE_DEFLATOR;
	return fuel + FixMul(GridPlantTypeCO2PerMWh(GridPlantType::IndustryThermal), GridCarbonPrice());
}

/**
 * Capacity of the interconnector at a bus.
 * @param tile Bus tile.
 * @param owner Owner of the bus.
 * @return Capacity in MW, 0 when there is no (valid) interconnector.
 */
Fix GridInterconnectorCapacityAt(TileIndex tile, Owner owner)
{
	auto it = _grid_interconnectors.find(tile);
	if (it == _grid_interconnectors.end() || it->second.owner != owner) return 0;
	return GridInterconnectorCapacity(it->second.level);
}

/**
 * Scarcity factor of the import price: the neighbouring grids sell a small share of an island's
 * demand at the market price, but charge more and more when they carry a large share of it, up to
 * three times the market price when the island imports everything.
 * @param import Imported power of the island (MW).
 * @param load Demand of the island (MW).
 * @return Factor in permille (1000 = market price).
 */
Fix GridImportScarcityPermille(Fix import, Fix load)
{
	struct Node { uint16_t share; uint16_t factor; };
	static const Node nodes[] = { { 0, 1000 }, { 200, 1000 }, { 400, 1250 }, { 600, 1700 }, { 800, 2300 }, { 1000, 3000 } };
	if (import <= 0) return 1000;
	if (load <= import) return nodes[std::size(nodes) - 1].factor;
	int64_t share = FixToInt(FixDiv(import, load) * 1000);
	for (size_t i = 1; i < std::size(nodes); i++) {
		if (share > nodes[i].share) continue;
		const Node &a = nodes[i - 1];
		const Node &b = nodes[i];
		return a.factor + (b.factor - a.factor) * (share - a.share) / (b.share - a.share);
	}
	return nodes[std::size(nodes) - 1].factor;
}

/**
 * Price of the energy traded by an island in the last hour. Exports earn the market price; imports
 * pay the market price times the scarcity factor of the imported share (#GridImportScarcityPermille).
 * The merit order still places the import at the market price.
 * @param price Market price (money per MWh, fixed point).
 * @param trade Net import of the island (MW, negative when exporting).
 * @param load Demand of the island (MW).
 * @return Price in money per MWh (fixed point).
 */
Fix GridImportPrice(Fix price, Fix trade, Fix load)
{
	if (trade <= 0) return price;
	return price * GridImportScarcityPermille(trade, load) / 1000;
}

/**
 * Store the result of the dispatch for an interconnector.
 * @param tile Substation tile.
 * @param flow Power in MW, positive when importing.
 * @param price Market price used by the dispatch.
 * @param bill_price Price booked per MWh (#GridImportPrice).
 */
void GridInterconnectorSetFlow(TileIndex tile, Fix flow, Fix price, Fix bill_price)
{
	auto it = _grid_interconnectors.find(tile);
	if (it == _grid_interconnectors.end()) return;
	it->second.flow = flow;
	it->second.price = price;
	it->second.bill_price = bill_price;
}

/** Book the energy bought and sold through the interconnectors in the last hour: imports as fuel, exports as sales. */
void GridInterconnectorsAccountHour()
{
	for (auto &[tile, ic] : _grid_interconnectors) {
		if (!Company::IsValidID(ic.owner) || ic.flow == 0) continue;
		GridCompanyState &cs = GridGetCompanyState(ic.owner);
		if (ic.flow > 0) {
			cs.pending[to_underlying(GridLedger::Fuel)] += FixMul(ic.flow, ic.bill_price);
		} else {
			cs.pending[to_underlying(GridLedger::Sales)] += FixMul(ic.flow, ic.bill_price);
		}
	}
}

/**
 * Monthly maintenance and capacity fee of the interconnectors of a company.
 * @param owner Company.
 * @return Cost in money units (fixed point).
 */
Fix GridInterconnectorsMaintenance(Owner owner)
{
	Fix cost = 0;
	for (const auto &[tile, ic] : _grid_interconnectors) {
		if (ic.owner != owner) continue;
		int64_t mw = FixToInt(GridInterconnectorCapacity(ic.level));
		cost += GridMonthlyOM(GridPriceItem::InterconnectorMW, mw);
		/* Capacity fee of the neighbouring grid for the reserved transfer capacity, whether used or not. */
		cost += GridMoneyUnit() * (GRID_INTERCONNECTOR_FEE_PER_MW_YEAR * mw) / (GRID_PRICE_DEFLATOR * 12);
	}
	return cost;
}

/**
 * A structure was removed: its interconnector goes with it.
 * @param tile Structure tile.
 */
void GridInterconnectorsOnStructureRemoved(TileIndex tile)
{
	_grid_interconnectors.erase(tile);
}

/**
 * Transfer or remove interconnectors when a company is merged or goes bankrupt.
 * @param old_owner Previous owner.
 * @param new_owner New owner, or #INVALID_OWNER to remove.
 */
void GridInterconnectorsChangeOwner(Owner old_owner, Owner new_owner)
{
	for (auto it = _grid_interconnectors.begin(); it != _grid_interconnectors.end();) {
		if (it->second.owner != old_owner) {
			++it;
		} else if (new_owner == INVALID_OWNER) {
			it = _grid_interconnectors.erase(it);
		} else {
			it->second.owner = new_owner;
			++it;
		}
	}
}

/**
 * The tile at the map edge closest to a tile, where the tie line to the neighbouring grid leaves the map.
 * @param tile Tile.
 * @return Edge tile.
 */
TileIndex GridInterconnectorEdgeTile(TileIndex tile)
{
	DiagDirection best = DiagDirection::NE;
	uint best_dist = UINT_MAX;
	for (DiagDirection dir : { DiagDirection::NE, DiagDirection::SE, DiagDirection::SW, DiagDirection::NW }) {
		uint d = DistanceFromEdgeDir(tile, dir);
		if (d < best_dist) {
			best_dist = d;
			best = dir;
		}
	}
	TileIndexDiffC diff = TileIndexDiffCByDiagDir(best);
	return TileXY(TileX(tile) + diff.x * best_dist, TileY(tile) + diff.y * best_dist);
}

/**
 * Text lines about the interconnector of a substation.
 * @param tile Substation tile.
 * @param lines Output lines.
 */
void GridBuildInterconnectorLines(TileIndex tile, std::vector<std::string> &lines)
{
	auto it = _grid_interconnectors.find(tile);
	if (it == _grid_interconnectors.end()) return;
	const GridInterconnector &ic = it->second;
	StringID direction = ic.flow > 0 ? STR_GRID_INTERCONNECTOR_IMPORT : (ic.flow < 0 ? STR_GRID_INTERCONNECTOR_EXPORT : STR_GRID_INTERCONNECTOR_IDLE);
	lines.push_back(GetString(STR_GRID_INTERCONNECTOR_INFO, ic.level, FixToInt(GridInterconnectorCapacity(ic.level)), direction, FixToInt(FixAbs(ic.flow)),
		static_cast<Money>(FixToInt((ic.flow > 0 ? ic.bill_price : ic.price) * 100)), static_cast<Money>(FixToInt(GridThermalMarginalCost() * 100))));
}

/**
 * Build, upgrade or remove the interconnector of a substation near the map edge.
 * Upgrading pays the build cost of the added levels; lowering the level or removing costs a tenth of the build cost of the removed levels.
 * @param flags Operation to perform.
 * @param tile Substation tile.
 * @param level New level (0 removes the interconnector).
 * @return The cost of this operation or an error.
 */
CommandCost CmdSetInterconnector(DoCommandFlags flags, TileIndex tile, uint8_t level)
{
	if (!Company::IsValidID(_current_company)) return CMD_ERROR;
	if (level > GRID_INTERCONNECTOR_MAX_LEVEL) return CMD_ERROR;
	CommandCost licence = GridCheckLicence(_current_company);
	if (licence.Failed()) return licence;
	if (!IsValidTile(tile) || GetGridStructureType(tile) != OBJECT_SUBSTATION) return CommandCost(STR_ERROR_GRID_INTERCONNECTOR_NEEDS_SUBSTATION);
	CommandCost ret = CheckTileOwnership(tile);
	if (ret.Failed()) return ret;
	if (DistanceFromEdge(tile) > GRID_INTERCONNECTOR_EDGE_DISTANCE) return CommandCostWithParam(STR_ERROR_GRID_INTERCONNECTOR_NOT_AT_EDGE, GRID_INTERCONNECTOR_EDGE_DISTANCE);

	auto it = _grid_interconnectors.find(tile);
	uint8_t current = it == _grid_interconnectors.end() ? 0 : it->second.level;
	if (level == current) return CommandCost(STR_ERROR_ALREADY_BUILT);

	Money cost = level > current ? GridInterconnectorBuildCost(current, level) : GridInterconnectorBuildCost(level, current) / 10;
	if (flags.Test(DoCommandFlag::Execute)) {
		if (level == 0) {
			_grid_interconnectors.erase(tile);
		} else {
			GridInterconnector &ic = _grid_interconnectors[tile];
			ic.tile = tile;
			ic.owner = _current_company;
			ic.level = level;
		}
		GridMarkTopologyDirty();
		MarkWholeScreenDirty();
		SetWindowClassesDirty(WindowClass::GridStructure);
		InvalidateWindowClassesData(WindowClass::GridOverview);
	}
	return CommandCost(ExpensesType::Construction, cost);
}
