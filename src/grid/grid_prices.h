/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_prices.h The price table of the power grid economy.
 *
 * Every grid price is one row of #_grid_price_table, given as a typical public
 * figure in 2020s pounds sterling. The game is historic with a 1950 start: each
 * price is scaled back to 1950 pounds by one deflator (#GRID_PRICE_DEFLATOR) and
 * from then on OpenTTD's own inflation (and construction cost setting) applies,
 * through Price::BuildObject. Fuel is bought on a market whose real prices change
 * by year (#_grid_fuel_years). See docs/opengtd/ECONOMICS.md.
 *
 * To add a plant type or line type, add a #GridPriceItem and a row to the table.
 */

#ifndef GRID_PRICES_H
#define GRID_PRICES_H

#include "../economy_type.h"
#include "grid_fixed.h"
#include "grid_type.h"

/** 1950 pounds = 2020s pounds / this (UK retail price inflation 1950 to the 2020s is about 36 to 40 times). */
static constexpr int64_t GRID_PRICE_DEFLATOR = 40;

/** What is priced. Rows of #_grid_price_table, in this order. */
enum class GridPriceItem : uint8_t {
	LineTile, ///< Standard overhead line, per tile.
	Pylon, ///< Angle or terminal tower.
	Substation, ///< Substation (the only size in the game).
	WindTurbine, ///< Wind turbine object (6 MW).
	SolarFarm, ///< Solar farm object (5 MW).
	Battery, ///< Battery object (20 MW / 80 MWh).
	PhaseShifter, ///< Phase-shifting transformer installed on a line.
	ThermalFixedOM, ///< Thermal plant fixed O&M, per MW of capacity and year.
	ThermalVariableOM, ///< Thermal plant variable (non fuel) O&M, per MWh generated.
	Tariff, ///< Standard (100 %) electricity tariff, per MWh sold.
	Penalty, ///< Compensation per MWh a supplied town does not get.
	InterconnectorMW, ///< Interconnector to a neighbouring grid, per MW of transfer capacity.
	CapacityPayment, ///< Capacity payment for firm reserve above the peak demand, per MW and year.
	CommunityFund, ///< Community fund of a town, per inhabitant.
	End, ///< End marker.
};

/** One row of the price table. */
struct GridPriceSpec {
	GridPriceItem item; ///< Item of this row (must equal the row index).
	int64_t real_2020s; ///< Price in 2020s pounds, per unit.
	uint16_t om_permille; ///< Annual operation and maintenance, permille of the price (capital items only).
};

/**
 * The grid price table. Reference units (see docs/opengtd/ECONOMICS.md):
 * - LineTile: the standard line (132 kV class since DECISIONS 73) at the price of a 66 kV wood/steel pole line,
 *   250k per km, kept so the economy calibration holds; the other line types scale it by the real ratios of their
 *   voltage classes (grid_line_types.cpp). A tile is #GRID_TILE_LENGTH_M.
 * - Pylon: 66 kV angle tower with foundations.
 * - Substation: 66/11 kV primary substation, 2 x 30 MVA.
 * - Wind 1.4M per MW, solar 0.7M per MW, battery 300k per MWh (4 hours).
 * - PhaseShifter: 66 kV phase-shifting transformer with its bay.
 * - InterconnectorMW: AC tie to a neighbouring grid (transformers, bays and reinforcement of the
 *   border circuit), 128k per MW; far below subsea HVDC links (about 1M per MW).
 * - CapacityPayment: 60k per MW of firm reserve and year, in the range of the British capacity market
 *   auctions (about 20k to 75k per MW and year); paid from 1990 (DECISIONS 87).
 * - CommunityFund: 100 per inhabitant, a local benefit fund like the community benefits of new
 *   transmission lines (DECISIONS 85).
 */
static constexpr GridPriceSpec _grid_price_table[] = {
	{ GridPriceItem::LineTile,          250'000 * GRID_TILE_LENGTH_M / 1000, 15 },
	{ GridPriceItem::Pylon,              60'000,                             15 },
	{ GridPriceItem::Substation,      2'400'000,                             20 },
	{ GridPriceItem::WindTurbine,     6 * 1'400'000,                         30 },
	{ GridPriceItem::SolarFarm,       5 *   700'000,                         15 },
	{ GridPriceItem::Battery,        80 *   300'000,                         25 },
	{ GridPriceItem::PhaseShifter,    4'000'000,                             20 },
	{ GridPriceItem::ThermalFixedOM,     30'000,                              0 },
	{ GridPriceItem::ThermalVariableOM,       3,                              0 },
	{ GridPriceItem::Tariff,                150,                              0 },
	{ GridPriceItem::Penalty,               400,                              0 },
	{ GridPriceItem::InterconnectorMW,  128'000,                             20 },
	{ GridPriceItem::CapacityPayment,    60'000,                              0 },
	{ GridPriceItem::CommunityFund,         100,                              0 },
};
static_assert(std::size(_grid_price_table) == static_cast<size_t>(GridPriceItem::End));

/**
 * Whether every row of the price table sits at the index of its item.
 * @return True when the table is in order.
 */
consteval bool GridPriceTableInOrder()
{
	for (size_t i = 0; i < std::size(_grid_price_table); i++) {
		if (static_cast<size_t>(_grid_price_table[i].item) != i) return false;
	}
	return true;
}
static_assert(GridPriceTableInOrder(), "rows of _grid_price_table must follow the order of GridPriceItem");

/**
 * Real 2020s price of an item.
 * @param item Item.
 * @return Price in 2020s pounds.
 */
constexpr int64_t GridPriceReal(GridPriceItem item)
{
	return _grid_price_table[static_cast<size_t>(item)].real_2020s;
}

/** Fuels on the market (and burnt by plants). */
enum class GridFuel : uint8_t {
	None, ///< No fuel (renewables, hydro, storage).
	Coal, ///< Steam coal.
	Oil, ///< Heavy fuel oil.
	Gas, ///< Natural gas.
	Uranium, ///< Nuclear fuel (enriched uranium fuel assemblies).
	End, ///< End marker.
};

/**
 * Reference fuel prices and heat contents (2020s pounds), per fuel: per real tonne at a real price
 * index of 100 (uranium: per kg of fuel, with the heat of one kg at 45 GWd/t burn-up). Per MWh of
 * heat this is coal 12, oil 39.5, gas 17.3 and uranium 1.4 pounds.
 */
static constexpr int64_t GRID_FUEL_PRICE_PER_TONNE[] = { 0, 80, 450, 240, 1500 };
static constexpr int64_t GRID_FUEL_GJ_PER_TONNE[] = { 1, 24, 41, 50, 3900 }; ///< Heat content per unit of #GRID_FUEL_PRICE_PER_TONNE.
static_assert(std::size(GRID_FUEL_PRICE_PER_TONNE) == static_cast<size_t>(GridFuel::End));
static_assert(std::size(GRID_FUEL_GJ_PER_TONNE) == static_cast<size_t>(GridFuel::End));
static constexpr int64_t GRID_LOCAL_FUEL_PERCENT = 60; ///< A plant near a coal mine or oil well pays this share of the market price (no long haul).
static constexpr uint GRID_LOCAL_FUEL_RADIUS = 24; ///< Tiles from a power station to a mine or well for the local fuel price.

/** Real market prices and plant efficiency in a year; years in between are interpolated. */
struct GridFuelYear {
	int32_t year; ///< Calendar year.
	uint16_t coal_index; ///< Real coal price, percent of the reference.
	uint16_t oil_index; ///< Real oil price, percent of the reference.
	uint16_t gas_index; ///< Real natural gas price, percent of the reference.
	uint16_t uranium_index; ///< Real nuclear fuel price, percent of the reference.
	uint16_t efficiency_permille; ///< Net efficiency of the average new steam (coal and oil) plant.
};

/**
 * Approximate real fuel price history (constant money) and steam plant efficiency. Gas is dear
 * before North Sea gas (late 1960s), cheap in the 1970s and 1990s, and spikes in 2022; early nuclear
 * fuel is dear (small enrichment capacity) and follows the uranium booms of 1980 and 2008.
 */
static constexpr GridFuelYear _grid_fuel_years[] = {
	{ 1950, 100,  35, 150, 300, 250 },
	{ 1960, 100,  30, 130, 250, 300 },
	{ 1970,  90,  30,  60, 120, 340 },
	{ 1974, 130, 110,  80, 150, 345 },
	{ 1980, 140, 200, 110, 200, 350 },
	{ 1986, 110,  60,  90, 100, 355 },
	{ 1999,  60,  50,  50,  60, 370 },
	{ 2008, 160, 150, 130, 150, 380 },
	{ 2015,  70,  80,  90,  80, 385 },
	{ 2020,  70,  60,  60,  80, 390 },
	{ 2022, 250, 130, 400, 100, 390 },
	{ 2025, 120, 100, 180, 120, 390 },
};

Money GridCapitalPrice(GridPriceItem item, int64_t units = 1);
Fix GridRunningPrice(GridPriceItem item);
Fix GridMonthlyOM(GridPriceItem item, int64_t units = 1);
Fix GridFuelCostPerMWh(GridFuel fuel, int32_t year, uint efficiency_permille = 0);
uint GridSteamEfficiency(int32_t year);
uint GridPlantEfficiency(const GridPlant *p);
uint GridPlantTypeEfficiency(GridPlantType type, int32_t year);
Fix GridPlantFuelCost(const GridPlant *p);

#endif /* GRID_PRICES_H */
