/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_interconnector.h Interconnectors to the neighbouring grids beyond the map edges.
 *
 * An interconnector is a converter station built onto a substation near the map edge. It links
 * the company's grid with a very large neighbouring grid that buys and sells energy at a market
 * price varying by hour, season and year, up to the capacity of the interconnector.
 */

#ifndef GRID_INTERCONNECTOR_H
#define GRID_INTERCONNECTOR_H

#include "../command_type.h"
#include "../company_type.h"
#include "../economy_type.h"
#include "../tile_type.h"
#include "grid_fixed.h"

static constexpr uint GRID_INTERCONNECTOR_EDGE_DISTANCE = 6; ///< An interconnector substation must be within this many tiles of the map edge.
static constexpr uint8_t GRID_INTERCONNECTOR_MAX_LEVEL = 3; ///< Highest upgrade level of an interconnector.

/** An interconnector at a substation. */
struct GridInterconnector {
	TileIndex tile = INVALID_TILE; ///< Substation tile.
	Owner owner = INVALID_OWNER; ///< Owner.
	uint8_t level = 0; ///< Upgrade level, 1 to #GRID_INTERCONNECTOR_MAX_LEVEL.
	Fix flow = 0; ///< Power of the last hour in MW, positive when importing (derived, not saved).
	Fix price = 0; ///< Market price of the last hour in money units per MWh (derived, not saved).
	Fix bill_price = 0; ///< Price paid or earned per MWh in the last hour: the market price, imports with the scarcity factor (derived, not saved).
	Fix pre_flow = 0; ///< Power before the disturbances of the last hour, for the swing dynamics (derived, not saved).
};

extern std::map<TileIndex, GridInterconnector> _grid_interconnectors;

Fix GridInterconnectorCapacity(uint8_t level);
Money GridInterconnectorBuildCost(uint8_t from_level, uint8_t to_level);
Fix GridMarketPrice(uint hour);
Fix GridThermalMarginalCost();
Fix GridInterconnectorCapacityAt(TileIndex tile, Owner owner);
Fix GridImportScarcityPermille(Fix import, Fix load);
Fix GridImportPrice(Fix price, Fix trade, Fix load);
void GridInterconnectorSetFlow(TileIndex tile, Fix flow, Fix price, Fix bill_price);
void GridInterconnectorsAccountHour();
Fix GridInterconnectorsMaintenance(Owner owner);
void GridInterconnectorsOnStructureRemoved(TileIndex tile);
void GridInterconnectorsChangeOwner(Owner old_owner, Owner new_owner);
TileIndex GridInterconnectorEdgeTile(TileIndex tile);
void GridBuildInterconnectorLines(TileIndex tile, std::vector<std::string> &lines);

CommandCost CmdSetInterconnector(DoCommandFlags flags, TileIndex tile, uint8_t level);

DEF_CMD_TRAIT(Commands::SetInterconnector, CmdSetInterconnector, CommandFlags({}), CommandType::LandscapeConstruction)

#endif /* GRID_INTERCONNECTOR_H */
