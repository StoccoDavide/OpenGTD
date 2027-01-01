/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_gui.cpp GUI of the power grid: construction toolbar, viewport overlay and info windows. */

#include "../stdafx.h"
#include "../window_gui.h"
#include "../window_func.h"
#include "../viewport_func.h"
#include "../tilehighlight_func.h"
#include "../command_func.h"
#include "../company_func.h"
#include "../company_base.h"
#include "../object_cmd.h"
#include "../road_cmd.h"
#include "../terraform_gui.h"
#include "../object_map.h"
#include "../object_base.h"
#include "../landscape.h"
#include "../zoom_func.h"
#include "../gfx_func.h"
#include "../strings_func.h"
#include "../sound_func.h"
#include "../error.h"
#include "../hotkeys.h"
#include "../timer/timer_game_tick.h"
#include "../widgets/grid_widget.h"
#include "grid.h"
#include "grid_cmd.h"
#include "grid_sim.h"
#include "grid_gui.h"
#include "grid_planner.h"
#include "grid_planner_cmd.h"
#include "../core/backup_type.hpp"
#include "grid_sim.h"
#include "../newgrf_object.h"

#include "../table/strings.h"
#include "../table/sprites.h"

#include "../safeguards.h"

/** Current overlay mode of the main viewport (client side only). */
GridOverlayMode _grid_overlay_mode = GridOverlayMode::Wires;

/** First end of the line currently being drawn with the line tool (client side only). */
static TileIndex _grid_line_start = INVALID_TILE;
/** Whether the line tool is active (client side only). */
static bool _grid_line_tool_active = false;

static constexpr int GRID_WIRE_HEIGHT = 52; ///< Height above ground at which wires hang from a pylon, in world pixels.
static constexpr int GRID_SUBSTATION_WIRE_HEIGHT = 14; ///< Height above ground at which wires attach to a substation.

/**
 * Project a point above a tile centre to window coordinates of a viewport.
 * @param vp Viewport.
 * @param tile Tile.
 * @param height Height above the highest corner of the tile, in world pixels.
 * @return Window coordinates.
 */
static Point GridProject(const Viewport &vp, TileIndex tile, int height)
{
	int x = TileX(tile) * TILE_SIZE + TILE_SIZE / 2;
	int y = TileY(tile) * TILE_SIZE + TILE_SIZE / 2;
	int z = GetTileMaxPixelZ(tile) + height;
	Point p = RemapCoords(x, y, z);
	p.x = UnScaleByZoom(p.x - vp.virtual_left, vp.zoom) + vp.left;
	p.y = UnScaleByZoom(p.y - vp.virtual_top, vp.zoom) + vp.top;
	return p;
}

/**
 * Scale a length in world pixels to window pixels.
 * @param vp Viewport.
 * @param len Length in world pixels.
 * @return Length in window pixels, at least 1.
 */
static int GridScreenLen(const Viewport &vp, int len)
{
	return std::max(1, UnScaleByZoom(len * static_cast<int>(ZOOM_BASE), vp.zoom));
}

/**
 * Height at which wires attach to a structure.
 * @param tile Structure tile.
 * @return Height in world pixels.
 */
static int GridWireHeight(TileIndex tile)
{
	return GetGridStructureType(tile) == OBJECT_SUBSTATION ? GRID_SUBSTATION_WIRE_HEIGHT : GRID_WIRE_HEIGHT;
}

/**
 * Whether a line between two points may be visible in the drawing area.
 * @param a First point.
 * @param b Second point.
 * @param dpi Drawing area.
 * @param margin Extra margin.
 * @return True if possibly visible.
 */
static bool GridIsVisible(Point a, Point b, const DrawPixelInfo *dpi, int margin)
{
	int left = dpi->left - margin, right = dpi->left + dpi->width + margin;
	int top = dpi->top - margin, bottom = dpi->top + dpi->height + margin;
	return !((a.x < left && b.x < left) || (a.x > right && b.x > right) || (a.y < top && b.y < top) || (a.y > bottom && b.y > bottom));
}

/**
 * Colour of a span in the current overlay mode.
 * @param s Span.
 * @return Colour.
 */
static PixelColour GridSpanColour(const GridSpan *s)
{
	if (!s->IsInService()) return GetColourGradient(Colours::Red, Shade::Normal);
	if (_grid_overlay_mode != GridOverlayMode::Loading) return GetColourGradient(Colours::Grey, Shade::Darkest);

	int percent = GridGetSpanLoadingPercent(s);
	if (percent < 50) return GetColourGradient(Colours::Green, Shade::Light);
	if (percent < 80) return GetColourGradient(Colours::Yellow, Shade::Normal);
	if (percent < 100) return GetColourGradient(Colours::Orange, Shade::Normal);
	return GetColourGradient(Colours::Red, Shade::Lighter);
}

/**
 * Draw a wind turbine procedurally (no sprite exists in the base set).
 * @param vp Viewport.
 * @param tile Tile of the turbine.
 */
static void DrawGridWindTurbine(const Viewport &vp, TileIndex tile)
{
	Point base = GridProject(vp, tile, 0);
	Point hub = GridProject(vp, tile, 48);
	PixelColour white = GetColourGradient(Colours::White, Shade::Normal);
	PixelColour grey = GetColourGradient(Colours::Grey, Shade::Light);
	GfxDrawLine(base.x, base.y, hub.x, hub.y, grey, GridScreenLen(vp, 2));

	/* Rotating blades: three blades, 120 degrees apart. */
	static const int8_t blade_dx[12] = { 0, 9, 16, 18, 16, 9, 0, -9, -16, -18, -16, -9 };
	static const int8_t blade_dy[12] = { -18, -16, -9, 0, 9, 16, 18, 16, 9, 0, -9, -16 };
	uint phase = (TimerGameTick::counter / 4 + tile.base()) % 12;
	for (uint i = 0; i < 3; i++) {
		uint k = (phase + i * 4) % 12;
		int dx = blade_dx[k] * GridScreenLen(vp, 16) / 16;
		int dy = blade_dy[k] * GridScreenLen(vp, 16) / 16;
		GfxDrawLine(hub.x, hub.y, hub.x + dx, hub.y + dy, white, std::max(1, GridScreenLen(vp, 1)));
	}
}

/**
 * Draw a solar farm procedurally: rows of dark blue panels.
 * @param vp Viewport.
 * @param tile Tile of the farm.
 */
static void DrawGridSolarFarm(const Viewport &vp, TileIndex tile)
{
	PixelColour panel = GetColourGradient(Colours::DarkBlue, Shade::Dark);
	PixelColour frame = GetColourGradient(Colours::Grey, Shade::Lighter);
	int x0 = TileX(tile) * TILE_SIZE, y0 = TileY(tile) * TILE_SIZE;
	int z = GetTileMaxPixelZ(tile);
	for (int row = 0; row < 3; row++) {
		int y = y0 + 3 + row * 5;
		Point a = RemapCoords(x0 + 2, y, z + 3);
		Point b = RemapCoords(x0 + 14, y, z + 3);
		Point c = RemapCoords(x0 + 14, y + 3, z + 1);
		Point d = RemapCoords(x0 + 2, y + 3, z + 1);
		std::vector<Point> poly;
		for (Point p : { a, b, c, d }) {
			p.x = UnScaleByZoom(p.x - vp.virtual_left, vp.zoom) + vp.left;
			p.y = UnScaleByZoom(p.y - vp.virtual_top, vp.zoom) + vp.top;
			poly.push_back(p);
		}
		GfxFillPolygon(poly, panel);
		GfxDrawLine(poly[0].x, poly[0].y, poly[1].x, poly[1].y, frame);
	}
}

/**
 * Draw a battery container procedurally.
 * @param vp Viewport.
 * @param tile Tile of the battery.
 */
static void DrawGridBattery(const Viewport &vp, TileIndex tile)
{
	PixelColour body = GetColourGradient(Colours::White, Shade::Dark);
	PixelColour top = GetColourGradient(Colours::White, Shade::Lightest);
	PixelColour mark = GetColourGradient(Colours::Green, Shade::Normal);
	int x0 = TileX(tile) * TILE_SIZE, y0 = TileY(tile) * TILE_SIZE;
	int z = GetTileMaxPixelZ(tile);
	auto proj = [&](int x, int y, int h) {
		Point p = RemapCoords(x0 + x, y0 + y, z + h);
		p.x = UnScaleByZoom(p.x - vp.virtual_left, vp.zoom) + vp.left;
		p.y = UnScaleByZoom(p.y - vp.virtual_top, vp.zoom) + vp.top;
		return p;
	};
	for (int row = 0; row < 2; row++) {
		int y = 2 + row * 7;
		/* Front (south-west) face and top of a box 12 x 5 x 7. */
		GfxFillPolygon(std::array<Point, 4>{ proj(2, y + 5, 0), proj(14, y + 5, 0), proj(14, y + 5, 7), proj(2, y + 5, 7) }, body);
		GfxFillPolygon(std::array<Point, 4>{ proj(14, y, 0), proj(14, y + 5, 0), proj(14, y + 5, 7), proj(14, y, 7) }, body);
		GfxFillPolygon(std::array<Point, 4>{ proj(2, y, 7), proj(14, y, 7), proj(14, y + 5, 7), proj(2, y + 5, 7) }, top);
		Point m1 = proj(6, y + 5, 4), m2 = proj(10, y + 5, 4);
		GfxDrawLine(m1.x, m1.y, m2.x, m2.y, mark);
	}
}

static void DrawGridPlannerPreview(const Viewport &vp, const DrawPixelInfo *dpi);

/**
 * Draw the power grid overlay (wires and procedural structures) into a viewport.
 * Called from ViewportDoDraw after all sprites have been drawn.
 * @param vp Viewport being drawn.
 * @param dpi Drawing area in window coordinates.
 */
void DrawGridViewportOverlay(const Viewport &vp, const DrawPixelInfo *dpi)
{
	if (_grid_overlay_mode == GridOverlayMode::Off) return;

	int margin = GridScreenLen(vp, 64);

	/* Procedural structures. */
	for (const Object *o : Object::Iterate()) {
		if (o->type != OBJECT_WIND_TURBINE && o->type != OBJECT_SOLAR_FARM && o->type != OBJECT_BATTERY) continue;
		Point p = GridProject(vp, o->location.tile, 0);
		if (!GridIsVisible(p, p, dpi, margin)) continue;
		switch (o->type) {
			case OBJECT_WIND_TURBINE: DrawGridWindTurbine(vp, o->location.tile); break;
			case OBJECT_SOLAR_FARM: DrawGridSolarFarm(vp, o->location.tile); break;
			case OBJECT_BATTERY: DrawGridBattery(vp, o->location.tile); break;
			default: break;
		}
	}

	/* Wires with a little sag in the middle. */
	int width = std::max(1, GridScreenLen(vp, 1));
	for (const GridSpan *s : GridSpan::Iterate()) {
		Point a = GridProject(vp, s->tile_a, GridWireHeight(s->tile_a));
		Point b = GridProject(vp, s->tile_b, GridWireHeight(s->tile_b));
		if (!GridIsVisible(a, b, dpi, margin)) continue;
		Point mid = { (a.x + b.x) / 2, (a.y + b.y) / 2 + GridScreenLen(vp, 2 + static_cast<int>(s->GetLength()) / 2) };
		PixelColour colour = GridSpanColour(s);
		int dash = s->IsInService() ? 0 : 3;
		GfxDrawLine(a.x, a.y, mid.x, mid.y, colour, width, dash);
		GfxDrawLine(mid.x, mid.y, b.x, b.y, colour, width, dash);
	}

	/* Stability overlay: a square at every bus of the last dynamic events. */
	if (_grid_overlay_mode == GridOverlayMode::Stability) {
		for (const auto &[tile, st] : _grid_stability) {
			if (GetGridStructureType(tile) == INVALID_OBJECT_TYPE) continue;
			Point p = GridProject(vp, tile, 20);
			if (!GridIsVisible(p, p, dpi, margin)) continue;
			Colours c = Colours::Green;
			if (st.unstable) {
				c = Colours::Red;
			} else if (st.damping < FixFromRatio(5, 100) || st.nadir < FixFromRatio(-5, 10)) {
				c = Colours::Orange;
			} else if (st.damping < FixFromRatio(15, 100)) {
				c = Colours::Yellow;
			}
			/* Size grows with the angle swing of the bus. */
			int size = GridScreenLen(vp, 3 + static_cast<int>(std::min<int64_t>(8, FixToInt(st.angle_dev * 20))));
			GfxFillRect(p.x - size, p.y - size, p.x + size, p.y + size, GetColourGradient(c, Shade::Normal));
			GfxDrawLine(p.x - size, p.y - size, p.x + size, p.y - size, GetColourGradient(Colours::Grey, Shade::Darkest));
		}
	}

	if (_grid_overlay_mode == GridOverlayMode::PhaseAngle) DrawGridPhaseOverlay(vp, dpi);

	DrawGridPlannerPreview(vp, dpi);

	/* Rubber band of the line tool. */
	if (_grid_line_tool_active && _grid_line_start != INVALID_TILE && IsGridLineEndpoint(_grid_line_start) && _thd.pos.x >= 0 && _thd.pos.y >= 0) {
		TileIndex cursor = TileVirtXY(_thd.pos.x, _thd.pos.y);
		if (IsValidTile(cursor)) {
			Point a = GridProject(vp, _grid_line_start, GridWireHeight(_grid_line_start));
			Point b = GridProject(vp, cursor, GRID_WIRE_HEIGHT);
			bool ok = GetGridSpanDistance(_grid_line_start, cursor) <= GRID_MAX_SPAN_LENGTH;
			GfxDrawLine(a.x, a.y, b.x, b.y, GetColourGradient(ok ? Colours::White : Colours::Red, Shade::Lighter), width, 2);
		}
	}
}

/**
 * Callback after building a pylon with the line tool: connect it to the previous structure.
 * @param result Result of the build.
 * @param tile Tile of the new pylon.
 */
void CcGridBuildPylonForLine(Commands, const CommandCost &result, TileIndex tile, ObjectType, uint8_t)
{
	if (result.Failed()) return;
	if (_settings_client.sound.confirm) SndPlayTileFx(SND_1F_CONSTRUCTION_OTHER, tile);
	if (_grid_line_start != INVALID_TILE && _grid_line_start != tile) {
		Command<Commands::BuildPowerLine>::Post(STR_ERROR_GRID_CAN_T_BUILD_LINE, CcGridBuildLine, _grid_line_start, tile);
	} else {
		_grid_line_start = tile;
	}
}

/**
 * Callback after building a span: continue drawing from the new end.
 * @param result Result of the build.
 * @param tile_b The new end of the polyline.
 */
void CcGridBuildLine(Commands, const CommandCost &result, TileIndex, TileIndex tile_b)
{
	if (result.Failed()) return;
	if (_settings_client.sound.confirm) SndPlayTileFx(SND_1F_CONSTRUCTION_OTHER, tile_b);
	_grid_line_start = tile_b;
}

/** Power grid construction toolbar. */
struct GridToolbarWindow : Window {
	WidgetID last_user_action = INVALID_WIDGET; ///< Last started user action.
	TileIndex last_cursor_tile = INVALID_TILE; ///< Tile under the cursor at the last mouse loop, for the rubber band.

	GridToolbarWindow(WindowDesc &desc, WindowNumber window_number) : Window(desc)
	{
		this->InitNested(window_number);
	}

	void Close(int data = 0) override
	{
		_grid_line_tool_active = false;
		_grid_line_start = INVALID_TILE;
		this->Window::Close(data);
	}

	void OnClick([[maybe_unused]] Point pt, WidgetID widget, [[maybe_unused]] int click_count) override
	{
		switch (widget) {
			case WID_GRT_PYLON:
			case WID_GRT_SUBSTATION:
			case WID_GRT_WIND:
			case WID_GRT_SOLAR:
			case WID_GRT_BATTERY:
				HandlePlacePushButton(this, widget, SPR_CURSOR_TRANSMITTER, HT_RECT);
				this->last_user_action = widget;
				break;

			case WID_GRT_LINE:
			case WID_GRT_REMOVE_LINE:
				if (HandlePlacePushButton(this, widget, SPR_CURSOR_TRANSMITTER, HT_RECT)) {
					_grid_line_tool_active = true;
					_grid_line_start = INVALID_TILE;
				}
				this->last_user_action = widget;
				break;

			case WID_GRT_DEMOLISH:
				HandlePlacePushButton(this, widget, ANIMCURSOR_DEMOLISH, HT_RECT | HT_DIAGONAL);
				this->last_user_action = widget;
				break;

			case WID_GRT_PLANNER:
				if (HandlePlacePushButton(this, widget, SPR_CURSOR_TRANSMITTER, HT_RECT)) {
					_grid_line_tool_active = true;
					_grid_line_start = INVALID_TILE;
				}
				this->last_user_action = widget;
				break;

			case WID_GRT_OVERLAY:
				_grid_overlay_mode = static_cast<GridOverlayMode>((to_underlying(_grid_overlay_mode) + 1) % to_underlying(GridOverlayMode::End));
				this->SetWidgetDirty(WID_GRT_OVERLAY);
				MarkWholeScreenDirty();
				break;

			case WID_GRT_OVERVIEW:
				ShowGridOverviewWindow();
				break;

			case WID_GRT_PROBE:
				HandlePlacePushButton(this, widget, SPR_CURSOR_QUERY, HT_RECT);
				this->last_user_action = widget;
				break;

			default: break;
		}
	}

	std::string GetWidgetString(WidgetID widget, StringID stringid) const override
	{
		if (widget == WID_GRT_OVERLAY && _grid_overlay_mode == GridOverlayMode::PhaseAngle) return GetString(STR_GRID_TOOLBAR_OVERLAY_PHASE);
		if (widget == WID_GRT_OVERLAY) return GetString(STR_GRID_TOOLBAR_OVERLAY_OFF + to_underlying(_grid_overlay_mode));
		return this->Window::GetWidgetString(widget, stringid);
	}

	void OnPlaceObject([[maybe_unused]] Point pt, TileIndex tile) override
	{
		switch (this->last_user_action) {
			case WID_GRT_PYLON:
				Command<Commands::BuildObject>::Post(STR_ERROR_GRID_CAN_T_BUILD_HERE, CcPlaySound_CONSTRUCTION_OTHER, tile, OBJECT_PYLON, 0);
				break;
			case WID_GRT_SUBSTATION:
				Command<Commands::BuildObject>::Post(STR_ERROR_GRID_CAN_T_BUILD_HERE, CcPlaySound_CONSTRUCTION_OTHER, tile, OBJECT_SUBSTATION, 0);
				break;
			case WID_GRT_WIND:
				Command<Commands::BuildObject>::Post(STR_ERROR_GRID_CAN_T_BUILD_HERE, CcPlaySound_CONSTRUCTION_OTHER, tile, OBJECT_WIND_TURBINE, 0);
				break;
			case WID_GRT_SOLAR:
				Command<Commands::BuildObject>::Post(STR_ERROR_GRID_CAN_T_BUILD_HERE, CcPlaySound_CONSTRUCTION_OTHER, tile, OBJECT_SOLAR_FARM, 0);
				break;
			case WID_GRT_BATTERY:
				Command<Commands::BuildObject>::Post(STR_ERROR_GRID_CAN_T_BUILD_HERE, CcPlaySound_CONSTRUCTION_OTHER, tile, OBJECT_BATTERY, 0);
				break;

			case WID_GRT_LINE:
				if (IsGridLineEndpoint(tile)) {
					if (_grid_line_start == INVALID_TILE || !IsGridLineEndpoint(_grid_line_start)) {
						_grid_line_start = tile;
					} else if (_grid_line_start != tile) {
						Command<Commands::BuildPowerLine>::Post(STR_ERROR_GRID_CAN_T_BUILD_LINE, CcGridBuildLine, _grid_line_start, tile);
					}
				} else {
					/* Empty land: build a pylon and connect it to the previous structure. */
					if (_grid_line_start != INVALID_TILE && GetGridSpanDistance(_grid_line_start, tile) > GRID_MAX_SPAN_LENGTH) {
						ShowErrorMessage(GetEncodedString(STR_ERROR_GRID_CAN_T_BUILD_LINE), GetEncodedString(STR_ERROR_GRID_LINE_TOO_LONG), WarningLevel::Info);
						break;
					}
					Command<Commands::BuildObject>::Post(STR_ERROR_GRID_CAN_T_BUILD_HERE, CcGridBuildPylonForLine, tile, OBJECT_PYLON, 0);
				}
				MarkWholeScreenDirty();
				break;

			case WID_GRT_REMOVE_LINE:
				if (!IsGridLineEndpoint(tile)) break;
				if (_grid_line_start == INVALID_TILE || !IsGridLineEndpoint(_grid_line_start)) {
					_grid_line_start = tile;
				} else {
					Command<Commands::RemovePowerLine>::Post(STR_ERROR_GRID_CAN_T_REMOVE_LINE, CcPlaySound_CONSTRUCTION_OTHER, _grid_line_start, tile);
					_grid_line_start = INVALID_TILE;
				}
				MarkWholeScreenDirty();
				break;

			case WID_GRT_DEMOLISH:
				PlaceProc_DemolishArea(tile);
				break;

			case WID_GRT_PROBE:
				ShowGridProbeWindow(tile);
				break;

			case WID_GRT_PLANNER:
				if (GetGridStructureType(tile) != OBJECT_SUBSTATION) {
					ShowErrorMessage(GetEncodedString(STR_ERROR_GRID_CAN_T_BUILD_LINE), GetEncodedString(STR_ERROR_GRID_ROUTE_NEEDS_SUBSTATIONS), WarningLevel::Info);
					break;
				}
				if (_grid_line_start == INVALID_TILE || GetGridStructureType(_grid_line_start) != OBJECT_SUBSTATION) {
					_grid_line_start = tile;
				} else if (_grid_line_start != tile) {
					ShowGridPlannerWindow(_grid_line_start, tile);
					_grid_line_start = INVALID_TILE;
				}
				MarkWholeScreenDirty();
				break;

			default: NOT_REACHED();
		}
	}

	void OnPlaceDrag(ViewportPlaceMethod select_method, [[maybe_unused]] ViewportDragDropSelectionProcess select_proc, Point pt) override
	{
		VpSelectTilesWithMethod(pt.x, pt.y, select_method);
	}

	void OnPlaceMouseUp([[maybe_unused]] ViewportPlaceMethod select_method, ViewportDragDropSelectionProcess select_proc, Point pt, TileIndex start_tile, TileIndex end_tile) override
	{
		if (pt.x == -1) return;
		if (select_proc == DDSP_DEMOLISH_AREA) GUIPlaceProcDragXY(select_proc, start_tile, end_tile);
	}

	void OnPlaceObjectAbort() override
	{
		_grid_line_tool_active = false;
		_grid_line_start = INVALID_TILE;
		this->RaiseButtons();
		MarkWholeScreenDirty();
	}

	void OnMouseLoop() override
	{
		if (this->last_user_action == WID_GRT_PROBE && this->IsWidgetLowered(WID_GRT_PROBE)) GridProbeHover(this);
		if (!_grid_line_tool_active || _grid_line_start == INVALID_TILE) return;
		TileIndex cursor = (_thd.pos.x >= 0 && _thd.pos.y >= 0) ? TileVirtXY(_thd.pos.x, _thd.pos.y) : INVALID_TILE;
		if (cursor != this->last_cursor_tile) {
			this->last_cursor_tile = cursor;
			MarkWholeScreenDirty();
		}
	}

	/**
	 * Handler for global hotkeys of the grid toolbar.
	 * @param hotkey Hotkey.
	 * @return EventState::Handled if hotkey was accepted.
	 */
	static EventState GridToolbarGlobalHotkeys(int hotkey)
	{
		if (_game_mode != GameMode::Normal) return EventState::NotHandled;
		Window *w = ShowGridToolbar();
		if (w == nullptr) return EventState::NotHandled;
		return w->OnHotkey(hotkey);
	}

	static inline HotkeyList hotkeys{"powergrid", {
		Hotkey('1', "pylon", WID_GRT_PYLON),
		Hotkey('2', "substation", WID_GRT_SUBSTATION),
		Hotkey('3', "line", WID_GRT_LINE),
		Hotkey('4', "removeline", WID_GRT_REMOVE_LINE),
		Hotkey('5', "wind", WID_GRT_WIND),
		Hotkey('6', "solar", WID_GRT_SOLAR),
		Hotkey('7', "battery", WID_GRT_BATTERY),
		Hotkey('8', "planner", WID_GRT_PLANNER),
		Hotkey('9', "probe", WID_GRT_PROBE),
		Hotkey('D', "demolish", WID_GRT_DEMOLISH),
		Hotkey('O', "overlay", WID_GRT_OVERLAY),
		Hotkey('G' | WKC_GLOBAL_HOTKEY | WKC_SHIFT, "overview", WID_GRT_OVERVIEW),
	}, GridToolbarGlobalHotkeys};
};

static constexpr std::initializer_list<NWidgetPart> _nested_grid_toolbar_widgets = {
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_CLOSEBOX, Colours::DarkGreen),
		NWidget(WWT_CAPTION, Colours::DarkGreen, WID_GRT_CAPTION), SetStringTip(STR_GRID_TOOLBAR_CAPTION, STR_TOOLTIP_WINDOW_TITLE_DRAG_THIS),
		NWidget(WWT_STICKYBOX, Colours::DarkGreen),
	EndContainer(),
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_TEXTBTN, Colours::DarkGreen, WID_GRT_PYLON), SetFill(0, 1), SetStringTip(STR_GRID_TOOLBAR_PYLON, STR_GRID_TOOLBAR_PYLON_TOOLTIP),
		NWidget(WWT_TEXTBTN, Colours::DarkGreen, WID_GRT_SUBSTATION), SetFill(0, 1), SetStringTip(STR_GRID_TOOLBAR_SUBSTATION, STR_GRID_TOOLBAR_SUBSTATION_TOOLTIP),
		NWidget(WWT_TEXTBTN, Colours::DarkGreen, WID_GRT_LINE), SetFill(0, 1), SetStringTip(STR_GRID_TOOLBAR_LINE, STR_GRID_TOOLBAR_LINE_TOOLTIP),
		NWidget(WWT_TEXTBTN, Colours::DarkGreen, WID_GRT_REMOVE_LINE), SetFill(0, 1), SetStringTip(STR_GRID_TOOLBAR_REMOVE_LINE, STR_GRID_TOOLBAR_REMOVE_LINE_TOOLTIP),
		NWidget(WWT_TEXTBTN, Colours::DarkGreen, WID_GRT_WIND), SetFill(0, 1), SetStringTip(STR_GRID_TOOLBAR_WIND, STR_GRID_TOOLBAR_WIND_TOOLTIP),
		NWidget(WWT_TEXTBTN, Colours::DarkGreen, WID_GRT_SOLAR), SetFill(0, 1), SetStringTip(STR_GRID_TOOLBAR_SOLAR, STR_GRID_TOOLBAR_SOLAR_TOOLTIP),
		NWidget(WWT_TEXTBTN, Colours::DarkGreen, WID_GRT_BATTERY), SetFill(0, 1), SetStringTip(STR_GRID_TOOLBAR_BATTERY, STR_GRID_TOOLBAR_BATTERY_TOOLTIP),
		NWidget(WWT_TEXTBTN, Colours::DarkGreen, WID_GRT_PLANNER), SetFill(0, 1), SetStringTip(STR_GRID_TOOLBAR_PLANNER, STR_GRID_TOOLBAR_PLANNER_TOOLTIP),
		NWidget(WWT_TEXTBTN, Colours::DarkGreen, WID_GRT_PROBE), SetFill(0, 1), SetStringTip(STR_GRID_TOOLBAR_PROBE, STR_GRID_TOOLBAR_PROBE_TOOLTIP),
		NWidget(WWT_IMGBTN, Colours::DarkGreen, WID_GRT_DEMOLISH), SetToolbarMinimalSize(1), SetFill(0, 1), SetSpriteTip(SPR_IMG_DYNAMITE, STR_TOOLTIP_DEMOLISH_BUILDINGS_ETC),
		NWidget(WWT_PUSHTXTBTN, Colours::DarkGreen, WID_GRT_OVERLAY), SetFill(0, 1), SetToolTip(STR_GRID_TOOLBAR_OVERLAY_TOOLTIP),
		NWidget(WWT_PUSHTXTBTN, Colours::DarkGreen, WID_GRT_OVERVIEW), SetFill(0, 1), SetStringTip(STR_GRID_TOOLBAR_OVERVIEW, STR_GRID_TOOLBAR_OVERVIEW_TOOLTIP),
	EndContainer(),
};

/** Window definition of the grid toolbar. */
static WindowDesc _grid_toolbar_desc(
	WindowPosition::Automatic, "toolbar_powergrid", 0, 0,
	WindowClass::GridToolbar, WindowClass::None,
	WindowDefaultFlag::Construction,
	_nested_grid_toolbar_widgets,
	&GridToolbarWindow::hotkeys
);

/**
 * Open the power grid construction toolbar.
 * @return The toolbar window, or nullptr when not available.
 */
Window *ShowGridToolbar()
{
	if (!Company::IsValidID(_local_company)) return nullptr;
	return AllocateWindowDescFront<GridToolbarWindow>(_grid_toolbar_desc, 0);
}

/** Base class for simple scrollable text windows of the grid. */
struct GridTextWindow : Window {
	Scrollbar *vscroll = nullptr; ///< Scrollbar of the panel.
	std::vector<std::string> lines; ///< Cached text lines.
	WidgetID panel; ///< Text panel widget.

	GridTextWindow(WindowDesc &desc, WidgetID panel, WidgetID scrollbar) : Window(desc), panel(panel)
	{
		this->CreateNestedTree();
		if (scrollbar != INVALID_WIDGET) this->vscroll = this->GetScrollbar(scrollbar);
	}

	/** Rebuild the text lines. */
	virtual void BuildLines() = 0;

	/** Rebuild the lines and update the scrollbar. */
	void Refresh()
	{
		this->lines.clear();
		this->BuildLines();
		if (this->vscroll != nullptr) this->vscroll->SetCount(this->lines.size());
		this->SetDirty();
	}

	void UpdateWidgetSize(WidgetID widget, Dimension &size, [[maybe_unused]] const Dimension &padding, [[maybe_unused]] Dimension &fill, Dimension &resize) override
	{
		if (widget != this->panel) return;
		resize.height = GetCharacterHeight(FontSize::Normal);
		size.height = std::max<uint>(size.height, 14 * resize.height + WidgetDimensions::scaled.framerect.Vertical());
		size.width = std::max<uint>(size.width, ScaleGUITrad(420));
	}

	void DrawWidget(const Rect &r, WidgetID widget) const override
	{
		if (widget != this->panel) return;
		Rect tr = r.Shrink(WidgetDimensions::scaled.framerect);
		int line_height = GetCharacterHeight(FontSize::Normal);
		size_t first = this->vscroll != nullptr ? this->vscroll->GetPosition() : 0;
		for (size_t i = first; i < this->lines.size(); i++) {
			if (tr.top + line_height > tr.bottom + 1) break;
			DrawString(tr, this->lines[i], TextColour::Black);
			tr.top += line_height;
		}
	}

	void OnResize() override
	{
		if (this->vscroll != nullptr) this->vscroll->SetCapacityFromWidget(this, this->panel);
	}

	void OnInvalidateData([[maybe_unused]] int data = 0, [[maybe_unused]] bool gui_scope = true) override
	{
		if (!gui_scope) return;
		this->Refresh();
	}
};

/** Overview of the local company's power grid. */
struct GridOverviewWindow : GridTextWindow {
	GridOverviewWindow(WindowDesc &desc, WindowNumber number) : GridTextWindow(desc, WID_GRO_PANEL, WID_GRO_SCROLLBAR)
	{
		this->FinishInitNested(number);
		this->Refresh();
	}

	void BuildLines() override
	{
		GridBuildOverviewLines(_local_company, this->lines);
	}

	void OnClick([[maybe_unused]] Point pt, WidgetID widget, [[maybe_unused]] int click_count) override
	{
		if (!Company::IsValidID(_local_company)) return;
		int tariff = GridGetCompanyState(_local_company).tariff;
		switch (widget) {
			case WID_GRO_TARIFF_DOWN: tariff = std::max(50, tariff - 10); break;
			case WID_GRO_TARIFF_UP: tariff = std::min(300, tariff + 10); break;
			default: return;
		}
		Command<Commands::SetGridTariff>::Post(tariff);
	}

	uint refresh_ticks = 0; ///< Ticks since the last refresh.

	void OnGameTick() override
	{
		if (++this->refresh_ticks >= Ticks::DAY_TICKS) {
			this->refresh_ticks = 0;
			this->Refresh();
		}
	}
};

static constexpr std::initializer_list<NWidgetPart> _nested_grid_overview_widgets = {
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_CLOSEBOX, Colours::Grey),
		NWidget(WWT_CAPTION, Colours::Grey, WID_GRO_CAPTION), SetStringTip(STR_GRID_OVERVIEW_CAPTION, STR_TOOLTIP_WINDOW_TITLE_DRAG_THIS),
		NWidget(WWT_SHADEBOX, Colours::Grey),
		NWidget(WWT_DEFSIZEBOX, Colours::Grey),
		NWidget(WWT_STICKYBOX, Colours::Grey),
	EndContainer(),
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_PANEL, Colours::Grey, WID_GRO_PANEL), SetResize(1, 1), SetScrollbar(WID_GRO_SCROLLBAR), EndContainer(),
		NWidget(NWID_VSCROLLBAR, Colours::Grey, WID_GRO_SCROLLBAR),
	EndContainer(),
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GRO_TARIFF_DOWN), SetFill(1, 1), SetStringTip(STR_GRID_OVERVIEW_TARIFF_DOWN, STR_GRID_OVERVIEW_TARIFF_TOOLTIP),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GRO_TARIFF_UP), SetFill(1, 1), SetStringTip(STR_GRID_OVERVIEW_TARIFF_UP, STR_GRID_OVERVIEW_TARIFF_TOOLTIP),
		NWidget(WWT_RESIZEBOX, Colours::Grey),
	EndContainer(),
};

/** Window definition of the grid overview. */
static WindowDesc _grid_overview_desc(
	WindowPosition::Automatic, "grid_overview", 0, 0,
	WindowClass::GridOverview, WindowClass::None,
	{},
	_nested_grid_overview_widgets
);

/** Open the grid overview window. */
void ShowGridOverviewWindow()
{
	AllocateWindowDescFront<GridOverviewWindow>(_grid_overview_desc, 0);
}

/** Route plans shown as preview in the viewport (client side only). */
static std::array<GridRoutePlan, to_underlying(GridRouteProfile::End)> _grid_preview_plans;
static TileIndex _grid_preview_from = INVALID_TILE; ///< Start substation of the previewed plans.
static TileIndex _grid_preview_to = INVALID_TILE; ///< End substation of the previewed plans.

/** Colour of each route profile in the preview. */
static const Colours _grid_profile_colours[] = { Colours::Red, Colours::Yellow, Colours::Green };

/**
 * Draw the route planner preview.
 * @param vp Viewport.
 * @param dpi Drawing area.
 */
static void DrawGridPlannerPreview(const Viewport &vp, const DrawPixelInfo *dpi)
{
	if (_grid_preview_from == INVALID_TILE || FindWindowById(WindowClass::GridPlanner, 0) == nullptr) return;
	int margin = GridScreenLen(vp, 64);
	for (uint i = 0; i < _grid_preview_plans.size(); i++) {
		const GridRoutePlan &plan = _grid_preview_plans[i];
		if (!plan.found) continue;
		PixelColour colour = GetColourGradient(_grid_profile_colours[i], Shade::Lighter);
		TileIndex prev = _grid_preview_from;
		std::vector<TileIndex> points = plan.pylons;
		points.push_back(_grid_preview_to);
		for (TileIndex t : points) {
			Point a = GridProject(vp, prev, GRID_WIRE_HEIGHT);
			Point b = GridProject(vp, t, GRID_WIRE_HEIGHT);
			if (GridIsVisible(a, b, dpi, margin)) {
				GfxDrawLine(a.x, a.y, b.x, b.y, colour, std::max(1, GridScreenLen(vp, 1)), 3);
				int size = GridScreenLen(vp, 2);
				GfxFillRect(b.x - size, b.y - size, b.x + size, b.y + size, colour);
			}
			prev = t;
		}
	}
}

/** Route planner: compares the three route options between two substations. */
struct GridPlannerWindow : GridTextWindow {
	GridPlannerWindow(WindowDesc &desc, WindowNumber number) : GridTextWindow(desc, WID_GRP_PANEL, INVALID_WIDGET)
	{
		this->FinishInitNested(number);
		this->Refresh();
	}

	void Close(int data = 0) override
	{
		_grid_preview_from = INVALID_TILE;
		MarkWholeScreenDirty();
		this->Window::Close(data);
	}

	void BuildLines() override
	{
		this->lines.push_back(GetString(STR_GRID_PLANNER_FROM_TO, TileX(_grid_preview_from), TileY(_grid_preview_from), TileX(_grid_preview_to), TileY(_grid_preview_to)));
		static const StringID names[] = { STR_GRID_PLANNER_CHEAP, STR_GRID_PLANNER_BALANCED, STR_GRID_PLANNER_ACCEPTED };
		for (uint i = 0; i < _grid_preview_plans.size(); i++) {
			const GridRoutePlan &plan = _grid_preview_plans[i];
			if (!plan.found) {
				this->lines.push_back(GetString(STR_GRID_PLANNER_NOT_FOUND, names[i]));
				continue;
			}
			this->lines.push_back(GetString(STR_GRID_PLANNER_OPTION, names[i], plan.cost, plan.length_tiles, plan.pylons.size(), plan.opposition, plan.houses_near));
		}
		this->lines.push_back(GetString(STR_GRID_PLANNER_HINT));
	}

	void OnClick([[maybe_unused]] Point pt, WidgetID widget, [[maybe_unused]] int click_count) override
	{
		GridRouteProfile profile;
		switch (widget) {
			case WID_GRP_CHEAP: profile = GridRouteProfile::Cheap; break;
			case WID_GRP_BALANCED: profile = GridRouteProfile::Balanced; break;
			case WID_GRP_ACCEPTED: profile = GridRouteProfile::Accepted; break;
			default: return;
		}
		Command<Commands::BuildPowerRoute>::Post(STR_ERROR_GRID_CAN_T_BUILD_LINE, CcPlaySound_CONSTRUCTION_OTHER, _grid_preview_from, _grid_preview_to, profile);
		this->Close();
	}
};

static constexpr std::initializer_list<NWidgetPart> _nested_grid_planner_widgets = {
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_CLOSEBOX, Colours::Grey),
		NWidget(WWT_CAPTION, Colours::Grey, WID_GRP_CAPTION), SetStringTip(STR_GRID_PLANNER_CAPTION, STR_TOOLTIP_WINDOW_TITLE_DRAG_THIS),
		NWidget(WWT_STICKYBOX, Colours::Grey),
	EndContainer(),
	NWidget(WWT_PANEL, Colours::Grey, WID_GRP_PANEL), SetResize(1, 0), EndContainer(),
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_PUSHTXTBTN, Colours::Red, WID_GRP_CHEAP), SetFill(1, 1), SetStringTip(STR_GRID_PLANNER_BUILD_CHEAP, STR_GRID_PLANNER_BUILD_TOOLTIP),
		NWidget(WWT_PUSHTXTBTN, Colours::Yellow, WID_GRP_BALANCED), SetFill(1, 1), SetStringTip(STR_GRID_PLANNER_BUILD_BALANCED, STR_GRID_PLANNER_BUILD_TOOLTIP),
		NWidget(WWT_PUSHTXTBTN, Colours::Green, WID_GRP_ACCEPTED), SetFill(1, 1), SetStringTip(STR_GRID_PLANNER_BUILD_ACCEPTED, STR_GRID_PLANNER_BUILD_TOOLTIP),
	EndContainer(),
};

/** Window definition of the route planner. */
static WindowDesc _grid_planner_desc(
	WindowPosition::Automatic, "grid_planner", 0, 0,
	WindowClass::GridPlanner, WindowClass::None,
	{},
	_nested_grid_planner_widgets
);

/**
 * Plan the three route options between two substations and show them.
 * @param from First substation.
 * @param to Second substation.
 */
void ShowGridPlannerWindow(TileIndex from, TileIndex to)
{
	if (!Company::IsValidID(_local_company)) return;
	CloseWindowById(WindowClass::GridPlanner, 0);
	/* Planning only uses test-mode commands, which never change the game state. */
	Backup<CompanyID> cur_company(_current_company, _local_company);
	for (uint i = 0; i < _grid_preview_plans.size(); i++) {
		_grid_preview_plans[i] = GridPlanRoute(from, to, static_cast<GridRouteProfile>(i));
	}
	cur_company.Restore();
	_grid_preview_from = from;
	_grid_preview_to = to;
	new GridPlannerWindow(_grid_planner_desc, 0);
	MarkWholeScreenDirty();
}

/** Details of a substation, pylon or plant, with governor and phase shifter controls. */
struct GridStructureWindow : GridTextWindow {
	TileIndex tile; ///< The structure.
	uint refresh_ticks = 0; ///< Ticks since the last refresh.
	size_t pst_index = 0; ///< Selected span (index into the spans at this structure) for the phase shifter.

	GridStructureWindow(WindowDesc &desc, WindowNumber number) : GridTextWindow(desc, WID_GRS_PANEL, INVALID_WIDGET), tile(TileIndex(static_cast<uint32_t>(number)))
	{
		this->FinishInitNested(number);
		this->Refresh();
	}

	/**
	 * The span selected for phase shifter control.
	 * @return The span or nullptr.
	 */
	GridSpan *SelectedSpan() const
	{
		std::vector<GridSpan *> spans = GetGridSpansAt(this->tile);
		if (spans.empty()) return nullptr;
		return spans[this->pst_index % spans.size()];
	}

	void BuildLines() override
	{
		GridBuildStructureLines(this->tile, this->lines);
		const GridSpan *s = this->SelectedSpan();
		if (s != nullptr) {
			TileIndex other = s->GetOtherEnd(this->tile);
			int shift = s->flags.Test(GridSpanFlag::PhaseShifter) ? (s->tile_a == this->tile ? s->phase_shift : -s->phase_shift) : 0;
			this->lines.push_back(GetString(STR_GRID_STRUCTURE_PST_SELECTED, TileX(other), TileY(other), shift));
		}
		auto it = _grid_stability.find(this->tile);
		if (it != _grid_stability.end()) {
			Fix nadir = it->second.nadir;
			this->lines.push_back(GetString(STR_GRID_STRUCTURE_STABILITY, nadir < 0 ? GetString(STR_GRID_MINUS) : std::string{}, FixToInt(FixAbs(nadir) * 1000),
				FixToInt(it->second.damping * 100), it->second.unstable ? GetString(STR_GRID_STRUCTURE_STABILITY_UNSTABLE) : std::string{}));
		}
	}

	std::string GetWidgetString(WidgetID widget, StringID stringid) const override
	{
		if (widget == WID_GRS_CAPTION) {
			ObjectType type = GetGridStructureType(this->tile);
			StringID name = STR_LAI_OBJECT_DESCRIPTION_SUBSTATION;
			if (type != INVALID_OBJECT_TYPE) name = ObjectSpec::Get(type)->name;
			return GetString(STR_GRID_STRUCTURE_CAPTION, name);
		}
		return this->Window::GetWidgetString(widget, stringid);
	}

	void OnClick([[maybe_unused]] Point pt, WidgetID widget, [[maybe_unused]] int click_count) override
	{
		switch (widget) {
			case WID_GRS_LOCATION:
				ScrollMainWindowToTile(this->tile);
				break;

			case WID_GRS_GOV_GAIN_DOWN:
			case WID_GRS_GOV_GAIN_UP:
			case WID_GRS_GOV_DELAY_DOWN:
			case WID_GRS_GOV_DELAY_UP: {
				int gain = -1, delay = 0;
				for (GridPlantID id : GridGetBusPlants(this->tile)) {
					const GridPlant *p = GridPlant::Get(id);
					if (p->kind != GridPlantKind::Thermal || p->owner != _local_company) continue;
					gain = static_cast<int>(FixToInt(p->gov_gain));
					delay = p->gov_delay;
					break;
				}
				if (gain < 0) {
					ShowErrorMessage(GetEncodedString(STR_ERROR_GRID_CAN_T_CHANGE), GetEncodedString(STR_ERROR_GRID_NO_THERMAL_PLANT), WarningLevel::Info);
					break;
				}
				if (widget == WID_GRS_GOV_GAIN_DOWN) gain = std::max(0, gain - 10);
				if (widget == WID_GRS_GOV_GAIN_UP) gain = std::min(400, gain + 10);
				if (widget == WID_GRS_GOV_DELAY_DOWN) delay = std::max(0, delay - 1);
				if (widget == WID_GRS_GOV_DELAY_UP) delay = std::min(30, delay + 1);
				Command<Commands::SetGovernor>::Post(STR_ERROR_GRID_CAN_T_CHANGE, this->tile, static_cast<uint16_t>(gain), static_cast<uint8_t>(delay));
				break;
			}

			case WID_GRS_PST_LINE:
				this->pst_index++;
				this->Refresh();
				break;

			case WID_GRS_PST_DOWN:
			case WID_GRS_PST_UP: {
				const GridSpan *s = this->SelectedSpan();
				if (s == nullptr) break;
				int shift = s->flags.Test(GridSpanFlag::PhaseShifter) ? (s->tile_a == this->tile ? s->phase_shift : -s->phase_shift) : 0;
				shift = Clamp(shift + (widget == WID_GRS_PST_UP ? 20 : -20), -300, 300);
				Command<Commands::SetPhaseShift>::Post(STR_ERROR_GRID_CAN_T_CHANGE, this->tile, s->GetOtherEnd(this->tile), static_cast<int16_t>(shift));
				break;
			}

			default: break;
		}
	}

	void OnGameTick() override
	{
		if (GetGridStructureType(this->tile) == INVALID_OBJECT_TYPE) {
			this->Close();
			return;
		}
		if (++this->refresh_ticks >= 8) {
			this->refresh_ticks = 0;
			this->Refresh();
		}
	}
};

static constexpr std::initializer_list<NWidgetPart> _nested_grid_structure_widgets = {
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_CLOSEBOX, Colours::Grey),
		NWidget(WWT_CAPTION, Colours::Grey, WID_GRS_CAPTION),
		NWidget(WWT_PUSHIMGBTN, Colours::Grey, WID_GRS_LOCATION), SetAspect(WidgetDimensions::ASPECT_LOCATION), SetSpriteTip(SPR_GOTO_LOCATION, STR_LAND_AREA_INFORMATION_LOCATION_TOOLTIP),
		NWidget(WWT_SHADEBOX, Colours::Grey),
		NWidget(WWT_STICKYBOX, Colours::Grey),
	EndContainer(),
	NWidget(WWT_PANEL, Colours::Grey, WID_GRS_PANEL), SetResize(1, 1), EndContainer(),
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GRS_GOV_GAIN_DOWN), SetFill(1, 1), SetStringTip(STR_GRID_STRUCTURE_GOV_GAIN_DOWN, STR_GRID_STRUCTURE_GOV_TOOLTIP),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GRS_GOV_GAIN_UP), SetFill(1, 1), SetStringTip(STR_GRID_STRUCTURE_GOV_GAIN_UP, STR_GRID_STRUCTURE_GOV_TOOLTIP),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GRS_GOV_DELAY_DOWN), SetFill(1, 1), SetStringTip(STR_GRID_STRUCTURE_GOV_DELAY_DOWN, STR_GRID_STRUCTURE_GOV_TOOLTIP),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GRS_GOV_DELAY_UP), SetFill(1, 1), SetStringTip(STR_GRID_STRUCTURE_GOV_DELAY_UP, STR_GRID_STRUCTURE_GOV_TOOLTIP),
	EndContainer(),
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GRS_PST_LINE), SetFill(1, 1), SetStringTip(STR_GRID_STRUCTURE_PST_LINE, STR_GRID_STRUCTURE_PST_LINE_TOOLTIP),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GRS_PST_DOWN), SetFill(1, 1), SetStringTip(STR_GRID_STRUCTURE_PST_DOWN, STR_GRID_STRUCTURE_PST_TOOLTIP),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GRS_PST_UP), SetFill(1, 1), SetStringTip(STR_GRID_STRUCTURE_PST_UP, STR_GRID_STRUCTURE_PST_TOOLTIP),
	EndContainer(),
};

/** Window definition of the structure details. */
static WindowDesc _grid_structure_desc(
	WindowPosition::Automatic, "grid_structure", 0, 0,
	WindowClass::GridStructure, WindowClass::None,
	{},
	_nested_grid_structure_widgets
);

/**
 * Open the details window of a grid structure.
 * @param tile Structure tile.
 */
void ShowGridStructureWindow(TileIndex tile)
{
	AllocateWindowDescFront<GridStructureWindow>(_grid_structure_desc, static_cast<WindowNumber>(tile.base()));
}

/** Called after every grid step to refresh windows and the overlay. */
void GridGuiOnStep()
{
	if (_grid_overlay_mode == GridOverlayMode::Loading || _grid_overlay_mode == GridOverlayMode::Stability || _grid_overlay_mode == GridOverlayMode::PhaseAngle) MarkWholeScreenDirty();
}
