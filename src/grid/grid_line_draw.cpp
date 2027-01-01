/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_line_draw.cpp Drawing of the power lines: pylons of every line type, substation gantries,
 * cable sealing ends and the sagging three-phase conductors between them.
 *
 * Everything here is drawn procedurally and depth sorted like sprites (see #AddSortableProceduralToDraw).
 * The pylon of a tile and the conductors of its spans share one geometry (#GridTowerShape), so every
 * conductor hangs from the insulator it belongs to. Nothing here changes the game state.
 */

#include "../stdafx.h"
#include "../viewport_func.h"
#include "../landscape.h"
#include "../zoom_func.h"
#include "../gfx_func.h"
#include "../tile_map.h"
#include "../map_func.h"
#include "../core/math_func.hpp"
#include "grid.h"
#include "grid_base.h"
#include "grid_gui.h"
#include "grid_line_types.h"
#include "grid_interconnector.h"

#include "../safeguards.h"

/** A point where a conductor hangs, in world pixels relative to the structure. */
struct GridConductorPoint {
	float s; ///< Offset across the line (along the crossarm); positive is left of the span direction.
	float h; ///< Height above the tile.
};

/** Drawn shape of the structure that holds the conductors of a line type. */
struct GridTowerShape {
	uint8_t height; ///< Height of the top of the structure, in world pixels.
	uint8_t conductors; ///< Number of conductors (3 per circuit).
	std::array<GridConductorPoint, 6> points; ///< Conductors, one circuit after the other (3 per circuit: bottom/right first).
	bool earth; ///< Whether it carries an earth wire.
	GridConductorPoint earth_point; ///< Where the earth wire hangs.
	std::array<uint8_t, 2> reduced; ///< Conductors drawn when zoomed out 2x.
	uint8_t reduced_count; ///< Number of entries of #reduced used.
};

/** Pylons of the overhead line types: wooden pole, single circuit lattice tower, double circuit lattice tower. */
static const GridTowerShape _grid_tower_shapes[] = {
	/* Light: three pin insulators side by side on a crossarm fixed to the side of the pole. */
	{ 22, 3, {{ { -5.0f, 21.0f }, { 0.0f, 21.0f }, { 5.0f, 21.0f } }}, false, { 0.0f, 0.0f }, {{ 1, 0 }}, 1 },
	/* Standard: one wide crossarm with a window for the middle phase, earth wire on a peak. */
	{ 46, 3, {{ { -9.0f, 36.0f }, { 0.0f, 36.0f }, { 9.0f, 36.0f } }}, true, { 0.0f, 46.0f }, {{ 0, 2 }}, 2 },
	/* Heavy: two circuits on three crossarm levels, earth wire on top. */
	{ 66, 6, {{ { -7.5f, 38.0f }, { -9.0f, 47.0f }, { -7.5f, 56.0f }, { 7.5f, 38.0f }, { 9.0f, 47.0f }, { 7.5f, 56.0f } }}, true, { 0.0f, 66.0f }, {{ 1, 4 }}, 2 },
};

/** Substation gantries (where the lines end), for one and for two circuits. */
static const GridTowerShape _grid_gantry_shapes[] = {
	{ 17, 3, {{ { -4.0f, 12.0f }, { 0.0f, 12.0f }, { 4.0f, 12.0f } }}, true, { 0.0f, 17.0f }, {{ 1, 0 }}, 1 },
	{ 17, 6, {{ { -7.5f, 12.0f }, { -4.5f, 12.0f }, { -1.5f, 12.0f }, { 7.5f, 12.0f }, { 4.5f, 12.0f }, { 1.5f, 12.0f } }}, true, { 0.0f, 17.0f }, {{ 1, 4 }}, 2 },
};

static constexpr float GRID_GANTRY_OFFSET = 5.0f; ///< Distance of a gantry from the centre of its substation, towards its line.
static constexpr int GRID_WIRE_T_ONE = 1 << 16; ///< Fixed point one of the position along a span stored in a wire piece.

/** Look of the pylon of one tile, derived from the spans that end there. */
struct GridTowerLayout {
	GridLineType drawn = GridLineType::Standard; ///< Pylon drawn (the heaviest overhead type); Cable when only cables end here.
	bool cable = false; ///< Whether a cable ends at an overhead pylon (sealing end).
	float ux = 0.0f; ///< Crossarm direction, X.
	float uy = 1.0f; ///< Crossarm direction, Y.
};

/** Spans per structure tile, rebuilt only when the spans change (client side drawing cache). */
static std::vector<std::pair<TileIndex, const GridSpan *>> _grid_draw_spans;
/** Pylon layouts computed from #_grid_draw_spans. */
static std::unordered_map<TileIndex, GridTowerLayout> _grid_draw_layouts;
/** Signature of the spans that #_grid_draw_spans was built from. */
static uint64_t _grid_draw_signature = UINT64_MAX;

/** Rebuild the drawing cache of the spans per tile when the spans changed. Called before drawing a viewport. */
void ViewportPrepareGridDraw()
{
	uint64_t sig = GridSpan::GetNumItems();
	for (const GridSpan *s : GridSpan::Iterate()) {
		sig = sig * 1000003 ^ (static_cast<uint64_t>(s->index.base()) << 40 | static_cast<uint64_t>(s->tile_a.base()) << 8 | to_underlying(s->line_type));
		sig = sig * 1000003 ^ s->tile_b.base();
	}
	if (sig == _grid_draw_signature) return;
	_grid_draw_signature = sig;
	_grid_draw_spans.clear();
	_grid_draw_layouts.clear();
	for (const GridSpan *s : GridSpan::Iterate()) {
		_grid_draw_spans.emplace_back(s->tile_a, s);
		_grid_draw_spans.emplace_back(s->tile_b, s);
	}
	std::sort(_grid_draw_spans.begin(), _grid_draw_spans.end(), [](const auto &a, const auto &b) { return a.first < b.first || (a.first == b.first && a.second->index < b.second->index); });
}

/**
 * The spans that end at a tile, from the drawing cache.
 * @param tile Structure tile.
 * @return The entries of #_grid_draw_spans of the tile.
 */
static std::span<const std::pair<TileIndex, const GridSpan *>> GridDrawSpansAt(TileIndex tile)
{
	auto lo = std::lower_bound(_grid_draw_spans.begin(), _grid_draw_spans.end(), tile, [](const auto &e, TileIndex t) { return e.first < t; });
	auto hi = lo;
	while (hi != _grid_draw_spans.end() && hi->first == tile) ++hi;
	return { lo, hi };
}

/**
 * Whether a line type hangs in the air.
 * @param type Line type.
 * @return False for underground cables.
 */
static bool GridIsOverhead(GridLineType type)
{
	return type != GridLineType::Cable;
}

/**
 * Look of the pylon of a tile: the heaviest overhead type that ends there, crossarms across the line.
 * @param tile Pylon tile.
 * @return The layout.
 */
static const GridTowerLayout &GridGetTowerLayout(TileIndex tile)
{
	auto it = _grid_draw_layouts.find(tile);
	if (it != _grid_draw_layouts.end()) return it->second;

	GridTowerLayout layout;
	bool overhead = false;
	bool any = false;
	/* Directions to the other ends of the overhead spans (or of all spans when only cables end here). */
	std::vector<std::pair<float, float>> dirs;
	for (const auto &[t, s] : GridDrawSpansAt(tile)) {
		any = true;
		if (GridIsOverhead(s->line_type)) {
			if (!overhead || to_underlying(s->line_type) > to_underlying(layout.drawn)) layout.drawn = s->line_type;
			if (!overhead) dirs.clear();
			overhead = true;
		} else {
			layout.cable = true;
			if (overhead) continue;
		}
		TileIndex other = s->GetOtherEnd(tile);
		float dx = static_cast<float>(TileX(other)) - TileX(tile);
		float dy = static_cast<float>(TileY(other)) - TileY(tile);
		float len = std::hypot(dx, dy);
		if (len > 0) dirs.emplace_back(dx / len, dy / len);
	}
	if (!overhead) {
		layout.drawn = any ? GridLineType::Cable : GridLineType::Standard;
		layout.cable = false;
	}

	/* Line direction at the pylon: the bisector of a pass-through pylon, otherwise the mean axis of the spans. */
	float lx = 1.0f, ly = 0.0f;
	if (dirs.size() == 2) {
		lx = dirs[1].first - dirs[0].first;
		ly = dirs[1].second - dirs[0].second;
	} else if (!dirs.empty()) {
		float c = 0, s = 0;
		for (auto [x, y] : dirs) {
			c += x * x - y * y;
			s += 2 * x * y;
		}
		if (std::hypot(c, s) > 1e-3f) {
			float angle = std::atan2(s, c) / 2;
			lx = std::cos(angle);
			ly = std::sin(angle);
		} else {
			lx = dirs[0].first;
			ly = dirs[0].second;
		}
	}
	float len = std::hypot(lx, ly);
	if (len < 1e-3f) {
		lx = 1.0f;
		ly = 0.0f;
		len = 1.0f;
	}
	layout.ux = -ly / len;
	layout.uy = lx / len;
	return _grid_draw_layouts.emplace(tile, layout).first->second;
}

/** A point in world pixels. */
struct GridWorldPoint {
	float x; ///< X.
	float y; ///< Y.
	float z; ///< Height.
};

/**
 * Drawing position of a world point.
 * @param x World X.
 * @param y World Y.
 * @param z World Z.
 * @param zoom Zoom level.
 * @return Position in the drawing area of a procedural sprite.
 */
static Point GridDrawPoint(float x, float y, float z, ZoomLevel zoom)
{
	float scale = static_cast<float>(ZOOM_BASE) / (1 << to_underlying(zoom));
	return { static_cast<int>(std::lround((y - x) * 2 * scale)), static_cast<int>(std::lround((y + x - z) * scale)) };
}

/** Helper to draw a structure in a frame turned with the line: s across the line, v along it, h up. */
struct GridTowerPainter {
	float cx; ///< World X of the foot of the structure.
	float cy; ///< World Y of the foot of the structure.
	float cz; ///< World Z of the foot of the structure.
	float ux; ///< Crossarm direction, X.
	float uy; ///< Crossarm direction, Y.
	ZoomLevel zoom; ///< Zoom level.

	/**
	 * Drawing position of a point of the structure.
	 * @param s Offset across the line.
	 * @param v Offset along the line.
	 * @param h Height.
	 * @return Drawing position.
	 */
	Point P(float s, float v, float h) const
	{
		return GridDrawPoint(this->cx + s * this->ux - v * this->uy, this->cy + s * this->uy + v * this->ux, this->cz + h, this->zoom);
	}

	/**
	 * Depth of a point of the structure towards the viewer (larger is nearer).
	 * @param s Offset across the line.
	 * @param v Offset along the line.
	 * @return Depth.
	 */
	float Depth(float s, float v) const
	{
		return s * (this->ux + this->uy) + v * (this->ux - this->uy);
	}

	/**
	 * Draw a line between two points of the structure.
	 * @param s1 First point, across.
	 * @param v1 First point, along.
	 * @param h1 First point, height.
	 * @param s2 Second point, across.
	 * @param v2 Second point, along.
	 * @param h2 Second point, height.
	 * @param colour Colour.
	 * @param width Width in world pixels (at least one drawing pixel).
	 */
	void Line(float s1, float v1, float h1, float s2, float v2, float h2, PixelColour colour, float width = 0.0f) const
	{
		Point a = this->P(s1, v1, h1);
		Point b = this->P(s2, v2, h2);
		GfxDrawLine(a.x, a.y, b.x, b.y, colour, this->W(width));
	}

	/**
	 * Width of a line in drawing pixels.
	 * @param width Width in world pixels.
	 * @return At least one.
	 */
	int W(float width) const
	{
		return std::max(1, static_cast<int>(width * static_cast<float>(ZOOM_BASE) / (1 << to_underlying(this->zoom)) + 0.5f));
	}
};

/** Colours of steel work, front and back. */
struct GridSteelColours {
	PixelColour front = GetColourGradient(Colours::Grey, Shade::Lighter); ///< Legs and arms in front.
	PixelColour brace = GetColourGradient(Colours::Grey, Shade::Light); ///< Bracing in front.
	PixelColour back = GetColourGradient(Colours::Grey, Shade::Normal); ///< Everything behind.
	PixelColour insulator = GetColourGradient(Colours::White, Shade::Lighter); ///< Insulators.
};

/**
 * Draw the body of a lattice tower: four legs tapering from the foot to the top, with X bracing on every face when zoomed in.
 * @param p Painter.
 * @param w0 Half width at the foot.
 * @param w1 Half width at the top.
 * @param top Height of the top.
 * @param front Whether to draw the faces in front (else the faces behind).
 */
static void DrawGridLatticeBody(const GridTowerPainter &p, float w0, float w1, float top, bool front)
{
	static const GridSteelColours steel;
	auto w = [&](float h) { return w0 + (w1 - w0) * h / top; };
	static const int8_t corners[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
	bool detail = p.zoom <= ZoomLevel::Normal;
	int panels = std::max(2, static_cast<int>(top / 6.0f));
	for (int f = 0; f < 4; f++) {
		const int8_t *c1 = corners[f];
		const int8_t *c2 = corners[(f + 1) % 4];
		bool is_front = p.Depth(c1[0] + c2[0], c1[1] + c2[1]) > 0;
		if (is_front != front) continue;
		PixelColour brace = front ? steel.brace : steel.back;
		if (detail) {
			for (int i = 0; i < panels; i++) {
				float h0 = top * i / panels, h1 = top * (i + 1) / panels;
				float a0 = w(h0), a1 = w(h1);
				p.Line(c1[0] * a0, c1[1] * a0, h0, c2[0] * a1, c2[1] * a1, h1, brace);
				p.Line(c2[0] * a0, c2[1] * a0, h0, c1[0] * a1, c1[1] * a1, h1, brace);
			}
		}
	}
	for (int c = 0; c < 4; c++) {
		bool is_front = p.Depth(corners[c][0], corners[c][1]) >= 0;
		if (is_front != front) continue;
		p.Line(corners[c][0] * w0, corners[c][1] * w0, 0, corners[c][0] * w1, corners[c][1] * w1, top, front ? steel.front : steel.back, 0.5f);
	}
}

/**
 * Draw one lattice crossarm with the insulator strings of its conductors.
 * @param p Painter.
 * @param body Half width of the tower body at the arm.
 * @param from Offset across the line where the arm starts (the body or the other arm).
 * @param tip Offset across the line of the tip.
 * @param h Height of the arm.
 * @param strings Length of the insulator strings (0 for none).
 * @param bundled Whether the conductors are bundles (a spacer under the string).
 */
static void DrawGridCrossarm(const GridTowerPainter &p, float body, float from, float tip, float h, float strings, bool bundled)
{
	static const GridSteelColours steel;
	p.Line(from, -body, h, tip, 0, h, steel.back);
	p.Line(from, body, h, tip, 0, h, steel.front, 0.5f);
	if (p.zoom <= ZoomLevel::Normal) p.Line(from, 0, h - 3, tip, 0, h, steel.brace);
	if (strings > 0 && p.zoom <= ZoomLevel::Out2x) {
		p.Line(tip, 0, h, tip, 0, h - strings, steel.insulator, 0.5f);
		if (bundled && p.zoom <= ZoomLevel::In2x) p.Line(tip - 0.6f, 0, h - strings, tip + 0.6f, 0, h - strings, steel.back);
	}
}

/**
 * Draw a pylon of a line type.
 * @param p Painter.
 * @param type Overhead line type.
 */
static void DrawGridTower(const GridTowerPainter &p, GridLineType type)
{
	static const GridSteelColours steel;
	const GridTowerShape &shape = _grid_tower_shapes[to_underlying(type)];
	switch (type) {
		case GridLineType::Light: {
			/* Wooden pole with a crossarm and pin insulators. */
			PixelColour wood = GetColourGradient(Colours::Brown, Shade::Dark);
			PixelColour arm = GetColourGradient(Colours::Brown, Shade::Light);
			/* The pole stands a little behind the crossarm (along the line), so the middle pin is free. */
			const float pole = -1.0f;
			p.Line(0, pole, 0, 0, pole, shape.height, wood, 1.2f);
			p.Line(-5.5f, 0, 19.5f, 5.5f, 0, 19.5f, arm, 0.8f);
			if (p.zoom <= ZoomLevel::Normal) {
				p.Line(-3.0f, 0, 19.5f, 0, pole, 16.5f, arm);
				p.Line(3.0f, 0, 19.5f, 0, pole, 16.5f, arm);
			}
			if (p.zoom <= ZoomLevel::Out2x) {
				for (const GridConductorPoint &c : std::span(shape.points.data(), shape.conductors)) p.Line(c.s, 0, 19.5f, c.s, 0, c.h, steel.insulator, 0.8f);
			}
			break;
		}

		case GridLineType::Standard: {
			/* Body up to the waist, a V-shaped head holding a wide crossarm, the middle phase in the window, earth peak. */
			const float waist = 31, arm = shape.points[0].h + 4;
			DrawGridLatticeBody(p, 3.4f, 1.6f, waist, false);
			/* The two legs of the head, each a narrow truss from the waist to the crossarm. */
			for (float side : { -1.0f, 1.0f }) {
				p.Line(side * 1.6f, -1.6f, waist, side * 4.5f, -1.0f, arm, steel.back);
				p.Line(side * 1.6f, 1.6f, waist, side * 4.5f, 1.0f, arm, side > 0 ? steel.front : steel.back, 0.5f);
			}
			p.Line(shape.points[0].s, -1.0f, arm, shape.points[2].s, -1.0f, arm, steel.back);
			DrawGridCrossarm(p, 1.0f, -4.5f, shape.points[0].s, arm, 4, false);
			DrawGridCrossarm(p, 1.0f, 4.5f, shape.points[2].s, arm, 4, false);
			p.Line(-4.5f, 1.0f, arm, 4.5f, 1.0f, arm, steel.front, 0.5f);
			if (p.zoom <= ZoomLevel::Out2x) p.Line(0, 0, arm, 0, 0, shape.points[1].h, steel.insulator, 0.5f);
			/* Earth wire peak. */
			p.Line(-2.0f, 0, arm, 0, 0, shape.earth_point.h, steel.front);
			p.Line(2.0f, 0, arm, 0, 0, shape.earth_point.h, steel.front);
			DrawGridLatticeBody(p, 3.4f, 1.6f, waist, true);
			break;
		}

		case GridLineType::Heavy: {
			/* Tall tapering body with three crossarms on each side. */
			const float w0 = 5.0f, w1 = 1.0f, top = shape.height;
			auto w = [&](float h) { return w0 + (w1 - w0) * h / top; };
			DrawGridLatticeBody(p, w0, w1, top, false);
			for (int i = 0; i < 3; i++) {
				const GridConductorPoint &c = shape.points[i];
				float h = c.h + 4;
				DrawGridCrossarm(p, w(h), -w(h), c.s, h, 4, true);
				DrawGridCrossarm(p, w(h), w(h), -c.s, h, 4, true);
			}
			DrawGridLatticeBody(p, w0, w1, top, true);
			break;
		}

		default: NOT_REACHED();
	}
}

/**
 * Draw the sealing end of a cable: a steel frame with three terminals, the cable cores coming up out of the ground.
 * @param p Painter, centred at the sealing end with the crossarm direction across the cable.
 */
static void DrawGridSealingEnd(const GridTowerPainter &p)
{
	static const GridSteelColours steel;
	PixelColour cable = GetColourGradient(Colours::Grey, Shade::Darkest);
	const float frame = 4.5f;
	for (float s : { -3.5f, 3.5f }) p.Line(s, 0, 0, s, 0, frame, steel.back, 0.5f);
	for (float s : { -2.5f, 0.0f, 2.5f }) p.Line(0, 0, 0.5f, s, 0, frame, cable, 0.5f);
	p.Line(-3.5f, 0, frame, 3.5f, 0, frame, steel.front, 0.6f);
	if (p.zoom <= ZoomLevel::Out2x) {
		for (float s : { -2.5f, 0.0f, 2.5f }) p.Line(s, 0, frame, s, 0, frame + 4, steel.insulator, 0.9f);
	}
}

/**
 * Call a function for every span that ends at a tile, with the direction towards its other end.
 * @param tile Structure tile.
 * @param func Function called with the span and the unit direction (x, y).
 */
template <typename F>
static void GridForEachSpanDirection(TileIndex tile, F func)
{
	for (const auto &[t, s] : GridDrawSpansAt(tile)) {
		TileIndex other = s->GetOtherEnd(tile);
		float dx = static_cast<float>(TileX(other)) - TileX(tile);
		float dy = static_cast<float>(TileY(other)) - TileY(tile);
		float len = std::hypot(dx, dy);
		if (len > 0) func(s, dx / len, dy / len);
	}
}

/**
 * Draw a substation gantry across a line that ends here.
 * @param p Painter, centred at the gantry.
 * @param shape Gantry shape.
 */
static void DrawGridGantry(const GridTowerPainter &p, const GridTowerShape &shape)
{
	static const GridSteelColours steel;
	float half = 0;
	for (const GridConductorPoint &c : std::span(shape.points.data(), shape.conductors)) half = std::max(half, std::abs(c.s));
	half += 1.5f;
	float beam = shape.points[0].h + 2;
	for (float s : { -half, half }) p.Line(s, 0, 0, s, 0, beam + 1, steel.front, 0.5f);
	p.Line(-half, 0, beam, half, 0, beam, steel.front, 0.5f);
	if (p.zoom <= ZoomLevel::Normal) p.Line(-half, 0, beam - 1.5f, half, 0, beam - 1.5f, steel.back);
	p.Line(0, 0, beam, 0, 0, shape.earth_point.h, steel.front);
	if (p.zoom <= ZoomLevel::Out2x) {
		for (const GridConductorPoint &c : std::span(shape.points.data(), shape.conductors)) p.Line(c.s, 0, beam, c.s, 0, c.h, steel.insulator, 0.5f);
	}
}

/**
 * Draw procedure of a pylon or of the gantries of a substation.
 * @param ps The structure: a is the foot of the structure (tile centre), b.x the structure tile, param the object type.
 * @param zoom Zoom level.
 */
static void DrawGridLineStructurePiece(const ViewportProceduralSprite &ps, ZoomLevel zoom)
{
	TileIndex tile{static_cast<uint32_t>(ps.b.x)};
	if (GB(ps.param, 0, 8) == OBJECT_PYLON) {
		const GridTowerLayout &layout = GridGetTowerLayout(tile);
		GridTowerPainter p{ static_cast<float>(ps.a.x), static_cast<float>(ps.a.y), static_cast<float>(ps.a.z), layout.ux, layout.uy, zoom };
		if (layout.drawn == GridLineType::Cable) {
			/* Only cables: a joint bay with a marker post, no pylon. */
			GfxFillPolygon(std::array<Point, 4>{ p.P(-2.5f, -2.5f, 0.5f), p.P(2.5f, -2.5f, 0.5f), p.P(2.5f, 2.5f, 0.5f), p.P(-2.5f, 2.5f, 0.5f) }, GetColourGradient(Colours::Grey, Shade::Light));
			p.Line(2.0f, 2.0f, 0.5f, 2.0f, 2.0f, 6, GetColourGradient(Colours::Yellow, Shade::Light), 0.8f);
			return;
		}
		/* A cable leaving an overhead line starts at a sealing end beside the pylon. */
		if (layout.cable) {
			GridForEachSpanDirection(tile, [&](const GridSpan *s, float dx, float dy) {
				if (!GridIsOverhead(s->line_type)) DrawGridSealingEnd({ p.cx + dx * GRID_GANTRY_OFFSET, p.cy + dy * GRID_GANTRY_OFFSET, p.cz, -dy, dx, zoom });
			});
		}
		DrawGridTower(p, layout.drawn);
		return;
	}

	/* Substation: a gantry for every overhead line and a sealing end for every cable, at the side of its line. */
	GridForEachSpanDirection(tile, [&](const GridSpan *s, float dx, float dy) {
		GridTowerPainter p{ ps.a.x + dx * GRID_GANTRY_OFFSET, ps.a.y + dy * GRID_GANTRY_OFFSET, static_cast<float>(ps.a.z), -dy, dx, zoom };
		if (GridIsOverhead(s->line_type)) {
			DrawGridGantry(p, _grid_gantry_shapes[s->line_type == GridLineType::Heavy ? 1 : 0]);
		} else {
			DrawGridSealingEnd(p);
		}
	});
	/* The tie line of an interconnector ends on a double circuit gantry facing the map edge. */
	if (_grid_interconnectors.contains(tile)) {
		TileIndex edge = GridInterconnectorEdgeTile(tile);
		float dx = static_cast<float>(TileX(edge)) - TileX(tile);
		float dy = static_cast<float>(TileY(edge)) - TileY(tile);
		float len = std::hypot(dx, dy);
		if (len > 0) {
			dx /= len;
			dy /= len;
			DrawGridGantry({ ps.a.x + dx * GRID_GANTRY_OFFSET, ps.a.y + dy * GRID_GANTRY_OFFSET, static_cast<float>(ps.a.z), -dy, dx, zoom }, _grid_gantry_shapes[1]);
		}
	}
}

/**
 * Add the procedurally drawn pylon or substation gantries of a tile, depth sorted like a sprite.
 * @param ti Tile being drawn.
 * @param type Object type (#OBJECT_PYLON or #OBJECT_SUBSTATION).
 */
void DrawGridLineStructureTile(const TileInfo *ti, ObjectType type)
{
	const int32_t half = static_cast<int32_t>(TILE_SIZE / 2);
	Coord3D<int32_t> foot{ static_cast<int32_t>(ti->x) + half, static_cast<int32_t>(ti->y) + half, GetTileMaxPixelZ(ti->tile) };
	Coord3D<int32_t> bb_min, bb_max;
	int height;
	if (type == OBJECT_PYLON) {
		const GridTowerLayout &layout = GridGetTowerLayout(ti->tile);
		height = layout.drawn == GridLineType::Cable ? 4 : _grid_tower_shapes[to_underlying(layout.drawn)].height;
		bb_min = { foot.x - 2, foot.y - 2, foot.z };
		bb_max = { foot.x + 1, foot.y + 1, foot.z + height };
	} else {
		if (GridDrawSpansAt(ti->tile).empty() && !_grid_interconnectors.contains(ti->tile)) return;
		/* Above the transformers of the substation sprite (same tile), so the gantries are drawn after them. */
		height = 18;
		bb_min = { foot.x - half, foot.y - half, foot.z + 1 };
		bb_max = { foot.x + half, foot.y + half, foot.z + 24 };
	}
	/* The tile and everything above it up to the top of the structure; crossarms reach beyond the tile. */
	int margin = static_cast<int>(ZOOM_BASE) * 36;
	Point top = RemapCoords(foot.x, foot.y, foot.z + height);
	Point bottom = RemapCoords(foot.x, foot.y, foot.z);
	Rect screen{ bottom.x - margin, top.y - margin, bottom.x + margin, bottom.y + margin };
	AddSortableProceduralToDraw({ &DrawGridLineStructurePiece, foot, { static_cast<int32_t>(ti->tile.base()), 0, 0 }, static_cast<uint32_t>(type) }, bb_min, bb_max, screen);
}

/** The conductors of one span as drawn this frame. */
struct GridWireSpan {
	std::array<GridWorldPoint, 7> a; ///< Conductors at the first end; the earth wire follows the conductors.
	std::array<GridWorldPoint, 7> b; ///< Conductors at the second end.
	uint8_t count; ///< Number of conductors.
	bool earth; ///< Whether the earth wire (index #count) is drawn.
	bool bundled; ///< Whether the conductors are bundles.
	bool underground; ///< Cable: one trace following the ground.
	std::array<uint8_t, 2> reduced; ///< Conductors drawn when zoomed out 2x.
	uint8_t reduced_count; ///< Number of entries of #reduced used.
	float sag; ///< Sag in the middle of the span in world pixels.
	PixelColour colour; ///< Colour of the conductors.
	uint8_t dash; ///< Dash length, 0 for solid.

	/**
	 * Position of a wire at a point of the span.
	 * @param k Wire index.
	 * @param t Position along the span, 0..1.
	 * @return World position.
	 */
	GridWorldPoint At(uint k, float t) const
	{
		const GridWorldPoint &p = this->a[k], &q = this->b[k];
		GridWorldPoint r{ p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t, 0 };
		if (this->underground) {
			r.z = GetSlopePixelZ(Clamp(static_cast<int>(r.x), 0, static_cast<int>(Map::SizeX() * TILE_SIZE - 1)), Clamp(static_cast<int>(r.y), 0, static_cast<int>(Map::SizeY() * TILE_SIZE - 1))) + 1.0f;
		} else {
			r.z = p.z + (q.z - p.z) * t - 4 * this->sag * t * (1 - t);
		}
		return r;
	}
};

/** Spans being drawn in the current viewport drawing; the wire pieces refer to them by index. */
static std::vector<GridWireSpan> _grid_wire_spans;

/**
 * Draw procedure of a piece of the wires of a span.
 * @param ps The piece: a.x and b.x are the start and end along the span (in 1/#GRID_WIRE_T_ONE), param the index in #_grid_wire_spans.
 * @param zoom Zoom level.
 */
static void DrawGridWirePiece(const ViewportProceduralSprite &ps, ZoomLevel zoom)
{
	if (ps.param >= _grid_wire_spans.size()) return;
	const GridWireSpan &w = _grid_wire_spans[ps.param];
	float t0 = static_cast<float>(ps.a.x) / GRID_WIRE_T_ONE, t1 = static_cast<float>(ps.b.x) / GRID_WIRE_T_ONE;
	int width = std::max(1, UnScaleByZoom(static_cast<int>(ZOOM_BASE) / 2, zoom));

	auto draw = [&](uint k, PixelColour colour, int line_width, int dy) {
		GridWorldPoint p = w.At(k, t0), q = w.At(k, t1);
		Point a = GridDrawPoint(p.x, p.y, p.z, zoom), b = GridDrawPoint(q.x, q.y, q.z, zoom);
		GfxDrawLine(a.x, a.y + dy, b.x, b.y + dy, colour, line_width, w.dash);
	};

	if (w.underground || zoom >= ZoomLevel::Out4x) {
		/* One line for the whole span: the cable trace, or the mean of the conductors when zoomed far out. */
		if (w.underground) {
			draw(0, w.colour, width, 0);
			return;
		}
		GridWorldPoint p{}, q{};
		for (uint k = 0; k < w.count; k++) {
			GridWorldPoint pk = w.At(k, t0), qk = w.At(k, t1);
			p = { p.x + pk.x / w.count, p.y + pk.y / w.count, p.z + pk.z / w.count };
			q = { q.x + qk.x / w.count, q.y + qk.y / w.count, q.z + qk.z / w.count };
		}
		Point a = GridDrawPoint(p.x, p.y, p.z, zoom), b = GridDrawPoint(q.x, q.y, q.z, zoom);
		GfxDrawLine(a.x, a.y, b.x, b.y, w.colour, 1, w.dash);
		return;
	}

	if (zoom == ZoomLevel::Out2x) {
		for (uint i = 0; i < w.reduced_count; i++) draw(w.reduced[i], w.colour, 1, 0);
		return;
	}

	if (w.earth) draw(w.count, GetColourGradient(Colours::Grey, Shade::Normal), 1, 0);
	for (uint k = 0; k < w.count; k++) {
		if (w.bundled && zoom <= ZoomLevel::In2x) {
			/* Twin bundles: two subconductors a little apart. */
			int gap = UnScaleByZoom(static_cast<int>(ZOOM_BASE) / 2, zoom);
			draw(k, w.colour, 1, 0);
			draw(k, w.colour, 1, gap);
		} else {
			draw(k, w.colour, width, 0);
		}
	}
}

/**
 * Colour of the conductors of a span in the current overlay mode.
 * @param s Span.
 * @return Colour.
 */
static PixelColour GridSpanColour(const GridSpan *s)
{
	if (!s->IsInService()) return GetColourGradient(Colours::Red, Shade::Normal);
	if (_grid_overlay_mode != GridOverlayMode::Loading) {
		const GridLineTypeSpec &spec = GetGridLineTypeSpec(s->line_type);
		switch (s->line_type) {
			case GridLineType::Light: return GetColourGradient(spec.colour, Shade::Darkest);
			case GridLineType::Cable: return GetColourGradient(spec.colour, Shade::Dark);
			default: return GetColourGradient(spec.colour, Shade::Light);
		}
	}

	int percent = GridGetSpanLoadingPercent(s);
	if (percent < 50) return GetColourGradient(Colours::Green, Shade::Light);
	if (percent < 80) return GetColourGradient(Colours::Yellow, Shade::Normal);
	if (percent < 100) return GetColourGradient(Colours::Orange, Shade::Normal);
	return GetColourGradient(Colours::Red, Shade::Lighter);
}

/**
 * Where the conductors of a span hang at one of its ends.
 * @param tile End of the span.
 * @param other Other end of the span.
 * @param type Line type of the span.
 * @param count Number of conductors drawn (three per circuit).
 * @param lx Left of the span direction (from its first to its second end), X.
 * @param ly Left of the span direction, Y.
 * @param[out] out Conductors, then the earth wire.
 * @param[out] earth Whether there is an earth wire at this end.
 */
static void GridSpanEndPoints(TileIndex tile, TileIndex other, GridLineType type, uint count, float lx, float ly, std::array<GridWorldPoint, 7> &out, bool &earth)
{
	float cx = static_cast<float>(TileX(tile) * TILE_SIZE + TILE_SIZE / 2);
	float cy = static_cast<float>(TileY(tile) * TILE_SIZE + TILE_SIZE / 2);
	float cz = static_cast<float>(GetTileMaxPixelZ(tile));
	ObjectType structure = GetGridStructureType(tile);

	/* Crossarm direction at this end and the shape that holds the conductors. */
	float ux = lx, uy = ly;
	const GridTowerShape *shape = type == GridLineType::Cable ? nullptr : &_grid_tower_shapes[to_underlying(type)];
	bool sealing_end = shape == nullptr && (structure == OBJECT_SUBSTATION || (structure == OBJECT_PYLON && GridGetTowerLayout(tile).drawn != GridLineType::Cable));
	if (sealing_end) {
		/* The cable comes out of the ground below the sealing end, beside the pylon or the substation. */
		float dx = static_cast<float>(TileX(other)) - TileX(tile);
		float dy = static_cast<float>(TileY(other)) - TileY(tile);
		float len = std::max(1e-3f, std::hypot(dx, dy));
		cx += dx / len * GRID_GANTRY_OFFSET;
		cy += dy / len * GRID_GANTRY_OFFSET;
	} else if (structure == OBJECT_PYLON) {
		const GridTowerLayout &layout = GridGetTowerLayout(tile);
		ux = layout.ux;
		uy = layout.uy;
		if (shape != nullptr) shape = &_grid_tower_shapes[to_underlying(layout.drawn)];
	} else if (structure == OBJECT_SUBSTATION) {
		float dx = static_cast<float>(TileX(other)) - TileX(tile);
		float dy = static_cast<float>(TileY(other)) - TileY(tile);
		float len = std::max(1e-3f, std::hypot(dx, dy));
		cx += dx / len * GRID_GANTRY_OFFSET;
		cy += dy / len * GRID_GANTRY_OFFSET;
		ux = -dy / len;
		uy = dx / len;
		if (shape != nullptr) shape = &_grid_gantry_shapes[type == GridLineType::Heavy ? 1 : 0];
	}
	/* Keep the left conductor on the left at both ends, whichever way the crossarm points. */
	if (ux * lx + uy * ly < 0) {
		ux = -ux;
		uy = -uy;
	}

	earth = false;
	if (shape == nullptr) {
		out[0] = { cx, cy, cz + 1 };
		return;
	}
	auto place = [&](const GridConductorPoint &c) { return GridWorldPoint{ cx + c.s * ux, cy + c.s * uy, cz + c.h }; };
	for (uint k = 0; k < count; k++) {
		/* A single circuit on a double circuit structure hangs on its left side. */
		uint index = shape->conductors > count ? k + 3 : k;
		out[k] = place(shape->points[index]);
	}
	if (shape->earth && _grid_tower_shapes[to_underlying(type)].earth) {
		out[count] = place(shape->earth_point);
		earth = true;
	}
}

/**
 * Add the wires of all power line spans to the viewport being drawn, cut into pieces per tile,
 * so they are depth sorted with buildings, vehicles and structures like any sprite.
 * Called from ViewportDoDraw after the landscape has been added.
 * @param dpi Area being drawn, in viewport coordinates.
 */
void ViewportAddGridWires(const DrawPixelInfo *dpi)
{
	_grid_wire_spans.clear();
	if (_grid_overlay_mode == GridOverlayMode::Off) return;

	const int zb = static_cast<int>(ZOOM_BASE);
	const int margin = zb * 4;
	struct WireRun {
		TileIndex tile_a; ///< First end.
		TileIndex tile_b; ///< Second end.
		GridLineType type; ///< Drawn like this line type.
		PixelColour colour; ///< Colour.
		uint8_t dash; ///< Dash length, 0 for solid.
		uint8_t circuits; ///< Number of circuits.
		uint length; ///< Length in tiles.
	};
	std::vector<WireRun> runs;
	for (const GridSpan *s : GridSpan::Iterate()) {
		const GridLineTypeSpec &spec = GetGridLineTypeSpec(s->line_type);
		uint8_t dash = !s->IsInService() ? 3 : (GridIsOverhead(s->line_type) ? 0 : 2);
		runs.push_back({ s->tile_a, s->tile_b, s->line_type, GridSpanColour(s), dash, spec.circuits, s->GetLength() });
	}
	/* Interconnectors: a heavy tie line from the substation to the map edge, one circuit per level (at most two drawn). */
	for (const auto &[tile, ic] : _grid_interconnectors) {
		TileIndex edge = GridInterconnectorEdgeTile(tile);
		if (edge == tile) continue;
		runs.push_back({ tile, edge, GridLineType::Heavy, GetColourGradient(Colours::Purple, Shade::Dark), 0, static_cast<uint8_t>(std::min<uint>(2, ic.level)), std::max(1u, DistanceMax(tile, edge)) });
	}

	bool far = dpi->zoom >= ZoomLevel::Out4x;
	for (const WireRun &s : runs) {
		bool underground = !GridIsOverhead(s.type);
		int sag = underground ? 0 : 3 + static_cast<int>(s.length);

		/* Skip spans outside the drawing area (the structures are at most 60 world pixels high and 10 wide). */
		int ax = TileX(s.tile_a) * TILE_SIZE + TILE_SIZE / 2, ay = TileY(s.tile_a) * TILE_SIZE + TILE_SIZE / 2;
		int bx = TileX(s.tile_b) * TILE_SIZE + TILE_SIZE / 2, by = TileY(s.tile_b) * TILE_SIZE + TILE_SIZE / 2;
		Point pa = RemapCoords(ax, ay, GetTileMaxPixelZ(s.tile_a));
		Point pb = RemapCoords(bx, by, GetTileMaxPixelZ(s.tile_b));
		int side = zb * 2 * 14;
		if (std::max(pa.x, pb.x) + side < dpi->left || std::min(pa.x, pb.x) - side >= dpi->left + dpi->width) continue;
		if (std::max(pa.y, pb.y) + (sag + 16) * zb < dpi->top || std::min(pa.y, pb.y) - 64 * zb >= dpi->top + dpi->height) continue;

		/* Where the conductors hang at both ends; "left" is seen from the first end towards the second. */
		GridWireSpan w{};
		float dx = static_cast<float>(bx - ax), dy = static_cast<float>(by - ay);
		float len = std::max(1e-3f, std::hypot(dx, dy));
		bool earth_a, earth_b;
		w.count = underground ? 1 : s.circuits * 3;
		GridSpanEndPoints(s.tile_a, s.tile_b, s.type, w.count, -dy / len, dx / len, w.a, earth_a);
		GridSpanEndPoints(s.tile_b, s.tile_a, s.type, w.count, -dy / len, dx / len, w.b, earth_b);
		w.underground = underground;
		w.earth = earth_a && earth_b;
		w.bundled = s.type == GridLineType::Heavy;
		const GridTowerShape &shape = _grid_tower_shapes[to_underlying(underground ? GridLineType::Standard : s.type)];
		w.reduced = shape.reduced;
		w.reduced_count = shape.reduced_count;
		if (w.count == 3 && shape.conductors == 6) {
			/* A single circuit interconnector: the outer conductors of its circuit. */
			w.reduced = { 0, 2 };
		}
		w.sag = static_cast<float>(sag);
		w.colour = s.colour;
		w.dash = s.dash;
		uint wires = w.count + (w.earth ? 1 : 0);
		uint32_t index = static_cast<uint32_t>(_grid_wire_spans.size());
		_grid_wire_spans.push_back(w);

		/* Cut the centre line at every tile border, and once more inside every tile to follow the sag. */
		std::vector<float> cuts = { 0.0f, 1.0f };
		auto add_borders = [&cuts](int from, int to) {
			if (from == to) return;
			int lo = std::min(from, to), hi = std::max(from, to);
			for (int c = (lo / static_cast<int>(TILE_SIZE) + 1) * static_cast<int>(TILE_SIZE); c < hi; c += TILE_SIZE) {
				cuts.push_back(static_cast<float>(c - from) / (to - from));
			}
		};
		add_borders(ax, bx);
		add_borders(ay, by);
		std::sort(cuts.begin(), cuts.end());
		if (!far) {
			size_t borders = cuts.size();
			for (size_t i = 0; i + 1 < borders; i++) cuts.push_back((cuts[i] + cuts[i + 1]) / 2);
			std::sort(cuts.begin(), cuts.end());
		}

		const int32_t ts = static_cast<int32_t>(TILE_SIZE);
		for (size_t i = 0; i + 1 < cuts.size(); i++) {
			float t0 = cuts[i], t1 = cuts[i + 1];
			if (t1 - t0 < 1e-5f) continue;
			/* Extent of all wires of the piece, in world and in viewport coordinates. */
			float zmin = 1e9f, zmax = -1e9f;
			Rect screen{ INT_MAX, INT_MAX, INT_MIN, INT_MIN };
			for (uint k = 0; k < wires; k++) {
				for (float t : { t0, t1 }) {
					GridWorldPoint p = w.At(k, t);
					zmin = std::min(zmin, p.z);
					zmax = std::max(zmax, p.z);
					Point sp = RemapCoords(static_cast<int>(p.x), static_cast<int>(p.y), static_cast<int>(p.z));
					screen.left = std::min(screen.left, sp.x - margin);
					screen.top = std::min(screen.top, sp.y - margin);
					screen.right = std::max(screen.right, sp.x + margin);
					screen.bottom = std::max(screen.bottom, sp.y + margin);
				}
			}
			/* The bounding box follows the centre line and stays within its tile. */
			float tm = (t0 + t1) / 2;
			float mx = ax + dx * tm, my = ay + dy * tm;
			int32_t tx = static_cast<int32_t>(mx) & ~(ts - 1), ty = static_cast<int32_t>(my) & ~(ts - 1);
			float px = ax + dx * t0, py = ay + dy * t0, qx = ax + dx * t1, qy = ay + dy * t1;
			Coord3D<int32_t> bb_min{ Clamp(static_cast<int32_t>(std::min(px, qx)), tx, tx + ts - 1), Clamp(static_cast<int32_t>(std::min(py, qy)), ty, ty + ts - 1), static_cast<int32_t>(zmin) - 1 };
			Coord3D<int32_t> bb_max{ Clamp(static_cast<int32_t>(std::max(px, qx)), tx, tx + ts - 1), Clamp(static_cast<int32_t>(std::max(py, qy)), ty, ty + ts - 1), static_cast<int32_t>(zmax) + 1 };
			Coord3D<int32_t> from{ static_cast<int32_t>(t0 * GRID_WIRE_T_ONE), 0, 0 };
			Coord3D<int32_t> to{ static_cast<int32_t>(t1 * GRID_WIRE_T_ONE), 0, 0 };
			AddSortableProceduralToDraw({ &DrawGridWirePiece, from, to, index }, bb_min, bb_max, screen);
		}
	}
}
