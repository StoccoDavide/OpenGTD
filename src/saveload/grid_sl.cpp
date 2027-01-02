/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_sl.cpp Code handling saving and loading of the power grid. */

#include "../stdafx.h"

#include "saveload.h"

#include "../grid/grid_base.h"
#include "../grid/grid.h"
#include "../grid/grid_sim.h"
#include "../grid/grid_line_types.h"
#include "../grid/grid_interconnector.h"
#include "../grid/grid_plant_types.h"

#include "../safeguards.h"

static const SaveLoad _grid_span_desc[] = {
	SaveLoad::Variable<VarFileType::U32>("tile_a", SLE_OBJECT_ADDRESS(GridSpan, tile_a), SaveLoadVersion::GridBase),
	SaveLoad::Variable<VarFileType::U32>("tile_b", SLE_OBJECT_ADDRESS(GridSpan, tile_b), SaveLoadVersion::GridBase),
	SaveLoad::Variable<VarFileType::U8>("owner", SLE_OBJECT_ADDRESS(GridSpan, owner), SaveLoadVersion::GridBase),
	SaveLoad::Variable<VarFileType::U8>("flags", SLE_OBJECT_ADDRESS(GridSpan, flags), SaveLoadVersion::GridBase),
	SaveLoad::Variable<VarFileType::U16>("reclose_hours", SLE_OBJECT_ADDRESS(GridSpan, reclose_hours), SaveLoadVersion::GridBase),
	SaveLoad::Variable<VarFileType::I16>("phase_shift", SLE_OBJECT_ADDRESS(GridSpan, phase_shift), SaveLoadVersion::GridBase),
	SaveLoad::Variable<VarFileType::I64>("temperature", SLE_OBJECT_ADDRESS(GridSpan, temperature), SaveLoadVersion::GridBase),
	SaveLoad::Variable<VarFileType::I64>("flow", SLE_OBJECT_ADDRESS(GridSpan, flow), SaveLoadVersion::GridBase),
	SaveLoad::Variable<VarFileType::U8>("line_type", SLE_OBJECT_ADDRESS(GridSpan, line_type), SaveLoadVersion::GridLineTypes),
};

/** Power line spans. */
struct GSPNChunkHandler : ChunkHandler {
	GSPNChunkHandler() : ChunkHandler("GSPN", ChunkType::Table) {}

	void Save() const override
	{
		SlTableHeader(_grid_span_desc);

		for (GridSpan *s : GridSpan::Iterate()) {
			SlSetArrayIndex(s->index);
			SlObject(s, _grid_span_desc);
		}
	}

	void Load() const override
	{
		const std::vector<SaveLoad> slt = SlTableHeader(_grid_span_desc);

		int index;
		while ((index = SlIterateArray()) != -1) {
			GridSpan *s = GridSpan::CreateAtIndex(GridSpanID(index));
			SlObject(s, slt);
			if (!IsValidGridLineType(s->line_type)) s->line_type = GridLineType::Standard;
		}
		GridMarkTopologyDirty();
	}
};

static const SaveLoad _grid_plant_desc[] = {
	SaveLoad::Variable<VarFileType::U8>("kind", SLE_OBJECT_ADDRESS(GridPlant, kind), SaveLoadVersion::GridSimulation),
	SaveLoad::Variable<VarFileType::U8>("owner", SLE_OBJECT_ADDRESS(GridPlant, owner), SaveLoadVersion::GridSimulation),
	SaveLoad::Variable<VarFileType::U32>("tile", SLE_OBJECT_ADDRESS(GridPlant, tile), SaveLoadVersion::GridSimulation),
	SaveLoad::Variable<VarFileType::U16>("industry", SLE_OBJECT_ADDRESS(GridPlant, industry), SaveLoadVersion::GridSimulation),
	SaveLoad::Variable<VarFileType::I64>("fuel", SLE_OBJECT_ADDRESS(GridPlant, fuel), SaveLoadVersion::GridSimulation),
	SaveLoad::Variable<VarFileType::I64>("soc", SLE_OBJECT_ADDRESS(GridPlant, soc), SaveLoadVersion::GridSimulation),
	SaveLoad::Variable<VarFileType::I64>("output", SLE_OBJECT_ADDRESS(GridPlant, output), SaveLoadVersion::GridSimulation),
	SaveLoad::Variable<VarFileType::I64>("gov_gain", SLE_OBJECT_ADDRESS(GridPlant, gov_gain), SaveLoadVersion::GridSimulation),
	SaveLoad::Variable<VarFileType::U8>("gov_delay", SLE_OBJECT_ADDRESS(GridPlant, gov_delay), SaveLoadVersion::GridSimulation),
	SaveLoad::Variable<VarFileType::U8>("type", SLE_OBJECT_ADDRESS(GridPlant, type), SaveLoadVersion::GridPlayerPlants),
	SaveLoad::Variable<VarFileType::U16>("outage_hours", SLE_OBJECT_ADDRESS(GridPlant, outage_hours), SaveLoadVersion::GridRealism),
	SaveLoad::Variable<VarFileType::Bool>("outage_planned", SLE_OBJECT_ADDRESS(GridPlant, outage_planned), SaveLoadVersion::GridRealism),
	SaveLoad::Variable<VarFileType::I32>("maint_year", SLE_OBJECT_ADDRESS(GridPlant, maint_year), SaveLoadVersion::GridRealism),
};

/** Power plants. */
struct GPLTChunkHandler : ChunkHandler {
	GPLTChunkHandler() : ChunkHandler("GPLT", ChunkType::Table) {}

	void Save() const override
	{
		SlTableHeader(_grid_plant_desc);
		for (GridPlant *p : GridPlant::Iterate()) {
			SlSetArrayIndex(p->index);
			SlObject(p, _grid_plant_desc);
		}
	}

	void Load() const override
	{
		const std::vector<SaveLoad> slt = SlTableHeader(_grid_plant_desc);
		int index;
		while ((index = SlIterateArray()) != -1) {
			GridPlant *p = GridPlant::CreateAtIndex(GridPlantID(index));
			SlObject(p, slt);
			/* Before player-built plants the technology followed from the kind. */
			if (IsSavegameVersionBefore(SaveLoadVersion::GridPlayerPlants)) p->type = GridPlantTypeFromLegacyKind(p->kind);
		}
	}
};

/** Saveable copy of a town state with its key. */
struct GridTownStateSL : GridTownState {
	TownID town = TownID::Invalid(); ///< Town of this state.
};

static const SaveLoad _grid_town_desc[] = {
	SaveLoad::Variable<VarFileType::U16>("town", SLE_OBJECT_ADDRESS(GridTownStateSL, town), SaveLoadVersion::GridSimulation),
	SaveLoad::Variable<VarFileType::U8>("supplier", SLE_OBJECT_ADDRESS(GridTownStateSL, supplier), SaveLoadVersion::GridSimulation),
	SaveLoad::Variable<VarFileType::I64>("demand", SLE_OBJECT_ADDRESS(GridTownStateSL, demand), SaveLoadVersion::GridSimulation),
	SaveLoad::Variable<VarFileType::I64>("served", SLE_OBJECT_ADDRESS(GridTownStateSL, served), SaveLoadVersion::GridSimulation),
	SaveLoad::Variable<VarFileType::I64>("month_demand", SLE_OBJECT_ADDRESS(GridTownStateSL, month_demand), SaveLoadVersion::GridSimulation),
	SaveLoad::Variable<VarFileType::I64>("month_served", SLE_OBJECT_ADDRESS(GridTownStateSL, month_served), SaveLoadVersion::GridSimulation),
	SaveLoad::Variable<VarFileType::U16>("month_blackout_hours", SLE_OBJECT_ADDRESS(GridTownStateSL, month_blackout_hours), SaveLoadVersion::GridSimulation),
	SaveLoad::Variable<VarFileType::U16>("last_reliability", SLE_OBJECT_ADDRESS(GridTownStateSL, last_reliability), SaveLoadVersion::GridSimulation),
	SaveLoad::Variable<VarFileType::U16>("last_blackout_hours", SLE_OBJECT_ADDRESS(GridTownStateSL, last_blackout_hours), SaveLoadVersion::GridSimulation),
	SaveLoad::Variable<VarFileType::U16>("opposition", SLE_OBJECT_ADDRESS(GridTownStateSL, opposition), SaveLoadVersion::GridSimulation),
	SaveLoad::Variable<VarFileType::U16>("opp_pylons", SLE_OBJECT_ADDRESS(GridTownStateSL, opp_pylons), SaveLoadVersion::GridSimulation),
	SaveLoad::Variable<VarFileType::U16>("opp_pollution", SLE_OBJECT_ADDRESS(GridTownStateSL, opp_pollution), SaveLoadVersion::GridSimulation),
	SaveLoad::Variable<VarFileType::U16>("opp_blackouts", SLE_OBJECT_ADDRESS(GridTownStateSL, opp_blackouts), SaveLoadVersion::GridSimulation),
	SaveLoad::Variable<VarFileType::U16>("opp_price", SLE_OBJECT_ADDRESS(GridTownStateSL, opp_price), SaveLoadVersion::GridSimulation),
	SaveLoad::Variable<VarFileType::U8>("poor_months", SLE_OBJECT_ADDRESS(GridTownStateSL, poor_months), SaveLoadVersion::GridRules),
	SaveLoad::Variable<VarFileType::U16>("goodwill", SLE_OBJECT_ADDRESS(GridTownStateSL, goodwill), SaveLoadVersion::GridSociety2),
	SaveLoad::Variable<VarFileType::U16>("fund", SLE_OBJECT_ADDRESS(GridTownStateSL, fund), SaveLoadVersion::GridSociety2),
	SaveLoad::Variable<VarFileType::U8>("fund_cooldown", SLE_OBJECT_ADDRESS(GridTownStateSL, fund_cooldown), SaveLoadVersion::GridSociety2),
};

/** Per-town grid state. */
struct GTWNChunkHandler : ChunkHandler {
	GTWNChunkHandler() : ChunkHandler("GTWN", ChunkType::Table) {}

	void Save() const override
	{
		SlTableHeader(_grid_town_desc);
		int i = 0;
		for (const auto &[tid, ts] : _grid_towns) {
			GridTownStateSL sl;
			static_cast<GridTownState &>(sl) = ts;
			sl.town = tid;
			SlSetArrayIndex(i++);
			SlObject(&sl, _grid_town_desc);
		}
	}

	void Load() const override
	{
		const std::vector<SaveLoad> slt = SlTableHeader(_grid_town_desc);
		_grid_towns.clear();
		while (SlIterateArray() != -1) {
			GridTownStateSL sl;
			SlObject(&sl, slt);
			_grid_towns[sl.town] = sl;
		}
	}
};

static const SaveLoad _grid_global_desc[] = {
	SaveLoad::Variable<VarFileType::U8>("last_hour", SLE_OBJECT_ADDRESS(GridGlobalState, last_hour), SaveLoadVersion::GridSimulation),
	SaveLoad::Variable<VarFileType::U16>("wind", SLE_OBJECT_ADDRESS(GridGlobalState, wind), SaveLoadVersion::GridWeather),
	SaveLoad::Variable<VarFileType::U16>("cloud", SLE_OBJECT_ADDRESS(GridGlobalState, cloud), SaveLoadVersion::GridWeather),
	SaveLoad::Variable<VarFileType::U16>("storm_hours", SLE_OBJECT_ADDRESS(GridGlobalState, storm_hours), SaveLoadVersion::GridWeather),
	SaveLoad::Variable<VarFileType::U32>("storm_tile", SLE_OBJECT_ADDRESS(GridGlobalState, storm_tile), SaveLoadVersion::GridWeather),
	SaveLoad::Variable<VarFileType::U8>("storm_radius", SLE_OBJECT_ADDRESS(GridGlobalState, storm_radius), SaveLoadVersion::GridWeather),
	SaveLoad::Array<VarFileType::U32, 2>("random_state", SLE_OBJECT_ADDRESS(GridGlobalState, random_state), SaveLoadVersion::GridWeather),
	SaveLoad::Variable<VarFileType::U8>("scenario", SLE_OBJECT_ADDRESS(GridGlobalState, scenario), SaveLoadVersion::GridScenarios),
	SaveLoad::Variable<VarFileType::U8>("tutorial_step", SLE_OBJECT_ADDRESS(GridGlobalState, tutorial_step), SaveLoadVersion::GridScenarios),
	SaveLoad::Variable<VarFileType::U16>("tutorial_goal", SLE_OBJECT_ADDRESS(GridGlobalState, tutorial_goal), SaveLoadVersion::GridScenarios),
	SaveLoad::Variable<VarFileType::U16>("tutorial_town", SLE_OBJECT_ADDRESS(GridGlobalState, tutorial_town), SaveLoadVersion::GridScenarios),
	SaveLoad::Variable<VarFileType::U16>("tutorial_station", SLE_OBJECT_ADDRESS(GridGlobalState, tutorial_station), SaveLoadVersion::GridScenarios),
	SaveLoad::Variable<VarFileType::I32>("tutorial_since", SLE_OBJECT_ADDRESS(GridGlobalState, tutorial_since), SaveLoadVersion::GridScenarios),
	SaveLoad::Variable<VarFileType::U8>("weak_governor", SLE_OBJECT_ADDRESS(GridGlobalState, weak_governor), SaveLoadVersion::GridScenarios),
	SaveLoad::Variable<VarFileType::U16>("tutorial_town2", SLE_OBJECT_ADDRESS(GridGlobalState, tutorial_town2), SaveLoadVersion::GridTutorials),
	SaveLoad::Variable<VarFileType::U8>("carbon_step", SLE_OBJECT_ADDRESS(GridGlobalState, carbon_step), SaveLoadVersion::GridDemandCarbon),
	SaveLoad::Variable<VarFileType::U8>("carbon_news", SLE_OBJECT_ADDRESS(GridGlobalState, carbon_news), SaveLoadVersion::GridDemandCarbon),
	SaveLoad::Variable<VarFileType::U8>("regulator_step", SLE_OBJECT_ADDRESS(GridGlobalState, regulator_step), SaveLoadVersion::GridDemandCarbon),
	SaveLoad::Array<VarFileType::U8, 3>("league_tables", SLE_OBJECT_ADDRESS(GridGlobalState, league_tables), SaveLoadVersion::GridDemandCarbon),
};

/** Global grid state. */
struct GRDSChunkHandler : ChunkHandler {
	GRDSChunkHandler() : ChunkHandler("GRDS", ChunkType::Table) {}

	void Save() const override
	{
		SlTableHeader(_grid_global_desc);
		SlSetArrayIndex(0);
		SlObject(&_grid_state, _grid_global_desc);
	}

	void Load() const override
	{
		const std::vector<SaveLoad> slt = SlTableHeader(_grid_global_desc);
		_grid_state = {};
		while (SlIterateArray() != -1) SlObject(&_grid_state, slt);
	}
};

/** Saveable copy of a company ledger with its key. */
struct GridCompanyStateSL : GridCompanyState {
	CompanyID company = CompanyID::Invalid(); ///< Company of this ledger.

	/* The first four ledger categories are saved as arrays of 4 since GridEconomy; the categories added later are saved separately. */
	static constexpr size_t OLD_LEDGER = 4; ///< Ledger categories saved in the original arrays.
	static constexpr size_t EXT_LEDGER = to_underlying(GridLedger::End) - OLD_LEDGER; ///< Ledger categories saved in the extension arrays.
	std::array<Fix, EXT_LEDGER> ext_pending{}; ///< Copy of #pending beyond the original categories.
	std::array<Money, EXT_LEDGER> ext_month_money{}; ///< Copy of #month_money beyond the original categories.
	std::array<Money, EXT_LEDGER> ext_last_money{}; ///< Copy of #last_money beyond the original categories.

	/** Copy the extension categories into the save copies. */
	void SplitLedger()
	{
		for (size_t i = 0; i < EXT_LEDGER; i++) {
			this->ext_pending[i] = this->pending[OLD_LEDGER + i];
			this->ext_month_money[i] = this->month_money[OLD_LEDGER + i];
			this->ext_last_money[i] = this->last_money[OLD_LEDGER + i];
		}
	}

	/** Copy the loaded extension categories back into the ledger. */
	void JoinLedger()
	{
		for (size_t i = 0; i < EXT_LEDGER; i++) {
			this->pending[OLD_LEDGER + i] = this->ext_pending[i];
			this->month_money[OLD_LEDGER + i] = this->ext_month_money[i];
			this->last_money[OLD_LEDGER + i] = this->ext_last_money[i];
		}
	}
};

/** Statistics of the current month of a company's grid. */
class SlGridCompanyStats : public DefaultSaveLoadHandler<SlGridCompanyStats, GridCompanyStateSL> {
public:
	static inline const SaveLoad description[] = {
		SaveLoad::Variable<VarFileType::I64>("demand", SLE_OBJECT_ADDRESS(GridMonthStats, demand), SaveLoadVersion::GridStatistics),
		SaveLoad::Variable<VarFileType::I64>("served", SLE_OBJECT_ADDRESS(GridMonthStats, served), SaveLoadVersion::GridStatistics),
		SaveLoad::Array<VarFileType::I64, to_underlying(GridPlantKind::End)>("generation", SLE_OBJECT_ADDRESS(GridMonthStats, generation), SaveLoadVersion::GridStatistics),
		SaveLoad::Variable<VarFileType::I64>("nadir", SLE_OBJECT_ADDRESS(GridMonthStats, nadir), SaveLoadVersion::GridStatistics),
		SaveLoad::Variable<VarFileType::I64>("income", SLE_OBJECT_ADDRESS(GridMonthStats, income), SaveLoadVersion::GridStatistics),
		SaveLoad::Variable<VarFileType::I64>("costs", SLE_OBJECT_ADDRESS(GridMonthStats, costs), SaveLoadVersion::GridStatistics),
		SaveLoad::Variable<VarFileType::U32>("population", SLE_OBJECT_ADDRESS(GridMonthStats, population), SaveLoadVersion::GridStatistics),
		SaveLoad::Variable<VarFileType::U32>("houses", SLE_OBJECT_ADDRESS(GridMonthStats, houses), SaveLoadVersion::GridStatistics),
		SaveLoad::Variable<VarFileType::I64>("co2", SLE_OBJECT_ADDRESS(GridMonthStats, co2), SaveLoadVersion::GridDemandCarbon),
		SaveLoad::Variable<VarFileType::U16>("saidi", SLE_OBJECT_ADDRESS(GridMonthStats, saidi), SaveLoadVersion::GridDemandCarbon),
		SaveLoad::Variable<VarFileType::U16>("ufls", SLE_OBJECT_ADDRESS(GridMonthStats, ufls), SaveLoadVersion::GridDemandCarbon),
		SaveLoad::Variable<VarFileType::U16>("collapses", SLE_OBJECT_ADDRESS(GridMonthStats, collapses), SaveLoadVersion::GridDemandCarbon),
		SaveLoad::Variable<VarFileType::I64>("losses", SLE_OBJECT_ADDRESS(GridMonthStats, losses), SaveLoadVersion::GridRealism),
		SaveLoad::Variable<VarFileType::U16>("unit_trips", SLE_OBJECT_ADDRESS(GridMonthStats, unit_trips), SaveLoadVersion::GridRealism),
		SaveLoad::Variable<VarFileType::I64>("unserved", SLE_OBJECT_ADDRESS(GridMonthStats, unserved), SaveLoadVersion::GridSociety2),
		SaveLoad::Variable<VarFileType::I64>("excused", SLE_OBJECT_ADDRESS(GridMonthStats, excused), SaveLoadVersion::GridSociety2),
		SaveLoad::Variable<VarFileType::U16>("excused_events", SLE_OBJECT_ADDRESS(GridMonthStats, excused_events), SaveLoadVersion::GridSociety2),
		SaveLoad::Variable<VarFileType::I64>("reserve", SLE_OBJECT_ADDRESS(GridMonthStats, reserve), SaveLoadVersion::GridSociety2),
		SaveLoad::Variable<VarFileType::I64>("capacity_payment", SLE_OBJECT_ADDRESS(GridMonthStats, capacity_payment), SaveLoadVersion::GridSociety2),
		SaveLoad::Variable<VarFileType::U16>("tariff", SLE_OBJECT_ADDRESS(GridMonthStats, tariff), SaveLoadVersion::GridSociety2),
	};
	static inline const SaveLoadCompatTable compat_description = {};

	void Save(GridCompanyStateSL *cs) const override
	{
		SlObject(&cs->cur_stats, this->GetDescription());
	}

	void Load(GridCompanyStateSL *cs) const override
	{
		SlObject(&cs->cur_stats, this->GetLoadDescription());
	}
};

/** Statistics of the past months of a company's grid. */
class SlGridCompanyOldStats : public SlGridCompanyStats {
public:
	void Save(GridCompanyStateSL *cs) const override
	{
		SlSetStructListLength(cs->num_old_stats);
		for (uint i = 0; i < cs->num_old_stats; i++) {
			SlObject(&cs->old_stats[i], this->GetDescription());
		}
	}

	void Load(GridCompanyStateSL *cs) const override
	{
		cs->num_old_stats = static_cast<uint8_t>(SlGetStructListLength(GRID_STATS_MONTHS));
		for (uint i = 0; i < cs->num_old_stats; i++) {
			SlObject(&cs->old_stats[i], this->GetLoadDescription());
		}
	}
};

static const SaveLoad _grid_company_desc[] = {
	SaveLoad::Variable<VarFileType::U8>("company", SLE_OBJECT_ADDRESS(GridCompanyStateSL, company), SaveLoadVersion::GridEconomy),
	SaveLoad::Variable<VarFileType::U16>("tariff", SLE_OBJECT_ADDRESS(GridCompanyStateSL, tariff), SaveLoadVersion::GridEconomy),
	SaveLoad::Array<VarFileType::I64, 4>("pending", SLE_OBJECT_ADDRESS(GridCompanyStateSL, pending), SaveLoadVersion::GridEconomy),
	SaveLoad::Array<VarFileType::I64, 4>("month_money", SLE_OBJECT_ADDRESS(GridCompanyStateSL, month_money), SaveLoadVersion::GridEconomy),
	SaveLoad::Array<VarFileType::I64, 4>("last_money", SLE_OBJECT_ADDRESS(GridCompanyStateSL, last_money), SaveLoadVersion::GridEconomy),
	SaveLoad::Variable<VarFileType::I64>("month_energy", SLE_OBJECT_ADDRESS(GridCompanyStateSL, month_energy), SaveLoadVersion::GridEconomy),
	SaveLoad::Variable<VarFileType::I64>("last_energy", SLE_OBJECT_ADDRESS(GridCompanyStateSL, last_energy), SaveLoadVersion::GridEconomy),
	SaveLoad::Struct<SlGridCompanyStats>("stats", SaveLoadVersion::GridStatistics),
	SaveLoad::StructList<SlGridCompanyOldStats>("old_stats", SaveLoadVersion::GridStatistics),
	SaveLoad::Array<VarFileType::I64, GridCompanyStateSL::EXT_LEDGER>("ext_pending", SLE_OBJECT_ADDRESS(GridCompanyStateSL, ext_pending), SaveLoadVersion::GridDemandCarbon),
	SaveLoad::Array<VarFileType::I64, GridCompanyStateSL::EXT_LEDGER>("ext_month_money", SLE_OBJECT_ADDRESS(GridCompanyStateSL, ext_month_money), SaveLoadVersion::GridDemandCarbon),
	SaveLoad::Array<VarFileType::I64, GridCompanyStateSL::EXT_LEDGER>("ext_last_money", SLE_OBJECT_ADDRESS(GridCompanyStateSL, ext_last_money), SaveLoadVersion::GridDemandCarbon),
	SaveLoad::Variable<VarFileType::I8>("regulator_verdict", SLE_OBJECT_ADDRESS(GridCompanyStateSL, regulator_verdict), SaveLoadVersion::GridDemandCarbon),
	SaveLoad::Variable<VarFileType::U16>("carbon_goal", SLE_OBJECT_ADDRESS(GridCompanyStateSL, carbon_goal), SaveLoadVersion::GridDemandCarbon),
	SaveLoad::Variable<VarFileType::U32>("tariff_sum", SLE_OBJECT_ADDRESS(GridCompanyStateSL, tariff_sum), SaveLoadVersion::GridRules),
	SaveLoad::Variable<VarFileType::U8>("tariff_days", SLE_OBJECT_ADDRESS(GridCompanyStateSL, tariff_days), SaveLoadVersion::GridRules),
	SaveLoad::Variable<VarFileType::U16>("avg_tariff", SLE_OBJECT_ADDRESS(GridCompanyStateSL, avg_tariff), SaveLoadVersion::GridRules),
	SaveLoad::Variable<VarFileType::U8>("licence_strikes", SLE_OBJECT_ADDRESS(GridCompanyStateSL, licence_strikes), SaveLoadVersion::GridRules),
	SaveLoad::Variable<VarFileType::U8>("licence", SLE_OBJECT_ADDRESS(GridCompanyStateSL, licence), SaveLoadVersion::GridRules),
	SaveLoad::Variable<VarFileType::U16>("tariff_months", SLE_OBJECT_ADDRESS(GridCompanyStateSL, tariff_months), SaveLoadVersion::GridSociety2),
	SaveLoad::Variable<VarFileType::U32>("tariff_months_sum", SLE_OBJECT_ADDRESS(GridCompanyStateSL, tariff_months_sum), SaveLoadVersion::GridSociety2),
	SaveLoad::Variable<VarFileType::U8>("cap_cut", SLE_OBJECT_ADDRESS(GridCompanyStateSL, cap_cut), SaveLoadVersion::GridSociety2),
};

/** Per-company grid ledger. */
struct GCMPChunkHandler : ChunkHandler {
	GCMPChunkHandler() : ChunkHandler("GCMP", ChunkType::Table) {}

	void Save() const override
	{
		SlTableHeader(_grid_company_desc);
		int i = 0;
		for (const auto &[cid, cs] : _grid_companies) {
			GridCompanyStateSL sl;
			static_cast<GridCompanyState &>(sl) = cs;
			sl.company = cid;
			sl.SplitLedger();
			SlSetArrayIndex(i++);
			SlObject(&sl, _grid_company_desc);
		}
	}

	void Load() const override
	{
		const std::vector<SaveLoad> slt = SlTableHeader(_grid_company_desc);
		_grid_companies.clear();
		while (SlIterateArray() != -1) {
			GridCompanyStateSL sl;
			SlObject(&sl, slt);
			sl.JoinLedger();
			/* Before the monthly average tariff, the tariff in force is the best guess. */
			if (IsSavegameVersionBefore(SaveLoadVersion::GridRules)) sl.avg_tariff = sl.tariff;
			_grid_companies[sl.company] = sl;
		}
	}
};

/** Saveable copy of an industry state with its key. */
struct GridIndustryStateSL : GridIndustryState {
	IndustryID industry = IndustryID::Invalid(); ///< Industry of this state.
};

static const SaveLoad _grid_industry_desc[] = {
	SaveLoad::Variable<VarFileType::U16>("industry", SLE_OBJECT_ADDRESS(GridIndustryStateSL, industry), SaveLoadVersion::GridSociety),
	SaveLoad::Variable<VarFileType::I64>("month_demand", SLE_OBJECT_ADDRESS(GridIndustryStateSL, month_demand), SaveLoadVersion::GridSociety),
	SaveLoad::Variable<VarFileType::I64>("month_served", SLE_OBJECT_ADDRESS(GridIndustryStateSL, month_served), SaveLoadVersion::GridSociety),
	SaveLoad::Variable<VarFileType::U8>("supplier", SLE_OBJECT_ADDRESS(GridIndustryStateSL, supplier), SaveLoadVersion::GridDemandCarbon),
	SaveLoad::Variable<VarFileType::I16>("last_powered", SLE_OBJECT_ADDRESS(GridIndustryStateSL, last_powered), SaveLoadVersion::GridDemandCarbon),
	SaveLoad::Variable<VarFileType::U16>("power_factor", SLE_OBJECT_ADDRESS(GridIndustryStateSL, power_factor), SaveLoadVersion::GridDemandCarbon),
};

/** Per-industry grid state. */
struct GINDChunkHandler : ChunkHandler {
	GINDChunkHandler() : ChunkHandler("GIND", ChunkType::Table) {}

	void Save() const override
	{
		SlTableHeader(_grid_industry_desc);
		int i = 0;
		for (const auto &[iid, is] : _grid_industries) {
			GridIndustryStateSL sl;
			static_cast<GridIndustryState &>(sl) = is;
			sl.industry = iid;
			SlSetArrayIndex(i++);
			SlObject(&sl, _grid_industry_desc);
		}
	}

	void Load() const override
	{
		const std::vector<SaveLoad> slt = SlTableHeader(_grid_industry_desc);
		_grid_industries.clear();
		while (SlIterateArray() != -1) {
			GridIndustryStateSL sl;
			SlObject(&sl, slt);
			_grid_industries[sl.industry] = sl;
		}
	}
};

static const SaveLoad _grid_interconnector_desc[] = {
	SaveLoad::Variable<VarFileType::U32>("tile", SLE_OBJECT_ADDRESS(GridInterconnector, tile), SaveLoadVersion::GridLineTypes),
	SaveLoad::Variable<VarFileType::U8>("owner", SLE_OBJECT_ADDRESS(GridInterconnector, owner), SaveLoadVersion::GridLineTypes),
	SaveLoad::Variable<VarFileType::U8>("level", SLE_OBJECT_ADDRESS(GridInterconnector, level), SaveLoadVersion::GridLineTypes),
};

/** Interconnectors to the neighbouring grids. */
struct GICNChunkHandler : ChunkHandler {
	GICNChunkHandler() : ChunkHandler("GICN", ChunkType::Table) {}

	void Save() const override
	{
		SlTableHeader(_grid_interconnector_desc);
		int i = 0;
		for (auto &[tile, ic] : _grid_interconnectors) {
			SlSetArrayIndex(i++);
			SlObject(&ic, _grid_interconnector_desc);
		}
	}

	void Load() const override
	{
		const std::vector<SaveLoad> slt = SlTableHeader(_grid_interconnector_desc);
		_grid_interconnectors.clear();
		while (SlIterateArray() != -1) {
			GridInterconnector ic;
			SlObject(&ic, slt);
			if (ic.level == 0 || ic.level > GRID_INTERCONNECTOR_MAX_LEVEL) continue;
			_grid_interconnectors[ic.tile] = ic;
		}
	}
};

static const GSPNChunkHandler GSPN;
static const GICNChunkHandler GICN;
static const GINDChunkHandler GIND;
static const GCMPChunkHandler GCMP;
static const GPLTChunkHandler GPLT;
static const GTWNChunkHandler GTWN;
static const GRDSChunkHandler GRDS;
static const ChunkHandlerRef grid_chunk_handlers[] = {
	GSPN,
	GPLT,
	GTWN,
	GRDS,
	GCMP,
	GIND,
	GICN,
};

extern const ChunkHandlerTable _grid_chunk_handlers(grid_chunk_handlers);
