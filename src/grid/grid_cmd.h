/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_cmd.h Commands of the power grid. */

#ifndef GRID_CMD_H
#define GRID_CMD_H

#include "../command_type.h"
#include "grid_type.h"
#include "../town_type.h"

CommandCost GridGetNewSpanCost(TileIndex tile_a, TileIndex tile_b, GridLineType type);

CommandCost CmdBuildPowerLine(DoCommandFlags flags, TileIndex tile_a, TileIndex tile_b, GridLineType type);
CommandCost CmdUpgradePowerLine(DoCommandFlags flags, TileIndex tile_a, TileIndex tile_b, GridLineType type);
CommandCost CmdRemovePowerLine(DoCommandFlags flags, TileIndex tile_a, TileIndex tile_b);

CommandCost CmdSetGridTariff(DoCommandFlags flags, uint16_t percent);
CommandCost CmdSetGovernor(DoCommandFlags flags, TileIndex substation, uint16_t gain, uint8_t delay);
CommandCost CmdSetPhaseShift(DoCommandFlags flags, TileIndex tile_a, TileIndex tile_b, int16_t shift);
CommandCost CmdGridCommunityFund(DoCommandFlags flags, TownID town);

DEF_CMD_TRAIT(Commands::BuildPowerLine, CmdBuildPowerLine, CommandFlags({CommandFlag::Auto}), CommandType::LandscapeConstruction)
DEF_CMD_TRAIT(Commands::UpgradePowerLine, CmdUpgradePowerLine, CommandFlags({CommandFlag::Auto}), CommandType::LandscapeConstruction)
DEF_CMD_TRAIT(Commands::RemovePowerLine, CmdRemovePowerLine, CommandFlags({CommandFlag::Auto}), CommandType::LandscapeConstruction)
DEF_CMD_TRAIT(Commands::SetGovernor, CmdSetGovernor, CommandFlags({}), CommandType::OtherManagement)
DEF_CMD_TRAIT(Commands::SetPhaseShift, CmdSetPhaseShift, CommandFlags({}), CommandType::LandscapeConstruction)
DEF_CMD_TRAIT(Commands::SetGridTariff, CmdSetGridTariff, CommandFlags({}), CommandType::CompanySetting)
DEF_CMD_TRAIT(Commands::GridCommunityFund, CmdGridCommunityFund, CommandFlags({}), CommandType::OtherManagement)

#endif /* GRID_CMD_H */
