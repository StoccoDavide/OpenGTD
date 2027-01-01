/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_prices.h Reference prices of the power grid economy.
 *
 * All prices are typical public figures in 2020s pounds sterling. The game charges
 * them divided by #GRID_PRICE_SCALE_DIV (one factor for everything, so all ratios such
 * as payback times and fuel share of revenue stay those of the real figures), and
 * follows OpenTTD's inflation and construction cost setting through Price::BuildObject.
 * See docs/opengtd/ECONOMICS.md for the table and the reasoning.
 */

#ifndef GRID_PRICES_H
#define GRID_PRICES_H

#include "../economy_type.h"
#include "grid_fixed.h"
#include "grid_type.h"

/** Game pounds (start of game, before inflation) = real 2020s pounds / this. */
static constexpr int64_t GRID_PRICE_SCALE_DIV = 100;

/* Capital costs, 2020s pounds. */
static constexpr int64_t GRID_REAL_LINE_PER_KM = 600'000; ///< 132 kV single circuit overhead line, including suspension towers, per km.
static constexpr int64_t GRID_REAL_LINE_PER_TILE = GRID_REAL_LINE_PER_KM * GRID_TILE_LENGTH_M / 1000; ///< Overhead line per tile.
static constexpr int64_t GRID_REAL_PYLON = 150'000; ///< Angle or terminal tower with foundations.
static constexpr int64_t GRID_REAL_SUBSTATION = 6'000'000; ///< 132/33 kV substation, about 90 MVA.
static constexpr int64_t GRID_REAL_WIND_PER_MW = 1'400'000; ///< Onshore wind, per MW.
static constexpr int64_t GRID_REAL_SOLAR_PER_MW = 700'000; ///< Utility scale solar PV, per MW.
static constexpr int64_t GRID_REAL_BATTERY_PER_MWH = 300'000; ///< Four hour lithium-ion battery, per MWh of storage.
static constexpr int64_t GRID_WIND_MW = 6; ///< Capacity of a wind turbine object.
static constexpr int64_t GRID_SOLAR_MW = 5; ///< Capacity of a solar farm object.
static constexpr int64_t GRID_BATTERY_MW = 20; ///< Power of a battery object.
static constexpr int64_t GRID_BATTERY_MWH = 80; ///< Energy of a battery object.

/* Annual operation and maintenance, permille of the capital cost per year. */
static constexpr int64_t GRID_OM_LINE_PERMILLE = 15; ///< Lines and towers: 1.5 % per year.
static constexpr int64_t GRID_OM_SUBSTATION_PERMILLE = 20; ///< Substations: 2 % per year.
static constexpr int64_t GRID_OM_WIND_PERMILLE = 30; ///< Wind: 3 % per year.
static constexpr int64_t GRID_OM_SOLAR_PERMILLE = 15; ///< Solar: 1.5 % per year.
static constexpr int64_t GRID_OM_BATTERY_PERMILLE = 25; ///< Batteries: 2.5 % per year.

/* Thermal generation. */
static constexpr int64_t GRID_REAL_THERMAL_FIXED_OM_PER_MW_YEAR = 30'000; ///< Fixed O&M of a coal plant per MW of capacity and year.
static constexpr int64_t GRID_REAL_THERMAL_VARIABLE_OM_PER_MWH = 3; ///< Variable (non fuel) O&M per MWh generated.
static constexpr int64_t GRID_REAL_COAL_PER_TONNE = 80; ///< Steam coal delivered, per real tonne.
static constexpr int64_t GRID_COAL_MJ_PER_KG = 24; ///< Heat content of steam coal (GJ per tonne).
static constexpr int64_t GRID_REAL_OIL_PER_TONNE = 450; ///< Heavy fuel oil, per real tonne (reference only).
static constexpr int64_t GRID_OIL_MJ_PER_KG = 41; ///< Heat content of heavy fuel oil (reference only).
static constexpr int64_t GRID_THERMAL_EFFICIENCY_PERMILLE = 360; ///< Net electrical efficiency of a thermal plant.

/* Sales and penalties. */
static constexpr int64_t GRID_REAL_TARIFF_PER_MWH = 120; ///< Standard (100 %) electricity tariff per MWh sold to towns.
static constexpr int64_t GRID_REAL_VOLL_PER_MWH = 17'000; ///< Value of lost load (reference).
static constexpr int64_t GRID_REAL_PENALTY_PER_MWH = 400; ///< Compensation per MWh not delivered to a supplied town: about 3x the tariff, a few percent of the value of lost load.

Money GridRealPrice(int64_t real_pounds);
Fix GridRealPriceFix(int64_t real_pounds);
Fix GridCoalCostPerMWh();

#endif /* GRID_PRICES_H */
