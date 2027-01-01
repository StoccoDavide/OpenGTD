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
#include "../timer/timer.h"
#include "../timer/timer_game_tick.h"
#include "../transparency.h"
#include "../widgets/grid_widget.h"
#include "grid.h"
#include "grid_cmd.h"
#include "grid_sim.h"
#include "grid_gui.h"
#include "grid_planner.h"
#include "grid_planner_cmd.h"
#include "../core/backup_type.hpp"
#include "../core/geometry_func.hpp"
#include "grid_sim.h"
#include "../newgrf_object.h"
#include "../help_gui.h"
#include "../graph_gui.h"
#include "../dropdown_type.h"
#include "../dropdown_func.h"
#include "grid_line_types.h"
#include "grid_interconnector.h"
#include "grid_plant_types.h"

#include "../table/strings.h"
#include "../table/sprites.h"

#include "../safeguards.h"

/** Current overlay mode of the main viewport (client side only). */
GridOverlayMode _grid_overlay_mode = GridOverlayMode::Wires;

/** First end of the line currently being drawn with the line tool (client side only). */
static TileIndex _grid_line_start = INVALID_TILE;
/** Whether the line tool is active (client side only). */
static bool _grid_line_tool_active = false;
/** Line type built by the line tool and the route planner, and the target of the upgrade tool (client side only). */
static GridLineType _grid_line_type = GridLineType::Standard;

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
 * Height at which wires of a line type attach to a structure.
 * @param tile Structure tile.
 * @param type Line type.
 * @return Height in world pixels (0 for underground cables).
 */
static int GridWireHeight(TileIndex tile, GridLineType type = GridLineType::Standard)
{
	const GridLineTypeSpec &spec = GetGridLineTypeSpec(type);
	if (spec.wire_height == 0) return 0;
	return GetGridStructureType(tile) == OBJECT_SUBSTATION ? GRID_SUBSTATION_WIRE_HEIGHT : spec.wire_height;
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
	if (_grid_overlay_mode != GridOverlayMode::Loading) {
		if (s->line_type == GridLineType::Standard) return PC_BLACK;
		return GetColourGradient(GetGridLineTypeSpec(s->line_type).colour, Shade::Dark);
	}

	int percent = GridGetSpanLoadingPercent(s);
	if (percent < 50) return GetColourGradient(Colours::Green, Shade::Light);
	if (percent < 80) return GetColourGradient(Colours::Yellow, Shade::Normal);
	if (percent < 100) return GetColourGradient(Colours::Orange, Shade::Normal);
	return GetColourGradient(Colours::Red, Shade::Lighter);
}

/**
 * Helper to draw a procedural grid structure in world coordinates relative to its tile.
 */
struct GridStructurePainter {
	Coord3D<int32_t> origin; ///< World coordinates of the north corner of the tile at its highest height.
	ZoomLevel zoom; ///< Zoom level.

	/**
	 * Drawing position of a point of the tile.
	 * @param x X offset in the tile (world pixels).
	 * @param y Y offset in the tile (world pixels).
	 * @param z Height above the tile (world pixels).
	 * @return Drawing position.
	 */
	Point P(int x, int y, int z) const { return ViewportProceduralPoint(this->origin.x + x, this->origin.y + y, this->origin.z + z, this->zoom); }

	/**
	 * Length in world pixels as drawing pixels, at least one.
	 * @param len Length in world pixels.
	 * @return Length in drawing pixels.
	 */
	int L(int len) const { return std::max(1, UnScaleByZoom(len * static_cast<int>(ZOOM_BASE), this->zoom)); }

	/**
	 * Fill a box of the tile with shaded faces (top, south-west and south-east face).
	 * @param x X offset of the box.
	 * @param y Y offset of the box.
	 * @param z Z offset of the box.
	 * @param dx Size in X.
	 * @param dy Size in Y.
	 * @param dz Height.
	 * @param colour Colour gradient of the box.
	 */
	void Box(int x, int y, int z, int dx, int dy, int dz, Colours colour) const
	{
		GfxFillPolygon(std::array<Point, 4>{ this->P(x, y + dy, z), this->P(x + dx, y + dy, z), this->P(x + dx, y + dy, z + dz), this->P(x, y + dy, z + dz) }, GetColourGradient(colour, Shade::Dark));
		GfxFillPolygon(std::array<Point, 4>{ this->P(x + dx, y, z), this->P(x + dx, y + dy, z), this->P(x + dx, y + dy, z + dz), this->P(x + dx, y, z + dz) }, GetColourGradient(colour, Shade::Normal));
		GfxFillPolygon(std::array<Point, 4>{ this->P(x, y, z + dz), this->P(x + dx, y, z + dz), this->P(x + dx, y + dy, z + dz), this->P(x, y + dy, z + dz) }, GetColourGradient(colour, Shade::Lighter));
	}
};

/**
 * Draw a wind turbine: tapered white tower with a band in company colour, nacelle and three rotating blades.
 * @param p Painter of the tile.
 * @param company_colour Colour of the owner.
 * @param phase Rotor position, 0..11.
 */
static void DrawGridWindTurbine(const GridStructurePainter &p, Colours company_colour, uint phase)
{
	/* Concrete foundation and the tower. */
	p.Box(5, 5, 0, 6, 6, 1, Colours::Grey);
	Point base = p.P(8, 8, 1);
	Point top = p.P(8, 8, 54);
	int wb = p.L(2), wt = std::max(1, p.L(1) / 2);
	GfxFillPolygon(std::array<Point, 4>{ Point{base.x - wb, base.y}, Point{base.x, base.y}, Point{top.x, top.y}, Point{top.x - wt, top.y} }, GetColourGradient(Colours::White, Shade::Lighter));
	GfxFillPolygon(std::array<Point, 4>{ Point{base.x, base.y}, Point{base.x + wb, base.y}, Point{top.x + wt, top.y}, Point{top.x, top.y} }, GetColourGradient(Colours::Grey, Shade::Lightest));
	/* Band in company colour near the foot of the tower. */
	Point band_lo = p.P(8, 8, 4), band_hi = p.P(8, 8, 8);
	GfxFillRect(band_lo.x - wb + 1, band_hi.y, band_lo.x + wb - 1, band_lo.y, GetColourGradient(company_colour, Shade::Normal));

	/* Nacelle, pointing north-west. */
	p.Box(6, 7, 53, 5, 2, 3, Colours::White);
	Point hub = p.P(11, 8, 55);

	/* Three blades, 120 degrees apart, as thin triangles in the rotor plane. */
	static const int8_t blade_dx[12] = { 0, 9, 16, 18, 16, 9, 0, -9, -16, -18, -16, -9 };
	static const int8_t blade_dy[12] = { -18, -16, -9, 0, 9, 16, 18, 16, 9, 0, -9, -16 };
	int len = p.L(20);
	PixelColour blade = GetColourGradient(Colours::White, Shade::Lightest);
	PixelColour edge = GetColourGradient(Colours::Grey, Shade::Light);
	for (uint i = 0; i < 3; i++) {
		uint k = (phase + i * 4) % 12;
		int dx = blade_dx[k] * len / 18;
		int dy = blade_dy[k] * len / 18;
		/* Perpendicular offset for the blade root width; the rotor is seen slightly from the side. */
		int px = -dy * p.L(2) / std::max(1, len * 2), py = dx * p.L(2) / std::max(1, len * 2);
		GfxFillPolygon(std::array<Point, 3>{ Point{hub.x + px, hub.y + py}, Point{hub.x - px, hub.y - py}, Point{hub.x + dx * 2 / 3, hub.y + dy}, }, blade);
		GfxDrawLine(hub.x, hub.y, hub.x + dx * 2 / 3, hub.y + dy, edge);
	}
	GfxFillRect(hub.x - p.L(1) / 2, hub.y - p.L(1) / 2, hub.x + p.L(1) / 2, hub.y + p.L(1) / 2, GetColourGradient(Colours::Grey, Shade::Normal));
}

/**
 * Draw a solar farm: three rows of tilted dark blue panels on posts, and an inverter in company colour.
 * @param p Painter of the tile.
 * @param company_colour Colour of the owner.
 */
static void DrawGridSolarFarm(const GridStructurePainter &p, Colours company_colour)
{
	PixelColour panel = GetColourGradient(Colours::DarkBlue, Shade::Dark);
	PixelColour shine = GetColourGradient(Colours::LightBlue, Shade::Normal);
	PixelColour frame = GetColourGradient(Colours::Grey, Shade::Lighter);
	PixelColour post = GetColourGradient(Colours::Grey, Shade::Darker);
	for (int row = 0; row < 3; row++) {
		int y = 2 + row * 5;
		for (int x : { 3, 12 }) {
			Point a = p.P(x, y + 2, 0), b = p.P(x, y + 2, 2);
			GfxDrawLine(a.x, a.y, b.x, b.y, post);
		}
		/* Panel tilted towards the south-west (higher at the north-east edge). */
		Point c0 = p.P(1, y, 4), c1 = p.P(14, y, 4), c2 = p.P(14, y + 4, 1), c3 = p.P(1, y + 4, 1);
		GfxFillPolygon(std::array<Point, 4>{ c0, c1, c2, c3 }, panel);
		GfxDrawLine(c0.x, c0.y, c1.x, c1.y, frame);
		GfxDrawLine(c3.x, c3.y, c2.x, c2.y, frame);
		Point m0 = p.P(1, y + 2, 2), m1 = p.P(14, y + 2, 2);
		GfxDrawLine(m0.x, m0.y, m1.x, m1.y, shine);
	}
	p.Box(13, 13, 0, 2, 2, 3, company_colour);
}

/**
 * Draw a battery storage: two containers with a stripe in company colour and a transformer.
 * @param p Painter of the tile.
 * @param company_colour Colour of the owner.
 */
static void DrawGridBattery(const GridStructurePainter &p, Colours company_colour)
{
	p.Box(1, 1, 0, 14, 14, 1, Colours::Grey);
	for (int row = 0; row < 2; row++) {
		int y = 2 + row * 6;
		p.Box(2, y, 1, 10, 4, 6, Colours::White);
		Point s0 = p.P(2, y + 4, 5), s1 = p.P(12, y + 4, 5);
		GfxDrawLine(s0.x, s0.y, s1.x, s1.y, GetColourGradient(company_colour, Shade::Normal), p.L(1));
	}
	p.Box(12, 12, 1, 3, 3, 4, Colours::Grey);
}

/**
 * Draw a natural draught cooling tower (hyperboloid) standing on the tile.
 * @param p Painter of the tile.
 * @param cx X of the centre.
 * @param cy Y of the centre.
 * @param h Height.
 */
static void DrawGridCoolingTower(const GridStructurePainter &p, int cx, int cy, int h)
{
	static const int8_t radius[] = { 6, 5, 4, 4, 5 }; // at 0, 1/4, 2/4, 3/4 and the full height
	std::array<Point, 10> shape;
	for (int i = 0; i < 5; i++) {
		int z = h * i / 4;
		shape[i] = p.P(cx - radius[i], cy + radius[i], z);
		shape[9 - i] = p.P(cx + radius[i], cy - radius[i], z);
	}
	GfxFillPolygon(shape, GetColourGradient(Colours::Grey, Shade::Lightest));
	/* Shaded right half. */
	std::array<Point, 10> right;
	for (int i = 0; i < 5; i++) {
		int z = h * i / 4;
		right[i] = p.P(cx, cy, z);
		right[9 - i] = shape[9 - i];
	}
	right[0] = p.P(cx + radius[0], cy + radius[0], 0);
	GfxFillPolygon(right, GetColourGradient(Colours::Grey, Shade::Lighter));
	int r = radius[4];
	GfxFillPolygon(std::array<Point, 4>{ p.P(cx - r, cy + r, h), p.P(cx - r, cy - r, h), p.P(cx + r, cy - r, h), p.P(cx + r, cy + r, h) }, GetColourGradient(Colours::Grey, Shade::Darker));
}

/**
 * Draw the procedural parts of a player-built power plant.
 * @param p Painter of the tile.
 * @param type Object type.
 * @param company_colour Colour of the owner.
 */
static void DrawGridPowerPlant(const GridStructurePainter &p, ObjectType type, Colours company_colour)
{
	switch (type) {
		case OBJECT_GAS_OCGT:
			/* The turbine hall is the base set building; add the exhaust stack. */
			p.Box(12, 12, 0, 3, 3, 28, Colours::Grey);
			p.Box(12, 12, 24, 3, 3, 2, company_colour);
			break;

		case OBJECT_GAS_CCGT:
			/* Heat recovery steam generator and its stack. */
			p.Box(10, 10, 0, 5, 5, 16, Colours::Grey);
			p.Box(12, 12, 16, 3, 3, 20, Colours::Grey);
			p.Box(12, 12, 32, 3, 3, 2, company_colour);
			break;

		case OBJECT_HYDRO_PLANT:
			/* Reservoir behind a concrete dam, the powerhouse below it and the tailrace. */
			p.Box(0, 0, 0, 16, 5, 7, Colours::LightBlue);
			p.Box(0, 5, 0, 16, 3, 10, Colours::Grey);
			p.Box(3, 8, 0, 9, 5, 6, Colours::Cream);
			p.Box(3, 8, 5, 9, 1, 1, company_colour);
			p.Box(0, 13, 0, 16, 3, 1, Colours::LightBlue);
			break;

		case OBJECT_NUCLEAR_PLANT:
			/* Reactor building with a dome, turbine hall and a cooling tower. */
			p.Box(1, 1, 0, 14, 14, 1, Colours::Grey);
			p.Box(9, 2, 1, 5, 5, 10, Colours::Cream);
			p.Box(10, 3, 11, 3, 3, 3, Colours::White);
			p.Box(9, 8, 1, 5, 6, 6, Colours::Grey);
			p.Box(9, 8, 6, 5, 1, 1, company_colour);
			DrawGridCoolingTower(p, 5, 9, 36);
			break;

		case OBJECT_PUMPED_HYDRO:
			/* Upper reservoir, penstock and the pump-turbine hall. */
			p.Box(1, 1, 0, 9, 9, 5, Colours::Grey);
			p.Box(2, 2, 5, 7, 7, 0, Colours::LightBlue);
			p.Box(6, 9, 0, 2, 4, 2, Colours::Grey);
			p.Box(9, 11, 0, 6, 4, 5, Colours::Cream);
			p.Box(9, 11, 4, 6, 1, 1, company_colour);
			break;

		default: break;
	}
}

/**
 * Whether a grid structure has a procedurally drawn part.
 * @param type Object type.
 * @return True for plants without (complete) base set sprites.
 */
static bool GridIsProceduralStructure(ObjectType type)
{
	switch (type) {
		case OBJECT_WIND_TURBINE:
		case OBJECT_SOLAR_FARM:
		case OBJECT_BATTERY:
		case OBJECT_GAS_OCGT:
		case OBJECT_GAS_CCGT:
		case OBJECT_HYDRO_PLANT:
		case OBJECT_NUCLEAR_PLANT:
		case OBJECT_PUMPED_HYDRO:
			return true;
		default:
			return false;
	}
}

/**
 * Draw procedure of a procedural grid structure.
 * @param ps The structure: a is the north corner of the tile, param the object type (bits 0-7) and company colour (bits 8-15).
 * @param zoom Zoom level.
 */
static void DrawGridStructurePiece(const ViewportProceduralSprite &ps, ZoomLevel zoom)
{
	GridStructurePainter p{ ps.a, zoom };
	Colours colour = static_cast<Colours>(GB(ps.param, 8, 8));
	switch (GB(ps.param, 0, 8)) {
		case OBJECT_WIND_TURBINE: DrawGridWindTurbine(p, colour, (TimerGameTick::counter / 4 + ps.b.x) % 12); break;
		case OBJECT_SOLAR_FARM: DrawGridSolarFarm(p, colour); break;
		case OBJECT_BATTERY: DrawGridBattery(p, colour); break;
		default: DrawGridPowerPlant(p, GB(ps.param, 0, 8), colour); break;
	}
}

/**
 * Add the procedurally drawn structure of a wind turbine, solar farm or battery tile (no base set sprite exists),
 * depth sorted like a sprite. Called from the tile drawing of objects.
 * @param ti Tile being drawn.
 * @param type Object type.
 */
void DrawGridStructureTile(const TileInfo *ti, ObjectType type)
{
	if (!GridIsProceduralStructure(type)) return;

	Owner owner = GetTileOwner(ti->tile);
	Colours colour = Company::IsValidID(owner) ? Company::Get(owner)->colour : Colours::Grey;
	Coord3D<int32_t> origin{ static_cast<int32_t>(ti->x), static_cast<int32_t>(ti->y), GetTileMaxPixelZ(ti->tile) };

	Coord3D<int32_t> bb_min, bb_max;
	int height;
	switch (type) {
		case OBJECT_WIND_TURBINE: bb_min = { 6, 6, 0 }; bb_max = { 9, 9, 60 }; height = 76; break;
		case OBJECT_SOLAR_FARM: bb_min = { 1, 1, 0 }; bb_max = { 14, 14, 4 }; height = 6; break;
		case OBJECT_GAS_OCGT:
		case OBJECT_GAS_CCGT: bb_min = { 10, 10, 0 }; bb_max = { 15, 15, 36 }; height = 40; break;
		case OBJECT_HYDRO_PLANT: bb_min = { 0, 0, 0 }; bb_max = { 15, 15, 10 }; height = 12; break;
		case OBJECT_NUCLEAR_PLANT: bb_min = { 1, 1, 0 }; bb_max = { 14, 14, 36 }; height = 44; break;
		case OBJECT_PUMPED_HYDRO: bb_min = { 1, 1, 0 }; bb_max = { 14, 14, 6 }; height = 8; break;
		default: bb_min = { 1, 1, 0 }; bb_max = { 14, 14, 7 }; height = 8; break;
	}
	bb_min = { origin.x + bb_min.x, origin.y + bb_min.y, origin.z + bb_min.z };
	bb_max = { origin.x + bb_max.x, origin.y + bb_max.y, origin.z + bb_max.z };

	/* The whole tile and everything above it up to the structure's height (blades reach beyond the tile). */
	int margin = static_cast<int>(ZOOM_BASE) * 20;
	Rect screen{
		RemapCoords(origin.x + TILE_SIZE, origin.y, origin.z).x - margin,
		RemapCoords(origin.x, origin.y, origin.z + height).y - margin,
		RemapCoords(origin.x, origin.y + TILE_SIZE, origin.z).x + margin,
		RemapCoords(origin.x + TILE_SIZE, origin.y + TILE_SIZE, origin.z).y + margin};
	AddSortableProceduralToDraw({ &DrawGridStructurePiece, origin, { static_cast<int32_t>(ti->tile.base() % 12), 0, 0 }, static_cast<uint32_t>(type) | to_underlying(colour) << 8 }, bb_min, bb_max, screen);
}

/** Redraw wind turbines regularly so that their blades turn (client side only). */
static const IntervalTimer<TimerGameTick> _grid_turbine_animation({TimerGameTick::Priority::None, 4}, [](auto) {
	if (_game_mode != GameMode::Normal || IsInvisibilitySet(TransparencyOption::Structures)) return;
	for (const Object *o : Object::Iterate()) {
		if (o->type == OBJECT_WIND_TURBINE) MarkTileDirtyByTile(o->location.tile);
	}
});

/**
 * World coordinates where the wires of a span attach to a structure.
 * @param tile Structure tile.
 * @param type Line type of the span.
 * @return World coordinates.
 */
static Coord3D<int32_t> GridWireAttachPoint(TileIndex tile, GridLineType type)
{
	return { static_cast<int32_t>(TileX(tile) * TILE_SIZE + TILE_SIZE / 2), static_cast<int32_t>(TileY(tile) * TILE_SIZE + TILE_SIZE / 2), GetTileMaxPixelZ(tile) + std::max(1, GridWireHeight(tile, type)) };
}

static constexpr int GRID_WIRE_SUBPIXELS = 16; ///< Wire piece ends are stored in 1/16 world pixels, so that the wire has no steps when zoomed in.

/**
 * Drawing position of a wire piece end.
 * @param p World coordinates in 1/#GRID_WIRE_SUBPIXELS world pixels.
 * @param zoom Zoom level.
 * @return Drawing position.
 */
static Point GridWirePoint(const Coord3D<int32_t> &p, ZoomLevel zoom)
{
	Point pt = RemapCoords(p.x, p.y, p.z);
	return { UnScaleByZoom(pt.x / GRID_WIRE_SUBPIXELS, zoom), UnScaleByZoom(pt.y / GRID_WIRE_SUBPIXELS, zoom) };
}

/**
 * Draw procedure of a piece of wire.
 * @param ps The piece: ends a and b (in 1/#GRID_WIRE_SUBPIXELS world pixels); param holds the colour in bits 0-7,
 *           the dash length in bits 8-15, the wire thickness in bits 16-19 and the number of circuits in bits 20-23.
 * @param zoom Zoom level.
 */
static void DrawGridWirePiece(const ViewportProceduralSprite &ps, ZoomLevel zoom)
{
	Point a = GridWirePoint(ps.a, zoom);
	Point b = GridWirePoint(ps.b, zoom);
	uint thickness = std::max<uint>(1, GB(ps.param, 16, 4));
	uint circuits = std::max<uint>(1, GB(ps.param, 20, 4));
	int width = std::max(1, UnScaleByZoom(static_cast<int>(ZOOM_BASE * thickness) / 2, zoom));
	PixelColour colour{static_cast<uint8_t>(GB(ps.param, 0, 8))};
	/* A double circuit hangs on both arms of the pylon: two wires a few world pixels apart. */
	int spread = UnScaleByZoom(static_cast<int>(ZOOM_BASE) * 3, zoom);
	for (uint c = 0; c < circuits; c++) {
		int dy = circuits == 1 ? 0 : (static_cast<int>(c) * 2 - 1) * spread / 2;
		GfxDrawLine(a.x, a.y + dy, b.x, b.y + dy, colour, width, GB(ps.param, 8, 8));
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
	if (_grid_overlay_mode == GridOverlayMode::Off) return;

	const int margin = static_cast<int>(ZOOM_BASE) * 4;
	struct WireRun {
		TileIndex tile_a; ///< First end.
		TileIndex tile_b; ///< Second end.
		GridLineType type; ///< Drawn like this line type.
		PixelColour colour; ///< Colour.
		uint dash; ///< Dash length, 0 for solid.
		uint circuits; ///< Number of drawn circuits.
		uint length; ///< Length in tiles.
	};
	std::vector<WireRun> runs;
	for (const GridSpan *s : GridSpan::Iterate()) {
		const GridLineTypeSpec &spec = GetGridLineTypeSpec(s->line_type);
		uint dash = !s->IsInService() ? 3 : (spec.wire_height == 0 ? 2 : 0);
		runs.push_back({ s->tile_a, s->tile_b, s->line_type, GridSpanColour(s), dash, spec.circuits, s->GetLength() });
	}
	/* Interconnectors: a heavy tie line from the substation to the map edge, one circuit per level. */
	for (const auto &[tile, ic] : _grid_interconnectors) {
		TileIndex edge = GridInterconnectorEdgeTile(tile);
		if (edge == tile) continue;
		runs.push_back({ tile, edge, GridLineType::Heavy, GetColourGradient(Colours::Purple, Shade::Dark), 0, ic.level, std::max(1u, DistanceMax(tile, edge)) });
	}

	for (const WireRun &s : runs) {
		const GridLineTypeSpec &spec = GetGridLineTypeSpec(s.type);
		bool underground = spec.wire_height == 0;
		Coord3D<int32_t> a = GridWireAttachPoint(s.tile_a, s.type);
		Coord3D<int32_t> b = GridWireAttachPoint(s.tile_b, s.type);
		/* Sag in the middle of the span, in world pixels; cables follow the ground as a dashed trace. */
		int sag = underground ? 0 : 3 + static_cast<int>(s.length);

		/* Skip spans outside the drawing area. */
		Point pa = RemapCoords(a.x, a.y, a.z);
		Point pb = RemapCoords(b.x, b.y, b.z);
		if (std::max(pa.x, pb.x) + margin < dpi->left || std::min(pa.x, pb.x) - margin >= dpi->left + dpi->width) continue;
		if (std::max(pa.y, pb.y) + (sag + 4) * static_cast<int>(ZOOM_BASE) < dpi->top || std::min(pa.y, pb.y) - margin >= dpi->top + dpi->height) continue;

		/* Cut at every tile border, and once more inside every tile to follow the sag. */
		std::vector<double> cuts = { 0.0, 1.0 };
		auto add_borders = [&cuts](int from, int to) {
			if (from == to) return;
			int lo = std::min(from, to), hi = std::max(from, to);
			for (int c = (lo / static_cast<int>(TILE_SIZE) + 1) * static_cast<int>(TILE_SIZE); c < hi; c += TILE_SIZE) {
				cuts.push_back(static_cast<double>(c - from) / (to - from));
			}
		};
		add_borders(a.x, b.x);
		add_borders(a.y, b.y);
		std::sort(cuts.begin(), cuts.end());
		size_t borders = cuts.size();
		for (size_t i = 0; i + 1 < borders; i++) cuts.push_back((cuts[i] + cuts[i + 1]) / 2);
		std::sort(cuts.begin(), cuts.end());

		/* Point of the wire, in 1/GRID_WIRE_SUBPIXELS world pixels. */
		auto point = [&](double t) {
			return Coord3D<int32_t>{
				static_cast<int32_t>(std::lround((a.x + (b.x - a.x) * t) * GRID_WIRE_SUBPIXELS)),
				static_cast<int32_t>(std::lround((a.y + (b.y - a.y) * t) * GRID_WIRE_SUBPIXELS)),
				static_cast<int32_t>(std::lround((a.z + (b.z - a.z) * t - 4 * sag * t * (1 - t)) * GRID_WIRE_SUBPIXELS))};
		};

		uint32_t param = s.colour.p | s.dash << 8 | spec.wire_width << 16 | s.circuits << 20;
		for (size_t i = 0; i + 1 < cuts.size(); i++) {
			if (cuts[i + 1] - cuts[i] < 1e-6) continue;
			Coord3D<int32_t> p = point(cuts[i]);
			Coord3D<int32_t> q = point(cuts[i + 1]);
			/* The bounding box (in world pixels) of the piece stays within its tile. */
			Coord3D<int32_t> mid = point((cuts[i] + cuts[i + 1]) / 2);
			const int32_t ts = static_cast<int32_t>(TILE_SIZE);
			int32_t tx = (mid.x / GRID_WIRE_SUBPIXELS) & ~(ts - 1), ty = (mid.y / GRID_WIRE_SUBPIXELS) & ~(ts - 1);
			auto world = [](int32_t v) { return v / GRID_WIRE_SUBPIXELS; };
			Coord3D<int32_t> bb_min{ Clamp(world(std::min(p.x, q.x)), tx, tx + ts - 1), Clamp(world(std::min(p.y, q.y)), ty, ty + ts - 1), world(std::min(p.z, q.z)) - 1 };
			Coord3D<int32_t> bb_max{ Clamp(world(std::max(p.x, q.x)), tx, tx + ts - 1), Clamp(world(std::max(p.y, q.y)), ty, ty + ts - 1), world(std::max(p.z, q.z)) + 1 };
			Point sp = RemapCoords(world(p.x), world(p.y), world(p.z));
			Point sq = RemapCoords(world(q.x), world(q.y), world(q.z));
			Rect screen{ std::min(sp.x, sq.x) - margin, std::min(sp.y, sq.y) - margin, std::max(sp.x, sq.x) + margin, std::max(sp.y, sq.y) + margin };
			AddSortableProceduralToDraw({ &DrawGridWirePiece, p, q, param }, bb_min, bb_max, screen);
		}
	}
}

static void DrawGridPlannerPreview(const Viewport &vp, const DrawPixelInfo *dpi);

/**
 * Draw the power grid overlay (stability markers, planner preview and the line tool) into a viewport.
 * Called from ViewportDoDraw after all sprites have been drawn.
 * @param vp Viewport being drawn.
 * @param dpi Drawing area in window coordinates.
 */
void DrawGridViewportOverlay(const Viewport &vp, const DrawPixelInfo *dpi)
{
	if (_grid_overlay_mode == GridOverlayMode::Off) return;

	int margin = GridScreenLen(vp, 64);
	int width = std::max(1, GridScreenLen(vp, 1));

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
			/* Size grows with the angle swing of the bus; it stays readable when zoomed out. */
			int size = std::max(ScaleGUITrad(4), GridScreenLen(vp, 4 + static_cast<int>(std::min<int64_t>(8, FixToInt(st.angle_dev * 20)))));
			int border = std::max(1, ScaleGUITrad(1));
			GfxFillRect(p.x - size - border, p.y - size - border, p.x + size + border, p.y + size + border, GetColourGradient(Colours::Grey, Shade::Darkest));
			GfxFillRect(p.x - size, p.y - size, p.x + size, p.y + size, GetColourGradient(c, Shade::Lighter));
		}
	}

	if (_grid_overlay_mode == GridOverlayMode::PhaseAngle) DrawGridPhaseOverlay(vp, dpi);

	DrawGridPlannerPreview(vp, dpi);

	/* Rubber band of the line tool. */
	if (_grid_line_tool_active && _grid_line_start != INVALID_TILE && IsGridLineEndpoint(_grid_line_start) && _thd.pos.x >= 0 && _thd.pos.y >= 0) {
		TileIndex cursor = TileVirtXY(_thd.pos.x, _thd.pos.y);
		if (IsValidTile(cursor)) {
			const GridLineTypeSpec &spec = GetGridLineTypeSpec(_grid_line_type);
			Point a = GridProject(vp, _grid_line_start, GridWireHeight(_grid_line_start, _grid_line_type));
			Point b = GridProject(vp, cursor, spec.wire_height);
			bool ok = GetGridSpanDistance(_grid_line_start, cursor) <= spec.max_span;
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
		Command<Commands::BuildPowerLine>::Post(STR_ERROR_GRID_CAN_T_BUILD_LINE, CcGridBuildLine, _grid_line_start, tile, _grid_line_type);
	} else {
		_grid_line_start = tile;
	}
}

/**
 * Callback after building a span: continue drawing from the new end.
 * @param result Result of the build.
 * @param tile_b The new end of the polyline.
 */
void CcGridBuildLine(Commands, const CommandCost &result, TileIndex, TileIndex tile_b, GridLineType)
{
	if (result.Failed()) return;
	if (_settings_client.sound.confirm) SndPlayTileFx(SND_1F_CONSTRUCTION_OTHER, tile_b);
	_grid_line_start = tile_b;
}

/** Power grid construction toolbar. */
struct GridToolbarWindow : Window {
	WidgetID last_user_action = INVALID_WIDGET; ///< Last started user action.
	ObjectType plant_object = INVALID_OBJECT_TYPE; ///< Object type of the power plant chosen in the Plant picker.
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

			case WID_GRT_LINE_TYPE: {
				DropDownList list;
				for (GridLineType t = GridLineType::Light; t < GridLineType::End; t = static_cast<GridLineType>(to_underlying(t) + 1)) {
					const GridLineTypeSpec &spec = GetGridLineTypeSpec(t);
					list.push_back(MakeDropDownListStringItem(GetString(STR_GRID_LINE_TYPE_ITEM, spec.name, spec.rating, GridGetLineTypeBuildCost(t, 1), spec.max_span), to_underlying(t)));
				}
				ShowDropDownList(this, std::move(list), to_underlying(_grid_line_type), widget);
				break;
			}

			case WID_GRT_LINE:
			case WID_GRT_REMOVE_LINE:
			case WID_GRT_UPGRADE_LINE:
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

			case WID_GRT_INTERCONNECTOR:
				HandlePlacePushButton(this, widget, SPR_CURSOR_TRANSMITTER, HT_RECT);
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

			case WID_GRT_HELP:
				ShowOpenGTDManual();
				break;

			case WID_GRT_STATISTICS:
				ShowGridStatisticsGraph();
				break;

			case WID_GRT_PLANT:
				ShowDropDownList(this, this->BuildPlantList(), this->plant_object, WID_GRT_PLANT);
				break;

			default: break;
		}
	}

	/**
	 * List of all plant technologies for the Plant picker: capacity, cost, fuel and CO2 of the
	 * available ones; the others are greyed out with their unlock year.
	 * @return The list; item values are object types.
	 */
	DropDownList BuildPlantList() const
	{
		DropDownList list;
		for (uint i = 0; i < to_underlying(GridPlantType::End); i++) {
			const GridPlantTypeInfo &info = GetGridPlantTypeInfo(static_cast<GridPlantType>(i));
			if (info.object == INVALID_OBJECT_TYPE) continue;
			if (GridIsPlantTypeAvailable(info.type)) {
				list.push_back(MakeDropDownListStringItem(GetString(STR_GRID_PLANT_PICKER_ITEM, info.name, info.capacity, GridGetStructureBuildCost(info.object), GridFuelName(info.fuel), info.co2), info.object));
			} else {
				list.push_back(MakeDropDownListStringItem(GetString(STR_GRID_PLANT_PICKER_ITEM_LOCKED, info.name, info.first_year), info.object, true));
			}
		}
		return list;
	}

	void UpdateWidgetSize(WidgetID widget, Dimension &size, const Dimension &padding, [[maybe_unused]] Dimension &fill, [[maybe_unused]] Dimension &resize) override
	{
		/* These buttons change their text; size them for the longest one so the toolbar never clips it. */
		Dimension d{};
		switch (widget) {
			case WID_GRT_OVERLAY:
				for (uint i = 0; i < to_underlying(GridOverlayMode::End); i++) {
					d = maxdim(d, GetStringBoundingBox(static_cast<GridOverlayMode>(i) == GridOverlayMode::PhaseAngle ? STR_GRID_TOOLBAR_OVERLAY_PHASE : STR_GRID_TOOLBAR_OVERLAY_OFF + i));
				}
				break;

			case WID_GRT_LINE_TYPE:
				for (GridLineType t = GridLineType::Light; t < GridLineType::End; t = static_cast<GridLineType>(to_underlying(t) + 1)) {
					d = maxdim(d, GetStringBoundingBox(GetGridLineTypeSpec(t).name));
				}
				d.width += NWidgetLeaf::dropdown_dimension.width;
				break;

			default:
				return;
		}
		d.width += padding.width;
		d.height += padding.height;
		size = maxdim(size, d);
	}

	std::string GetWidgetString(WidgetID widget, StringID stringid) const override
	{
		if (widget == WID_GRT_OVERLAY && _grid_overlay_mode == GridOverlayMode::PhaseAngle) return GetString(STR_GRID_TOOLBAR_OVERLAY_PHASE);
		if (widget == WID_GRT_OVERLAY) return GetString(STR_GRID_TOOLBAR_OVERLAY_OFF + to_underlying(_grid_overlay_mode));
		if (widget == WID_GRT_LINE_TYPE) return GetString(GetGridLineTypeSpec(_grid_line_type).name);
		return this->Window::GetWidgetString(widget, stringid);
	}

	void OnDropdownSelect(WidgetID widget, int index, int) override
	{
		if (widget == WID_GRT_PLANT) {
			this->plant_object = static_cast<ObjectType>(index);
			if (HandlePlacePushButton(this, WID_GRT_PLANT, SPR_CURSOR_TRANSMITTER, HT_RECT)) this->last_user_action = WID_GRT_PLANT;
			return;
		}
		if (widget != WID_GRT_LINE_TYPE) return;
		GridLineType type = static_cast<GridLineType>(index);
		if (!IsValidGridLineType(type)) return;
		_grid_line_type = type;
		this->SetWidgetDirty(WID_GRT_LINE_TYPE);
		MarkWholeScreenDirty();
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
			case WID_GRT_PLANT:
				if (IsGridObjectType(this->plant_object)) Command<Commands::BuildObject>::Post(STR_ERROR_GRID_CAN_T_BUILD_HERE, CcPlaySound_CONSTRUCTION_OTHER, tile, this->plant_object, 0);
				break;

			case WID_GRT_LINE:
				if (IsGridLineEndpoint(tile)) {
					if (_grid_line_start == INVALID_TILE || !IsGridLineEndpoint(_grid_line_start)) {
						_grid_line_start = tile;
					} else if (_grid_line_start != tile) {
						Command<Commands::BuildPowerLine>::Post(STR_ERROR_GRID_CAN_T_BUILD_LINE, CcGridBuildLine, _grid_line_start, tile, _grid_line_type);
					}
				} else {
					/* Empty land: build a pylon and connect it to the previous structure. */
					uint max_span = GetGridLineTypeSpec(_grid_line_type).max_span;
					if (_grid_line_start != INVALID_TILE && GetGridSpanDistance(_grid_line_start, tile) > max_span) {
						ShowErrorMessage(GetEncodedString(STR_ERROR_GRID_CAN_T_BUILD_LINE), GetEncodedString(STR_ERROR_GRID_LINE_TYPE_SPAN_TOO_LONG, max_span), WarningLevel::Info);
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

			case WID_GRT_UPGRADE_LINE:
				/* Click both ends of a span: it is rebuilt as the selected line type. */
				if (!IsGridLineEndpoint(tile)) break;
				if (_grid_line_start == INVALID_TILE || !IsGridLineEndpoint(_grid_line_start)) {
					_grid_line_start = tile;
				} else {
					Command<Commands::UpgradePowerLine>::Post(STR_ERROR_GRID_CAN_T_UPGRADE_LINE, CcPlaySound_CONSTRUCTION_OTHER, _grid_line_start, tile, _grid_line_type);
					_grid_line_start = INVALID_TILE;
				}
				MarkWholeScreenDirty();
				break;

			case WID_GRT_DEMOLISH:
				PlaceProc_DemolishArea(tile);
				break;

			case WID_GRT_INTERCONNECTOR: {
				/* Each click raises the level by one; Ctrl+click lowers it (level 0 removes the interconnector). */
				auto it = _grid_interconnectors.find(tile);
				int level = it == _grid_interconnectors.end() ? 0 : it->second.level;
				level = _ctrl_pressed ? level - 1 : level + 1;
				if (level < 0 || level > GRID_INTERCONNECTOR_MAX_LEVEL) break;
				Command<Commands::SetInterconnector>::Post(STR_ERROR_GRID_CAN_T_BUILD_INTERCONNECTOR, CcPlaySound_CONSTRUCTION_OTHER, tile, static_cast<uint8_t>(level));
				break;
			}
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
		Hotkey('9', "upgradeline", WID_GRT_UPGRADE_LINE),
		Hotkey('0', "interconnector", WID_GRT_INTERCONNECTOR),
		Hotkey('I', "probe", WID_GRT_PROBE),
		Hotkey('P', "plant", WID_GRT_PLANT),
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
	/* Two rows, so the toolbar fits on small screens: building the network, then plants and views. */
	NWidget(NWID_VERTICAL),
		NWidget(NWID_HORIZONTAL),
			NWidget(WWT_TEXTBTN, Colours::DarkGreen, WID_GRT_PYLON), SetFill(1, 1), SetStringTip(STR_GRID_TOOLBAR_PYLON, STR_GRID_TOOLBAR_PYLON_TOOLTIP),
			NWidget(WWT_TEXTBTN, Colours::DarkGreen, WID_GRT_SUBSTATION), SetFill(1, 1), SetStringTip(STR_GRID_TOOLBAR_SUBSTATION, STR_GRID_TOOLBAR_SUBSTATION_TOOLTIP),
			NWidget(WWT_TEXTBTN, Colours::DarkGreen, WID_GRT_LINE), SetFill(1, 1), SetStringTip(STR_GRID_TOOLBAR_LINE, STR_GRID_TOOLBAR_LINE_TOOLTIP),
			NWidget(WWT_TEXTBTN, Colours::DarkGreen, WID_GRT_REMOVE_LINE), SetFill(1, 1), SetStringTip(STR_GRID_TOOLBAR_REMOVE_LINE, STR_GRID_TOOLBAR_REMOVE_LINE_TOOLTIP),
			NWidget(WWT_DROPDOWN, Colours::DarkGreen, WID_GRT_LINE_TYPE), SetFill(1, 1), SetToolTip(STR_GRID_TOOLBAR_LINE_TYPE_TOOLTIP),
			NWidget(WWT_TEXTBTN, Colours::DarkGreen, WID_GRT_UPGRADE_LINE), SetFill(1, 1), SetStringTip(STR_GRID_TOOLBAR_UPGRADE_LINE, STR_GRID_TOOLBAR_UPGRADE_LINE_TOOLTIP),
			NWidget(WWT_TEXTBTN, Colours::DarkGreen, WID_GRT_PLANNER), SetFill(1, 1), SetStringTip(STR_GRID_TOOLBAR_PLANNER, STR_GRID_TOOLBAR_PLANNER_TOOLTIP),
			NWidget(WWT_TEXTBTN, Colours::DarkGreen, WID_GRT_INTERCONNECTOR), SetFill(1, 1), SetStringTip(STR_GRID_TOOLBAR_INTERCONNECTOR, STR_GRID_TOOLBAR_INTERCONNECTOR_TOOLTIP),
			NWidget(WWT_TEXTBTN, Colours::DarkGreen, WID_GRT_PROBE), SetFill(1, 1), SetStringTip(STR_GRID_TOOLBAR_PROBE, STR_GRID_TOOLBAR_PROBE_TOOLTIP),
		EndContainer(),
		NWidget(NWID_HORIZONTAL),
			NWidget(WWT_TEXTBTN, Colours::DarkGreen, WID_GRT_WIND), SetFill(1, 1), SetStringTip(STR_GRID_TOOLBAR_WIND, STR_GRID_TOOLBAR_WIND_TOOLTIP),
			NWidget(WWT_TEXTBTN, Colours::DarkGreen, WID_GRT_SOLAR), SetFill(1, 1), SetStringTip(STR_GRID_TOOLBAR_SOLAR, STR_GRID_TOOLBAR_SOLAR_TOOLTIP),
			NWidget(WWT_TEXTBTN, Colours::DarkGreen, WID_GRT_BATTERY), SetFill(1, 1), SetStringTip(STR_GRID_TOOLBAR_BATTERY, STR_GRID_TOOLBAR_BATTERY_TOOLTIP),
			NWidget(WWT_TEXTBTN, Colours::DarkGreen, WID_GRT_PLANT), SetFill(1, 1), SetStringTip(STR_GRID_TOOLBAR_PLANT, STR_GRID_TOOLBAR_PLANT_TOOLTIP),
			NWidget(WWT_IMGBTN, Colours::DarkGreen, WID_GRT_DEMOLISH), SetToolbarMinimalSize(1), SetFill(1, 1), SetSpriteTip(SPR_IMG_DYNAMITE, STR_TOOLTIP_DEMOLISH_BUILDINGS_ETC),
			NWidget(WWT_PUSHTXTBTN, Colours::DarkGreen, WID_GRT_OVERLAY), SetFill(1, 1), SetToolTip(STR_GRID_TOOLBAR_OVERLAY_TOOLTIP),
			NWidget(WWT_PUSHTXTBTN, Colours::DarkGreen, WID_GRT_OVERVIEW), SetFill(1, 1), SetStringTip(STR_GRID_TOOLBAR_OVERVIEW, STR_GRID_TOOLBAR_OVERVIEW_TOOLTIP),
			NWidget(WWT_PUSHTXTBTN, Colours::DarkGreen, WID_GRT_STATISTICS), SetFill(1, 1), SetStringTip(STR_GRID_STATS_BUTTON, STR_GRID_STATS_BUTTON_TOOLTIP),
			NWidget(WWT_PUSHTXTBTN, Colours::DarkGreen, WID_GRT_HELP), SetFill(1, 1), SetStringTip(STR_GRID_TOOLBAR_HELP, STR_GRID_TOOLBAR_HELP_TOOLTIP),
		EndContainer(),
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

	/**
	 * Build the lines and finish the window, so its first size fits the text.
	 * @param number Window number.
	 */
	void FinishInitWithLines(WindowNumber number)
	{
		this->BuildLines();
		this->FinishInitNested(number);
		this->Refresh();
	}

	/**
	 * Width the panel needs for the widest line, limited to most of the screen.
	 * @return Width of the text in pixels.
	 */
	uint GetTextWidth() const
	{
		uint width = ScaleGUITrad(420);
		for (const std::string &line : this->lines) width = std::max(width, GetStringBoundingBox(line).width);
		return std::min<uint>(width, std::max(ScaleGUITrad(420), _screen.width - ScaleGUITrad(40)));
	}

	/**
	 * Number of text rows the panel shows without resizing.
	 * Windows with a scrollbar keep a fixed height; the others grow with their text.
	 * @return Number of rows.
	 */
	uint GetTextRows() const
	{
		if (this->vscroll != nullptr) return 14;
		return std::max<uint>(4, static_cast<uint>(this->lines.size()));
	}

	/** Rebuild the lines and update the scrollbar; grow the window when the text no longer fits. */
	void Refresh()
	{
		this->lines.clear();
		this->BuildLines();
		if (this->vscroll != nullptr) this->vscroll->SetCount(this->lines.size());
		const NWidgetBase *nwid = this->GetWidget<NWidgetBase>(this->panel);
		uint rows_shown = (nwid->current_y - WidgetDimensions::scaled.framerect.Vertical()) / GetCharacterHeight(FontSize::Normal);
		if (this->GetTextWidth() + WidgetDimensions::scaled.framerect.Horizontal() > nwid->current_x || (this->vscroll == nullptr && this->lines.size() > rows_shown)) {
			this->ReInit();
			return;
		}
		this->SetDirty();
	}

	void UpdateWidgetSize(WidgetID widget, Dimension &size, [[maybe_unused]] const Dimension &padding, [[maybe_unused]] Dimension &fill, Dimension &resize) override
	{
		if (widget != this->panel) return;
		resize.height = GetCharacterHeight(FontSize::Normal);
		size.height = std::max<uint>(size.height, this->GetTextRows() * resize.height + WidgetDimensions::scaled.framerect.Vertical());
		size.width = std::max<uint>(size.width, this->GetTextWidth() + WidgetDimensions::scaled.framerect.Horizontal());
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
		this->FinishInitWithLines(number);
	}

	void BuildLines() override
	{
		GridBuildOverviewLines(_local_company, this->lines);
	}

	void OnClick([[maybe_unused]] Point pt, WidgetID widget, [[maybe_unused]] int click_count) override
	{
		if (!Company::IsValidID(_local_company)) return;
		int tariff = GridFindCompanyState(_local_company).tariff;
		switch (widget) {
			case WID_GRO_STATISTICS: ShowGridStatisticsGraph(); return;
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
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GRO_STATISTICS), SetFill(1, 1), SetStringTip(STR_GRID_STATS_BUTTON, STR_GRID_STATS_BUTTON_TOOLTIP),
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
static GridLineType _grid_preview_type = GridLineType::Standard; ///< Line type of the previewed plans.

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
		this->FinishInitWithLines(number);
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
		this->lines.push_back(GetString(STR_GRID_PLANNER_LINE_TYPE, GetGridLineTypeSpec(_grid_preview_type).name));
		static const StringID names[] = { STR_GRID_PLANNER_CHEAP, STR_GRID_PLANNER_BALANCED, STR_GRID_PLANNER_ACCEPTED };
		bool missing = false;
		for (uint i = 0; i < _grid_preview_plans.size(); i++) {
			const GridRoutePlan &plan = _grid_preview_plans[i];
			if (!plan.found) {
				this->lines.push_back(GetString(STR_GRID_PLANNER_NOT_FOUND, names[i]));
				missing = true;
				continue;
			}
			this->lines.push_back(GetString(STR_GRID_PLANNER_OPTION, names[i], plan.cost, plan.length_tiles, plan.pylons.size(), plan.opposition, plan.houses_near));
		}
		this->lines.push_back(GetString(STR_GRID_PLANNER_HINT));
		if (missing) this->lines.push_back(GetString(STR_GRID_PLANNER_NOT_FOUND_HINT));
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
		Command<Commands::BuildPowerRoute>::Post(STR_ERROR_GRID_CAN_T_BUILD_LINE, CcPlaySound_CONSTRUCTION_OTHER, _grid_preview_from, _grid_preview_to, profile, _grid_preview_type);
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
		_grid_preview_plans[i] = GridPlanRoute(from, to, static_cast<GridRouteProfile>(i), _grid_line_type);
	}
	_grid_preview_type = _grid_line_type;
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
		/* Governors are tuned at substations; phase shifters sit on the lines of pylons and substations. */
		ObjectType type = GetGridStructureType(this->tile);
		this->GetWidget<NWidgetStacked>(WID_GRS_SEL_GOV)->SetDisplayedPlane(type == OBJECT_SUBSTATION ? 0 : SZSP_HORIZONTAL);
		this->GetWidget<NWidgetStacked>(WID_GRS_SEL_PST)->SetDisplayedPlane(IsGridLineEndpoint(this->tile) ? 0 : SZSP_HORIZONTAL);
		this->FinishInitWithLines(number);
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
	NWidget(NWID_SELECTION, Colours::Invalid, WID_GRS_SEL_GOV),
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GRS_GOV_GAIN_DOWN), SetFill(1, 1), SetStringTip(STR_GRID_STRUCTURE_GOV_GAIN_DOWN, STR_GRID_STRUCTURE_GOV_TOOLTIP),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GRS_GOV_GAIN_UP), SetFill(1, 1), SetStringTip(STR_GRID_STRUCTURE_GOV_GAIN_UP, STR_GRID_STRUCTURE_GOV_TOOLTIP),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GRS_GOV_DELAY_DOWN), SetFill(1, 1), SetStringTip(STR_GRID_STRUCTURE_GOV_DELAY_DOWN, STR_GRID_STRUCTURE_GOV_TOOLTIP),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GRS_GOV_DELAY_UP), SetFill(1, 1), SetStringTip(STR_GRID_STRUCTURE_GOV_DELAY_UP, STR_GRID_STRUCTURE_GOV_TOOLTIP),
	EndContainer(),
	EndContainer(),
	NWidget(NWID_SELECTION, Colours::Invalid, WID_GRS_SEL_PST),
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GRS_PST_LINE), SetFill(1, 1), SetStringTip(STR_GRID_STRUCTURE_PST_LINE, STR_GRID_STRUCTURE_PST_LINE_TOOLTIP),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GRS_PST_DOWN), SetFill(1, 1), SetStringTip(STR_GRID_STRUCTURE_PST_DOWN, STR_GRID_STRUCTURE_PST_TOOLTIP),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GRS_PST_UP), SetFill(1, 1), SetStringTip(STR_GRID_STRUCTURE_PST_UP, STR_GRID_STRUCTURE_PST_TOOLTIP),
	EndContainer(),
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
