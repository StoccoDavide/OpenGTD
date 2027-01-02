/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_gui.h GUI functions of the power grid. */

#ifndef GRID_GUI_H
#define GRID_GUI_H

#include "../command_type.h"
#include "../object_type.h"
#include "../gfx_type.h"
#include "../viewport_type.h"
#include "../window_type.h"
#include "grid_type.h"
#include "grid_fixed.h"

/** What the grid overlay in the main viewport shows. */
enum class GridOverlayMode : uint8_t {
	Off, ///< Nothing (wires hidden).
	Wires, ///< Wires in neutral colour.
	Loading, ///< Wires coloured by loading.
	Stability, ///< Substations coloured by dynamic stability.
	PhaseAngle, ///< Buses coloured by voltage phase angle, arrows for the flow direction.
	End, ///< End marker.
};

extern GridOverlayMode _grid_overlay_mode;

struct Window;
struct Viewport;

Window *ShowGridToolbar();
void ShowGridOverviewWindow();
void ShowGridPlannerWindow(TileIndex from, TileIndex to);
void ShowGridStructureWindow(TileIndex tile);
void ShowGridPlantPicker();
bool GridReportPlantPicker();
bool GridSelectPickerPlant(GridPlantType type);
void DrawGridViewportOverlay(const Viewport &vp, const DrawPixelInfo *dpi);
void ViewportAddGridWires(const DrawPixelInfo *dpi);
struct TileInfo;
void DrawGridStructureTile(const TileInfo *ti, ObjectType type);

/* grid_line_draw.cpp */
void ViewportPrepareGridDraw();
void DrawGridLineStructureTile(const TileInfo *ti, ObjectType type);
void GridGuiOnStep();

/* grid_probe_gui.cpp */

/** What the probe tool measures for a clicked tile. */
struct GridProbeTarget {
	int bus = -1; ///< Bus index in #_grid_probe, or -1.
	int branch = -1; ///< Branch index in #_grid_probe (for lines and pass-through pylons), or -1.
	GridSpanID span = GridSpanID::Invalid(); ///< Span under the cursor, if any.
	GridPlantID plant = GridPlantID::Invalid(); ///< Plant on the tile, if any.
};

int64_t GridAngleDeciDegrees(Fix theta);
const GridSpan *GridFindSpanOverTile(TileIndex tile);
GridProbeTarget GridResolveProbeTarget(TileIndex tile);
void GridBuildProbeLines(TileIndex tile, std::vector<std::string> &lines);
void ShowGridProbeWindow(TileIndex tile);
void GridProbeHover(Window *w);
void DrawGridPhaseOverlay(const Viewport &vp, const DrawPixelInfo *dpi);

void CcGridBuildPylonForLine(Commands cmd, const CommandCost &result, TileIndex tile, ObjectType type, uint8_t view);
void CcGridBuildLine(Commands cmd, const CommandCost &result, TileIndex tile_a, TileIndex tile_b, GridLineType type);

#endif /* GRID_GUI_H */
