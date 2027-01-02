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
#include "../town.h"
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
#include "grid_events.h"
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
#include "grid_carbon.h"
#include "grid_console.h"
#include "../timer/timer_game_calendar.h"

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
static constexpr int GRID_SUBSTATION_WIRE_HEIGHT = 12; ///< Height above ground at which wires attach to a substation gantry (grid_line_draw.cpp).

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
 * Helper to draw a procedural grid structure in world coordinates relative to its tile.
 */
struct GridStructurePainter {
	Coord3D<int32_t> origin; ///< World coordinates of the north corner of the tile at its highest height.
	ZoomLevel zoom; ///< Zoom level.
	Point offset{}; ///< Added to every drawing position (window drawing; 0 in the viewport).

	/**
	 * Drawing position of a point of the tile.
	 * @param x X offset in the tile (world pixels).
	 * @param y Y offset in the tile (world pixels).
	 * @param z Height above the tile (world pixels).
	 * @return Drawing position.
	 */
	Point P(int x, int y, int z) const
	{
		Point pt = ViewportProceduralPoint(this->origin.x + x, this->origin.y + y, this->origin.z + z, this->zoom);
		return { pt.x + this->offset.x, pt.y + this->offset.y };
	}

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

static constexpr int GRID_ICON_HEIGHT = 60; ///< Height above the ground that a plant picture shows, in world pixels (the blades of a wind turbine).

/**
 * Size of the picture of a plant on one tile.
 * @param zoom Zoom level of the picture.
 * @return Width and height in pixels.
 */
static Dimension GridPlantIconSize(ZoomLevel zoom)
{
	return { static_cast<uint>(UnScaleByZoom(RemapCoords(0, TILE_SIZE, 0).x * 2, zoom)), static_cast<uint>(UnScaleByZoom(RemapCoords(TILE_SIZE, TILE_SIZE, -GRID_ICON_HEIGHT).y, zoom)) };
}

/**
 * Zoom level of small plant pictures (lists): one step out from the interface zoom.
 * @return Zoom level.
 */
static ZoomLevel GridSmallIconZoom()
{
	return static_cast<ZoomLevel>(std::min<int>(to_underlying(_gui_zoom) + 1, to_underlying(ZoomLevel::Max)));
}

/**
 * Draw the picture of a player-built plant in a window: its ground and base set building, and its
 * procedurally drawn parts, as on the map, in the local company's colour.
 * @param object Object type of the plant.
 * @param r Rectangle of the picture, as large as #GridPlantIconSize.
 * @param zoom Zoom level of the picture.
 */
static void DrawGridPlantIcon(ObjectType object, const Rect &r, ZoomLevel zoom)
{
	extern const DrawTileSpriteSpan _objects[];
	/* North corner of the tile: centred, with the structure's height above it. */
	const int x = (r.left + r.right + 1) / 2;
	const int y = r.top + UnScaleByZoom(RemapCoords(0, 0, -GRID_ICON_HEIGHT).y, zoom);
	const bool company = Company::IsValidID(_local_company);
	const PaletteID palette = company ? GetCompanyPalette(_local_company) : PAL_NONE;
	const Colours colour = company ? Company::Get(_local_company)->colour : Colours::Grey;

	const DrawTileSprites &dts = _objects[object];
	DrawSprite(dts.ground.sprite, PAL_NONE, x, y, nullptr, zoom);
	for (const DrawTileSeqStruct &dtss : dts.GetSequence()) {
		Point pt = RemapCoords(dtss.origin.x, dtss.origin.y, dtss.origin.z);
		DrawSprite(dtss.image.sprite, palette, x + UnScaleByZoom(pt.x, zoom), y + UnScaleByZoom(pt.y, zoom), nullptr, zoom);
	}

	GridStructurePainter p{ { 0, 0, 0 }, zoom, { x, y } };
	switch (object) {
		case OBJECT_WIND_TURBINE: DrawGridWindTurbine(p, colour, 1); break;
		case OBJECT_SOLAR_FARM: DrawGridSolarFarm(p, colour); break;
		case OBJECT_BATTERY: DrawGridBattery(p, colour); break;
		default: DrawGridPowerPlant(p, object, colour); break;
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
	if (type == OBJECT_PYLON || type == OBJECT_SUBSTATION) {
		DrawGridLineStructureTile(ti, type);
		return;
	}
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

/** Result of the siting check of the tile under the cursor while placing a plant (client side only; empty when none). */
static std::string _grid_plant_site_status;

/** Power grid construction toolbar. */
struct GridToolbarWindow : Window {
	WidgetID last_user_action = INVALID_WIDGET; ///< Last started user action.
	ObjectType plant_object = INVALID_OBJECT_TYPE; ///< Object type of the power plant chosen in the Plant picker.
	TileIndex last_cursor_tile = INVALID_TILE; ///< Tile under the cursor at the last mouse loop, for the rubber band.
	TileIndex site_tile = INVALID_TILE; ///< Tile of the last siting check of the Plant tool.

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

			case WID_GRT_CONTRACTS:
				ShowGridContractsWindow();
				break;

			case WID_GRT_PLANT:
				/* As the object tool: the button builds the plant chosen in the picker, and opens the picker. */
				if (this->IsWidgetLowered(WID_GRT_PLANT)) {
					ResetObjectToPlace();
					break;
				}
				if (!IsGridObjectType(this->plant_object) || !GridIsPlantTypeAvailable(GridPlantTypeForObject(this->plant_object))) this->plant_object = GridFirstAvailablePlantObject();
				if (HandlePlacePushButton(this, WID_GRT_PLANT, SPR_CURSOR_TRANSMITTER, HT_RECT)) {
					this->last_user_action = WID_GRT_PLANT;
					this->site_tile = INVALID_TILE;
				}
				ShowGridPlantPicker();
				break;

			default: break;
		}
	}

	/**
	 * Object type of the first technology that can be built this year.
	 * @return The object type, or #INVALID_OBJECT_TYPE.
	 */
	static ObjectType GridFirstAvailablePlantObject()
	{
		for (uint i = 0; i < to_underlying(GridPlantType::End); i++) {
			const GridPlantTypeInfo &info = GetGridPlantTypeInfo(static_cast<GridPlantType>(i));
			if (info.object != INVALID_OBJECT_TYPE && GridIsPlantTypeAvailable(info.type)) return info.object;
		}
		return INVALID_OBJECT_TYPE;
	}

	/**
	 * Build a plant of this technology with the next click on the map (from the plant picker).
	 * @param object Object type of the plant.
	 */
	void SelectPlant(ObjectType object)
	{
		this->plant_object = object;
		this->site_tile = INVALID_TILE;
		if (this->last_user_action == WID_GRT_PLANT && this->IsWidgetLowered(WID_GRT_PLANT)) return; // Already placing: only the technology changes.
		if (HandlePlacePushButton(this, WID_GRT_PLANT, SPR_CURSOR_TRANSMITTER, HT_RECT)) this->last_user_action = WID_GRT_PLANT;
	}

	/**
	 * Whether the Plant tool is placing a plant.
	 * @return True while the plant follows the cursor.
	 */
	bool IsPlacingPlant() const
	{
		return this->last_user_action == WID_GRT_PLANT && this->IsWidgetLowered(WID_GRT_PLANT);
	}

	/** Check the siting rules at the tile under the cursor: the selection turns red where the plant is not allowed. Reads the game state only. */
	void UpdatePlantSiteCheck()
	{
		TileIndex tile = (_thd.pos.x >= 0 && _thd.pos.y >= 0) ? TileVirtXY(_thd.pos.x, _thd.pos.y) : INVALID_TILE;
		if (tile != INVALID_TILE && !IsValidTile(tile)) tile = INVALID_TILE;
		if (tile == this->site_tile) return;
		this->site_tile = tile;
		GridPlantType type = GridPlantTypeForObject(this->plant_object);
		if (tile == INVALID_TILE || type == GridPlantType::End) {
			_grid_plant_site_status.clear();
			SetSelectionRed(false);
		} else {
			uint extra = 0;
			CommandCost res = GridCheckPlantBuild(tile, this->plant_object, extra);
			if (res.Succeeded()) {
				_grid_plant_site_status = GetString(STR_GRID_PLANT_PICKER_SITE_OK, TileX(tile), TileY(tile), GetGridPlantTypeInfo(type).name);
			} else {
				EncodedString &msg = res.GetEncodedMessage();
				_grid_plant_site_status = GetString(STR_GRID_PLANT_PICKER_SITE_BAD, TileX(tile), TileY(tile), GetGridPlantTypeInfo(type).name, msg.empty() ? GetString(res.GetErrorMessage()) : msg.GetDecodedString());
			}
			SetSelectionRed(res.Failed());
		}
		SetWindowWidgetDirty(WindowClass::GridPlantPicker, 0, WID_GPP_STATUS);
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
		this->site_tile = INVALID_TILE;
		_grid_plant_site_status.clear();
		SetWindowWidgetDirty(WindowClass::GridPlantPicker, 0, WID_GPP_STATUS);
		this->RaiseButtons();
		MarkWholeScreenDirty();
	}

	void OnMouseLoop() override
	{
		if (this->last_user_action == WID_GRT_PROBE && this->IsWidgetLowered(WID_GRT_PROBE)) GridProbeHover(this);
		if (this->IsPlacingPlant()) this->UpdatePlantSiteCheck();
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
			NWidget(WWT_PUSHTXTBTN, Colours::DarkGreen, WID_GRT_CONTRACTS), SetFill(1, 1), SetStringTip(STR_GRID_TOOLBAR_CONTRACTS, STR_GRID_TOOLBAR_CONTRACTS_TOOLTIP),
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

/**
 * The three lines of a technology in the plant picker, also shown on the card of a built plant:
 * name and size; build, running and O&M cost; levelised cost, CO2 and outage rate (or why it cannot
 * be built yet).
 * @param type Technology.
 * @param f Its figures this year.
 * @return The lines.
 */
static std::array<std::string, 3> GridPlantRowLines(GridPlantType type, const GridPlantTypeFigures &f)
{
	const GridPlantTypeInfo &info = GetGridPlantTypeInfo(type);
	const bool storage = GridPlantIsStorage(info.kind);
	std::array<std::string, 3> text;
	text[0] = storage ? GetString(STR_GRID_PLANT_PICKER_ROW_NAME_STORAGE, info.name, info.capacity, info.capacity * info.energy_hours) : GetString(STR_GRID_PLANT_PICKER_ROW_NAME, info.name, info.capacity);
	text[1] = GetString(STR_GRID_PLANT_PICKER_ROW_COST, f.build_cost, GridFormatMoneyPerMWh(f.Running()), f.fixed_om);
	if (!f.available) {
		text[2] = GetString(STR_GRID_PLANT_PICKER_ROW_LOCKED, info.first_year);
	} else if (storage) {
		text[2] = GetString(STR_GRID_PLANT_PICKER_ROW_STORAGE, GridFormatMoneyPerMWh(f.lcoe), info.efficiency / 10);
	} else {
		const GridOutageData &d = GridPlantTypeOutageData(type);
		text[2] = GetString(STR_GRID_PLANT_PICKER_ROW_LCOE, GridFormatMoneyPerMWh(f.lcoe), f.load_factor / 10, info.co2, d.forced_permille / 10, d.forced_permille % 10);
	}
	return text;
}

/**
 * All figures of a technology for the details panel of the plant picker.
 * @param type Technology.
 * @param f Its figures this year.
 * @param lines Output lines.
 */
static void GridBuildPlantTypeInfoLines(GridPlantType type, const GridPlantTypeFigures &f, std::vector<std::string> &lines)
{
	const GridPlantTypeInfo &info = GetGridPlantTypeInfo(type);
	const bool storage = GridPlantIsStorage(info.kind);
	if (f.available) {
		lines.push_back(GetString(STR_GRID_PLANT_INFO_AVAILABLE));
	} else if (TimerGameCalendar::year.base() > info.last_year) {
		lines.push_back(GetString(STR_GRID_PLANT_INFO_RETIRED, info.last_year));
	} else {
		lines.push_back(GetString(STR_GRID_PLANT_INFO_LOCKED, info.first_year));
	}
	lines.push_back(storage ? GetString(STR_GRID_PLANT_INFO_CAPACITY_STORAGE, info.capacity, info.capacity * info.energy_hours, info.efficiency / 10) : GetString(STR_GRID_PLANT_INFO_CAPACITY, info.capacity));
	lines.push_back(GetString(STR_GRID_PLANT_INFO_BUILD, f.build_cost));
	lines.push_back(GetString(STR_GRID_PLANT_INFO_FIXED_OM, f.fixed_om));
	if (info.fuel != GridFuel::None) {
		lines.push_back(GetString(STR_GRID_PLANT_INFO_FUEL, GridFuelName(info.fuel), f.efficiency / 10));
	} else if (!storage) {
		lines.push_back(GetString(STR_GRID_PLANT_INFO_NO_FUEL));
	}
	lines.push_back(GetString(STR_GRID_PLANT_INFO_RUNNING, GridFormatMoneyPerMWh(f.Running()), GridFormatMoneyPerMWh(f.fuel), GridFormatMoneyPerMWh(f.carbon), GridFormatMoneyPerMWh(f.variable_om)));
	if (info.fuel == GridFuel::Coal || info.fuel == GridFuel::Oil) {
		lines.push_back(GetString(STR_GRID_PLANT_INFO_LOCAL_FUEL, GRID_LOCAL_FUEL_PERCENT, GridFuelName(info.fuel), GRID_LOCAL_FUEL_RADIUS));
	}
	if (storage) {
		lines.push_back(GetString(STR_GRID_PLANT_INFO_STORAGE_COST, GridFormatMoneyPerMWh(f.lcoe)));
	} else {
		lines.push_back(GetString(STR_GRID_PLANT_INFO_LCOE, GridFormatMoneyPerMWh(f.lcoe), f.load_factor / 10, GRID_LCOE_LIFE_YEARS, f.interest));
	}
	lines.push_back(GetString(STR_GRID_PLANT_DETAIL_OPERATION, info.min_stable, info.ramp == 0 ? 100 : info.ramp, info.co2));
	const GridOutageData &d = GridPlantTypeOutageData(type);
	if (d.forced_permille > 0) {
		lines.push_back(GetString(STR_GRID_PLANT_INFO_OUTAGES, d.forced_permille / 10, d.forced_permille % 10, (d.repair_hours + GRID_HOURS_PER_DAY - 1) / GRID_HOURS_PER_DAY, d.maintenance_days));
	} else {
		lines.push_back(GetString(STR_GRID_PLANT_INFO_NO_OUTAGES));
	}
	lines.push_back(GetString(STR_GRID_PLANT_INFO_SITE, GridPlantTypeSitingSummary(type)));
}

/** The technology last chosen in the plant picker (client side only). */
static GridPlantType _grid_picker_selected = GridPlantType::End;

/** Power station picker: every technology with its picture and decision figures this year; a click chooses it for the Plant tool. */
struct GridPlantPickerWindow : Window {
	/** One technology of the list. */
	struct Row {
		GridPlantType type; ///< Technology.
		GridPlantTypeFigures figures; ///< Its figures this year.
		std::array<std::string, 3> text; ///< Its lines in the list.
	};
	std::vector<Row> rows; ///< The technologies, in the order of the plant table.
	Scrollbar *vscroll = nullptr; ///< Scrollbar of the list.
	uint refresh_ticks = 0; ///< Ticks since the last refresh.

	GridPlantPickerWindow(WindowDesc &desc, WindowNumber number) : Window(desc)
	{
		this->BuildRows();
		if (_grid_picker_selected == GridPlantType::End || GetGridPlantTypeInfo(_grid_picker_selected).object == INVALID_OBJECT_TYPE) {
			for (const Row &row : this->rows) {
				if (!row.figures.available) continue;
				_grid_picker_selected = row.type;
				break;
			}
		}
		this->CreateNestedTree();
		this->vscroll = this->GetScrollbar(WID_GPP_SCROLLBAR);
		this->vscroll->SetCount(this->rows.size());
		this->FinishInitNested(number);
	}

	Point OnInitialPosition(int16_t sm_width, int16_t sm_height, int window_number) override
	{
		/* Below the toolbar, which it belongs to, when there is room. */
		const Window *toolbar = FindWindowById(WindowClass::GridToolbar, 0);
		if (toolbar == nullptr) return this->Window::OnInitialPosition(sm_width, sm_height, window_number);
		return { Clamp(toolbar->left, 0, std::max(0, _screen.width - sm_width)), Clamp(toolbar->top + toolbar->height, 0, std::max(0, _screen.height - sm_height)) };
	}

	void Close(int data = 0) override
	{
		/* Closing the picker ends the Plant tool, as closing the object picker ends the object tool. */
		GridToolbarWindow *toolbar = dynamic_cast<GridToolbarWindow *>(FindWindowById(WindowClass::GridToolbar, 0));
		if (toolbar != nullptr && toolbar->IsPlacingPlant()) ResetObjectToPlace();
		this->Window::Close(data);
	}

	/** Rebuild the rows with the figures of today. */
	void BuildRows()
	{
		this->rows.clear();
		for (uint i = 0; i < to_underlying(GridPlantType::End); i++) {
			GridPlantType type = static_cast<GridPlantType>(i);
			if (GetGridPlantTypeInfo(type).object == INVALID_OBJECT_TYPE) continue;
			GridPlantTypeFigures f = GridGetPlantTypeFigures(type);
			this->rows.push_back({ type, f, GridPlantRowLines(type, f) });
		}
	}

	/**
	 * Height of one row of the list.
	 * @return Pixels.
	 */
	uint RowHeight() const
	{
		uint height = std::max<uint>(3 * GetCharacterHeight(FontSize::Normal), GridPlantIconSize(GridSmallIconZoom()).height) + WidgetDimensions::scaled.matrix.Vertical();
		return Align(height, 2); // Even, so the greying checker pattern is the same in every row.
	}

	/**
	 * Width of the details panel.
	 * @return Pixels.
	 */
	static uint InfoWidth()
	{
		return ScaleGUITrad(280);
	}

	void UpdateWidgetSize(WidgetID widget, Dimension &size, [[maybe_unused]] const Dimension &padding, [[maybe_unused]] Dimension &fill, Dimension &resize) override
	{
		switch (widget) {
			case WID_GPP_LIST: {
				uint width = 0;
				for (const Row &row : this->rows) {
					for (const std::string &line : row.text) width = std::max(width, GetStringBoundingBox(line).width);
				}
				resize.height = this->RowHeight();
				size.width = std::max<uint>(size.width, GridPlantIconSize(GridSmallIconZoom()).width + WidgetDimensions::scaled.hsep_wide + width + WidgetDimensions::scaled.matrix.Horizontal());
				size.height = resize.height * std::min<uint>(6, static_cast<uint>(this->rows.size()));
				break;
			}

			case WID_GPP_INFO: {
				/* As high as the longest details (the texts wrap at the panel width). */
				const uint width = InfoWidth() - WidgetDimensions::scaled.framerect.Horizontal();
				uint height = 0;
				for (const Row &row : this->rows) {
					std::vector<std::string> lines;
					GridBuildPlantTypeInfoLines(row.type, row.figures, lines);
					uint h = GetCharacterHeight(FontSize::Normal) + WidgetDimensions::scaled.vsep_normal;
					for (const std::string &line : lines) h += GetStringHeight(line, width);
					height = std::max(height, h);
				}
				size.width = std::max(size.width, InfoWidth());
				size.height = std::max<uint>(size.height, GridPlantIconSize(_gui_zoom).height + height + WidgetDimensions::scaled.framerect.Vertical());
				break;
			}

			case WID_GPP_STATUS:
				size.height = std::max<uint>(size.height, GetCharacterHeight(FontSize::Normal) + WidgetDimensions::scaled.framerect.Vertical());
				break;

			default: break;
		}
	}

	void DrawWidget(const Rect &r, WidgetID widget) const override
	{
		switch (widget) {
			case WID_GPP_LIST: this->DrawList(r); break;
			case WID_GPP_INFO: this->DrawInfo(r); break;
			case WID_GPP_STATUS:
				DrawString(r.Shrink(WidgetDimensions::scaled.framerect), _grid_plant_site_status.empty() ? GetString(STR_GRID_PLANT_PICKER_HINT) : _grid_plant_site_status);
				break;
			default: break;
		}
	}

	/**
	 * Draw the list of technologies.
	 * @param r Rectangle of the list.
	 */
	void DrawList(const Rect &r) const
	{
		const uint row_height = this->RowHeight();
		const ZoomLevel zoom = GridSmallIconZoom();
		const Dimension icon = GridPlantIconSize(zoom);
		const bool rtl = _current_text_dir == TD_RTL;
		const int line_height = GetCharacterHeight(FontSize::Normal);
		Rect row = r.WithHeight(row_height);
		auto [first, last] = this->vscroll->GetVisibleRangeIterators(this->rows);
		for (auto it = first; it != last; ++it) {
			if (it->type == _grid_picker_selected) GfxFillRect(row.Shrink(WidgetDimensions::scaled.bevel), PC_DARK_GREY);
			Rect ir = row.Shrink(WidgetDimensions::scaled.matrix);
			Rect icon_rect = ir.WithWidth(icon.width, rtl);
			icon_rect.top = ir.top + (ir.Height() - static_cast<int>(icon.height)) / 2;
			icon_rect.bottom = icon_rect.top + icon.height - 1;
			/* Clip the picture to its row (the blades of a wind turbine reach above it). */
			const Rect clip = ir.WithWidth(icon.width, rtl);
			DrawPixelInfo tmp_dpi;
			if (FillDrawPixelInfo(&tmp_dpi, clip)) {
				AutoRestoreBackup dpi_backup(_cur_dpi, &tmp_dpi);
				DrawGridPlantIcon(GetGridPlantTypeInfo(it->type).object, icon_rect.Translate(-clip.left, -clip.top), zoom);
			}
			Rect tr = ir.Indent(icon.width + WidgetDimensions::scaled.hsep_wide, rtl);
			tr.top += (tr.Height() - 3 * line_height) / 2;
			for (const std::string &line : it->text) {
				DrawString(tr, line);
				tr.top += line_height;
			}
			/* Technologies not available this year are greyed out, as in the other pickers. */
			if (!it->figures.available) GfxFillRect(row.Shrink(WidgetDimensions::scaled.bevel), GetColourGradient(Colours::Grey, Shade::Darker), FillRectMode::Checker);
			row = row.Translate(0, row_height);
		}
	}

	/**
	 * Draw the details of the selected technology.
	 * @param r Rectangle of the panel.
	 */
	void DrawInfo(const Rect &r) const
	{
		auto it = std::ranges::find(this->rows, _grid_picker_selected, &Row::type);
		if (it == this->rows.end()) return;
		const GridPlantTypeInfo &info = GetGridPlantTypeInfo(it->type);
		Rect ir = r.Shrink(WidgetDimensions::scaled.framerect);
		const Dimension icon = GridPlantIconSize(_gui_zoom);
		Rect icon_rect{ (ir.left + ir.right - static_cast<int>(icon.width)) / 2, ir.top, 0, ir.top + static_cast<int>(icon.height) - 1 };
		icon_rect.right = icon_rect.left + icon.width - 1;
		DrawGridPlantIcon(info.object, icon_rect, _gui_zoom);
		ir.top += icon.height;
		DrawString(ir, GetString(STR_GRID_OVERVIEW_TILE_HEADING, info.name), TextColour::FromString, AlignmentH::Centre);
		ir.top += GetCharacterHeight(FontSize::Normal) + WidgetDimensions::scaled.vsep_normal;
		std::vector<std::string> lines;
		GridBuildPlantTypeInfoLines(it->type, it->figures, lines);
		for (const std::string &line : lines) ir.top = DrawStringMultiLine(ir, line, TextColour::Black);
	}

	void OnClick([[maybe_unused]] Point pt, WidgetID widget, [[maybe_unused]] int click_count) override
	{
		if (widget != WID_GPP_LIST) return;
		auto it = this->vscroll->GetScrolledItemFromWidget(this->rows, pt.y, this, WID_GPP_LIST);
		if (it != this->rows.end()) this->Select(*it);
	}

	/**
	 * Select a technology: show its details and, when it can be built, build it with the next click on the map.
	 * @param row Its row.
	 */
	void Select(const Row &row)
	{
		_grid_picker_selected = row.type;
		this->SetDirty();
		if (!row.figures.available) return; // Only the details.
		ShowGridToolbar();
		GridToolbarWindow *toolbar = dynamic_cast<GridToolbarWindow *>(FindWindowById(WindowClass::GridToolbar, 0));
		if (toolbar != nullptr) toolbar->SelectPlant(GetGridPlantTypeInfo(row.type).object);
	}

	void OnResize() override
	{
		this->vscroll->SetCapacityFromWidget(this, WID_GPP_LIST);
	}

	void OnGameTick() override
	{
		/* Prices change with the year, inflation and the carbon price. */
		if (++this->refresh_ticks < Ticks::DAY_TICKS) return;
		this->refresh_ticks = 0;
		this->BuildRows();
		this->SetDirty();
	}
};

static constexpr std::initializer_list<NWidgetPart> _nested_grid_plant_picker_widgets = {
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_CLOSEBOX, Colours::DarkGreen),
		NWidget(WWT_CAPTION, Colours::DarkGreen, WID_GPP_CAPTION), SetStringTip(STR_GRID_PLANT_PICKER_CAPTION, STR_TOOLTIP_WINDOW_TITLE_DRAG_THIS),
		NWidget(WWT_SHADEBOX, Colours::DarkGreen),
		NWidget(WWT_DEFSIZEBOX, Colours::DarkGreen),
		NWidget(WWT_STICKYBOX, Colours::DarkGreen),
	EndContainer(),
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_MATRIX, Colours::DarkGreen, WID_GPP_LIST), SetResize(1, 1), SetFill(1, 0), SetMatrixDataTip(1, 0, STR_GRID_PLANT_PICKER_LIST_TOOLTIP), SetScrollbar(WID_GPP_SCROLLBAR),
		NWidget(NWID_VSCROLLBAR, Colours::DarkGreen, WID_GPP_SCROLLBAR),
		NWidget(WWT_PANEL, Colours::DarkGreen, WID_GPP_INFO), SetFill(0, 1), SetToolTip(STR_GRID_PLANT_PICKER_INFO_TOOLTIP), EndContainer(),
	EndContainer(),
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_PANEL, Colours::DarkGreen, WID_GPP_STATUS), SetFill(1, 0), SetResize(1, 0), EndContainer(),
		NWidget(WWT_RESIZEBOX, Colours::DarkGreen),
	EndContainer(),
};

/** Window definition of the power station picker. */
static WindowDesc _grid_plant_picker_desc(
	WindowPosition::Automatic, "grid_plant_picker", 0, 0,
	WindowClass::GridPlantPicker, WindowClass::GridToolbar,
	WindowDefaultFlag::Construction,
	_nested_grid_plant_picker_widgets
);

/** Open the power station picker. */
void ShowGridPlantPicker()
{
	AllocateWindowDescFront<GridPlantPickerWindow>(_grid_plant_picker_desc, 0);
}

/**
 * Select a technology in the open power station picker, as a click on its row (screenshots).
 * @param type Technology.
 * @return False when the picker is not open or the technology is not in it.
 */
bool GridSelectPickerPlant(GridPlantType type)
{
	GridPlantPickerWindow *w = dynamic_cast<GridPlantPickerWindow *>(FindWindowById(WindowClass::GridPlantPicker, 0));
	if (w == nullptr) return false;
	auto it = std::ranges::find(w->rows, type, &GridPlantPickerWindow::Row::type);
	if (it == w->rows.end()) return false;
	w->Select(*it);
	return true;
}

/**
 * Report the rows of the open power station picker on the console (headless tests).
 * @return False when the picker is not open.
 */
bool GridReportPlantPicker()
{
	const GridPlantPickerWindow *w = dynamic_cast<const GridPlantPickerWindow *>(FindWindowById(WindowClass::GridPlantPicker, 0));
	if (w == nullptr) {
		GridConsoleReport("GTD_PICKER open=0");
		return false;
	}
	uint available = 0;
	for (const GridPlantPickerWindow::Row &row : w->rows) {
		if (row.figures.available) available++;
		GridConsoleReport(fmt::format("GTD_PICKER_ROW tech={} available={} build={} om={} running_x100={} lcoe_x100={} load={} lines={}", GetGridPlantTypeInfo(row.type).console_name,
			row.figures.available ? 1 : 0, row.figures.build_cost, row.figures.fixed_om, FixToInt(row.figures.Running() * 100), FixToInt(row.figures.lcoe * 100), row.figures.load_factor,
			std::ranges::count_if(row.text, [](const std::string &t) { return !t.empty(); })));
	}
	GridConsoleReport(fmt::format("GTD_PICKER open=1 year={} rows={} available={}", TimerGameCalendar::year.base(), w->rows.size(), available));
	return true;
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
	 * Whether another part of the window no longer fits its contents.
	 * @return True to resize the window.
	 */
	virtual bool NeedsResize() const
	{
		return false;
	}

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
		if (this->GetTextWidth() + WidgetDimensions::scaled.framerect.Horizontal() > nwid->current_x || (this->vscroll == nullptr && this->lines.size() > rows_shown) || this->NeedsResize()) {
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

/** One section of the overview dashboard: key figures with their status colour, and the last 12 months. */
struct GridOverviewTile {
	StringID heading = STR_NULL; ///< Name of the section.
	std::array<std::string, 3> lines; ///< Key figures.
	std::vector<int64_t> months; ///< One value per month, oldest first (sparkline).
	Colours colour = Colours::Grey; ///< Colour of the sparkline.
	uint8_t page = 0; ///< Page of the grid statistics graph with this section.
};

/**
 * A figure in the status colour of the overview's key figures.
 * @param status 0 fine (green), 1 watch it (orange), 2 act now (red).
 * @param text The figure.
 * @return Coloured text.
 */
static std::string GridStatusText(uint status, const std::string &text)
{
	static const StringID colours[] = { STR_GRID_OVERVIEW_KPI_GOOD, STR_GRID_OVERVIEW_KPI_FAIR, STR_GRID_OVERVIEW_KPI_BAD };
	return GetString(colours[std::min(status, 2u)], text);
}

/**
 * The four sections of the overview dashboard of a company, with the thresholds of its key figure
 * lines (#GridBuildKpiLines). Reads the game state only.
 * @param company Company.
 * @return Supply, money, environment and regulator.
 */
static std::array<GridOverviewTile, 4> GridBuildOverviewTiles(CompanyID company)
{
	std::array<GridOverviewTile, 4> tiles{};
	const Company *c = Company::GetIfValid(company);
	if (c == nullptr) return tiles;
	const GridCompanyState &cs = GridFindCompanyState(company);
	const uint months = std::min<uint>(12, cs.num_old_stats);
	auto series = [&](auto value) {
		std::vector<int64_t> v;
		for (uint i = months; i-- > 0;) v.push_back(value(cs.old_stats[i]));
		return v;
	};

	/* Supply: reliability, spare firm capacity and units out of service. */
	GridOverviewTile &supply = tiles[0];
	supply.heading = STR_GRID_OVERVIEW_SECTION_SUPPLY;
	supply.colour = Colours::DarkBlue;
	supply.page = 1;
	const uint reliability = GridGetCompanyScores(company).reliability;
	Fix firm = 0, firm_output = 0, output = 0, failed = 0, planned = 0;
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (p->owner != company) continue;
		output += std::max<Fix>(p->output, 0);
		if (p->outage_hours > 0) (p->outage_planned ? planned : failed) += GridPlantUnitSize(p);
		if (p->kind == GridPlantKind::Wind || p->kind == GridPlantKind::Solar) continue;
		firm += p->GetCapacity();
		firm_output += std::max<Fix>(p->output, 0);
	}
	const int spare_pct = output > 0 ? static_cast<int>(FixToInt(FixDiv(firm - firm_output, output) * 100)) : 0;
	supply.lines[0] = GetString(STR_GRID_OVERVIEW_TILE_RELIABILITY, GridStatusText(reliability >= 990 ? 0 : (reliability >= 900 ? 1 : 2), GetString(STR_GRID_OVERVIEW_KPI_PERCENT, reliability, 1)));
	supply.lines[1] = GetString(STR_GRID_OVERVIEW_TILE_SPARE, GridStatusText(output == 0 || spare_pct >= 15 ? 0 : (spare_pct >= 5 ? 1 : 2), GetString(STR_GRID_OVERVIEW_KPI_MW, FixToInt(firm - firm_output))), FixToInt(firm));
	supply.lines[2] = GetString(STR_GRID_OVERVIEW_TILE_UNITS_OUT, GridStatusText(failed > 0 ? 2 : (planned > 0 ? 1 : 0), GetString(STR_GRID_OVERVIEW_KPI_MW, FixToInt(failed + planned))));
	supply.months = series([](const GridMonthStats &st) { return st.demand > 0 ? std::min<int64_t>(1000, FixToInt(FixDiv(st.served, st.demand) * 1000)) : int64_t{1000}; });

	/* Money: the grid result of last month and this month, and the cash. */
	GridOverviewTile &money = tiles[1];
	money.heading = STR_GRID_OVERVIEW_SECTION_MONEY;
	money.colour = Colours::DarkGreen;
	money.page = 3;
	Money month = 0, last = 0;
	for (uint i = 0; i < to_underlying(GridLedger::End); i++) {
		month -= cs.month_money[i];
		last -= cs.last_money[i];
	}
	money.lines[0] = GetString(STR_GRID_OVERVIEW_TILE_RESULT_LAST, GridStatusText(last >= 0 ? 0 : 2, GetString(STR_GRID_OVERVIEW_KPI_MONEY_VALUE, last)));
	money.lines[1] = GetString(STR_GRID_OVERVIEW_TILE_RESULT_NOW, GridStatusText(month >= 0 ? 0 : 2, GetString(STR_GRID_OVERVIEW_KPI_MONEY_VALUE, month)));
	money.lines[2] = GetString(STR_GRID_OVERVIEW_TILE_CASH, c->money);
	money.months = series([](const GridMonthStats &st) { return static_cast<int64_t>(st.income - st.costs); });

	/* Environment: CO2 intensity last month and over 12 months against the current target. */
	GridOverviewTile &env = tiles[2];
	env.heading = STR_GRID_OVERVIEW_SECTION_ENVIRONMENT;
	env.colour = Colours::Brown;
	env.page = 5;
	const GridCarbonTarget *target = GridCurrentCarbonTarget();
	auto intensity_text = [&](Fix co2, Fix gen) {
		if (gen <= 0) return GetString(STR_GRID_OVERVIEW_KPI_NONE);
		const uint kg = static_cast<uint>(FixToInt(FixDiv(co2, gen) * 1000));
		std::string text = GetString(STR_GRID_OVERVIEW_KPI_CO2_VALUE, kg);
		return target == nullptr ? text : GridStatusText(kg <= target->intensity ? 0 : 2, text);
	};
	auto generation = [](const GridMonthStats &st) {
		Fix gen = 0;
		for (Fix g : st.generation) gen += g;
		return gen;
	};
	env.lines[0] = GetString(STR_GRID_OVERVIEW_TILE_CO2, cs.num_old_stats > 0 ? intensity_text(cs.old_stats[0].co2, generation(cs.old_stats[0])) : GetString(STR_GRID_OVERVIEW_KPI_NONE));
	Fix co2 = 0, gen = 0;
	GridCompanyCarbonIntensity(cs, 12, co2, gen);
	env.lines[1] = GetString(STR_GRID_OVERVIEW_TILE_CO2_YEAR, intensity_text(co2, gen));
	env.lines[2] = target != nullptr ? GetString(STR_GRID_OVERVIEW_TILE_TARGET, target->intensity, target->deadline) : GetString(STR_GRID_OVERVIEW_TILE_NO_TARGET);
	env.months = series([&](const GridMonthStats &st) { Fix g = generation(st); return g > 0 ? FixToInt(FixDiv(st.co2, g) * 1000) : int64_t{0}; });

	/* Regulator: last verdict, licence strikes and the most opposed supplied town. */
	GridOverviewTile &reg = tiles[3];
	reg.heading = STR_GRID_OVERVIEW_SECTION_REGULATOR;
	reg.colour = Colours::Red;
	reg.page = 6;
	const StringID verdict = cs.regulator_verdict < 0 ? STR_GRID_OVERVIEW_KPI_REGULATOR_FINED : (cs.regulator_verdict > 0 ? STR_GRID_OVERVIEW_KPI_REGULATOR_REWARDED : STR_GRID_OVERVIEW_KPI_REGULATOR_NEUTRAL);
	reg.lines[0] = GetString(STR_GRID_OVERVIEW_TILE_VERDICT, verdict);
	const uint strikes = cs.licence_strikes;
	const uint revoke = GridLicenceRevokeStrikes();
	reg.lines[1] = GetString(STR_GRID_OVERVIEW_TILE_STRIKES, GridStatusText(strikes == 0 ? 0 : (strikes * 2 < revoke ? 1 : 2), GetString(STR_GRID_OVERVIEW_TILE_STRIKES_VALUE, strikes, revoke)));
	TownID opposed = TownID::Invalid();
	uint opposition = 0;
	for (const auto &[tid, ts] : _grid_towns) {
		if (ts.supplier != company || !Town::IsValidID(tid)) continue;
		if (opposed == TownID::Invalid() || ts.opposition > opposition) {
			opposed = tid;
			opposition = ts.opposition;
		}
	}
	reg.lines[2] = GetString(STR_GRID_OVERVIEW_TILE_OPPOSITION, opposed == TownID::Invalid() ? GetString(STR_GRID_OVERVIEW_KPI_NONE) :
		GridStatusText(opposition < 300 ? 0 : (opposition < 600 ? 1 : 2), GetString(STR_GRID_OVERVIEW_KPI_TOWN_PERCENT, opposed, opposition / 10)));
	reg.months = series([](const GridMonthStats &st) { return static_cast<int64_t>(st.saidi); });
	return tiles;
}

/**
 * Draw a sparkline: the values as a line from the left (oldest) to the right (newest), scaled to the rectangle.
 * @param r Rectangle.
 * @param values Values, oldest first.
 * @param colour Colour of the line.
 */
static void DrawGridSparkline(const Rect &r, const std::vector<int64_t> &values, Colours colour)
{
	if (values.size() < 2 || r.Width() < 4 || r.Height() < 4) return;
	auto [lo_it, hi_it] = std::ranges::minmax_element(values);
	const int64_t lo = std::min<int64_t>(*lo_it, 0);
	int64_t hi = *hi_it;
	if (hi <= lo) hi = lo + 1;
	auto y_of = [&](int64_t v) { return r.bottom - static_cast<int>((v - lo) * (r.Height() - 1) / (hi - lo)); };
	const int n = static_cast<int>(values.size());
	auto x_of = [&](int i) { return r.left + i * (r.Width() - 1) / (n - 1); };
	/* The zero line, and the months as a polyline with the last month marked. */
	GfxDrawLine(r.left, y_of(0), r.right, y_of(0), GetColourGradient(Colours::Grey, Shade::Dark));
	const PixelColour pc = GetColourGradient(colour, Shade::Normal);
	for (int i = 1; i < n; i++) GfxDrawLine(x_of(i - 1), y_of(values[i - 1]), x_of(i), y_of(values[i]), pc, ScaleGUITrad(1));
	const int size = ScaleGUITrad(1);
	GfxFillRect(x_of(n - 1) - size, y_of(values.back()) - size, x_of(n - 1) + size, y_of(values.back()) + size, pc);
}

/** Overview of the local company's power grid: a dashboard of four sections above their text lines. */
struct GridOverviewWindow : GridTextWindow {
	GridOverviewWindow(WindowDesc &desc, WindowNumber number) : GridTextWindow(desc, WID_GRO_PANEL, WID_GRO_SCROLLBAR)
	{
		this->FinishInitWithLines(number);
	}

	void BuildLines() override
	{
		/* The lines of the overview (GridBuildOverviewLines, as printed by the console) grouped by section;
		 * the key figures at their top are the dashboard. */
		std::vector<std::string> all;
		std::vector<GridOverviewSection> sections;
		GridBuildOverviewLines(_local_company, all, &sections);
		static const StringID names[] = { STR_GRID_OVERVIEW_SECTION_SUPPLY, STR_GRID_OVERVIEW_SECTION_MONEY, STR_GRID_OVERVIEW_SECTION_ENVIRONMENT, STR_GRID_OVERVIEW_SECTION_REGULATOR };
		for (GridOverviewSection s = GridOverviewSection::Supply; s < GridOverviewSection::End; s = static_cast<GridOverviewSection>(to_underlying(s) + 1)) {
			bool header = false;
			for (size_t i = 0; i < all.size(); i++) {
				if (i >= sections.size() || sections[i] != s || all[i].empty()) continue;
				if (!header) this->lines.push_back(GetString(STR_GRID_OVERVIEW_SECTION_HEADER, names[to_underlying(s) - to_underlying(GridOverviewSection::Supply)]));
				header = true;
				this->lines.push_back(all[i]);
			}
		}
	}

	/**
	 * Height of one dashboard section.
	 * @return Pixels.
	 */
	static uint TileHeight()
	{
		return 4 * GetCharacterHeight(FontSize::Normal) + ScaleGUITrad(20) + WidgetDimensions::scaled.framerect.Vertical() + WidgetDimensions::scaled.vsep_normal;
	}

	void UpdateWidgetSize(WidgetID widget, Dimension &size, const Dimension &padding, Dimension &fill, Dimension &resize) override
	{
		if (widget != WID_GRO_DASHBOARD) {
			this->GridTextWindow::UpdateWidgetSize(widget, size, padding, fill, resize);
			return;
		}
		size.width = std::max<uint>(size.width, DashboardWidth());
		size.height = std::max<uint>(size.height, TileHeight() + WidgetDimensions::scaled.bevel.Vertical());
	}

	bool NeedsResize() const override
	{
		/* Grow when a figure of the dashboard no longer fits (e.g. a town with a long name). */
		return DashboardWidth() > this->GetWidget<NWidgetBase>(WID_GRO_DASHBOARD)->current_x;
	}

	/**
	 * Width the dashboard needs for its widest figure in each of its four sections.
	 * @return Pixels.
	 */
	static uint DashboardWidth()
	{
		uint width = 0;
		for (const GridOverviewTile &tile : GridBuildOverviewTiles(_local_company)) {
			for (const std::string &line : tile.lines) width = std::max(width, GetStringBoundingBox(line).width);
		}
		return 4 * (width + WidgetDimensions::scaled.framerect.Horizontal() + WidgetDimensions::scaled.hsep_normal) + WidgetDimensions::scaled.bevel.Horizontal();
	}

	/**
	 * Rectangle of a dashboard section.
	 * @param r Rectangle of the dashboard.
	 * @param i Section (0 to 3).
	 * @return Its rectangle.
	 */
	static Rect TileRect(const Rect &r, int i)
	{
		const int w = r.Width() / 4;
		const int left = _current_text_dir == TD_RTL ? r.right - (i + 1) * w + 1 : r.left + i * w;
		return { left, r.top, left + w - 1, r.bottom };
	}

	void DrawWidget(const Rect &r, WidgetID widget) const override
	{
		if (widget != WID_GRO_DASHBOARD) {
			this->GridTextWindow::DrawWidget(r, widget);
			return;
		}
		const std::array<GridOverviewTile, 4> tiles = GridBuildOverviewTiles(_local_company);
		const Rect ir = r.Shrink(WidgetDimensions::scaled.bevel);
		const int line_height = GetCharacterHeight(FontSize::Normal);
		for (int i = 0; i < 4; i++) {
			const GridOverviewTile &tile = tiles[i];
			Rect tr = TileRect(ir, i);
			DrawFrameRect(tr, Colours::Grey, FrameFlag::Lowered);
			tr = tr.Shrink(WidgetDimensions::scaled.framerect);
			if (tile.heading == STR_NULL) continue;
			DrawString(tr, GetString(STR_GRID_OVERVIEW_TILE_HEADING, tile.heading));
			tr.top += line_height;
			for (const std::string &line : tile.lines) {
				DrawString(tr, line);
				tr.top += line_height;
			}
			tr.top += WidgetDimensions::scaled.vsep_normal;
			DrawGridSparkline(tr, tile.months, tile.colour);
		}
	}

	void OnClick([[maybe_unused]] Point pt, WidgetID widget, [[maybe_unused]] int click_count) override
	{
		if (!Company::IsValidID(_local_company)) return;
		if (widget == WID_GRO_DASHBOARD) {
			/* Each section opens its page of the statistics graph. */
			const Rect r = this->GetWidget<NWidgetBase>(WID_GRO_DASHBOARD)->GetCurrentRect().Shrink(WidgetDimensions::scaled.bevel);
			for (int i = 0; i < 4; i++) {
				const Rect tr = TileRect(r, i);
				if (pt.x < tr.left || pt.x > tr.right) continue;
				ShowGridStatisticsGraph(GridBuildOverviewTiles(_local_company)[i].page, _local_company);
				break;
			}
			return;
		}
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
	NWidget(WWT_PANEL, Colours::Grey, WID_GRO_DASHBOARD), SetFill(1, 0), SetResize(1, 0), SetToolTip(STR_GRID_OVERVIEW_DASHBOARD_TOOLTIP), EndContainer(),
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
		this->GetWidget<NWidgetStacked>(WID_GRS_SEL_PLANT)->SetDisplayedPlane(GridPlantTypeForObject(type) != GridPlantType::End ? 0 : SZSP_HORIZONTAL);
		this->FinishInitWithLines(number);
	}

	/**
	 * The player-built plant on this tile.
	 * @return The plant or nullptr.
	 */
	const GridPlant *Plant() const
	{
		for (const GridPlant *p : GridPlant::Iterate()) {
			if (p->tile == this->tile && !p->IsIndustryPlant()) return p;
		}
		return nullptr;
	}

	/**
	 * Status line of the plant card: output, storage or outage.
	 * @param p The plant.
	 * @return The line.
	 */
	static std::string PlantStatusLine(const GridPlant *p)
	{
		if (p->outage_hours > 0) {
			uint days = (p->outage_hours + GRID_HOURS_PER_DAY - 1) / GRID_HOURS_PER_DAY;
			return GetString(p->outage_planned ? STR_GRID_PLANT_CARD_PLANNED : STR_GRID_PLANT_CARD_FORCED, FixToInt(GridPlantUnitSize(p)), days);
		}
		const int output = static_cast<int>(FixToInt(p->output));
		const int capacity = static_cast<int>(FixToInt(p->GetCapacity()));
		if (GridPlantIsStorage(p)) {
			if (output < 0) return GetString(STR_GRID_PLANT_CARD_CHARGING, -output, FixToInt(p->soc), FixToInt(p->GetEnergyCapacity()));
			return GetString(STR_GRID_PLANT_CARD_STORED, output, capacity, FixToInt(p->soc), FixToInt(p->GetEnergyCapacity()));
		}
		if (output > 0) return GetString(STR_GRID_PLANT_CARD_RUNNING, output, capacity);
		return GetString(STR_GRID_PLANT_CARD_IDLE, capacity);
	}

	/**
	 * Lines of the plant card: the picker's lines of its technology with the status after the name.
	 * @param p The plant.
	 * @return The lines.
	 */
	static std::array<std::string, 4> PlantCardLines(const GridPlant *p)
	{
		std::array<std::string, 3> row = GridPlantRowLines(p->type, GridGetPlantTypeFigures(p->type));
		return { row[0], PlantStatusLine(p), row[1], row[2] };
	}

	void UpdateWidgetSize(WidgetID widget, Dimension &size, const Dimension &padding, Dimension &fill, Dimension &resize) override
	{
		if (widget != WID_GRS_PLANT_CARD) {
			this->GridTextWindow::UpdateWidgetSize(widget, size, padding, fill, resize);
			return;
		}
		const Dimension icon = GridPlantIconSize(_gui_zoom);
		uint width = 0;
		const GridPlant *p = this->Plant();
		if (p != nullptr) {
			for (const std::string &line : PlantCardLines(p)) width = std::max(width, GetStringBoundingBox(line).width);
		}
		size.width = std::max<uint>(size.width, icon.width + WidgetDimensions::scaled.hsep_wide + width + WidgetDimensions::scaled.framerect.Horizontal());
		size.height = std::max<uint>(size.height, std::max<uint>(icon.height, 4 * GetCharacterHeight(FontSize::Normal)) + WidgetDimensions::scaled.framerect.Vertical());
	}

	void DrawWidget(const Rect &r, WidgetID widget) const override
	{
		if (widget != WID_GRS_PLANT_CARD) {
			this->GridTextWindow::DrawWidget(r, widget);
			return;
		}
		const GridPlant *p = this->Plant();
		if (p == nullptr) return;
		const bool rtl = _current_text_dir == TD_RTL;
		const Rect ir = r.Shrink(WidgetDimensions::scaled.framerect);
		const Dimension icon = GridPlantIconSize(_gui_zoom);
		Rect icon_rect = ir.WithWidth(icon.width, rtl);
		icon_rect.bottom = icon_rect.top + icon.height - 1;
		DrawGridPlantIcon(GetGridPlantTypeInfo(p->type).object, icon_rect, _gui_zoom);
		Rect tr = ir.Indent(icon.width + WidgetDimensions::scaled.hsep_wide, rtl);
		const int line_height = GetCharacterHeight(FontSize::Normal);
		tr.top += (tr.Height() - 4 * line_height) / 2;
		for (const std::string &line : PlantCardLines(p)) {
			DrawString(tr, line);
			tr.top += line_height;
		}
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
				GridFormatDamping(it->second.damping, it->second.unstable)));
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
	NWidget(NWID_SELECTION, Colours::Invalid, WID_GRS_SEL_PLANT),
		NWidget(WWT_PANEL, Colours::Grey, WID_GRS_PLANT_CARD), SetFill(1, 0), SetResize(1, 0), EndContainer(),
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
