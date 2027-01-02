/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_linetype_console.cpp Console test commands of the line types and the interconnectors (headless tests).
 * They change the game state outside the command system and are therefore refused in multiplayer.
 */

#include "../stdafx.h"
#include "../core/format.hpp"
#include "../console_func.h"
#include "../console_internal.h"
#include "../command_func.h"
#include "../company_base.h"
#include "../company_func.h"
#include "../core/backup_type.hpp"
#include "../landscape_cmd.h"
#include "../object_cmd.h"
#include "../industry.h"
#include "../town.h"
#include "../map_func.h"
#include "../viewport_func.h"
#include "../core/string_consumer.hpp"
#include "../tile_map.h"
#include "grid.h"
#include "grid_cmd.h"
#include "grid_console.h"
#include "grid_interconnector.h"
#include "grid_prices.h"
#include "grid_line_types.h"
#include "grid_sim.h"
#include "grid_planner.h"
#include "grid_planner_cmd.h"

#include "../safeguards.h"

/** Short names of the line types for the test output. */
static const char * const _grid_line_type_keys[] = { "light", "standard", "heavy", "cable" };

/**
 * Find a row of pylon sites far from every town, where the residents do not object to lines.
 * @param offsets X offsets of the pylons from the start of the row.
 * @return Start of a row where a pylon can be built at every offset, or INVALID_TILE.
 */
static TileIndex GridTestFindRemoteRow(std::initializer_list<int> offsets)
{
	int max_offset = 0;
	for (int o : offsets) max_offset = std::max(max_offset, o);
	for (uint y = 8; y + 8 < Map::SizeY(); y++) {
		for (uint x = 8; x + 8 + max_offset < Map::SizeX(); x++) {
			TileIndex tile = TileXY(x, y);
			bool ok = true;
			for (const Town *t : Town::Iterate()) {
				if (DistanceMax(tile, t->xy) <= GridTownConcernRadius(t) + max_offset + 2) ok = false;
			}
			for (int o : offsets) {
				if (!ok) break;
				TileIndex p = TileXY(x + o, y);
				if (GetGridStructureType(p) != INVALID_OBJECT_TYPE || Command<Commands::BuildObject>::Do(DoCommandFlag::Auto, p, OBJECT_PYLON, 0).Failed()) ok = false;
			}
			if (ok) return tile;
		}
	}
	return INVALID_TILE;
}

/**
 * Build a pylon for a test.
 * @param tile Tile.
 * @return The tile, or INVALID_TILE on failure.
 */
static TileIndex GridTestPylon(TileIndex tile)
{
	return Command<Commands::BuildObject>::Do({DoCommandFlag::Execute, DoCommandFlag::Auto}, tile, OBJECT_PYLON, 0).Succeeded() ? tile : INVALID_TILE;
}

/**
 * Spans that exist now but not in a snapshot.
 * @param before Span ids of the snapshot.
 * @return New spans.
 */
static std::vector<GridSpan *> GridTestNewSpans(const std::vector<GridSpanID> &before)
{
	std::vector<GridSpan *> result;
	for (GridSpan *s : GridSpan::Iterate()) {
		if (std::find(before.begin(), before.end(), s->index) == before.end()) result.push_back(s);
	}
	return result;
}

/**
 * Snapshot of the span ids.
 * @return Span ids.
 */
static std::vector<GridSpanID> GridTestSpanIds()
{
	std::vector<GridSpanID> ids;
	for (const GridSpan *s : GridSpan::Iterate()) ids.push_back(s->index);
	return ids;
}

/**
 * Build cost, span limit and cable run limit of every line type, away from towns.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridLineTestBuild()
{
	for (GridLineType type = GridLineType::Light; type < GridLineType::End; type = static_cast<GridLineType>(to_underlying(type) + 1)) {
		const GridLineTypeSpec &spec = GetGridLineTypeSpec(type);
		TileIndex row = GridTestFindRemoteRow({ 0, spec.max_span, spec.max_span + 1 });
		if (row == INVALID_TILE) return fmt::format("no remote pylon sites for {}", _grid_line_type_keys[to_underlying(type)]);
		TileIndex a = GridTestPylon(row);
		TileIndex b = GridTestPylon(TileAddXY(row, spec.max_span, 0));
		/* The third pylon is one tile further than the type allows; it gets a separate span from a. */
		TileIndex c = GridTestPylon(TileAddXY(row, spec.max_span + 1, 0));
		if (a == INVALID_TILE || b == INVALID_TILE || c == INVALID_TILE) return fmt::format("could not build pylons for {}", _grid_line_type_keys[to_underlying(type)]);
		uint length = GetGridSpanDistance(a, b);

		CommandCost test = Command<Commands::BuildPowerLine>::Do(DoCommandFlags{}, a, b, type);
		CommandCost res = Command<Commands::BuildPowerLine>::Do(DoCommandFlag::Execute, a, b, type);
		if (test.Failed() || res.Failed()) return fmt::format("could not build a {} span of {} tiles", _grid_line_type_keys[to_underlying(type)], length);
		const GridSpan *s = FindGridSpan(a, b);
		if (s == nullptr || s->line_type != type) return "span built with the wrong type";
		Money expected = GridGetLineTypeBuildCost(type, length);
		if (res.GetCost() != expected || test.GetCost() != expected) return fmt::format("{} span cost {} (test {}), expected {}", _grid_line_type_keys[to_underlying(type)], res.GetCost(), test.GetCost(), expected);
		/* One tile longer than the type allows must be refused. */
		if (Command<Commands::BuildPowerLine>::Do(DoCommandFlag::Execute, a, c, type).Succeeded()) {
			return fmt::format("{} span of {} tiles accepted", _grid_line_type_keys[to_underlying(type)], GetGridSpanDistance(a, c));
		}
		GridConsoleReport(fmt::format("GTD_LINETYPE {} rating={} reactance={} cost_per_tile={} maintenance={} opposition={} storm={} max_span={} built_length={} cost={}",
			_grid_line_type_keys[to_underlying(type)], FixToInt(GridLineTypeRating(type)), spec.reactance, static_cast<int64_t>(GridGetLineTypeBuildCost(type, 1)), spec.maintenance,
			spec.opposition, spec.storm, spec.max_span, length, static_cast<int64_t>(res.GetCost())));
	}

	/* A chain of cable spans through pass-through pylons is limited to GRID_CABLE_MAX_RUN tiles. */
	TileIndex row = GridTestFindRemoteRow({ 0, 5 });
	if (row == INVALID_TILE) return "no remote row for the cable run";
	TileIndex prev = GridTestPylon(row);
	if (prev == INVALID_TILE) return "no pylon for the cable run";
	uint run = 0;
	bool refused = false;
	for (int i = 1; i <= 12 && !refused; i++) {
		/* Next pylon about 5 tiles further, beside the straight line where the land is not buildable. */
		TileIndex next = INVALID_TILE;
		for (int dy : { 0, 1, -1, 2, -2 }) {
			for (int dx : { 5, 4, 6 }) {
				TileIndex t = TileAddWrap(prev, dx, dy);
				if (next != INVALID_TILE || t == INVALID_TILE || GetGridSpanDistance(prev, t) > GetGridLineTypeSpec(GridLineType::Cable).max_span) continue;
				if (GetGridStructureType(t) == INVALID_OBJECT_TYPE) next = GridTestPylon(t);
			}
		}
		if (next == INVALID_TILE) return "no pylon site for the cable run";
		CommandCost res = Command<Commands::BuildPowerLine>::Do(DoCommandFlag::Execute, prev, next, GridLineType::Cable);
		if (res.Failed()) {
			refused = true;
			break;
		}
		run += GetGridSpanDistance(prev, next);
		prev = next;
	}
	GridConsoleReport(fmt::format("GTD_LINETYPE cable_run built={} limit={} refused_beyond={}", run, GRID_CABLE_MAX_RUN, refused ? 1 : 0));
	if (!refused || run > GRID_CABLE_MAX_RUN || run + GetGridLineTypeSpec(GridLineType::Cable).max_span <= GRID_CABLE_MAX_RUN) return "cable run limit not applied";
	return {};
}

/**
 * Storms fault overhead lines but never underground cables.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridLineTestStorm()
{
	TileIndex base = INVALID_TILE;
	std::array<GridSpan *, to_underlying(GridLineType::End)> spans{};
	for (GridLineType type = GridLineType::Light; type < GridLineType::End; type = static_cast<GridLineType>(to_underlying(type) + 1)) {
		TileIndex row = GridTestFindRemoteRow({ 0, 5 });
		if (row == INVALID_TILE) return "no pylon sites for the storm test";
		if (base == INVALID_TILE) base = row;
		TileIndex a = GridTestPylon(row);
		TileIndex b = GridTestPylon(TileAddXY(row, 5, 0));
		if (a == INVALID_TILE || b == INVALID_TILE) return "no pylon sites for the storm test";
		if (Command<Commands::BuildPowerLine>::Do(DoCommandFlag::Execute, a, b, type).Failed()) return "could not build the storm test spans";
		spans[to_underlying(type)] = FindGridSpan(a, b);
	}

	std::array<uint, to_underlying(GridLineType::End)> faults{};
	GridGlobalState saved = _grid_state;
	GridStartStorm(base, 30, 2000);
	for (uint hour = 0; hour < 800; hour++) {
		GridWeatherHour();
		for (GridSpan *s : spans) {
			if (s->IsInService()) continue;
			faults[to_underlying(s->line_type)]++;
			s->flags.Reset(GridSpanFlag::Tripped);
			s->reclose_hours = 0;
		}
	}
	/* Continue with the weather from before the test (the random generator keeps its new state). */
	std::array<uint32_t, 2> random_state = _grid_state.random_state;
	_grid_state = saved;
	_grid_state.random_state = random_state;

	GridConsoleReport(fmt::format("GTD_LINESTORM hours=800 light={} standard={} heavy={} cable={} base={}", faults[0], faults[1], faults[2], faults[3], base.base()));
	if (faults[to_underlying(GridLineType::Cable)] != 0) return "a storm faulted an underground cable";
	if (faults[to_underlying(GridLineType::Standard)] == 0 || faults[to_underlying(GridLineType::Light)] == 0 || faults[to_underlying(GridLineType::Heavy)] == 0) return "storm did not fault the overhead lines";
	if (faults[to_underlying(GridLineType::Light)] <= faults[to_underlying(GridLineType::Heavy)]) return "light lines are not more exposed than heavy lines";
	return {};
}

/**
 * Whether any of the spans is tripped.
 * @param spans Spans.
 * @return True when one is tripped.
 */
static bool GridTestAnyTripped(const std::vector<GridSpan *> &spans)
{
	for (const GridSpan *s : spans) {
		if (!s->IsInService()) return true;
	}
	return false;
}

/**
 * Close all spans and cool them down.
 * @param spans Spans.
 */
static void GridTestResetSpans(const std::vector<GridSpan *> &spans)
{
	for (GridSpan *s : spans) {
		s->flags.Reset(GridSpanFlag::Tripped);
		s->reclose_hours = 0;
		s->temperature = 0;
	}
}

/**
 * A radial feeder from a power station to a town: with ratings scaled so the flow is 1.7 times the
 * rating of a standard line, the standard feeder trips; rebuilt as a heavy line (through the upgrade
 * command, paying the difference) it carries the same flow.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridLineTestHeavy()
{
	const Town *town = nullptr;
	for (const Town *t : Town::Iterate()) {
		if (town == nullptr || t->cache.population > town->cache.population) town = t;
	}
	const Industry *station = nullptr;
	for (const Industry *ind : Industry::Iterate()) {
		if (!GridIsPowerStation(ind)) continue;
		if (station == nullptr || DistanceManhattan(ind->location.tile, town->xy) < DistanceManhattan(station->location.tile, town->xy)) station = ind;
	}
	if (station == nullptr) return "no power station";
	TileIndex s1 = GridConsoleBuildNear(TileAddXY(station->location.tile, station->location.w / 2, station->location.h / 2), OBJECT_SUBSTATION, 6);
	TileIndex s2 = GridConsoleBuildNear(town->xy, OBJECT_SUBSTATION, 8);
	if (s1 == INVALID_TILE || s2 == INVALID_TILE) return "no substation sites";
	std::vector<GridSpanID> before = GridTestSpanIds();
	std::string r = GridConsoleConnect(s1, s2, GridLineType::Standard);
	if (!r.empty()) return "connect: " + r;
	std::vector<GridSpan *> feeder = GridTestNewSpans(before);

	const uint hour = 18;
	GridRunHour(hour);
	GridRunHour(hour);
	Fix flow = FixAbs(feeder.front()->flow);
	if (flow < FixFromInt(2)) return fmt::format("feeder carries only {} MW", FixToInt(flow));

	uint divisor = static_cast<uint>(std::max<int64_t>(1, (FixFromInt(340) + flow - 1) / flow));
	uint saved_divisor = _grid_test_rating_divisor;
	_grid_test_rating_divisor = divisor;
	uint64_t trips_before = _grid_stats.trips;
	GridTestResetSpans(feeder);
	for (int i = 0; i < 6 && !GridTestAnyTripped(feeder); i++) GridRunHour(hour);
	bool standard_tripped = GridTestAnyTripped(feeder);
	GridConsoleReport(fmt::format("GTD_LINEHEAVY flow={} divisor={} standard_rating={} standard_tripped={} trips={}", FixToInt(flow), divisor,
		FixToInt(GridLineTypeRating(GridLineType::Standard)), standard_tripped ? 1 : 0, _grid_stats.trips - trips_before));

	/* Upgrade every span of the feeder: the price is the difference of the build costs. */
	Money paid = 0, expected = 0;
	for (GridSpan *s : feeder) {
		TileIndex a = s->tile_a, b = s->tile_b;
		uint length = s->GetLength();
		CommandCost test = Command<Commands::UpgradePowerLine>::Do(DoCommandFlags{}, a, b, GridLineType::Heavy);
		CommandCost res = Command<Commands::UpgradePowerLine>::Do(DoCommandFlag::Execute, a, b, GridLineType::Heavy);
		if (test.Failed() || res.Failed() || test.GetCost() != res.GetCost()) return "upgrade to heavy failed";
		paid += res.GetCost();
		expected += GridGetLineTypeBuildCost(GridLineType::Heavy, length) - GridGetLineTypeBuildCost(GridLineType::Standard, length);
		if (FindGridSpan(a, b)->line_type != GridLineType::Heavy) return "upgrade did not change the type";
	}
	if (Command<Commands::UpgradePowerLine>::Do(DoCommandFlag::Execute, feeder.front()->tile_a, feeder.front()->tile_b, GridLineType::Heavy).Succeeded()) return "upgrade to the same type accepted";

	GridTestResetSpans(feeder);
	trips_before = _grid_stats.trips;
	for (int i = 0; i < 6; i++) GridRunHour(hour);
	bool heavy_tripped = GridTestAnyTripped(feeder);
	Fix heavy_flow = FixAbs(feeder.front()->flow);
	GridConsoleReport(fmt::format("GTD_LINEHEAVY heavy_rating={} heavy_flow={} heavy_tripped={} trips={} upgrade_paid={} upgrade_expected={}", FixToInt(GridLineTypeRating(GridLineType::Heavy)),
		FixToInt(heavy_flow), heavy_tripped ? 1 : 0, _grid_stats.trips - trips_before, static_cast<int64_t>(paid), static_cast<int64_t>(expected)));
	_grid_test_rating_divisor = saved_divisor;

	if (!standard_tripped) return "overloaded standard feeder did not trip";
	if (heavy_tripped) return "heavy feeder tripped with the same flow";
	if (heavy_flow * 10 < flow * 8) return "heavy feeder does not carry the flow";
	if (paid != expected) return "upgrade did not cost the difference of the build costs";

	/* Downgrading costs the removal of the old line; a span too long for the new type is refused. */
	for (GridSpan *s : feeder) {
		uint length = s->GetLength();
		CommandCost res = Command<Commands::UpgradePowerLine>::Do(DoCommandFlag::Execute, s->tile_a, s->tile_b, GridLineType::Light);
		if (length > GetGridLineTypeSpec(GridLineType::Light).max_span) {
			if (res.Succeeded()) return "downgrade of a too long span accepted";
			continue;
		}
		if (res.Failed()) return "downgrade to light failed";
		if (res.GetCost() != GridGetLineTypeBuildCost(GridLineType::Heavy, length) / 10) return "downgrade cost wrong";
		GridConsoleReport(fmt::format("GTD_LINEHEAVY downgrade length={} cost={}", length, static_cast<int64_t>(res.GetCost())));
		break;
	}
	GridRunHour(hour);

	/* Route planner with line types: light lines need shorter spans (more pylons) but cost less. */
	GridRoutePlan light = GridPlanRoute(s1, s2, GridRouteProfile::Balanced, GridLineType::Light);
	GridRoutePlan heavy = GridPlanRoute(s1, s2, GridRouteProfile::Balanced, GridLineType::Heavy);
	GridConsoleReport(fmt::format("GTD_LINEPLAN distance={} light_pylons={} light_cost={} light_opposition={} heavy_pylons={} heavy_cost={} heavy_opposition={}", DistanceMax(s1, s2),
		light.pylons.size(), static_cast<int64_t>(light.cost), light.opposition, heavy.pylons.size(), static_cast<int64_t>(heavy.cost), heavy.opposition));
	if (!light.found || !heavy.found) return "planner found no route for light or heavy lines";
	if (DistanceMax(s1, s2) > GRID_MAX_SPAN_LENGTH && light.pylons.size() < heavy.pylons.size()) return "light route has fewer pylons than heavy route";
	if (light.cost >= heavy.cost) return "light route not cheaper than heavy route";
	/* Residents do not see cables: the planner ignores them for cable routes and reports no opposition. */
	GridRoutePlan cable = GridPlanRoute(s1, s2, GridRouteProfile::Balanced, GridLineType::Cable);
	GridConsoleReport(fmt::format("GTD_LINEPLAN cable_found={} cable_pylons={} cable_length={} cable_opposition={}", cable.found ? 1 : 0, cable.pylons.size(), cable.length_tiles, cable.opposition));
	if (cable.found && cable.opposition != 0) return "cable route has opposition";
	if (light.length_tiles > GRID_CABLE_MAX_RUN && Command<Commands::BuildPowerRoute>::Do(DoCommandFlags{}, s1, s2, GridRouteProfile::Balanced, GridLineType::Cable).Succeeded()) return "cable route longer than the cable run limit accepted";
	std::vector<GridSpanID> before_route = GridTestSpanIds();
	if (Command<Commands::BuildPowerRoute>::Do(DoCommandFlag::Execute, s1, s2, GridRouteProfile::Balanced, GridLineType::Heavy).Failed()) return "could not build a heavy route";
	std::vector<GridSpan *> route = GridTestNewSpans(before_route);
	if (route.empty()) return "heavy route built no spans";
	for (const GridSpan *s : route) {
		if (s->line_type != GridLineType::Heavy) return "planned route built with the wrong line type";
	}
	GridConsoleReport(fmt::format("GTD_LINEPLAN heavy_route_spans={}", route.size()));
	return {};
}

/** @copydoc IConsoleCmdProc */
static bool ConGridLineTest(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Test the power line types: build costs and limits, storms, overload of standard vs heavy lines, upgrades. Usage: 'gtd_linetest'.");
		return true;
	}
	std::string result = "no local company";
	if (Company::IsValidID(_local_company) && Town::GetNumItems() > 0) {
		Backup<CompanyID> cur_company(_current_company, _local_company);
		GridGiveTestMoney(_local_company);
		result = GridLineTestBuild();
		if (result.empty()) result = GridLineTestStorm();
		if (result.empty()) result = GridLineTestHeavy();
		cur_company.Restore();
	}
	GridConsoleReport(result.empty() ? "GTD_LINETEST PASS" : "GTD_LINETEST FAIL " + result);
	return true;
}

/**
 * Find a buildable substation site within the interconnector distance of the map edge, close to a tile.
 * @param near Tile to stay close to.
 * @return The new substation, or INVALID_TILE.
 */
static TileIndex GridTestBuildEdgeSubstation(TileIndex near)
{
	TileIndex edge = GridInterconnectorEdgeTile(near);
	/* Step back from the edge towards the tile until a substation can be built within the allowed distance. */
	int dx = static_cast<int>(TileX(near)) - static_cast<int>(TileX(edge));
	int dy = static_cast<int>(TileY(near)) - static_cast<int>(TileY(edge));
	int dist = std::max(1, std::max(std::abs(dx), std::abs(dy)));
	for (int back = 3; back <= static_cast<int>(GRID_INTERCONNECTOR_EDGE_DISTANCE); back++) {
		TileIndex t = TileAddWrap(edge, dx * back / dist, dy * back / dist);
		if (t == INVALID_TILE) continue;
		TileIndex s = GridConsoleBuildNear(t, OBJECT_SUBSTATION, 2);
		if (s != INVALID_TILE && DistanceFromEdge(s) <= GRID_INTERCONNECTOR_EDGE_DISTANCE) return s;
		if (s != INVALID_TILE) Command<Commands::LandscapeClear>::Do(DoCommandFlag::Execute, s);
	}
	return INVALID_TILE;
}

/**
 * Interconnector tests: build rules, import when short, export of surplus, economic dispatch and frequency support.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridInterconnectorTestInner()
{
	const Town *town = nullptr;
	for (const Town *t : Town::Iterate()) {
		if (town == nullptr || t->cache.population > town->cache.population) town = t;
	}
	const Industry *station = nullptr;
	for (const Industry *ind : Industry::Iterate()) {
		if (!GridIsPowerStation(ind)) continue;
		if (station == nullptr || DistanceManhattan(ind->location.tile, town->xy) < DistanceManhattan(station->location.tile, town->xy)) station = ind;
	}
	if (station == nullptr) return "no power station";

	/* Market prices of today. */
	std::string prices;
	for (uint h = 0; h < GRID_HOURS_PER_DAY; h += 3) prices += fmt::format(" h{}={}", h, FixToInt(GridMarketPrice(h) * 100));
	GridConsoleReport(fmt::format("GTD_MARKET per_100mwh{} fuel={}", prices, FixToInt(GridThermalMarginalCost() * 100)));

	/* Build rules: not in the middle of the map, not on a pylon, only on own substations. */
	TileIndex s_town = GridConsoleBuildNear(town->xy, OBJECT_SUBSTATION, 8);
	if (s_town == INVALID_TILE) return "no substation site in the town";
	if (DistanceFromEdge(s_town) > GRID_INTERCONNECTOR_EDGE_DISTANCE && Command<Commands::SetInterconnector>::Do(DoCommandFlag::Execute, s_town, 1).Succeeded()) return "interconnector accepted far from the map edge";
	TileIndex edge = GridTestBuildEdgeSubstation(s_town);
	if (edge == INVALID_TILE) return "no substation site near the map edge";
	if (Command<Commands::SetInterconnector>::Do(DoCommandFlag::Execute, edge, GRID_INTERCONNECTOR_MAX_LEVEL + 1).Succeeded()) return "invalid level accepted";
	CommandCost built = Command<Commands::SetInterconnector>::Do(DoCommandFlag::Execute, edge, 1);
	if (built.Failed() || built.GetCost() != GridInterconnectorBuildCost(0, 1)) return "could not build the interconnector";
	CommandCost upgraded = Command<Commands::SetInterconnector>::Do(DoCommandFlag::Execute, edge, 2);
	if (upgraded.Failed() || upgraded.GetCost() != GridInterconnectorBuildCost(1, 2)) return "could not upgrade the interconnector";
	if (Command<Commands::SetInterconnector>::Do(DoCommandFlag::Execute, edge, 0).Failed()) return "could not remove the interconnector";
	GridConsoleReport(fmt::format("GTD_ICTEST edge=({},{}) edge_distance={} build_cost={} upgrade_cost={}", TileX(edge), TileY(edge), DistanceFromEdge(edge),
		static_cast<int64_t>(built.GetCost()), static_cast<int64_t>(upgraded.GetCost())));

	/* 1. Town fed only through the interconnector: without it nothing is served, with it the town imports. */
	std::vector<GridSpanID> before = GridTestSpanIds();
	std::string r = GridConsoleConnect(s_town, edge, GridLineType::Heavy);
	if (!r.empty()) return "connect town: " + r;
	std::vector<GridSpan *> town_link = GridTestNewSpans(before);
	const uint hour = 12;
	GridRunHour(hour);
	Fix load = 0, served_without = 0, gen = 0;
	if (!GridGetBusHour(s_town, load, served_without, gen)) return "town substation is not a bus";
	if (load <= 0) return "town has no demand";
	Fix local_gen = 0;
	for (GridPlantID id : GridGetBusPlants(s_town)) local_gen += GridPlant::Get(id)->GetCapacity();
	for (GridPlantID id : GridGetBusPlants(edge)) local_gen += GridPlant::Get(id)->GetCapacity();
	if (local_gen >= load) return "the town is not short of local generation";

	if (Command<Commands::SetInterconnector>::Do(DoCommandFlag::Execute, edge, 1).Failed()) return "could not rebuild the interconnector";
	GridCompanyState &cs = GridGetCompanyState(_current_company);
	Fix fuel_before = cs.pending[to_underlying(GridLedger::Fuel)];
	GridRunHour(hour);
	Fix served_with = 0;
	if (!GridGetBusHour(s_town, load, served_with, gen)) return "town substation is not a bus after building the interconnector";
	const GridInterconnector &ic = _grid_interconnectors.at(edge);
	Fix import_cost = cs.pending[to_underlying(GridLedger::Fuel)] - fuel_before;
	GridConsoleReport(fmt::format("GTD_ICIMPORT load={} served_without={} served_with={} flow={} price={} bill_price={} cost={}", FixToInt(load), FixToInt(served_without), FixToInt(served_with),
		FixToInt(ic.flow), FixToInt(ic.price * 100), FixToInt(ic.bill_price * 100), FixToInt(import_cost)));
	if (ic.flow <= 0) return "no import when short";
	if (served_with <= served_without) return "import did not serve the town";
	if (import_cost <= 0) return "import not booked";
	/* Imports are billed at the market price times the scarcity factor of the imported share (decision 76). */
	if (ic.bill_price < ic.price) return "import billed below the market price";
	if (FixAbs(import_cost - FixMul(ic.flow, ic.bill_price)) > FIX_ONE) return "import booked at the wrong price";

	/* 2. Power station with spare capacity and (almost) no load: it exports at a market price above the fuel cost. */
	for (GridSpan *s : town_link) {
		if (Command<Commands::RemovePowerLine>::Do(DoCommandFlag::Execute, s->tile_a, s->tile_b).Failed()) return "could not remove the town link";
	}
	TileIndex s_station = GridConsoleBuildNear(TileAddXY(station->location.tile, station->location.w / 2, station->location.h / 2), OBJECT_SUBSTATION, 6);
	if (s_station == INVALID_TILE) return "no substation site at the power station";
	before = GridTestSpanIds();
	r = GridConsoleConnect(s_station, edge, GridLineType::Heavy);
	if (!r.empty()) return "connect station: " + r;
	std::vector<GridSpan *> station_link = GridTestNewSpans(before);
	/* The merit order compares the market with the fuel cost of this power station (market fuel, local discount near a mine or well). */
	const GridPlant *station_plant = nullptr;
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (p->industry == station->index) station_plant = p;
	}
	if (station_plant == nullptr) return "power station not taken over";
	auto fuel_cost = [&]() { return GridPlantFuelCost(station_plant); };
	const uint peak_hour = 18;
	Fix sales_before = cs.pending[to_underlying(GridLedger::Sales)];
	GridRunHour(peak_hour);
	Fix sales_delta = cs.pending[to_underlying(GridLedger::Sales)] - sales_before;
	Fix export_flow = _grid_interconnectors.at(edge).flow;
	Fix export_price = _grid_interconnectors.at(edge).price;
	GridConsoleReport(fmt::format("GTD_ICEXPORT flow={} price={} fuel={} revenue={}", FixToInt(export_flow), FixToInt(export_price * 100), FixToInt(fuel_cost() * 100), FixToInt(-sales_delta)));
	if (export_price <= fuel_cost()) return "peak market price not above the fuel cost";
	if (export_flow >= 0) return "no export of the surplus";
	if (sales_delta >= 0) return "export revenue not booked";

	/* 3. Town, power station and interconnector together: economic dispatch and frequency support. */
	before = GridTestSpanIds();
	r = GridConsoleConnect(s_town, s_station, GridLineType::Heavy);
	if (!r.empty()) return "connect town and station: " + r;
	for (uint h : { 2u, 12u, 18u }) {
		GridRunHour(h);
		Fix price = _grid_interconnectors.at(edge).price;
		Fix flow = _grid_interconnectors.at(edge).flow;
		/* Spare thermal capacity in the grid. */
		Fix spare = 0;
		for (TileIndex bus : { s_town, s_station, edge }) {
			for (GridPlantID id : GridGetBusPlants(bus)) {
				const GridPlant *p = GridPlant::Get(id);
				if (p->kind == GridPlantKind::Thermal) spare += p->GetCapacity() - p->output;
			}
		}
		GridConsoleReport(fmt::format("GTD_ICDISPATCH hour={} price={} fuel={} flow={} spare_thermal={}", h, FixToInt(price * 100), FixToInt(fuel_cost() * 100), FixToInt(flow), FixToInt(spare)));
		/* Cheaper than fuel: import; dearer: thermal runs first and only a shortage is imported. */
		if (price < fuel_cost() && flow <= 0) return fmt::format("no import at hour {} although the market is cheaper than fuel", h);
		if (price > fuel_cost() && flow > 0 && spare > FIX_ONE) return fmt::format("import at hour {} although own fuel is cheaper and spare", h);
	}

	/* The morning demand ramp (hour 5 to 6) starts a swing simulation: compare the frequency nadir with and without interconnector. */
	/* Lowest frequency of the swing simulations of hours 0 to 6 (the ramps at hours 5 and 6). */
	auto morning_nadir = [&]() -> Fix {
		Fix lowest = 0;
		for (uint h = 0; h <= 6; h++) {
			uint64_t runs = _grid_stats.dynamic_runs;
			GridRunHour(h);
			if (_grid_stats.dynamic_runs != runs) lowest = std::min(lowest, _grid_last_event.nadir);
		}
		return lowest;
	};
	if (Command<Commands::SetInterconnector>::Do(DoCommandFlag::Execute, edge, 0).Failed()) return "could not remove the interconnector";
	uint64_t runs_before = _grid_stats.dynamic_runs;
	Fix nadir_without = morning_nadir();
	uint64_t runs_without = _grid_stats.dynamic_runs - runs_before;
	if (Command<Commands::SetInterconnector>::Do(DoCommandFlag::Execute, edge, GRID_INTERCONNECTOR_MAX_LEVEL).Failed()) return "could not build the large interconnector";
	runs_before = _grid_stats.dynamic_runs;
	Fix nadir_with = morning_nadir();
	uint64_t runs_with = _grid_stats.dynamic_runs - runs_before;
	GridConsoleReport(fmt::format("GTD_ICNADIR without_mhz={} with_mhz={} runs_without={} runs_with={} collapses={}", FixToInt(nadir_without * 1000), FixToInt(nadir_with * 1000), runs_without, runs_with, _grid_stats.collapses));
	if (runs_without == 0 || runs_with == 0) return "no swing simulation after the morning ramp";
	if (nadir_without >= 0) return "no frequency dip without interconnector";
	if (nadir_with <= nadir_without) return "interconnector did not reduce the frequency dip";
	return {};
}

/** @copydoc IConsoleCmdProc */
static bool ConGridInterconnectorTest(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Test the interconnectors: build rules, import when short, export of surplus, economic dispatch, frequency support. Usage: 'gtd_ictest'.");
		return true;
	}
	std::string result = "no local company";
	if (Company::IsValidID(_local_company) && Town::GetNumItems() > 0) {
		Backup<CompanyID> cur_company(_current_company, _local_company);
		GridGiveTestMoney(_local_company);
		result = GridInterconnectorTestInner();
		cur_company.Restore();
	}
	GridConsoleReport(result.empty() ? "GTD_ICTEST PASS" : "GTD_ICTEST FAIL " + result);
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridLineTypes(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Print the number of spans of every line type and the interconnectors. Usage: 'gtd_linetypes'.");
		return true;
	}
	std::array<uint, to_underlying(GridLineType::End)> count{};
	for (const GridSpan *s : GridSpan::Iterate()) count[to_underlying(s->line_type)]++;
	uint levels = 0;
	for (const auto &[tile, ic] : _grid_interconnectors) levels += ic.level;
	GridConsoleReport(fmt::format("GTD_LINETYPES light={} standard={} heavy={} cable={} interconnectors={} levels={}", count[0], count[1], count[2], count[3], _grid_interconnectors.size(), levels));
	return true;
}

/** Structures of the last line scene, the substation first (client side, for the screenshot scripts). */
static std::vector<TileIndex> _grid_scene_tiles;

/**
 * Build a scene of every line type around the largest town for screenshots: lines leaving a substation in
 * several directions, changes of type at shared pylons, a cable with sealing ends and a line over the houses.
 * @return Report line.
 */
static std::string GridLineSceneInner()
{
	Company::Get(_local_company)->money = INT64_MAX / 4;
	const Town *town = nullptr;
	for (const Town *t : Town::Iterate()) {
		/* The scene reaches about 20 tiles from the town centre. */
		if (DistanceFromEdge(t->xy) < 24) continue;
		if (town == nullptr || t->cache.population > town->cache.population) town = t;
	}
	if (town == nullptr) return "GTD_LINESCENE FAIL no town";

	TileIndex sub = GridConsoleBuildNear(town->xy, OBJECT_SUBSTATION, 6);
	if (sub == INVALID_TILE) return "GTD_LINESCENE FAIL no substation";
	_grid_scene_tiles = { sub };

	/** One leg of the scene: structures at offsets from the substation and the type of the span to each. */
	struct Step {
		int dx; ///< X offset from the substation.
		int dy; ///< Y offset from the substation.
		GridLineType type; ///< Type of the span from the previous structure.
		ObjectType object; ///< Structure to build.
	};
	using enum GridLineType;
	static const std::vector<std::vector<Step>> legs = {
		/* Along X: light, then standard and heavy to a substation, changing type at shared pylons. */
		{ { 5, 0, Light, OBJECT_PYLON }, { 12, 0, Standard, OBJECT_PYLON }, { 19, 0, Heavy, OBJECT_SUBSTATION } },
		/* Along Y: heavy double circuit, then underground cable to a substation. */
		{ { 0, 7, Heavy, OBJECT_PYLON }, { 0, 12, Cable, OBJECT_PYLON }, { 0, 17, Cable, OBJECT_SUBSTATION } },
		/* Diagonals: a standard line and a light line. */
		{ { 5, 5, Standard, OBJECT_PYLON }, { 10, 10, Standard, OBJECT_PYLON } },
		{ { 5, -5, Light, OBJECT_PYLON }, { 9, -9, Light, OBJECT_PYLON } },
	};
	uint spans = 0;
	std::string failed;
	for (size_t l = 0; l < legs.size(); l++) {
		TileIndex prev = sub;
		for (size_t i = 0; i < legs[l].size(); i++) {
			const Step &step = legs[l][i];
			TileIndex t = TileAddWrap(sub, step.dx, step.dy);
			TileIndex built = t == INVALID_TILE ? INVALID_TILE : GridConsoleBuildNear(t, step.object, 3);
			if (built == INVALID_TILE) {
				failed += fmt::format(" structure{}.{}", l, i);
				break;
			}
			if (Command<Commands::BuildPowerLine>::Do(DoCommandFlag::Execute, prev, built, step.type).Succeeded()) {
				spans++;
			} else {
				failed += fmt::format(" span{}.{}", l, i);
			}
			prev = built;
			_grid_scene_tiles.push_back(built);
		}
	}
	TileIndex centre = TileAddWrap(sub, 6, 3);
	ScrollMainWindowToTile(centre != INVALID_TILE ? centre : sub, true);
	return fmt::format("GTD_LINESCENE town={} sub={} spans={} failed:{}", town->index.base(), sub.base(), spans, failed.empty() ? " none" : failed);
}

/** @copydoc IConsoleCmdProc */
static bool ConGridLineScene(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Build every line type around the largest town and centre the main view on it (for screenshots). Usage: 'gtd_linescene [focus <n>|centre]'.");
		IConsolePrint(CC_HELP, "  'focus <n>' centres the view on the n-th structure of the scene (0 = the substation).");
		return true;
	}
	if (argv.size() == 3 && argv[1] == "focus") {
		if (argv[2] == "centre" && !_grid_scene_tiles.empty()) {
			TileIndex centre = TileAddWrap(_grid_scene_tiles[0], 6, 3);
			ScrollMainWindowToTile(centre != INVALID_TILE ? centre : _grid_scene_tiles[0], true);
			return true;
		}
		auto n = ParseInteger<uint>(argv[2]);
		if (!n.has_value() || *n >= _grid_scene_tiles.size()) return false;
		ScrollMainWindowToTile(_grid_scene_tiles[*n], true);
		return true;
	}
	std::string result = "GTD_LINESCENE FAIL no local company";
	if (Company::IsValidID(_local_company)) {
		Backup<CompanyID> cur_company(_current_company, _local_company);
		result = GridLineSceneInner();
		cur_company.Restore();
	}
	GridConsoleReport(result);
	return true;
}

/** Register the console commands of the line types and interconnectors. */
void GridLineTypesRegisterConsoleCommands()
{
	IConsole::CmdRegister("gtd_linescene", ConGridLineScene, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_linetest", ConGridLineTest, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_ictest", ConGridInterconnectorTest, ConHookGridNoNetwork);
	IConsole::CmdRegister("gtd_linetypes", ConGridLineTypes);
}
