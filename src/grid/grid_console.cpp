/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_console.cpp Console commands of the power grid, used by headless tests and scenario creation.
 * Results are printed to the console and to the "grid" debug category (run with -d grid=4).
 */

#include "../stdafx.h"
#include "../console_func.h"
#include "../console_internal.h"
#include "../command_func.h"
#include "../company_base.h"
#include "../company_func.h"
#include "../core/backup_type.hpp"
#include "../landscape_cmd.h"
#include "../object_cmd.h"
#include "../object_map.h"
#include "../object_base.h"
#include "../town.h"
#include "../map_func.h"
#include "../tile_map.h"
#include "../debug.h"
#include "../timer/timer_game_economy.h"
#include "grid.h"
#include "grid_cmd.h"
#include "grid_console.h"

#include "../safeguards.h"

/**
 * Print a line to the console and to the grid debug log.
 * @param text Text to print.
 */
void GridConsoleReport(const std::string &text)
{
	IConsolePrint(CC_DEFAULT, text);
	Debug(Facility::Grid, Severity::Info, "{}", text);
}

/**
 * Build a structure on the first suitable tile around a centre.
 * @param centre Centre tile.
 * @param type Object type.
 * @param radius Search radius.
 * @return The tile where it was built, or INVALID_TILE.
 */
TileIndex GridConsoleBuildNear(TileIndex centre, ObjectType type, uint radius)
{
	for (uint r = 0; r <= radius; r++) {
		for (int dx = -static_cast<int>(r); dx <= static_cast<int>(r); dx++) {
			for (int dy = -static_cast<int>(r); dy <= static_cast<int>(r); dy++) {
				if (std::max(std::abs(dx), std::abs(dy)) != static_cast<int>(r)) continue;
				TileIndex t = TileAddWrap(centre, dx, dy);
				if (t == INVALID_TILE) continue;
				if (Command<Commands::BuildObject>::Do(DoCommandFlag::Execute, t, type, 0).Succeeded()) return t;
			}
		}
	}
	return INVALID_TILE;
}

extern Company *DoStartupNewCompany(bool is_ai, CompanyID company);

/** @copydoc IConsoleCmdProc */
static bool ConGridCompany(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Create a player company and make it the local company (for headless tests). Usage: 'gtd_company'.");
		return true;
	}
	if (!Company::IsValidID(_local_company)) {
		Company *c = Company::IsValidID(CompanyID::Begin()) ? Company::Get(CompanyID::Begin()) : DoStartupNewCompany(false, CompanyID::Invalid());
		SetLocalCompany(c->index);
	}
	GridConsoleReport(fmt::format("GTD_COMPANY {}", _local_company.base()));
	return true;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridHash(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Print a hash of the power grid state. Usage: 'gtd_hash'.");
		return true;
	}
	uint structures = 0;
	for (const Object *o : Object::Iterate()) {
		if (IsGridObjectType(o->type)) structures++;
	}
	GridConsoleReport(fmt::format("GTD_HASH {:016x} spans={} structures={} date={}", GridStateHash(), GridSpan::GetNumItems(), structures, TimerGameEconomy::date.base()));
	return true;
}

/**
 * Self test of building and demolishing grid structures and lines as the local company.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridSelfTestInner()
{
	Company::Get(_local_company)->money = INT64_MAX / 4;

	/* Find the largest town as a starting point. */
	const Town *town = nullptr;
	for (const Town *t : Town::Iterate()) {
		if (town == nullptr || t->cache.population > town->cache.population) town = t;
	}

	size_t spans_before = GridSpan::GetNumItems();
	TileIndex sub_a = GridConsoleBuildNear(TileAddWrap(town->xy, 6, 6) != INVALID_TILE ? TileAddWrap(town->xy, 6, 6) : town->xy, OBJECT_SUBSTATION, 8);
	if (sub_a == INVALID_TILE) return "could not build substation A";

	/* Walk away from the town building pylons every 6 tiles and connecting them. */
	std::vector<TileIndex> chain = { sub_a };
	for (int i = 1; i <= 4; i++) {
		TileIndex target = TileAddWrap(sub_a, 6 * i, 0);
		if (target == INVALID_TILE) target = TileAddWrap(sub_a, -6 * i, 0);
		if (target == INVALID_TILE) return "map too small";
		TileIndex p = GridConsoleBuildNear(target, i == 4 ? OBJECT_SUBSTATION : OBJECT_PYLON, 2);
		if (p == INVALID_TILE) return fmt::format("could not build structure {}", i);
		if (Command<Commands::BuildPowerLine>::Do(DoCommandFlag::Execute, chain.back(), p).Failed()) return fmt::format("could not build span {}", i);
		chain.push_back(p);
	}
	if (GridSpan::GetNumItems() != spans_before + 4) return "wrong span count after building";

	/* Invalid spans must be refused. */
	if (Command<Commands::BuildPowerLine>::Do(DoCommandFlag::Execute, chain[0], chain[1]).Succeeded()) return "duplicate span accepted";
	if (Command<Commands::BuildPowerLine>::Do(DoCommandFlag::Execute, chain[0], chain[4]).Succeeded()) return "too long span accepted";

	/* Demolishing a pylon removes its two spans. */
	if (Command<Commands::LandscapeClear>::Do(DoCommandFlag::Execute, chain[2]).Failed()) return "could not demolish pylon";
	if (GridSpan::GetNumItems() != spans_before + 2) return "spans not removed with pylon";
	if (FindGridSpan(chain[1], chain[2]) != nullptr || FindGridSpan(chain[2], chain[3]) != nullptr) return "dangling span";

	/* Rebuild the pylon and reconnect. */
	if (Command<Commands::BuildObject>::Do(DoCommandFlag::Execute, chain[2], OBJECT_PYLON, 0).Failed()) return "could not rebuild pylon";
	if (Command<Commands::BuildPowerLine>::Do(DoCommandFlag::Execute, chain[1], chain[2]).Failed()) return "could not rebuild span 2";
	if (Command<Commands::BuildPowerLine>::Do(DoCommandFlag::Execute, chain[2], chain[3]).Failed()) return "could not rebuild span 3";

	/* Removing a single span. */
	if (Command<Commands::RemovePowerLine>::Do(DoCommandFlag::Execute, chain[3], chain[4]).Failed()) return "could not remove span";
	if (Command<Commands::BuildPowerLine>::Do(DoCommandFlag::Execute, chain[3], chain[4]).Failed()) return "could not rebuild span 4";
	if (GridSpan::GetNumItems() != spans_before + 4) return "wrong final span count";


	return {};
}

/**
 * Run the self test as the local company.
 * @return Empty string on success, else the failure reason.
 */
static std::string GridSelfTest()
{
	if (!Company::IsValidID(_local_company)) return "no local company";
	if (Town::GetNumItems() == 0) return "no towns";

	Backup<CompanyID> cur_company(_current_company, _local_company);
	std::string result = GridSelfTestInner();
	cur_company.Restore();
	return result;
}

/** @copydoc IConsoleCmdProc */
static bool ConGridSelfTest(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Build and demolish a test power line near the largest town. Usage: 'gtd_selftest'.");
		return true;
	}
	std::string result = GridSelfTest();
	GridConsoleReport(result.empty() ? "GTD_SELFTEST PASS" : "GTD_SELFTEST FAIL " + result);
	return true;
}

/** Register the power grid console commands. */
void GridRegisterConsoleCommands()
{
	IConsole::CmdRegister("gtd_company", ConGridCompany);
	IConsole::CmdRegister("gtd_hash", ConGridHash);
	IConsole::CmdRegister("gtd_selftest", ConGridSelfTest);
	GridPlannerRegisterConsoleCommands();
}
