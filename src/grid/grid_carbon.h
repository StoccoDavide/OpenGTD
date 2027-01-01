/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_carbon.h Decarbonisation (CO2, carbon price, targets), the reliability regulator and the sandbox scores. */

#ifndef GRID_CARBON_H
#define GRID_CARBON_H

#include "../company_type.h"
#include "../economy_type.h"
#include "grid_type.h"
#include "grid_fixed.h"

struct GridPlant;
struct GridCompanyState;

/* grid_carbon.cpp */
static constexpr Fix GRID_CO2_COAL = FixFromInt(1); ///< CO2 intensity of coal fired generation (t/MWh).
static constexpr Fix GRID_CO2_OIL = FixFromRatio(80, 100); ///< CO2 intensity of oil fired generation (t/MWh).
static constexpr Fix GRID_CO2_GAS = FixFromRatio(45, 100); ///< CO2 intensity of gas fired generation (t/MWh).

/** A CO2 intensity target of all companies. */
struct GridCarbonTarget {
	int32_t announce; ///< Year the target is announced (January).
	int32_t deadline; ///< Year the target is checked (January, over the 12 months before).
	uint16_t intensity; ///< Highest allowed CO2 intensity of the generation, kg per MWh.
};

Fix GridPlantCO2Intensity(GridPlantKind kind);
bool GridPlantIsStorage(GridPlantKind kind);
uint GridCarbonPricePermille(int32_t year, uint month);
Fix GridCarbonPrice();
const GridCarbonTarget *GridCarbonTargetAt(uint index);
const GridCarbonTarget *GridCurrentCarbonTarget();
void GridAccountEmissions(const GridPlant *p, Fix mwh);
bool GridCompanyCarbonIntensity(const GridCompanyState &cs, uint months, Fix &co2, Fix &generation);
void GridOnMonthCarbon();
void GridBuildCarbonLines(CompanyID company, std::vector<std::string> &lines);

/* grid_regulator.cpp */
uint GridRegulatorSaidiTarget(int32_t year, uint month);
uint GridRegulatorEventsAllowed(int32_t year);
Fix GridRegulatorAmount(Fix revenue, uint saidi, uint saidi_target, uint events, uint events_allowed);
void GridOnMonthRegulator();
void GridBuildRegulatorLines(CompanyID company, std::vector<std::string> &lines);

/** Sandbox scores of a company. */
struct GridCompanyScores {
	Money value = 0; ///< Company value.
	uint reliability = 1000; ///< Served share of the demand over the last 12 months, permille.
	uint32_t population = 0; ///< Population of the supplied towns at the end of the last month.
	int32_t growth = 0; ///< Growth of the supplied population over the last 12 months.
};

GridCompanyScores GridGetCompanyScores(CompanyID company);
void GridOnMonthScores();
void GridBuildScoreLines(CompanyID company, std::vector<std::string> &lines);

#endif /* GRID_CARBON_H */
