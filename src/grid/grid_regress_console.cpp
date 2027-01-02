/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_regress_console.cpp Console regression tests of fixed power grid bugs (headless tests only). */

#include "../stdafx.h"
#include "../core/format.hpp"
#include "../console_func.h"
#include "../console_internal.h"
#include "../command_func.h"
#include "../company_base.h"
#include "../company_func.h"
#include "../core/backup_type.hpp"
#include "../object_base.h"
#include "../story_base.h"
#include "../news_gui.h"
#include "../news_type.h"
#include "../misc/endian_buffer.hpp"
#include "../core/utf8.hpp"
#include "../table/control_codes.h"
#include "../strings_func.h"
#include "../table/strings.h"
#include "../object_map.h"
#include "../object_cmd.h"
#include "../landscape_cmd.h"
#include "../town.h"
#include "../industry.h"
#include "../map_func.h"
#include "../tile_map.h"
#include "../strings_func.h"
#include "../table/strings.h"
#include "grid.h"
#include "grid_base.h"
#include "grid_cmd.h"
#include "grid_console.h"
#include "grid_sim.h"
#include "grid_plant_types.h"
#include "grid_line_types.h"
#include "grid_cmd.h"
#include "grid_planner.h"
#include "grid_planner_cmd.h"

#include "../safeguards.h"

/**
 * The route command must cost the same in test and execution and must not build anything when
 * the residents at one end refuse it.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridRegressRouteOpposition()
{
	Company *c = Company::Get(_current_company);
	GridGiveTestMoney(c->index);

	Town *town = nullptr;
	for (Town *t : Town::Iterate()) {
		if (town == nullptr || t->cache.population > town->cache.population) town = t;
	}
	if (town == nullptr) return "no towns";
	int radius = static_cast<int>(GridTownConcernRadius(town));

	/* One substation just inside the concern radius, the other one far outside, in the same direction. */
	TileIndex sub_a = INVALID_TILE, sub_b = INVALID_TILE;
	static const int dirs[4][2] = { {1, 0}, {-1, 0}, {0, 1}, {0, -1} };
	for (const auto &d : dirs) {
		if (sub_a != INVALID_TILE) Command<Commands::LandscapeClear>::Do(DoCommandFlag::Execute, sub_a);
		sub_a = INVALID_TILE;
		for (int r = radius; r > radius - 4 && sub_a == INVALID_TILE; r--) {
			TileIndex t = TileAddWrap(town->xy, d[0] * r, d[1] * r);
			if (t != INVALID_TILE && Command<Commands::BuildObject>::Do({DoCommandFlag::Execute, DoCommandFlag::Auto}, t, OBJECT_SUBSTATION, 0).Succeeded()) sub_a = t;
		}
		if (sub_a == INVALID_TILE) continue;
		TileIndex far = TileAddWrap(town->xy, d[0] * (radius + 30), d[1] * (radius + 30));
		if (far == INVALID_TILE) continue;
		sub_b = GridConsoleBuildNear(far, OBJECT_SUBSTATION, 4);
		if (sub_b != INVALID_TILE) break;
	}
	if (sub_a == INVALID_TILE || sub_b == INVALID_TILE) return "could not build the substations";

	GridRoutePlan plan = GridPlanRoute(sub_a, sub_b, GridRouteProfile::Cheap, GridLineType::Standard);
	if (!plan.found || plan.pylons.empty()) return "no route with pylons";
	GridConsoleReport(fmt::format("GTD_REGRESS route a_dist={} radius={} pylons={} first_pylon_dist={}",
			DistanceMax(sub_a, town->xy), radius, plan.pylons.size(), DistanceMax(plan.pylons.front(), town->xy)));

	GridTownState &ts = _grid_towns[town->index];
	auto count_state = [&]() { return fmt::format("objects={} spans={} money={}", Object::GetNumItems(), GridSpan::GetNumItems(), static_cast<int64_t>(c->money)); };
	auto route = [&](DoCommandFlags flags) { return Command<Commands::BuildPowerRoute>::Do(flags, sub_a, sub_b, GridRouteProfile::Cheap, GridLineType::Standard); };

	/* Refusing town: the test fails and the execution fails without building anything. */
	ts.opposition = 700;
	std::string before = count_state();
	if (route({}).Succeeded()) return "test succeeded although the town refuses";
	CommandCost res = route(DoCommandFlag::Execute);
	std::string after = count_state();
	if (res.Succeeded()) return "execution succeeded although the town refuses";
	if (before != after) return fmt::format("failed execution changed the game: {} -> {}", before, after);

	/* Opposing town: the surcharge is part of the test cost and equals the execution cost. */
	ts.opposition = 0;
	CommandCost plain = route({});
	ts.opposition = 300;
	CommandCost test = route({});
	if (plain.Failed() || test.Failed()) return "route test failed";
	if (test.GetCost() <= plain.GetCost()) return fmt::format("no opposition surcharge in the test cost ({} vs {})", static_cast<int64_t>(test.GetCost()), static_cast<int64_t>(plain.GetCost()));
	res = route(DoCommandFlag::Execute);
	if (res.Failed()) return "route execution failed";
	GridConsoleReport(fmt::format("GTD_REGRESS route plain={} test={} exec={}", static_cast<int64_t>(plain.GetCost()), static_cast<int64_t>(test.GetCost()), static_cast<int64_t>(res.GetCost())));
	if (res.GetCost() != test.GetCost()) return fmt::format("execution cost {} differs from test cost {}", static_cast<int64_t>(res.GetCost()), static_cast<int64_t>(test.GetCost()));
	ts.opposition = 0;
	return {};
}

/**
 * Demolishing a wind turbine must not leave its plant in the substation's plant list until the next
 * grid hour: reading the structure window text or tuning governors in the same tick must not crash,
 * also when the freed plant id is reused at once.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridRegressStalePlant()
{
	GridGiveTestMoney(_current_company);
	TileIndex centre = TileXY(Map::SizeX() / 2, Map::SizeY() / 2);
	TileIndex sub = GridConsoleBuildNear(centre, OBJECT_SUBSTATION, 20);
	if (sub == INVALID_TILE) return "could not build the substation";
	TileIndex turbine = GridConsoleBuildNear(sub, OBJECT_WIND_TURBINE, 4);
	if (turbine == INVALID_TILE) return "could not build the turbine";
	GridRunHour(_grid_state.last_hour < GRID_HOURS_PER_DAY ? _grid_state.last_hour : 0);

	GridPlantID id = GridPlantID::Invalid();
	for (GridPlantID pid : GridGetBusPlants(sub)) {
		if (GridPlant::Get(pid)->tile == turbine) id = pid;
	}
	if (id == GridPlantID::Invalid()) return "turbine not attached to the substation";

	if (Command<Commands::LandscapeClear>::Do(DoCommandFlag::Execute, turbine).Failed()) return "could not demolish the turbine";
	if (GridPlant::IsValidID(id)) return "turbine plant not removed";
	std::vector<std::string> lines;
	GridBuildStructureLines(sub, lines);
	Command<Commands::SetGovernor>::Do({}, sub, 50, 5);
	for (GridPlantID pid : GridGetBusPlants(sub)) {
		if (pid == id) return "demolished plant still attached";
	}

	/* A battery far away reuses the plant id; it must not appear at the substation. */
	TileIndex far = TileAddWrap(sub, 30, 30);
	if (far == INVALID_TILE) far = TileAddWrap(sub, -30, -30);
	TileIndex battery = GridConsoleBuildNear(far, OBJECT_BATTERY, 10);
	if (battery == INVALID_TILE) return "could not build the battery";
	lines.clear();
	GridBuildStructureLines(sub, lines);
	for (GridPlantID pid : GridGetBusPlants(sub)) {
		if (GridPlant::Get(pid)->tile == battery) return "reused plant id attached to the wrong substation";
	}
	GridConsoleReport(fmt::format("GTD_REGRESS stale_plant id={} lines={} reused={}", id.base(), lines.size(), GridPlant::IsValidID(id) && GridPlant::Get(id)->tile == battery ? 1 : 0));
	return {};
}

/**
 * A thermal plant whose industry id now belongs to an industry that is not a power station
 * (the power station closed and the id was reused) must be removed at the next topology rebuild.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridRegressThermalReuse()
{
	GridRunHour(_grid_state.last_hour < GRID_HOURS_PER_DAY ? _grid_state.last_hour : 0);
	GridPlant *plant = nullptr;
	for (GridPlant *p : GridPlant::Iterate()) {
		if (p->IsIndustryPlant()) plant = p;
	}
	if (plant == nullptr) return "no thermal plant";
	const Industry *other = nullptr;
	for (const Industry *ind : Industry::Iterate()) {
		if (!GridIsPowerStation(ind)) other = ind;
	}
	if (other == nullptr) return "no other industry";
	/* Simulate the reuse of the industry id. */
	plant->industry = other->index;
	GridRunHour(_grid_state.last_hour < GRID_HOURS_PER_DAY ? _grid_state.last_hour : 0);
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (p->IsIndustryPlant() && !GridIsPowerStation(Industry::Get(p->industry))) return fmt::format("thermal plant {} kept for industry {} which is not a power station", p->index.base(), p->industry.base());
	}
	return {};
}

/**
 * Tune the governors at every substation of the current company, with a different gain per substation.
 * @param delay Governor delay.
 * @return For every substation whose command succeeded: the substation tile and the tuned plants.
 */
static std::string GridRegressTuneAll(uint8_t delay)
{
	std::vector<std::pair<TileIndex, uint16_t>> tuned;
	uint16_t gain = 100;
	for (const Object *o : Object::Iterate()) {
		if (o->type != OBJECT_SUBSTATION || GetTileOwner(o->location.tile) != _current_company) continue;
		gain++;
		if (Command<Commands::SetGovernor>::Do(DoCommandFlag::Execute, o->location.tile, gain, delay).Succeeded()) tuned.emplace_back(o->location.tile, gain);
	}
	std::string result;
	for (const auto &[tile, g] : tuned) {
		result += fmt::format(" {}:", tile.base());
		for (const GridPlant *p : GridPlant::Iterate()) {
			if (p->gov_gain == FixFromInt(g) && p->gov_delay == delay) result += fmt::format("{},", p->index.base());
		}
	}
	return result;
}

/**
 * Right after loading a game (before the first grid hour rebuilt the unsaved topology) the governor
 * command must tune the same plants as after one grid hour.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridRegressGovernorLoad()
{
	std::string loaded = GridRegressTuneAll(9);
	GridRunHour(_grid_state.last_hour < GRID_HOURS_PER_DAY ? _grid_state.last_hour : 0);
	std::string after_hour = GridRegressTuneAll(8);
	GridConsoleReport(fmt::format("GTD_REGRESS governor_load loaded=[{}] after_hour=[{}]", loaded, after_hour));
	if (after_hour.empty()) return "no governor tuned after one hour";
	if (loaded != after_hour) return "governor command after loading differs from the command after one hour";
	/* The tuned plants are the thermal plants the topology attaches to the substation. */
	std::string topo;
	for (const Object *o : Object::Iterate()) {
		if (o->type != OBJECT_SUBSTATION || GetTileOwner(o->location.tile) != _current_company) continue;
		std::string plants;
		for (GridPlantID id : GridGetBusPlants(o->location.tile)) {
			const GridPlant *p = GridPlant::Get(id);
			if (p->kind == GridPlantKind::Thermal && p->owner == _current_company) plants += fmt::format("{},", id.base());
		}
		if (!plants.empty()) topo += fmt::format(" {}:{}", o->location.tile.base(), plants);
	}
	if (topo != after_hour) return fmt::format("tuned plants differ from the topology: [{}]", topo);
	return {};
}

/**
 * The overview and town window texts of a company without any grid activity must not create a
 * (saved) grid ledger for it.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridRegressReadOnlyCompany()
{
	CompanyID c = _current_company;
	if (_grid_companies.contains(c)) return "the company already has a grid ledger";
	Town *town = Town::Iterate().begin() != Town::Iterate().end() ? *Town::Iterate().begin() : nullptr;
	if (town == nullptr) return "no towns";
	/* A town supplied by the company, so the town window reads its tariff. */
	_grid_towns[town->index].supplier = c;
	uint64_t hash = GridStateHash();

	std::vector<std::string> lines;
	GridBuildOverviewLines(c, lines);
	GridBuildTownLines(town, lines);
	uint factor = GridTownGrowthFactor(town);
	int level = GridTownServiceLevel(town);
	GridConsoleReport(fmt::format("GTD_REGRESS readonly_company lines={} growth_factor={} service_level={}", lines.size(), factor, level));

	if (_grid_companies.contains(c)) return "reading the window texts created a grid ledger";
	if (GridStateHash() != hash) return "reading the window texts changed the grid state hash";
	_grid_towns[town->index].supplier = INVALID_OWNER;
	return {};
}

/**
 * A power station industry loses its owner when the owner's substation next to it is demolished,
 * so the company pays no more maintenance for it.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridRegressThermalOrphan()
{
	CompanyID c = _current_company;
	GridGiveTestMoney(c);
	uint hour = _grid_state.last_hour < GRID_HOURS_PER_DAY ? _grid_state.last_hour : 0;
	GridRunHour(hour);
	for (const Object *o : Object::Iterate()) {
		if (IsGridObjectType(o->type)) return "the map already has grid structures";
	}
	TileIndex sub = INVALID_TILE;
	GridPlantID id = GridPlantID::Invalid();
	for (const GridPlant *p : GridPlant::Iterate()) {
		if (!p->IsIndustryPlant()) continue;
		const Industry *ind = Industry::Get(p->industry);
		sub = GridConsoleBuildNear(TileAddXY(ind->location.tile, ind->location.w / 2, ind->location.h / 2), OBJECT_SUBSTATION, 4);
		if (sub == INVALID_TILE) continue;
		id = p->index;
		break;
	}
	if (sub == INVALID_TILE) return "could not build a substation next to a power station";
	GridRunHour(hour);
	if (GridPlant::Get(id)->owner != c) return "power station not taken over by the company";

	if (Command<Commands::LandscapeClear>::Do(DoCommandFlag::Execute, sub).Failed()) return "could not demolish the substation";
	GridRunHour(hour);
	if (GridPlant::Get(id)->owner != INVALID_OWNER) return fmt::format("power station still owned by company {} without a substation", GridPlant::Get(id)->owner.base());

	/* The monthly bookkeeping charges no maintenance any more. */
	GridOnMonthEconomy();
	Money maintenance = GridFindCompanyState(c).last_money[to_underlying(GridLedger::Maintenance)];
	GridConsoleReport(fmt::format("GTD_REGRESS thermal_orphan plant={} maintenance={}", id.base(), static_cast<int64_t>(maintenance)));
	if (maintenance != 0) return "maintenance charged for a power station without a substation";
	return {};
}

extern Company *DoStartupNewCompany(bool is_ai, CompanyID company);

/**
 * Merging a company into another one moves its pending grid amounts and removes its ledger,
 * so a new company that reuses the id starts without the old tariff and ledger.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridRegressChangeOwner()
{
	CompanyID old_owner = _current_company;
	Company *other = DoStartupNewCompany(false, CompanyID::Invalid());
	if (other == nullptr) return "could not create a second company";
	CompanyID new_owner = other->index;

	GridCompanyState &os = GridGetCompanyState(old_owner);
	os.tariff = 250;
	os.pending[to_underlying(GridLedger::Maintenance)] = FixFromInt(7);
	GridCompanyState &ns = GridGetCompanyState(new_owner);
	ns.tariff = 120;
	ns.pending[to_underlying(GridLedger::Maintenance)] = FixFromInt(5);

	GridChangeOwner(old_owner, new_owner);
	if (_grid_companies.contains(old_owner)) return "ledger of the merged company kept";
	const GridCompanyState &after = GridFindCompanyState(new_owner);
	if (after.tariff != 120) return "tariff of the buying company changed";
	if (after.pending[to_underlying(GridLedger::Maintenance)] != FixFromInt(12)) return "pending amounts not transferred";
	return {};
}

/**
 * Companies have a name from their founding, not "Unnamed" until their first station, and no
 * two companies share a name.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridRegressCompanyName()
{
	const Company *first = Company::GetIfValid(_current_company);
	if (first == nullptr) return "no company";
	if (first->name_1 == STR_SV_UNNAMED) return "the company is unnamed";
	const Company *other = DoStartupNewCompany(false, CompanyID::Invalid());
	if (other == nullptr) return "could not create a second company";
	if (other->name_1 == STR_SV_UNNAMED) return "the new company is unnamed";
	std::string first_name = GetString(STR_COMPANY_NAME, first->index);
	std::string other_name = GetString(STR_COMPANY_NAME, other->index);
	GridConsoleReport(fmt::format("GTD_REGRESS company_name first='{}' new='{}'", first_name, other_name));
	if (first_name == other_name) return "two companies share a name";
	return {};
}

/**
 * Starting a new game or loading one resets the test-only demand scale, rating divisor and outage switch.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridRegressInitReset()
{
	_grid_test_demand_scale = 7;
	_grid_test_rating_divisor = 3;
	_grid_test_outages = false;
	InitializeGrid();
	GridConsoleReport(fmt::format("GTD_REGRESS init_reset demand_scale={} rating_divisor={} outages={}", _grid_test_demand_scale, _grid_test_rating_divisor, _grid_test_outages ? 1 : 0));
	if (_grid_test_demand_scale != 1 || _grid_test_rating_divisor != 1 || !_grid_test_outages) return "test scales not reset";
	return {};
}

/**
 * Loading a savegame from before the grid plants (GridBase until before GridSimulation) creates the
 * plants of its wind turbines, solar farms and batteries. No such save exists, so the plants are
 * removed from a new game and recreated by the load conversion.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridRegressMissingPlants()
{
	GridGiveTestMoney(_current_company);
	TileIndex centre = TileXY(Map::SizeX() / 2, Map::SizeY() / 2);
	std::vector<TileIndex> tiles;
	for (ObjectType type : { OBJECT_WIND_TURBINE, OBJECT_SOLAR_FARM, OBJECT_BATTERY }) {
		TileIndex t = GridConsoleBuildNear(centre, type, 20);
		if (t == INVALID_TILE) return "could not build a plant object";
		tiles.push_back(t);
	}
	for (GridPlant *p : GridPlant::Iterate()) {
		if (!p->IsIndustryPlant()) delete p;
	}
	GridCreateMissingObjectPlants();
	GridCreateMissingObjectPlants(); // must not create a second plant
	for (TileIndex t : tiles) {
		uint found = 0;
		for (const GridPlant *p : GridPlant::Iterate()) {
			if (p->IsIndustryPlant() || p->tile != t) continue;
			found++;
			if (p->owner != _current_company || p->type != GridPlantTypeForObject(GetObjectType(t))) return "recreated plant has the wrong owner or type";
		}
		if (found != 1) return fmt::format("{} plants for the object at tile {}", found, t.base());
	}
	return {};
}

/**
 * The titles of the tutorial story pages are saved as string ids with parameters, never as text
 * decoded in the language of the server.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridRegressStoryTitles()
{
	auto [marker, marker_len] = EncodeUtf8(SCC_ENCODED_STRING);
	std::string_view raw_param(marker, marker_len);
	uint pages = 0;
	for (const StoryPage *page : StoryPage::Iterate()) {
		std::vector<uint8_t> bytes;
		EndianBufferWriter<> writer(bytes);
		writer << page->title;
		std::string_view title(reinterpret_cast<const char *>(bytes.data()), bytes.size());
		if (title.find(raw_param) != std::string_view::npos) return fmt::format("story page {} title contains decoded text: {}", page->index.base(), page->title.GetDecodedString());
		pages++;
	}
	GridConsoleReport(fmt::format("GTD_REGRESS story_titles pages={}", pages));
	if (pages < 2) return "no tutorial step page";
	return {};
}

/**
 * The news of a tutorial step shows the goal as a string id with parameters, never as text
 * decoded in the language of the server.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridRegressTutorialNews()
{
	auto [marker, marker_len] = EncodeUtf8(SCC_ENCODED_STRING);
	std::string_view raw_param(marker, marker_len);
	EncodedString prefix_string = GetEncodedString(STR_NEWS_GRID_TUTORIAL_STEP);
	std::vector<uint8_t> prefix_bytes;
	EndianBufferWriter<> prefix_writer(prefix_bytes);
	prefix_writer << prefix_string;
	/* Drop the terminator and expect the separator of the first parameter, so only this string id matches. */
	prefix_bytes.pop_back();
	auto [separator, separator_len] = EncodeUtf8(SCC_RECORD_SEPARATOR);
	prefix_bytes.insert(prefix_bytes.end(), separator, separator + separator_len);
	std::string_view prefix(reinterpret_cast<const char *>(prefix_bytes.data()), prefix_bytes.size());
	uint items = 0;
	for (const NewsItem &ni : GetNews()) {
		std::vector<uint8_t> bytes;
		EndianBufferWriter<> writer(bytes);
		writer << ni.headline;
		std::string_view headline(reinterpret_cast<const char *>(bytes.data()), bytes.size());
		if (!headline.starts_with(prefix)) continue;
		if (headline.find(raw_param) != std::string_view::npos) return fmt::format("tutorial news contains decoded text: {}", ni.headline.GetDecodedString());
		/* The goal of the first step names the tutorial town: its parameters must reach the goal string. */
		if (items == 0 && ni.headline.GetDecodedString().find(GetString(STR_TOWN_NAME, _grid_state.tutorial_town)) == std::string::npos) {
			return fmt::format("tutorial news does not name the town: {}", ni.headline.GetDecodedString());
		}
		items++;
	}
	GridConsoleReport(fmt::format("GTD_REGRESS tutorial_news items={}", items));
	if (items < 1) return "no tutorial step news";
	return {};
}

/**
 * A plant between an isolated substation and a farther one that is connected to a town joins the
 * connected one (assessment 1, item 2). When no substation in range reaches a customer, the plant
 * joins the closest, is reported stranded and produces nothing.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridRegressStranded()
{
	Company::Get(_current_company)->money = INT64_MAX / 4;
	Town *town = nullptr;
	for (Town *t : Town::Iterate()) {
		if (town == nullptr || t->cache.population > town->cache.population) town = t;
	}
	if (town == nullptr) return "no towns";
	TileIndex town_sub = GridConsoleBuildNear(town->xy, OBJECT_SUBSTATION, 4);
	if (town_sub == INVALID_TILE) return "could not build the town substation";

	/* The plant about 22 tiles away, a substation 1-2 tiles from it (isolated) and one 5 tiles from it towards the town (connected). */
	static const int dirs[4][2] = { {1, 0}, {-1, 0}, {0, 1}, {0, -1} };
	TileIndex plant = INVALID_TILE, near_sub = INVALID_TILE, far_sub = INVALID_TILE;
	for (const auto &d : dirs) {
		TileIndex c = TileAddWrap(town_sub, d[0] * 22, d[1] * 22);
		if (c == INVALID_TILE) continue;
		plant = GridConsoleBuildNear(c, OBJECT_GAS_OCGT, 3);
		if (plant == INVALID_TILE) continue;
		TileIndex f = TileAddWrap(plant, -d[0] * 5, -d[1] * 5);
		far_sub = f == INVALID_TILE ? INVALID_TILE : GridConsoleBuildNear(f, OBJECT_SUBSTATION, 1);
		near_sub = GridConsoleBuildNear(TileAddWrap(plant, d[0] * 2, d[1] * 2), OBJECT_SUBSTATION, 1);
		if (far_sub != INVALID_TILE && near_sub != INVALID_TILE && DistanceMax(near_sub, plant) < DistanceMax(far_sub, plant) &&
				DistanceMax(far_sub, plant) <= GRID_PLANT_CONNECT_RADIUS && DistanceMax(near_sub, town->xy) > GRID_TOWN_CONNECT_RADIUS &&
				DistanceMax(far_sub, town->xy) > GRID_TOWN_CONNECT_RADIUS) {
			/* Neither may serve a customer of its own (an industry nearby). */
			std::set<TileIndex> reach = GridSubstationsReachingLoad();
			if (!reach.contains(near_sub) && !reach.contains(far_sub)) break;
		}
		for (TileIndex t : { plant, far_sub, near_sub }) {
			if (t != INVALID_TILE) Command<Commands::LandscapeClear>::Do(DoCommandFlag::Execute, t);
		}
		plant = near_sub = far_sub = INVALID_TILE;
	}
	if (plant == INVALID_TILE) return "could not place the plant and its substations";
	std::string r = GridConsoleConnect(far_sub, town_sub);
	if (!r.empty()) return "line: " + r;

	const GridPlant *p = nullptr;
	for (const GridPlant *gp : GridPlant::Iterate()) {
		if (gp->tile == plant) p = gp;
	}
	if (p == nullptr) return "no plant";
	GridPlantID id = p->index;
	if (GridFindPlantSubstation(p) != far_sub) {
		std::set<TileIndex> reach = GridSubstationsReachingLoad();
		return fmt::format("plant joined {} instead of the connected substation {} (isolated one {}); reach far={} near={} town={} reach_size={} spans={}", GridFindPlantSubstation(p).base(), far_sub.base(), near_sub.base(),
			reach.contains(far_sub), reach.contains(near_sub), reach.contains(town_sub), reach.size(), GridSpan::GetNumItems());
	}
	if (GridPlantIsStranded(p)) return "plant at a connected substation reported stranded";
	for (uint h = 0; h < 24; h++) GridRunHour(h);
	Fix load, served, gen;
	if (!GridGetBusHour(far_sub, load, served, gen) || gen <= 0) return "connected plant produced nothing";
	GridConsoleReport(fmt::format("GTD_REGRESS stranded connected sub={} gen_kw={}", far_sub.base(), FixToInt(gen * 1000)));

	/* Without the town substation nothing reaches a customer: the plant joins the closest substation and is stranded. */
	if (Command<Commands::LandscapeClear>::Do(DoCommandFlag::Execute, town_sub).Failed()) return "could not demolish the town substation";
	p = GridPlant::Get(id);
	if (GridFindPlantSubstation(p) != near_sub) return "plant did not fall back to the closest substation";
	if (!GridPlantIsStranded(p)) return "plant without customers not reported stranded";
	for (uint h = 0; h < 2; h++) GridRunHour(h);
	if (GridPlant::Get(id)->output != 0) return "stranded plant produced power";
	std::vector<std::string> lines;
	GridBuildStructureLines(plant, lines);
	std::string expect = GetString(STR_GRID_STRUCTURE_PLANT_STRANDED);
	if (std::find(lines.begin(), lines.end(), expect) == lines.end()) return "no stranded line in the plant window";
	GridConsoleReport(fmt::format("GTD_REGRESS stranded isolated sub={} lines={}", near_sub.base(), lines.size()));
	return {};
}

/**
 * Build a small grid for the realism tests: a substation at the largest (or smallest) town and, about \p distance tiles
 * away, a substation with two open cycle gas turbines, joined by a line of \p type.
 * @param distance Distance between the substations in tiles.
 * @param type Line type.
 * @param[out] town_sub Substation of the town.
 * @param[out] plant_sub Substation of the plants.
 * @param[out] plants The two plants.
 * @param smallest Use the smallest town instead of the largest.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridRegressBuildTwoUnitGrid(uint distance, GridLineType type, TileIndex &town_sub, TileIndex &plant_sub, std::vector<GridPlantID> &plants, bool smallest = false)
{
	Company::Get(_current_company)->money = INT64_MAX / 4;
	Town *town = nullptr;
	for (Town *t : Town::Iterate()) {
		if (town == nullptr || (smallest ? t->cache.population < town->cache.population : t->cache.population > town->cache.population)) town = t;
	}
	if (town == nullptr) return "no towns";
	town_sub = GridConsoleBuildNear(town->xy, OBJECT_SUBSTATION, 4);
	if (town_sub == INVALID_TILE) return "could not build the town substation";
	static const int dirs[4][2] = { {1, 0}, {-1, 0}, {0, 1}, {0, -1} };
	plant_sub = INVALID_TILE;
	for (const auto &d : dirs) {
		TileIndex c = TileAddWrap(town_sub, d[0] * distance, d[1] * distance);
		if (c == INVALID_TILE) continue;
		plant_sub = GridConsoleBuildNear(c, OBJECT_SUBSTATION, 3);
		if (plant_sub != INVALID_TILE && DistanceMax(plant_sub, town->xy) > GRID_TOWN_CONNECT_RADIUS) break;
		if (plant_sub != INVALID_TILE) Command<Commands::LandscapeClear>::Do(DoCommandFlag::Execute, plant_sub);
		plant_sub = INVALID_TILE;
	}
	if (plant_sub == INVALID_TILE) return "could not build the plant substation";
	for (int i = 0; i < 2; i++) {
		TileIndex t = GridConsoleBuildNear(plant_sub, OBJECT_GAS_OCGT, GRID_PLANT_CONNECT_RADIUS);
		if (t == INVALID_TILE) return "could not build a gas turbine";
		for (const GridPlant *p : GridPlant::Iterate()) {
			if (p->tile == t) plants.push_back(p->index);
		}
	}
	if (plants.size() != 2) return "plants missing";
	std::string r = GridConsoleConnect(plant_sub, town_sub, type);
	if (!r.empty()) return "line: " + r;
	return {};
}

/**
 * Forced outages (assessment 1, item 4): a failed unit produces nothing while it is repaired, the
 * other unit covers the town (N-1), both out leave the town dark; a unit that fails at random is a
 * disturbance of the swing simulation (its lost output shows as a frequency dip).
 * @return Empty string on success, else the failure reason.
 */
static std::string GridRegressOutages()
{
	TileIndex town_sub, plant_sub;
	std::vector<GridPlantID> plants;
	std::string r = GridRegressBuildTwoUnitGrid(15, GridLineType::Standard, town_sub, plant_sub, plants, true);
	if (!r.empty()) return r;
	for (uint h = 0; h < 24; h++) GridRunHour(h);
	Fix load, served, gen;
	if (!GridGetBusHour(town_sub, load, served, gen) || load <= 0) return "town has no demand";
	if (load > FixFromInt(20)) return fmt::format("town demand {} MW does not fit one unit", FixToInt(load));
	GridPlant *a = GridPlant::Get(plants[0]);
	GridPlant *b = GridPlant::Get(plants[1]);

	/* One unit out: the other one carries the town. */
	a->outage_hours = 30;
	a->outage_planned = false;
	for (uint h = 0; h < 24; h++) GridRunHour(h);
	GridGetBusHour(town_sub, load, served, gen);
	if (GridPlant::Get(plants[0])->output != 0) return "failed unit produced power";
	if (served != load) return fmt::format("N-1: town served {} of {} kW with one unit out", FixToInt(served * 1000), FixToInt(load * 1000));
	if (GridPlantAvailableCapacity(a) != 0) return "failed unit still available";

	/* Both out: no supply. */
	a->outage_hours = 30;
	b->outage_hours = 30;
	GridRunHour(12);
	GridGetBusHour(town_sub, load, served, gen);
	if (served != 0) return "town served with both units out";
	a->outage_hours = 0;
	b->outage_hours = 0;
	GridConsoleReport(fmt::format("GTD_REGRESS outages n1_served_kw={} load_kw={}", FixToInt(served * 1000), FixToInt(load * 1000)));

	/* Random failures: run until a unit fails; that hour has a swing simulation with a frequency dip. */
	for (uint i = 0; i < 20000; i++) {
		uint64_t trips = _grid_stats.unit_trips;
		uint64_t runs = _grid_stats.dynamic_runs;
		GridRunHour(i % GRID_HOURS_PER_DAY);
		if (_grid_stats.unit_trips == trips) continue;
		if (_grid_stats.dynamic_runs == runs) return "failed unit caused no swing simulation";
		if (_grid_last_event.nadir >= 0) return "failed unit caused no frequency dip";
		const GridPlant *failed = GridPlant::Get(plants[0])->outage_hours > 0 ? GridPlant::Get(plants[0]) : GridPlant::Get(plants[1]);
		if (failed->outage_hours == 0 || failed->outage_planned) return "no unit in a forced outage";
		GridConsoleReport(fmt::format("GTD_REGRESS outages hours={} nadir_mhz={} repair_hours={} company_trips={}", i + 1, FixToInt(_grid_last_event.nadir * 1000), failed->outage_hours,
			GridGetCompanyState(_current_company).cur_stats.unit_trips));
		if (GridGetCompanyState(_current_company).cur_stats.unit_trips == 0) return "failure not counted for the company";
		std::vector<std::string> lines;
		GridBuildStructureLines(failed->tile, lines);
		bool shown = false;
		for (const std::string &l : lines) shown |= l.find(GetString(STR_GRID_PLANT_OUTAGE_FORCED, FixToInt(failed->GetCapacity()), (failed->outage_hours + GRID_HOURS_PER_DAY - 1) / GRID_HOURS_PER_DAY)) != std::string::npos;
		if (!shown) return "outage not shown in the plant window";
		return {};
	}
	return "no unit failed in 20000 hours";
}

/**
 * Line losses (assessment 1, item 6): the plants generate the served demand plus the I^2 R losses of
 * the line; the company statistics count them; a 400 kV line loses less than a 132 kV line for the same flow.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridRegressLosses()
{
	TileIndex town_sub, plant_sub;
	std::vector<GridPlantID> plants;
	std::string r = GridRegressBuildTwoUnitGrid(40, GridLineType::Standard, town_sub, plant_sub, plants);
	if (!r.empty()) return r;
	auto measure = [&](Fix &loss, Fix &flow) -> std::string {
		for (uint h = 10; h < 14; h++) GridRunHour(h);
		const GridProbeBus *pb = _grid_probe.FindBus(town_sub);
		if (pb == nullptr) return "no probe data";
		const GridProbeIsland &isl = _grid_probe.islands[pb->island];
		if (isl.served <= 0) return "nothing served";
		/* Generation = served + losses (exact balance of the solve). */
		if (FixAbs(isl.gen - isl.served - isl.loss) > FixFromRatio(1, 100)) return fmt::format("generation {} kW is not served {} kW plus losses {} kW", FixToInt(isl.gen * 1000), FixToInt(isl.served * 1000), FixToInt(isl.loss * 1000));
		loss = isl.loss;
		flow = isl.served + isl.loss;
		return {};
	};
	Fix loss_std, flow_std;
	r = measure(loss_std, flow_std);
	if (!r.empty()) return "standard: " + r;
	if (loss_std <= 0) return "no losses on the standard line";
	if (GridGetCompanyState(_current_company).cur_stats.losses <= 0) return "losses not in the company statistics";

	/* Rebuild the line as heavy (400 kV). */
	std::vector<std::pair<TileIndex, TileIndex>> spans;
	for (const GridSpan *s : GridSpan::Iterate()) spans.emplace_back(s->tile_a, s->tile_b);
	for (auto [a, b] : spans) {
		if (Command<Commands::UpgradePowerLine>::Do(DoCommandFlag::Execute, a, b, GridLineType::Heavy).Failed()) return "upgrade to heavy failed";
	}
	Fix loss_heavy, flow_heavy;
	r = measure(loss_heavy, flow_heavy);
	if (!r.empty()) return "heavy: " + r;
	GridConsoleReport(fmt::format("GTD_REGRESS losses standard_kw={} of {} kW heavy_kw={} of {} kW", FixToInt(loss_std * 1000), FixToInt(flow_std * 1000), FixToInt(loss_heavy * 1000), FixToInt(flow_heavy * 1000)));
	if (loss_heavy * 4 > loss_std) return "heavy line does not lose much less than the standard line";
	return {};
}

/** A regression test case. */
struct GridRegressCase {
	std::string_view name; ///< Name on the console.
	std::string (*proc)(); ///< Test procedure, returns the failure reason or an empty string.
};

static const GridRegressCase _grid_regress_cases[] = {
	{ "route_opposition", GridRegressRouteOpposition },
	{ "stale_plant", GridRegressStalePlant },
	{ "thermal_reuse", GridRegressThermalReuse },
	{ "governor_load", GridRegressGovernorLoad },
	{ "readonly_company", GridRegressReadOnlyCompany },
	{ "thermal_orphan", GridRegressThermalOrphan },
	{ "change_owner", GridRegressChangeOwner },
	{ "company_name", GridRegressCompanyName },
	{ "init_reset", GridRegressInitReset },
	{ "missing_plants", GridRegressMissingPlants },
	{ "story_titles", GridRegressStoryTitles },
	{ "tutorial_news", GridRegressTutorialNews },
	{ "stranded", GridRegressStranded },
	{ "outages", GridRegressOutages },
	{ "losses", GridRegressLosses },
};

/** @copydoc IConsoleCmdProc */
static bool ConGridRegress(std::span<std::string_view> argv)
{
	if (argv.size() != 2) {
		IConsolePrint(CC_HELP, "Run a regression test of the power grid as the local company. Usage: 'gtd_regress <case>'.");
		return true;
	}
	for (const GridRegressCase &rc : _grid_regress_cases) {
		if (rc.name != argv[1]) continue;
		std::string result = "no local company";
		if (Company::IsValidID(_local_company)) {
			Backup<CompanyID> cur_company(_current_company, _local_company);
			result = rc.proc();
			cur_company.Restore();
		}
		GridConsoleReport(fmt::format("GTD_REGRESS {} {}", rc.name, result.empty() ? "PASS" : "FAIL " + result));
		return true;
	}
	IConsolePrint(CC_ERROR, "Unknown regression test.");
	return true;
}

/** Register the console commands of the grid regression tests. */
void GridRegressRegisterConsoleCommands()
{
	IConsole::CmdRegister("gtd_regress", ConGridRegress, ConHookGridNoNetwork);
}
