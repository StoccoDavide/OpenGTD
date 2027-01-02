/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid.h Public interface of the power grid module, used by hooks in the rest of the game. */

#ifndef GRID_H
#define GRID_H

#include "../command_type.h"
#include "../company_type.h"
#include "../economy_type.h"
#include "../object_type.h"
#include "../tile_type.h"
#include "grid_base.h"

Money GridGetStructureBuildCost(ObjectType type);
enum class GridPriceItem : uint8_t;
GridPriceItem GridGetStructurePriceItem(ObjectType type);
Money GridGetStructureClearCost(ObjectType type);
Money GridGetLineBuildCost(uint length, GridLineType type = GridLineType::Standard);
CommandCost GridCheckStructureBuild(TileIndex tile, ObjectType type);
void GridOnStructureBuilt(TileIndex tile, ObjectType type, Owner owner);
void GridOnStructureRemoved(TileIndex tile, ObjectType type);
void GridChangeOwner(Owner old_owner, Owner new_owner);
void GridCreateMissingObjectPlants();
void GridMarkTopologyDirty();
void InitializeGrid();

bool IsGridLineEndpoint(TileIndex tile);
ObjectType GetGridStructureType(TileIndex tile);
std::vector<GridSpan *> GetGridSpansAt(TileIndex tile);
GridSpan *FindGridSpan(TileIndex a, TileIndex b);
uint GetGridSpanDistance(TileIndex a, TileIndex b);

int GridGetSpanLoadingPercent(const GridSpan *s);
/** Section of a line of the grid overview (the overview window groups its lines by section). */
enum class GridOverviewSection : uint8_t {
	Summary, ///< Key figures at the top (shown as the dashboard in the window).
	Supply, ///< Network, plants, losses, weather, dynamics and demand.
	Money, ///< Tariff, market and ledger.
	Environment, ///< CO2 and its targets.
	Regulator, ///< Regulator, licence and scores.
	End, ///< End marker.
};

void GridBuildOverviewLines(CompanyID company, std::vector<std::string> &lines, std::vector<GridOverviewSection> *sections = nullptr);

uint64_t GridStateHash();

CommandCost GridCheckLicence(CompanyID company);
void GridRevokeLicence(CompanyID company, GridLicence reason);

/* grid_gameover_gui.cpp */
void ShowGridGameOver(GridLicence reason);
void ShowGridGameEnd();
void ShowGridHighScores();

/* intro_gui.cpp */
uint GridTutorialCount();
std::string GridTutorialPath(uint index);
bool GridStartTutorial(uint index);
std::string GridReportMainMenu();

#endif /* GRID_H */
