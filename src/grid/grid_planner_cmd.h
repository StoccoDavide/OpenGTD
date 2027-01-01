/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_planner_cmd.h Command for building a planned power line route. */

#ifndef GRID_PLANNER_CMD_H
#define GRID_PLANNER_CMD_H

#include "../command_type.h"
#include "grid_planner.h"

CommandCost CmdBuildPowerRoute(DoCommandFlags flags, TileIndex from, TileIndex to, GridRouteProfile profile, GridLineType type);

DEF_CMD_TRAIT(Commands::BuildPowerRoute, CmdBuildPowerRoute, CommandFlags({CommandFlag::Auto}), CommandType::LandscapeConstruction)

#endif /* GRID_PLANNER_CMD_H */
