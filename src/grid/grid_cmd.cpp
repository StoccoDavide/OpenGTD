/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_cmd.cpp Commands for building and removing power lines. */

#include "../stdafx.h"
#include "../command_func.h"
#include "../company_func.h"
#include "../company_base.h"
#include "../map_func.h"
#include "../tile_map.h"
#include "../viewport_func.h"
#include "../window_func.h"
#include "../economy_func.h"
#include "grid.h"
#include "grid_cmd.h"
#include "grid_sim.h"
#include "grid_prices.h"

#include "../table/strings.h"

#include "../safeguards.h"

/**
 * Check that a tile is a line end point owned by the current company.
 * @param tile Tile to check.
 * @return Success or an error.
 */
static CommandCost CheckLineEndpoint(TileIndex tile)
{
	if (!IsValidTile(tile) || !IsGridLineEndpoint(tile)) return CommandCost(STR_ERROR_GRID_LINE_NEEDS_PYLON);
	return CheckTileOwnership(tile);
}

/**
 * Maximum number of spans that may end at a structure.
 * @param tile Structure tile.
 * @return Maximum span count.
 */
static uint GetMaxSpans(TileIndex tile)
{
	return GetGridStructureType(tile) == OBJECT_SUBSTATION ? GRID_MAX_SUBSTATION_SPANS : GRID_MAX_PYLON_SPANS;
}

/**
 * Build a power line span between two pylons or substations.
 * @param flags Operation to perform.
 * @param tile_a First structure.
 * @param tile_b Second structure.
 * @return The cost of this operation or an error.
 */
CommandCost CmdBuildPowerLine(DoCommandFlags flags, TileIndex tile_a, TileIndex tile_b)
{
	if (!Company::IsValidID(_current_company)) return CMD_ERROR;
	if (tile_a == tile_b) return CommandCost(STR_ERROR_GRID_LINE_SAME_END);

	CommandCost ret = CheckLineEndpoint(tile_a);
	if (ret.Failed()) return ret;
	ret = CheckLineEndpoint(tile_b);
	if (ret.Failed()) return ret;

	uint length = GetGridSpanDistance(tile_a, tile_b);
	if (length > GRID_MAX_SPAN_LENGTH) return CommandCost(STR_ERROR_GRID_LINE_TOO_LONG);
	if (FindGridSpan(tile_a, tile_b) != nullptr) return CommandCost(STR_ERROR_ALREADY_BUILT);
	if (GetGridSpansAt(tile_a).size() >= GetMaxSpans(tile_a) || GetGridSpansAt(tile_b).size() >= GetMaxSpans(tile_b)) {
		return CommandCost(STR_ERROR_GRID_TOO_MANY_LINES);
	}
	if (!GridSpan::CanAllocateItem()) return CommandCost(STR_ERROR_GRID_TOO_MANY_LINES);

	uint extra_a = 0, extra_b = 0;
	ret = GridCheckOpposition(tile_a, extra_a);
	if (ret.Failed()) return ret;
	ret = GridCheckOpposition(tile_b, extra_b);
	if (ret.Failed()) return ret;

	if (flags.Test(DoCommandFlag::Execute)) {
		GridSpan::Create(tile_a, tile_b, _current_company);
		GridMarkTopologyDirty();
		MarkWholeScreenDirty();
		InvalidateWindowClassesData(WindowClass::GridOverview);
	}

	Money cost = GridGetLineBuildCost(length);
	return CommandCost(ExpensesType::Construction, cost + cost * std::max(extra_a, extra_b) / 1000);
}

/**
 * Remove the power line span between two structures.
 * @param flags Operation to perform.
 * @param tile_a First structure.
 * @param tile_b Second structure.
 * @return The cost of this operation or an error.
 */
CommandCost CmdRemovePowerLine(DoCommandFlags flags, TileIndex tile_a, TileIndex tile_b)
{
	GridSpan *s = FindGridSpan(tile_a, tile_b);
	if (s == nullptr) return CommandCost(STR_ERROR_GRID_NO_LINE_HERE);
	if (_current_company != OWNER_DEITY) {
		CommandCost ret = CheckOwnership(s->owner);
		if (ret.Failed()) return ret;
	}

	Money cost = GridGetLineBuildCost(s->GetLength()) / 10;
	if (flags.Test(DoCommandFlag::Execute)) {
		delete s;
		GridMarkTopologyDirty();
		MarkWholeScreenDirty();
		InvalidateWindowClassesData(WindowClass::GridOverview);
	}
	return CommandCost(ExpensesType::Construction, cost);
}

/**
 * Set the electricity tariff of the current company.
 * @param flags Operation to perform.
 * @param percent Tariff in percent of the standard price (50 to 300).
 * @return The cost of this operation or an error.
 */
CommandCost CmdSetGridTariff(DoCommandFlags flags, uint16_t percent)
{
	if (!Company::IsValidID(_current_company)) return CMD_ERROR;
	if (percent < 50 || percent > 300) return CMD_ERROR;
	if (flags.Test(DoCommandFlag::Execute)) {
		GridGetCompanyState(_current_company).tariff = percent;
		InvalidateWindowClassesData(WindowClass::GridOverview);
	}
	return CommandCost();
}

/**
 * Tune the governors of all thermal plants connected to a substation of the current company.
 * @param flags Operation to perform.
 * @param substation Substation tile.
 * @param gain Governor gain in MW per Hz (0 to 400).
 * @param delay Governor delay in tenths of a second (0 to 30).
 * @return The cost of this operation or an error.
 */
CommandCost CmdSetGovernor(DoCommandFlags flags, TileIndex substation, uint16_t gain, uint8_t delay)
{
	if (gain > 400 || delay > 30) return CMD_ERROR;
	if (!IsValidTile(substation) || GetGridStructureType(substation) != OBJECT_SUBSTATION) return CMD_ERROR;
	CommandCost ret = CheckTileOwnership(substation);
	if (ret.Failed()) return ret;
	bool any = false;
	for (GridPlantID id : GridGetBusPlants(substation)) {
		GridPlant *p = GridPlant::Get(id);
		if (p->kind != GridPlantKind::Thermal || p->owner != _current_company) continue;
		any = true;
		if (flags.Test(DoCommandFlag::Execute)) {
			p->gov_gain = FixFromInt(gain);
			p->gov_delay = delay;
		}
	}
	if (!any) return CommandCost(STR_ERROR_GRID_NO_THERMAL_PLANT);
	if (flags.Test(DoCommandFlag::Execute)) SetWindowClassesDirty(WindowClass::GridStructure);
	return CommandCost();
}

/**
 * Install (first use) or adjust a phase-shifting transformer on a span of the current company.
 * @param flags Operation to perform.
 * @param tile_a One end of the span.
 * @param tile_b Other end of the span.
 * @param shift Phase shift in milliradians from tile_a to tile_b (-300 to 300).
 * @return The cost of this operation or an error.
 */
CommandCost CmdSetPhaseShift(DoCommandFlags flags, TileIndex tile_a, TileIndex tile_b, int16_t shift)
{
	if (shift < -300 || shift > 300) return CMD_ERROR;
	GridSpan *s = FindGridSpan(tile_a, tile_b);
	if (s == nullptr) return CommandCost(STR_ERROR_GRID_NO_LINE_HERE);
	CommandCost ret = CheckOwnership(s->owner);
	if (ret.Failed()) return ret;
	CommandCost cost(ExpensesType::Construction);
	if (!s->flags.Test(GridSpanFlag::PhaseShifter)) cost.AddCost(GridCapitalPrice(GridPriceItem::PhaseShifter));
	if (flags.Test(DoCommandFlag::Execute)) {
		s->flags.Set(GridSpanFlag::PhaseShifter);
		s->phase_shift = s->tile_a == tile_a ? shift : -shift;
		GridMarkTopologyDirty();
		SetWindowClassesDirty(WindowClass::GridStructure);
	}
	return cost;
}
