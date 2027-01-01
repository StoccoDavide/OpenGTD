/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_demand.h Electricity demand by era and industry demand (see docs/opengtd/DEMAND.md). */

#ifndef GRID_DEMAND_H
#define GRID_DEMAND_H

#include "../industry_type.h"
#include "grid_fixed.h"

struct Industry;

/** Components of the demand of a town (per inhabitant). */
enum class GridDemandComponent : uint8_t {
	Lighting, ///< Lighting, cooking and basic uses (the 1950 curve).
	Appliances, ///< Household and office appliances.
	Heating, ///< Resistive electric heating, including night storage heaters (winter).
	Cooling, ///< Air conditioning (summer afternoons).
	Vehicles, ///< Electric vehicle charging (evening and night).
	HeatPumps, ///< Heat pumps (winter, flatter than resistive heating).
	End, ///< End marker.
};

/** Climate groups used for the seasonal components (index of the landscape). */
static constexpr uint GRID_DEMAND_CLIMATES = 4;

/* Pure era model: only depends on its arguments (used by the simulation, the GUI and the unit tests). */
uint GridDemandComponentWeight(GridDemandComponent comp, int32_t year, uint month);
uint GridDemandSeasonFactor(GridDemandComponent comp, uint month, uint climate);
uint GridDemandComponentProfile(GridDemandComponent comp, uint hour);
Fix GridDemandCurveAt(int32_t year, uint month, uint hour, uint climate);
Fix GridDemandDailyPeakAt(int32_t year, uint month, uint climate, uint *peak_hour = nullptr);
uint GridIndustryEraFactor(int32_t year, uint month);
uint GridIndustryTypeDemand(IndustryType type);

/* Current date. */
Fix GridDemandCurveNow(uint hour);
Fix GridDemandDailyPeakNow();
void GridBuildDemandLines(std::vector<std::string> &lines);
Fix GridIndustryDemandNow(const Industry *ind);

/* Industries and their power supply. */
static constexpr uint GRID_INDUSTRY_CONNECT_RADIUS = 6; ///< Industries are supplied by the closest substation within this many tiles of the industry.
static constexpr uint16_t GRID_INDUSTRY_FACTOR_MIN = 500; ///< Lowest production factor (permille) caused by the power supply.
static constexpr uint16_t GRID_INDUSTRY_FACTOR_MAX = 2000; ///< Highest production factor (permille) caused by the power supply.
static constexpr uint16_t GRID_INDUSTRY_FACTOR_UP = 25; ///< Monthly production factor increase of a reliably supplied industry (permille).
static constexpr uint16_t GRID_INDUSTRY_FACTOR_DOWN = 20; ///< Monthly production factor decrease of a connected but badly supplied industry (permille).
static constexpr uint16_t GRID_INDUSTRY_FACTOR_DOWN_UNCONNECTED = 5; ///< Monthly production factor decrease of an industry without power (permille).
static constexpr int GRID_INDUSTRY_SUPPLIED = 980; ///< Served share (permille) from which an industry counts as reliably supplied.
static constexpr int GRID_INDUSTRY_UNDERSUPPLIED = 800; ///< Served share (permille) below which a connected industry declines.

uint16_t GridIndustryNextFactor(uint16_t factor, int powered);
uint16_t GridIndustryPowerFactor(const Industry *ind);
uint GridIndustryScaleProduction(const Industry *ind, uint amount);
uint8_t GridIndustryServiceShare(const Industry *ind, uint8_t transported);
void GridBuildIndustryLines(const Industry *ind, std::vector<std::string> &lines);
void GridOnMonthIndustries();

#endif /* GRID_DEMAND_H */
