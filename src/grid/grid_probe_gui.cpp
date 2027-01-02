/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_probe_gui.cpp Probe tool, phase angle overlay and line tooltips: local views of the grid's electrical state.
 *
 * Everything here only reads #_grid_probe, the read-only copy of the last hour's
 * electrical solution, so it can never influence the game state.
 */

#include "../stdafx.h"
#include "../core/format.hpp"
#include "../window_gui.h"
#include "../window_func.h"
#include "../viewport_func.h"
#include "../tilehighlight_func.h"
#include "../company_func.h"
#include "../object_map.h"
#include "../object_base.h"
#include "../industry_map.h"
#include "../landscape.h"
#include "../zoom_func.h"
#include "../gfx_func.h"
#include "../strings_func.h"
#include "../widgets/grid_widget.h"
#include "grid.h"
#include "grid_sim.h"
#include "grid_gui.h"

#include "../table/strings.h"
#include "../table/sprites.h"

#include "../safeguards.h"

/* ---------- What a click on a tile probes ---------- */

/**
 * Convert an angle to tenths of a degree, rounded to nearest.
 * @param theta Angle in rad (fixed point).
 * @return Angle in 0.1 degree.
 */
int64_t GridAngleDeciDegrees(Fix theta)
{
	/* deg/10 = theta / 2^20 * 1800 / pi; pi as 3141593 / 10^6. */
	static constexpr int64_t DEN = static_cast<int64_t>(3141593) << FIX_FRAC_BITS;
	int64_t num = theta * 1800 * 1000000;
	return num >= 0 ? (num + DEN / 2) / DEN : -((-num + DEN / 2) / DEN);
}

/**
 * Format an angle in degrees with one decimal, e.g. "-12.5".
 * @param theta Angle in rad (fixed point).
 * @return The text.
 */
std::string GridFormatAngle(Fix theta)
{
	int64_t d = GridAngleDeciDegrees(theta);
	int64_t a = d < 0 ? -d : d;
	return fmt::format("{}{}.{}", d < 0 ? "-" : "", a / 10, a % 10);
}

/**
 * Distance from the centre of a tile to the straight line segment of a span, in 1/16 tile.
 * @param tile Tile.
 * @param s Span.
 * @return Distance in 1/16 of a tile.
 */
static int64_t GridSpanTileDistance16(TileIndex tile, const GridSpan *s)
{
	int64_t px = TileX(tile) * 16, py = TileY(tile) * 16;
	int64_t ax = TileX(s->tile_a) * 16, ay = TileY(s->tile_a) * 16;
	int64_t bx = TileX(s->tile_b) * 16, by = TileY(s->tile_b) * 16;
	int64_t dx = bx - ax, dy = by - ay;
	int64_t len2 = dx * dx + dy * dy;
	int64_t cx = ax, cy = ay;
	if (len2 > 0) {
		int64_t t = Clamp<int64_t>(((px - ax) * dx + (py - ay) * dy) * 1024 / len2, 0, 1024);
		cx = ax + dx * t / 1024;
		cy = ay + dy * t / 1024;
	}
	int64_t ex = px - cx, ey = py - cy;
	return IntSqrt(static_cast<uint32_t>(std::min<int64_t>(ex * ex + ey * ey, UINT32_MAX)));
}

/**
 * Find the span whose wire passes over a tile.
 * @param tile Tile.
 * @return Closest span within about half a tile, or nullptr.
 */
const GridSpan *GridFindSpanOverTile(TileIndex tile)
{
	const GridSpan *best = nullptr;
	int64_t best_dist = 10; // a bit more than half a tile
	for (const GridSpan *s : GridSpan::Iterate()) {
		int64_t d = GridSpanTileDistance16(tile, s);
		if (d < best_dist) {
			best_dist = d;
			best = s;
		}
	}
	return best;
}

/**
 * Resolve the tile the player clicked with the probe to a bus or a branch of the last solution.
 * @param tile Clicked tile.
 * @return What to show.
 */
GridProbeTarget GridResolveProbeTarget(TileIndex tile)
{
	GridProbeTarget target;
	if (!IsValidTile(tile)) return target;
	const GridProbeState &p = _grid_probe;

	/* A bus: substation or junction pylon. */
	auto it = p.bus_of_tile.find(tile);
	if (it != p.bus_of_tile.end()) {
		target.bus = static_cast<int>(it->second);
		return target;
	}

	/* A plant: the bus it feeds. */
	GridPlantID plant = GridPlantID::Invalid();
	if (IsTileType(tile, TileType::Industry)) {
		IndustryID ind = GetIndustryIndex(tile);
		for (const GridPlant *gp : GridPlant::Iterate()) {
			if (gp->kind == GridPlantKind::Thermal && gp->industry == ind) plant = gp->index;
		}
	} else if (GetGridStructureType(tile) != INVALID_OBJECT_TYPE && !IsGridLineEndpoint(tile)) {
		for (const GridPlant *gp : GridPlant::Iterate()) {
			if (gp->kind != GridPlantKind::Thermal && gp->tile == tile) plant = gp->index;
		}
	}
	if (plant != GridPlantID::Invalid()) {
		target.plant = plant;
		for (size_t b = 0; b < p.buses.size(); b++) {
			const std::vector<GridPlantID> &plants = p.buses[b].plants;
			if (std::find(plants.begin(), plants.end(), plant) != plants.end()) target.bus = static_cast<int>(b);
		}
		return target;
	}

	/* A pass-through pylon or a wire over the tile: the branch it belongs to. */
	const GridSpan *span = nullptr;
	if (IsGridLineEndpoint(tile)) {
		std::vector<GridSpan *> spans = GetGridSpansAt(tile);
		if (!spans.empty()) span = spans.front();
	} else {
		span = GridFindSpanOverTile(tile);
	}
	if (span != nullptr) {
		target.span = span->index;
		for (size_t i = 0; i < p.branches.size(); i++) {
			const std::vector<GridSpanID> &spans = p.branches[i].spans;
			if (std::find(spans.begin(), spans.end(), span->index) != spans.end()) target.branch = static_cast<int>(i);
		}
	}
	return target;
}

/* ---------- Text of the probe ---------- */

/**
 * Describe one branch as seen from one of its buses.
 * @param br Branch.
 * @param from Bus index the branch is seen from.
 * @return The text line.
 */
static std::string GridProbeBranchLine(const GridProbeBranch &br, uint32_t from)
{
	const GridProbeState &p = _grid_probe;
	uint32_t to = br.bus_a == from ? br.bus_b : br.bus_a;
	TileIndex other = p.buses[to].tile;
	bool tripped = !br.in_service;
	for (GridSpanID id : br.spans) {
		const GridSpan *s = GridSpan::GetIfValid(id);
		if (s != nullptr && !s->IsInService()) tripped = true;
	}
	if (tripped) {
		uint hours = 0;
		for (GridSpanID id : br.spans) {
			const GridSpan *s = GridSpan::GetIfValid(id);
			if (s != nullptr) hours = std::max<uint>(hours, s->reclose_hours);
		}
		return GetString(STR_GRID_PROBE_LINE_TRIPPED, TileX(other), TileY(other), br.length, hours);
	}
	Fix out = br.bus_a == from ? br.flow : -br.flow;
	Fix dtheta = p.buses[from].theta - p.buses[to].theta;
	int loading = br.rating > 0 ? static_cast<int>(FixToInt(FixDiv(FixAbs(out), br.rating) * 100)) : 0;
	std::string extra;
	if (br.phase_shift != 0) {
		Fix shift = br.bus_a == from ? br.phase_shift : -br.phase_shift;
		extra = GetString(STR_GRID_PROBE_LINE_PST, GridFormatAngle(shift));
	}
	return GetString(STR_GRID_PROBE_LINE, TileX(other), TileY(other), br.length, GridFormatAngle(dtheta),
		FixToInt(FixAbs(out)), out >= 0 ? STR_GRID_PROBE_DIR_OUT : STR_GRID_PROBE_DIR_IN, loading, FixToInt(br.rating),
		static_cast<int>(FixToInt(br.temperature * 100)), extra);
}

/**
 * Build the measurement lines of the probe for a tile.
 * @param tile Probed tile.
 * @param lines Output lines.
 */
void GridBuildProbeLines(TileIndex tile, std::vector<std::string> &lines)
{
	const GridProbeState &p = _grid_probe;
	if (p.hour == 0) {
		lines.push_back(GetString(STR_GRID_PROBE_NO_DATA));
		return;
	}
	GridProbeTarget target = GridResolveProbeTarget(tile);

	if (target.plant != GridPlantID::Invalid()) {
		const GridPlant *gp = GridPlant::Get(target.plant);
		lines.push_back(GetString(STR_GRID_PROBE_PLANT, FixToInt(gp->output), FixToInt(gp->GetCapacity())));
		if (target.bus < 0) {
			lines.push_back(GetString(STR_GRID_PROBE_PLANT_UNCONNECTED, GRID_PLANT_CONNECT_RADIUS));
			return;
		}
		if (GridPlantIsStranded(gp)) lines.push_back(GetString(STR_GRID_PROBE_PLANT_STRANDED));
	}

	if (target.bus < 0 && target.branch >= 0) {
		/* A line: show the branch, then both of its ends. */
		const GridProbeBranch &br = p.branches[target.branch];
		const GridProbeBus &a = p.buses[br.bus_a];
		const GridProbeBus &b = p.buses[br.bus_b];
		lines.push_back(GetString(STR_GRID_PROBE_BRANCH, TileX(a.tile), TileY(a.tile), TileX(b.tile), TileY(b.tile), br.length, br.length * GRID_TILE_LENGTH_M / 100, 1));
		lines.push_back(GetString(STR_GRID_PROBE_BRANCH_B, FixToInt(br.susceptance)));
		if (br.in_service) lines.push_back(GetString(STR_GRID_PROBE_BRANCH_LOSS, FixToInt(br.loss * 1000)));
		lines.push_back(GridProbeBranchLine(br, br.bus_a));
		lines.push_back(GetString(STR_GRID_PROBE_BRANCH_ENDS, TileX(a.tile), TileY(a.tile), GridFormatAngle(a.theta), TileX(b.tile), TileY(b.tile), GridFormatAngle(b.theta)));
		return;
	}
	if (target.bus < 0) {
		lines.push_back(GetString(target.span != GridSpanID::Invalid() ? STR_GRID_PROBE_DANGLING : STR_GRID_PROBE_NOTHING));
		return;
	}

	uint32_t bus = static_cast<uint32_t>(target.bus);
	const GridProbeBus &pb = p.buses[bus];
	const GridProbeIsland &isl = p.islands[pb.island];
	const GridProbeBus &ref = p.buses[isl.slack];
	lines.push_back(GetString(STR_GRID_PROBE_BUS, TileX(pb.tile), TileY(pb.tile), pb.island + 1, isl.num_buses));
	if (isl.slack == bus) {
		lines.push_back(GetString(STR_GRID_PROBE_ANGLE_REFERENCE));
	} else {
		lines.push_back(GetString(STR_GRID_PROBE_ANGLE, GridFormatAngle(pb.theta), TileX(ref.tile), TileY(ref.tile)));
	}
	lines.push_back(GetString(STR_GRID_PROBE_POWER, FixToInt(pb.load), FixToInt(pb.served), FixToInt(pb.gen)));
	lines.push_back(GetString(STR_GRID_PROBE_ISLAND, FixToInt(isl.load), FixToInt(isl.served), FixToInt(isl.gen)));
	if (isl.loss > 0) lines.push_back(GetString(STR_GRID_PROBE_LOSSES, FixToInt(pb.loss * 1000), FixToInt(isl.loss * 1000)));

	/* Frequency: the hourly dispatch keeps every island balanced at 50 Hz (shedding load when short); disturbances are simulated separately. */
	if (isl.load > 0 && isl.served <= 0) {
		lines.push_back(GetString(STR_GRID_PROBE_BLACKOUT));
	} else if (isl.served < isl.load && (isl.load - isl.served) >= FIX_ONE / 2) {
		lines.push_back(GetString(STR_GRID_PROBE_SHORT, FixToInt(isl.load - isl.served)));
	} else {
		lines.push_back(GetString(STR_GRID_PROBE_FREQ_OK));
	}
	auto st = _grid_stability.find(pb.tile);
	if (st != _grid_stability.end()) {
		lines.push_back(GetString(STR_GRID_PROBE_FREQ_EVENT, FixToInt(st->second.nadir * 1000), GridFormatAngle(st->second.angle_dev),
			FixToInt(st->second.damping * 100), st->second.unstable ? STR_GRID_PROBE_UNSTABLE : STR_EMPTY));
	}

	bool header = false;
	for (const GridProbeBranch &br : p.branches) {
		if (br.bus_a != bus && br.bus_b != bus) continue;
		if (!header) lines.push_back(GetString(STR_GRID_PROBE_LINES_HEADER));
		header = true;
		lines.push_back(GridProbeBranchLine(br, bus));
	}
	if (!header) lines.push_back(GetString(STR_GRID_PROBE_NO_LINES));
}

/* ---------- Probe window ---------- */

/** Live measurement window of the probe tool. */
struct GridProbeWindow : Window {
	TileIndex tile; ///< Probed tile.
	Scrollbar *vscroll = nullptr; ///< Scrollbar of the measurements.
	std::vector<std::string> lines; ///< Cached measurement lines.
	uint64_t shown_hour = UINT64_MAX; ///< Hour of the solution currently shown.

	GridProbeWindow(WindowDesc &desc, WindowNumber number) : Window(desc), tile(TileIndex(static_cast<uint32_t>(number)))
	{
		this->CreateNestedTree();
		this->vscroll = this->GetScrollbar(WID_GPR_SCROLLBAR);
		this->FinishInitNested(number);
		this->Refresh();
	}

	/** Rebuild the measurement lines. */
	void Refresh()
	{
		this->lines.clear();
		GridBuildProbeLines(this->tile, this->lines);
		this->vscroll->SetCount(this->lines.size());
		this->shown_hour = _grid_probe.hour;
		this->SetDirty();
	}

	std::string GetWidgetString(WidgetID widget, StringID stringid) const override
	{
		if (widget == WID_GPR_CAPTION) return GetString(STR_GRID_PROBE_CAPTION, TileX(this->tile), TileY(this->tile));
		return this->Window::GetWidgetString(widget, stringid);
	}

	void UpdateWidgetSize(WidgetID widget, Dimension &size, [[maybe_unused]] const Dimension &padding, [[maybe_unused]] Dimension &fill, Dimension &resize) override
	{
		switch (widget) {
			case WID_GPR_PANEL:
				resize.height = GetCharacterHeight(FontSize::Normal);
				size.height = std::max<uint>(size.height, 10 * resize.height + WidgetDimensions::scaled.framerect.Vertical());
				size.width = std::max<uint>(size.width, ScaleGUITrad(500));
				break;

			case WID_GPR_EXPLAIN:
				size.width = std::max<uint>(size.width, ScaleGUITrad(500));
				size.height = std::max<uint>(size.height, GetStringHeight(STR_GRID_PROBE_EXPLAIN, size.width - WidgetDimensions::scaled.framerect.Horizontal()) + WidgetDimensions::scaled.framerect.Vertical());
				break;

			default: break;
		}
	}

	void DrawWidget(const Rect &r, WidgetID widget) const override
	{
		Rect tr = r.Shrink(WidgetDimensions::scaled.framerect);
		switch (widget) {
			case WID_GPR_PANEL: {
				int line_height = GetCharacterHeight(FontSize::Normal);
				for (size_t i = this->vscroll->GetPosition(); i < this->lines.size(); i++) {
					if (tr.top + line_height > tr.bottom + 1) break;
					DrawString(tr, this->lines[i], TextColour::Black);
					tr.top += line_height;
				}
				break;
			}

			case WID_GPR_EXPLAIN:
				DrawStringMultiLine(tr, STR_GRID_PROBE_EXPLAIN, TextColour::Black);
				break;

			default: break;
		}
	}

	void OnClick([[maybe_unused]] Point pt, WidgetID widget, [[maybe_unused]] int click_count) override
	{
		if (widget == WID_GPR_LOCATION) ScrollMainWindowToTile(this->tile);
	}

	void OnResize() override
	{
		this->vscroll->SetCapacityFromWidget(this, WID_GPR_PANEL);
	}

	void OnGameTick() override
	{
		/* Live: refresh after every grid hour. */
		if (_grid_probe.hour != this->shown_hour) this->Refresh();
	}
};

static constexpr std::initializer_list<NWidgetPart> _nested_grid_probe_widgets = {
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_CLOSEBOX, Colours::Grey),
		NWidget(WWT_CAPTION, Colours::Grey, WID_GPR_CAPTION),
		NWidget(WWT_PUSHIMGBTN, Colours::Grey, WID_GPR_LOCATION), SetAspect(WidgetDimensions::ASPECT_LOCATION), SetSpriteTip(SPR_GOTO_LOCATION, STR_LAND_AREA_INFORMATION_LOCATION_TOOLTIP),
		NWidget(WWT_SHADEBOX, Colours::Grey),
		NWidget(WWT_DEFSIZEBOX, Colours::Grey),
		NWidget(WWT_STICKYBOX, Colours::Grey),
	EndContainer(),
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_PANEL, Colours::Grey, WID_GPR_PANEL), SetResize(1, 1), SetScrollbar(WID_GPR_SCROLLBAR), EndContainer(),
		NWidget(NWID_VSCROLLBAR, Colours::Grey, WID_GPR_SCROLLBAR),
	EndContainer(),
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_PANEL, Colours::Grey, WID_GPR_EXPLAIN), SetResize(1, 0), EndContainer(),
		NWidget(WWT_RESIZEBOX, Colours::Grey),
	EndContainer(),
};

/** Window definition of the probe window. */
static WindowDesc _grid_probe_desc(
	WindowPosition::Automatic, "grid_probe", 0, 0,
	WindowClass::GridProbe, WindowClass::None,
	{},
	_nested_grid_probe_widgets
);

/**
 * Open the probe window for a tile.
 * @param tile Probed tile (structure, plant or line).
 */
void ShowGridProbeWindow(TileIndex tile)
{
	AllocateWindowDescFront<GridProbeWindow>(_grid_probe_desc, static_cast<WindowNumber>(tile.base()));
}

/* ---------- Line tooltip while the probe tool is active ---------- */

/**
 * Show a tooltip with flow and angle difference of the line under the cursor.
 * Called from the grid toolbar's mouse loop while the probe tool is selected.
 * @param w Toolbar window (parent of the tooltip).
 */
void GridProbeHover(Window *w)
{
	static TileIndex last_tile = INVALID_TILE;
	if (_thd.pos.x < 0 || _thd.pos.y < 0) {
		last_tile = INVALID_TILE;
		return;
	}
	TileIndex tile = TileVirtXY(_thd.pos.x, _thd.pos.y);
	if (tile == last_tile || !IsValidTile(tile)) return;
	last_tile = tile;
	const GridSpan *s = GridFindSpanOverTile(tile);
	if (s == nullptr) return;
	const GridProbeBranch *br = _grid_probe.FindBranchOfSpan(s->index);
	if (br == nullptr) return;
	const GridProbeBus &a = _grid_probe.buses[br->bus_a];
	const GridProbeBus &b = _grid_probe.buses[br->bus_b];
	Fix flow = br->flow;
	const GridProbeBus &from = flow >= 0 ? a : b;
	const GridProbeBus &to = flow >= 0 ? b : a;
	int loading = br->rating > 0 ? static_cast<int>(FixToInt(FixDiv(FixAbs(flow), br->rating) * 100)) : 0;
	if (!br->in_service) {
		GuiShowTooltips(w, GetEncodedString(STR_GRID_PROBE_TOOLTIP_TRIPPED), TooltipCloseCondition::Hover);
		return;
	}
	GuiShowTooltips(w, GetEncodedString(STR_GRID_PROBE_TOOLTIP_LINE, FixToInt(FixAbs(flow)), loading, TileX(from.tile), TileY(from.tile), TileX(to.tile), TileY(to.tile),
		GridFormatAngle(from.theta - to.theta)), TooltipCloseCondition::Hover);
}

/* ---------- Phase angle overlay ---------- */

/**
 * Project a point above a tile centre to window coordinates of a viewport.
 * @param vp Viewport.
 * @param tile Tile.
 * @param height Height above the highest corner of the tile, in world pixels.
 * @return Window coordinates.
 */
static Point GridProbeProject(const Viewport &vp, TileIndex tile, int height)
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
 * Colour of a bus by its phase angle.
 * @param deci_degrees Angle in 0.1 degree.
 * @return Colour.
 */
static Colours GridAngleColour(int64_t deci_degrees)
{
	if (deci_degrees <= -300) return Colours::DarkBlue;
	if (deci_degrees <= -100) return Colours::Blue;
	if (deci_degrees <= -20) return Colours::LightBlue;
	if (deci_degrees < 20) return Colours::Green;
	if (deci_degrees < 100) return Colours::Yellow;
	if (deci_degrees < 300) return Colours::Orange;
	return Colours::Red;
}

/**
 * Draw the phase angle overlay: buses coloured and labelled by angle, arrows for the flow direction on every span.
 * Called from the grid overlay drawing when the overlay mode is #GridOverlayMode::PhaseAngle.
 * @param vp Viewport being drawn.
 * @param dpi Drawing area in window coordinates.
 */
void DrawGridPhaseOverlay(const Viewport &vp, const DrawPixelInfo *dpi)
{
	const GridProbeState &p = _grid_probe;
	if (p.hour == 0) return;
	int unit = std::max(1, UnScaleByZoom(static_cast<int>(ZOOM_BASE), vp.zoom));
	int margin = 64 * unit;
	auto visible = [&](Point a) {
		return a.x >= dpi->left - margin && a.x <= dpi->left + dpi->width + margin && a.y >= dpi->top - margin && a.y <= dpi->top + dpi->height + margin;
	};

	/* Flow direction arrows in the middle of every span. */
	PixelColour arrow = GetColourGradient(Colours::White, Shade::Lightest);
	PixelColour shadow = GetColourGradient(Colours::Grey, Shade::Darkest);
	for (const GridSpan *s : GridSpan::Iterate()) {
		if (!s->IsInService() || FixAbs(s->flow) < FIX_ONE / 2) continue;
		Point a = GridProbeProject(vp, s->flow > 0 ? s->tile_a : s->tile_b, 30);
		Point b = GridProbeProject(vp, s->flow > 0 ? s->tile_b : s->tile_a, 30);
		Point mid = { (a.x + b.x) / 2, (a.y + b.y) / 2 };
		if (!visible(mid)) continue;
		int dx = b.x - a.x, dy = b.y - a.y;
		int len = static_cast<int>(IntSqrt(static_cast<uint32_t>(dx * dx + dy * dy)));
		if (len < 4) continue;
		/* At least a few GUI pixels, so the arrows stay readable when zoomed out. */
		int size = std::max(ScaleGUITrad(6), 4 * unit + 2);
		/* Tip ahead of the middle, two wings behind it. */
		int tx = mid.x + dx * size / len, ty = mid.y + dy * size / len;
		int bx = mid.x - dx * size / len, by = mid.y - dy * size / len;
		int px = -dy * size * 2 / 3 / len, py = dx * size * 2 / 3 / len;
		for (int pass = 0; pass < 2; pass++) {
			PixelColour c = pass == 0 ? shadow : arrow;
			int o = pass == 0 ? 1 : 0;
			GfxDrawLine(tx + o, ty + o, bx + px + o, by + py + o, c, 2);
			GfxDrawLine(tx + o, ty + o, bx - px + o, by - py + o, c, 2);
		}
	}

	/* Buses: coloured squares with the angle next to them. */
	bool labels = vp.zoom <= ZoomLevel::Normal;
	for (const GridProbeBus &pb : p.buses) {
		if (GetGridStructureType(pb.tile) == INVALID_OBJECT_TYPE) continue;
		Point pt = GridProbeProject(vp, pb.tile, 24);
		if (!visible(pt)) continue;
		int64_t deg = GridAngleDeciDegrees(pb.theta);
		int size = std::max(ScaleGUITrad(4), 3 * unit + 1);
		GfxFillRect(pt.x - size - 1, pt.y - size - 1, pt.x + size + 1, pt.y + size + 1, shadow);
		GfxFillRect(pt.x - size, pt.y - size, pt.x + size, pt.y + size, GetColourGradient(GridAngleColour(deg), Shade::Normal));
		if (labels) {
			bool is_ref = p.islands[pb.island].slack == static_cast<uint32_t>(&pb - p.buses.data());
			int h = GetCharacterHeight(FontSize::Normal);
			std::string label = GetString(is_ref ? STR_GRID_PROBE_OVERLAY_REFERENCE : STR_GRID_PROBE_OVERLAY_ANGLE, GridFormatAngle(pb.theta));
			int left = pt.x + size + ScaleGUITrad(3);
			/* A dark shadow keeps the white label readable over grass, fields and water. */
			DrawString(left + 1, left + 1 + ScaleGUITrad(120), pt.y - h / 2 + 1, label, TextColour::Black, AlignmentH::Start, false, FontSize::Normal);
			DrawString(left, left + ScaleGUITrad(120), pt.y - h / 2, label, TextColour::White, AlignmentH::Start, false, FontSize::Normal);
		}
	}
}
