/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_news.h News, alerts and key figures of the local company's grid. */

#ifndef GRID_NEWS_H
#define GRID_NEWS_H

#include "../company_type.h"
#include "../economy_type.h"
#include "../strings_type.h"
#include "../tile_type.h"
#include "../economy_type.h"

/** Counters of the grid news module (client side, not saved; for tests and the console). */
struct GridNewsStats {
	uint32_t trips = 0; ///< Trips of the local company's lines seen.
	uint32_t frequency_events = 0; ///< Load shedding events and collapses of the local company seen.
	uint32_t fault_items = 0; ///< Fault news items shown at once (first fault after a quiet period).
	uint32_t summary_items = 0; ///< Monthly fault summaries.
	uint32_t storms = 0; ///< Storms started anywhere.
	uint32_t storm_items = 0; ///< Storm news items (storms over the local company's lines).
	uint32_t reliability_items = 0; ///< Reliability alerts.
	uint32_t regulator_items = 0; ///< Regulator warnings.
	uint32_t contract_items = 0; ///< Offers and contract results of requests and events shown.
	uint32_t event_items = 0; ///< World events announced (weather, fuel shocks, emission standards).
	uint32_t price_cap_items = 0; ///< Price cap clawback news items.
};

extern GridNewsStats _grid_news_stats;

void GridNewsInitialize();
void GridNewsOnTrip(Owner owner, TileIndex tile, int loading);
void GridNewsOnFrequencyEvent(Owner owner, TileIndex tile, bool collapse);
void GridNewsOnStorm(TileIndex tile, uint radius);
void GridNewsOnMonth();
void GridNewsOnContractOffer(CompanyID company, const std::string &title, int32_t respond_by, TileIndex tile);
void GridNewsOnContractResult(CompanyID company, const std::string &title, Money amount, bool met, TileIndex tile);
void GridNewsOnEmissionFine(CompanyID company, Money amount);
void GridNewsOnGridEvent(EncodedString &&text);
void GridNewsOnPriceCap(Money clawback, uint avg_tariff, uint price_cap);
void GridNewsRegisterConsoleCommands();
void GridBuildKpiLines(CompanyID company, std::vector<std::string> &lines);

#endif /* GRID_NEWS_H */
