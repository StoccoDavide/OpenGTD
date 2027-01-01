/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_console.h Console commands of the power grid. */

#ifndef GRID_CONSOLE_H
#define GRID_CONSOLE_H

#include "../object_type.h"
#include "../tile_type.h"
#include "grid_type.h"

enum class ConsoleHookResult : uint8_t;
ConsoleHookResult ConHookGridNoNetwork(bool echo);
void GridRegisterConsoleCommands();
void GridConsoleReport(const std::string &text);
TileIndex GridConsoleBuildNear(TileIndex centre, ObjectType type, uint radius);
std::string GridConsoleConnect(TileIndex from, TileIndex to, GridLineType type = GridLineType::Standard);
void GridPlannerRegisterConsoleCommands();
void GridLineTypesRegisterConsoleCommands();
void GridPlantRegisterConsoleCommands();
void GridCarbonRegisterConsoleCommands();
void GridCarbonConsoleReport();
void GridTestRegisterConsoleCommands();
void GridRegressRegisterConsoleCommands();

#endif /* GRID_CONSOLE_H */
