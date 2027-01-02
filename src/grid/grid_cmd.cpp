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
#include "../industry.h"
#include "grid.h"
#include "grid_cmd.h"
#include "grid_sim.h"
#include "grid_line_types.h"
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
 * Check the length limits of a span of a line type.
 * @param tile_a First end.
 * @param tile_b Second end.
 * @param type Line type.
 * @return Success or an error.
 */
static CommandCost CheckLineTypeLength(TileIndex tile_a, TileIndex tile_b, GridLineType type)
{
	const GridLineTypeSpec &spec = GetGridLineTypeSpec(type);
	if (GetGridSpanDistance(tile_a, tile_b) > spec.max_span) return CommandCostWithParam(STR_ERROR_GRID_LINE_TYPE_SPAN_TOO_LONG, spec.max_span);
	if (type == GridLineType::Cable && GridGetCableRun(tile_a, tile_b) > GRID_CABLE_MAX_RUN) return CommandCostWithParam(STR_ERROR_GRID_CABLE_RUN_TOO_LONG, GRID_CABLE_MAX_RUN);
	return CommandCost();
}

/**
 * Check the public opposition against a line at both ends.
 * Underground cables are not seen, so residents do not object to them.
 * @param tile_a First end.
 * @param tile_b Second end.
 * @param type Line type.
 * @param[out] extra Cost surcharge in permille caused by opposition.
 * @return Success or an error.
 */
static CommandCost CheckLineOpposition(TileIndex tile_a, TileIndex tile_b, GridLineType type, uint &extra)
{
	extra = 0;
	uint weight = GetGridLineTypeSpec(type).opposition;
	if (weight == 0) return CommandCost();
	uint extra_a = 0, extra_b = 0;
	CommandCost ret = GridCheckOpposition(tile_a, extra_a);
	if (ret.Failed()) return ret;
	ret = GridCheckOpposition(tile_b, extra_b);
	if (ret.Failed()) return ret;
	extra = std::max(extra_a, extra_b) * weight / 1000;
	return CommandCost();
}

/**
 * Check the opposition against a new span and compute its build cost including the opposition surcharge.
 * The structures at the ends do not need to exist yet.
 * @param tile_a First end.
 * @param tile_b Second end.
 * @param type Line type.
 * @return The cost of the span or an error.
 */
CommandCost GridGetNewSpanCost(TileIndex tile_a, TileIndex tile_b, GridLineType type)
{
	uint extra = 0;
	CommandCost ret = CheckLineOpposition(tile_a, tile_b, type, extra);
	if (ret.Failed()) return ret;
	Money cost = GridGetLineBuildCost(GetGridSpanDistance(tile_a, tile_b), type);
	return CommandCost(ExpensesType::Construction, cost + cost * extra / 1000);
}

/**
 * Build a power line span between two pylons or substations.
 * @param flags Operation to perform.
 * @param tile_a First structure.
 * @param tile_b Second structure.
 * @param type Line type.
 * @return The cost of this operation or an error.
 */
CommandCost CmdBuildPowerLine(DoCommandFlags flags, TileIndex tile_a, TileIndex tile_b, GridLineType type)
{
	if (!Company::IsValidID(_current_company)) return CMD_ERROR;
	if (!IsValidGridLineType(type)) return CMD_ERROR;
	if (tile_a == tile_b) return CommandCost(STR_ERROR_GRID_LINE_SAME_END);
	CommandCost licence = GridCheckLicence(_current_company);
	if (licence.Failed()) return licence;

	CommandCost ret = CheckLineEndpoint(tile_a);
	if (ret.Failed()) return ret;
	ret = CheckLineEndpoint(tile_b);
	if (ret.Failed()) return ret;

	uint length = GetGridSpanDistance(tile_a, tile_b);
	if (length > GRID_MAX_SPAN_LENGTH) return CommandCost(STR_ERROR_GRID_LINE_TOO_LONG);
	if (FindGridSpan(tile_a, tile_b) != nullptr) return CommandCost(STR_ERROR_ALREADY_BUILT);
	ret = CheckLineTypeLength(tile_a, tile_b, type);
	if (ret.Failed()) return ret;
	if (GetGridSpansAt(tile_a).size() >= GetMaxSpans(tile_a) || GetGridSpansAt(tile_b).size() >= GetMaxSpans(tile_b)) {
		return CommandCost(STR_ERROR_GRID_TOO_MANY_LINES);
	}
	if (!GridSpan::CanAllocateItem()) return CommandCost(STR_ERROR_GRID_TOO_MANY_LINES);

	CommandCost cost = GridGetNewSpanCost(tile_a, tile_b, type);
	if (cost.Failed()) return cost;

	if (flags.Test(DoCommandFlag::Execute)) {
		GridSpan::Create(tile_a, tile_b, _current_company, type);
		GridMarkTopologyDirty();
		MarkWholeScreenDirty();
		InvalidateWindowClassesData(WindowClass::GridOverview);
	}

	return cost;
}

/**
 * Rebuild an existing span as another line type. The company pays the difference of the build costs
 * (plus the opposition surcharge); changing to a cheaper type costs the removal of the old line.
 * @param flags Operation to perform.
 * @param tile_a One end of the span.
 * @param tile_b Other end of the span.
 * @param type New line type.
 * @return The cost of this operation or an error.
 */
CommandCost CmdUpgradePowerLine(DoCommandFlags flags, TileIndex tile_a, TileIndex tile_b, GridLineType type)
{
	if (!Company::IsValidID(_current_company)) return CMD_ERROR;
	if (!IsValidGridLineType(type)) return CMD_ERROR;
	CommandCost licence = GridCheckLicence(_current_company);
	if (licence.Failed()) return licence;
	GridSpan *s = FindGridSpan(tile_a, tile_b);
	if (s == nullptr) return CommandCost(STR_ERROR_GRID_NO_LINE_HERE);
	CommandCost ret = CheckOwnership(s->owner);
	if (ret.Failed()) return ret;
	if (s->line_type == type) return CommandCost(STR_ERROR_GRID_LINE_ALREADY_THIS_TYPE);
	ret = CheckLineTypeLength(s->tile_a, s->tile_b, type);
	if (ret.Failed()) return ret;

	uint extra = 0;
	if (GetGridLineTypeSpec(type).opposition > GetGridLineTypeSpec(s->line_type).opposition) {
		/* A more visible line needs the consent of the residents again. */
		ret = CheckLineOpposition(s->tile_a, s->tile_b, type, extra);
		if (ret.Failed()) return ret;
	}

	uint length = s->GetLength();
	Money new_cost = GridGetLineBuildCost(length, type);
	Money old_cost = GridGetLineBuildCost(length, s->line_type);
	Money cost = new_cost > old_cost ? new_cost - old_cost + new_cost * extra / 1000 : old_cost / 10;

	if (flags.Test(DoCommandFlag::Execute)) {
		s->line_type = type;
		s->temperature = 0;
		GridMarkTopologyDirty();
		MarkWholeScreenDirty();
		InvalidateWindowClassesData(WindowClass::GridOverview);
		SetWindowClassesDirty(WindowClass::GridStructure);
	}
	return CommandCost(ExpensesType::Construction, cost);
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

	Money cost = GridGetLineBuildCost(s->GetLength(), s->line_type) / 10;
	if (flags.Test(DoCommandFlag::Execute)) {
		delete s;
		GridMarkTopologyDirty();
		MarkWholeScreenDirty();
		InvalidateWindowClassesData(WindowClass::GridOverview);
	}
	return CommandCost(ExpensesType::Construction, cost);
}

/**
 * Set the electricity tariff of the current company. Sales and demand follow the new tariff at once;
 * public opposition, town growth and the regulator's price cap judge the monthly average tariff,
 * so a change around the month boundary hides nothing.
 * @param flags Operation to perform.
 * @param percent Tariff in percent of the standard price (50 to 300).
 * @return The cost of this operation or an error.
 */
CommandCost CmdSetGridTariff(DoCommandFlags flags, uint16_t percent)
{
	if (!Company::IsValidID(_current_company)) return CMD_ERROR;
	if (percent < 50 || percent > 300) return CMD_ERROR;
	CommandCost licence = GridCheckLicence(_current_company);
	if (licence.Failed()) return licence;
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
	/* Find the plants from the saved state only: the cached topology is not saved and may be
	 * empty (just loaded or joined) or outdated until the next grid hour. */
	bool any = false;
	std::set<TileIndex> reach = GridSubstationsReachingLoad();
	for (GridPlant *p : GridPlant::Iterate()) {
		if (p->kind != GridPlantKind::Thermal) continue;
		if (p->IsIndustryPlant()) {
			/* The topology rebuild removes these plants and gives the others to the company of their substation. */
			if (!Industry::IsValidID(p->industry) || !GridIsPowerStation(Industry::Get(p->industry))) continue;
		} else if (p->owner != _current_company) {
			continue;
		}
		if (GridFindPlantSubstation(p, &reach) != substation) continue;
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
