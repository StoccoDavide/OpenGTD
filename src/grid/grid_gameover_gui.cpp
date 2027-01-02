/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_gameover_gui.cpp The end of an OpenGTD game: the game over window after the supply
 * licence is revoked, the end of game window in the configured end year, and the high score table.
 *
 * The window replaces OpenTTD's end of game newspaper and high score chart (transport pictures and
 * transport titles). It shows why the game ended and on which date, a summary of the company's last
 * 12 months and the OpenGTD score, which also goes into the high score table (DECISIONS 85).
 * Everything here is client side: the game state only decides when the window opens.
 */

#include "../stdafx.h"
#include "../company_base.h"
#include "../company_func.h"
#include "../command_func.h"
#include "../core/math_func.hpp"
#include "../debug.h"
#include "../fios.h"
#include "../gfx_func.h"
#include "../zoom_func.h"
#include "../highscore.h"
#include "../misc_cmd.h"
#include "../network/network.h"
#include "../openttd.h"
#include "../strings_func.h"
#include "../town.h"
#include "../timer/timer_game_calendar.h"
#include "../window_func.h"
#include "../window_gui.h"
#include "../widget_type.h"
#include "grid.h"
#include "grid_sim.h"
#include "grid_carbon.h"

#include "../table/strings.h"

#include "../safeguards.h"

/** Widgets of the game over window. */
enum GridGameOverWidgets : WidgetID {
	WID_GGO_CAPTION, ///< Caption.
	WID_GGO_INFO, ///< Reason, summary, score and high scores.
	WID_GGO_BUTTONS, ///< Selection of the button row.
	WID_GGO_WATCH, ///< Close the window and keep watching (or playing).
	WID_GGO_LOAD, ///< Load a game.
	WID_GGO_MENU, ///< Back to the main menu.
};

/** What the window shows. */
enum class GridEndMode : uint8_t {
	Revoked, ///< The supply licence was revoked.
	EndYear, ///< The configured end year was reached.
	Table, ///< Only the high score table (main menu and toolbar).
};

static constexpr uint GRID_SCORE_MAX = 1000; ///< Highest OpenGTD score (the high score table's titles are spread over 0-1000).

/** The last 12 months of a company, for the end of game summary and the score. */
struct GridEndSummary {
	uint months = 0; ///< Months with statistics (at most 12).
	uint reliability = 1000; ///< Served share of the demand, permille.
	uint towns = 0; ///< Towns the company supplies now.
	uint64_t population = 0; ///< Their population.
	Money income = 0; ///< Electricity sales.
	Money costs = 0; ///< Fuel, maintenance and penalties.
	Money money = 0; ///< Cash now.
	Money loan = 0; ///< Loan now.
	Money value = 0; ///< Company value now.
	int64_t co2 = 0; ///< CO2 emitted (t).
	int64_t generated = 0; ///< Energy generated (MWh).
	uint events = 0; ///< Frequency events (load shedding and collapses).
	uint unit_trips = 0; ///< Forced outages of generating units.
	TownID opposed = TownID::Invalid(); ///< Supplied town with the highest public opposition.
	uint opposition = 0; ///< Its opposition, permille.
	uint score = 0; ///< OpenGTD score, 0 to #GRID_SCORE_MAX.
};

/**
 * Collect the summary of the last 12 months of a company and compute its score.
 *
 * The score (0-1000) rewards what a grid company is for: reliability over the last 12 months
 * (400 points from 90% to 100%), the population it supplies (300 points, square root up to
 * 100,000 inhabitants), its company value (200 points up to ten times the maximum loan, so the
 * scale follows inflation) and clean generation (100 points at 0 t CO2 per MWh, none at 1 t or
 * more). A company that lost its licence gets half.
 * @param c Company.
 * @param revoked Whether the licence was revoked.
 * @return The summary.
 */
static GridEndSummary GridCollectEndSummary(const Company *c, bool revoked)
{
	GridEndSummary s;
	const GridCompanyState &cs = GridFindCompanyState(c->index);
	const GridCompanyScores sc = GridGetCompanyScores(c->index);
	s.months = std::min<uint>(12, cs.num_old_stats);
	s.reliability = sc.reliability;
	s.value = sc.value;
	s.money = c->money;
	s.loan = c->current_loan;
	Fix co2 = 0, generated = 0;
	for (uint i = 0; i < s.months; i++) {
		const GridMonthStats &st = cs.old_stats[i];
		s.income += st.income;
		s.costs += st.costs;
		co2 += st.co2;
		for (Fix g : st.generation) generated += g;
		s.events += st.ufls + st.collapses;
		s.unit_trips += st.unit_trips;
	}
	s.co2 = FixToInt(co2);
	s.generated = FixToInt(generated);
	for (const auto &[tid, ts] : _grid_towns) {
		if (ts.supplier != c->index) continue;
		const Town *t = Town::GetIfValid(tid);
		if (t == nullptr) continue;
		s.towns++;
		s.population += t->cache.population;
		if (s.opposed == TownID::Invalid() || ts.opposition > s.opposition) {
			s.opposed = tid;
			s.opposition = ts.opposition;
		}
	}

	uint reliability_points = 400 * static_cast<uint>(Clamp<int>(static_cast<int>(s.reliability) - 900, 0, 100)) / 100;
	uint population_points = 3 * IntSqrt(static_cast<uint32_t>(std::min<uint64_t>(s.population, 100000) * 10000 / 100000));
	Money value_scale = std::max<Money>(1, c->GetMaxLoan() * 10);
	uint value_points = static_cast<uint>(200 * std::clamp<Money>(s.value, 0, value_scale) / value_scale);
	uint clean_points = 0;
	if (s.generated > 0) {
		int64_t kg_per_mwh = s.co2 * 1000 / s.generated;
		clean_points = static_cast<uint>(100 * (1000 - std::clamp<int64_t>(kg_per_mwh, 0, 1000)) / 1000);
	}
	s.score = std::min(GRID_SCORE_MAX, reliability_points + population_points + value_points + clean_points);
	if (revoked) s.score /= 2;
	return s;
}

/**
 * Put a company's score into the local high score table.
 * @param c Company.
 * @param score Its OpenGTD score.
 * @return Its place (0 = first), or -1 when the score is not high enough.
 */
static int8_t GridSaveHighScore(const Company *c, uint score)
{
	HighScores &table = _highscore_table[SP_CUSTOM];
	auto it = std::ranges::find_if(table, [score](const HighScore &hs) { return hs.score <= score; });
	if (it == table.end()) return -1;
	std::move_backward(it, table.end() - 1, table.end());
	it->name = GetString(STR_HIGHSCORE_NAME, c->index, c->index);
	it->score = static_cast<uint16_t>(score);
	it->title = EndGameGetPerformanceTitleFromValue(score);
	return static_cast<int8_t>(std::distance(table.begin(), it));
}

/** One line of the window. */
struct GridEndLine {
	std::string text; ///< Text (may wrap).
	TextColour colour = TextColour::Black; ///< Colour.
	FontSize size = FontSize::Normal; ///< Font size.
	bool gap = false; ///< Leave space above the line.
};

/** The game over, end of game and high score window. */
struct GridGameOverWindow : Window {
	GridEndMode mode; ///< What the window shows.
	std::vector<GridEndLine> lines; ///< The text, built when the window opens.
	int8_t rank = -1; ///< Place of the company in the high score table, or -1.
	bool paused = false; ///< The window paused the game.

	GridGameOverWindow(WindowDesc &desc, GridEndMode mode, GridLicence reason) : Window(desc), mode(mode)
	{
		const Company *c = Company::GetIfValid(_local_company);
		if (mode != GridEndMode::Table && c != nullptr) {
			GridEndSummary s = GridCollectEndSummary(c, mode == GridEndMode::Revoked);
			if (!_networking) this->rank = GridSaveHighScore(c, s.score);
			this->BuildSummary(c, reason, s);
			Debug(Facility::Grid, Severity::Info, "GTD_GAMEOVER mode={} reason={} date={} score={} rank={} reliability={} towns={} population={} co2={} money={} loan={}",
				mode == GridEndMode::Revoked ? "revoked" : "end_year",
				reason == GridLicence::RevokedInsolvent ? "insolvent" : (reason == GridLicence::RevokedUnreliable ? "unreliable" : "none"),
				TimerGameCalendar::date.base(), s.score, this->rank, s.reliability, s.towns, s.population, s.co2, s.money, s.loan);
		}
		this->BuildTable();

		this->CreateNestedTree();
		this->GetWidget<NWidgetStacked>(WID_GGO_BUTTONS)->SetDisplayedPlane(_game_mode == GameMode::Menu ? SZSP_NONE : 0);
		this->FinishInitNested(0);

		/* Single player: pause, so that the player can read it at leisure (as OpenTTD's end of game chart). */
		if (!_networking && _game_mode != GameMode::Menu && _pause_mode.None()) {
			Command<Commands::Pause>::Post(PauseMode::Normal, true);
			this->paused = true;
		}
	}

	void Close([[maybe_unused]] int data = 0) override
	{
		if (this->paused && !_networking) Command<Commands::Pause>::Post(PauseMode::Normal, false);
		this->Window::Close();
	}

	/**
	 * Build the reason and the summary of the last 12 months.
	 * @param c Company.
	 * @param reason Why the game ended (Held: the end year).
	 * @param s The summary.
	 */
	void BuildSummary(const Company *c, GridLicence reason, const GridEndSummary &s)
	{
		const TimerGameCalendar::Year year = TimerGameCalendar::year;
		switch (reason) {
			case GridLicence::RevokedUnreliable:
				this->lines.push_back({GetString(STR_GRID_GAMEOVER_HEADLINE_REVOKED), TextColour::Red, FontSize::Large});
				this->lines.push_back({GetString(STR_GRID_GAMEOVER_COMPANY_DATE, c->index, TimerGameCalendar::date)});
				this->lines.push_back({GetString(STR_GRID_GAMEOVER_REASON_UNRELIABLE), TextColour::Black, FontSize::Normal, true});
				break;
			case GridLicence::RevokedInsolvent:
				this->lines.push_back({GetString(STR_GRID_GAMEOVER_HEADLINE_REVOKED), TextColour::Red, FontSize::Large});
				this->lines.push_back({GetString(STR_GRID_GAMEOVER_COMPANY_DATE, c->index, TimerGameCalendar::date)});
				this->lines.push_back({GetString(STR_GRID_GAMEOVER_REASON_INSOLVENT), TextColour::Black, FontSize::Normal, true});
				break;
			case GridLicence::Held:
				this->lines.push_back({GetString(STR_GRID_GAMEOVER_HEADLINE_END, year.base() - 1), TextColour::Black, FontSize::Large});
				this->lines.push_back({GetString(STR_GRID_GAMEOVER_COMPANY_DATE, c->index, TimerGameCalendar::date)});
				this->lines.push_back({GetString(STR_GRID_GAMEOVER_REASON_END, year.base() - 1), TextColour::Black, FontSize::Normal, true});
				break;
		}

		this->lines.push_back({GetString(STR_GRID_GAMEOVER_SUMMARY_TITLE, s.months), TextColour::Black, FontSize::Normal, true});
		TextColour rel_colour = s.reliability >= 990 ? TextColour::DarkGreen : (s.reliability >= 900 ? TextColour::Orange : TextColour::Red);
		this->lines.push_back({GetString(STR_GRID_GAMEOVER_RELIABILITY, s.reliability / 10, s.reliability % 10, s.events, s.unit_trips), rel_colour});
		this->lines.push_back({GetString(STR_GRID_GAMEOVER_TOWNS, s.towns, s.population)});
		if (s.opposed != TownID::Invalid()) this->lines.push_back({GetString(STR_GRID_GAMEOVER_OPPOSITION, s.opposed, s.opposition / 10)});
		this->lines.push_back({GetString(STR_GRID_GAMEOVER_SALES, s.income, s.costs)});
		this->lines.push_back({GetString(STR_GRID_GAMEOVER_MONEY, s.money, s.loan, s.value)});
		this->lines.push_back({GetString(STR_GRID_GAMEOVER_CO2, s.co2, s.generated > 0 ? s.co2 * 1000 / s.generated : 0)});
		this->lines.push_back({GetString(STR_GRID_GAMEOVER_SCORE, s.score, GRID_SCORE_MAX), TextColour::Black, FontSize::Large, true});
		this->lines.push_back({GetString(STR_GRID_GAMEOVER_TITLE, EndGameGetPerformanceTitleFromValue(s.score))});
		if (_networking) {
			this->lines.push_back({GetString(STR_GRID_GAMEOVER_SCORE_NETWORK)});
		} else if (this->rank < 0) {
			this->lines.push_back({GetString(STR_GRID_GAMEOVER_SCORE_NO_RANK)});
		}
	}

	/** Build the high score table. */
	void BuildTable()
	{
		if (_networking) return;
		const HighScores &table = _highscore_table[SP_CUSTOM];
		this->lines.push_back({GetString(STR_GRID_HIGHSCORE_TITLE), TextColour::Black, FontSize::Normal, !this->lines.empty()});
		bool any = false;
		for (uint i = 0; i < table.size(); i++) {
			const HighScore &hs = table[i];
			if (hs.name.empty()) continue;
			any = true;
			this->lines.push_back({GetString(STR_GRID_HIGHSCORE_ENTRY, i + 1, hs.name, hs.title, hs.score), this->rank == static_cast<int8_t>(i) ? TextColour::Red : TextColour::Black});
		}
		if (!any) this->lines.push_back({GetString(STR_GRID_HIGHSCORE_EMPTY)});
	}

	std::string GetWidgetString(WidgetID widget, StringID stringid) const override
	{
		if (widget == WID_GGO_CAPTION) {
			switch (this->mode) {
				case GridEndMode::Revoked: return GetString(STR_GRID_GAMEOVER_CAPTION_REVOKED);
				case GridEndMode::EndYear: return GetString(STR_GRID_GAMEOVER_CAPTION_END);
				case GridEndMode::Table: return GetString(STR_GRID_HIGHSCORE_CAPTION);
			}
		}
		if (widget == WID_GGO_WATCH) return GetString(this->mode == GridEndMode::EndYear ? STR_GRID_GAMEOVER_CONTINUE : STR_GRID_GAMEOVER_WATCH);
		return this->Window::GetWidgetString(widget, stringid);
	}

	/**
	 * Height of the text at a width.
	 * @param width Width of the text area.
	 * @return Height in pixels.
	 */
	int TextHeight(int width) const
	{
		int height = 0;
		for (const GridEndLine &line : this->lines) {
			if (line.gap) height += WidgetDimensions::scaled.vsep_wide * 2;
			height += GetStringHeight(line.text, width, line.size);
		}
		return height;
	}

	void UpdateWidgetSize(WidgetID widget, Dimension &size, [[maybe_unused]] const Dimension &padding, [[maybe_unused]] Dimension &fill, [[maybe_unused]] Dimension &resize) override
	{
		if (widget != WID_GGO_INFO) return;
		size.width = std::max<uint>(size.width, ScaleGUITrad(520));
		size.height = std::max<uint>(size.height, this->TextHeight(size.width - WidgetDimensions::scaled.frametext.Horizontal()) + WidgetDimensions::scaled.frametext.Vertical());
	}

	void DrawWidget(const Rect &r, WidgetID widget) const override
	{
		if (widget != WID_GGO_INFO) return;
		Rect tr = r.Shrink(WidgetDimensions::scaled.frametext);
		for (const GridEndLine &line : this->lines) {
			if (line.gap) tr.top += WidgetDimensions::scaled.vsep_wide * 2;
			tr.top = DrawStringMultiLine(tr.left, tr.right, tr.top, tr.bottom, line.text, line.colour, AlignmentH::Start, false, line.size);
		}
	}

	void OnClick([[maybe_unused]] Point pt, WidgetID widget, [[maybe_unused]] int click_count) override
	{
		switch (widget) {
			case WID_GGO_WATCH:
				this->Close();
				break;

			case WID_GGO_LOAD:
				this->Close();
				ShowSaveLoadDialog(AbstractFileType::Savegame, SaveLoadOperation::Load);
				break;

			case WID_GGO_MENU:
				this->Close();
				_switch_mode = SwitchMode::Menu;
				break;

			default: break;
		}
	}
};

static constexpr std::initializer_list<NWidgetPart> _nested_grid_gameover_widgets = {
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_CLOSEBOX, Colours::Grey),
		NWidget(WWT_CAPTION, Colours::Grey, WID_GGO_CAPTION),
	EndContainer(),
	NWidget(WWT_PANEL, Colours::Grey, WID_GGO_INFO), EndContainer(),
	NWidget(NWID_SELECTION, Colours::Invalid, WID_GGO_BUTTONS),
		NWidget(NWID_HORIZONTAL, NWidContainerFlag::EqualSize),
			NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GGO_WATCH), SetFill(1, 0), SetToolTip(STR_GRID_GAMEOVER_WATCH_TOOLTIP),
			NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GGO_LOAD), SetFill(1, 0), SetStringTip(STR_GRID_GAMEOVER_LOAD, STR_GRID_GAMEOVER_LOAD_TOOLTIP),
			NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GGO_MENU), SetFill(1, 0), SetStringTip(STR_GRID_GAMEOVER_MENU, STR_GRID_GAMEOVER_MENU_TOOLTIP),
		EndContainer(),
	EndContainer(),
};

/** Window definition of the game over window. */
static WindowDesc _grid_gameover_desc(
	WindowPosition::Center, {}, 0, 0,
	WindowClass::Endscreen, WindowClass::None,
	{},
	_nested_grid_gameover_widgets
);

/**
 * Open the end of game window.
 * @param mode What it shows.
 * @param reason Why the game ended.
 */
static void ShowGridEndWindow(GridEndMode mode, GridLicence reason)
{
	CloseWindowByClass(WindowClass::Endscreen);
	CloseWindowByClass(WindowClass::Highscore);
	new GridGameOverWindow(_grid_gameover_desc, mode, reason);
}

/**
 * Show the game over window of the local company: the regulator revoked its supply licence.
 * @param reason Why.
 */
void ShowGridGameOver(GridLicence reason)
{
	if (_network_dedicated || !Company::IsValidID(_local_company)) return;
	ShowGridEndWindow(GridEndMode::Revoked, reason);
}

/** Show the end of game window in the configured end year (the local company still holds its licence). */
void ShowGridGameEnd()
{
	if (_network_dedicated || !Company::IsValidID(_local_company)) return;
	if (GridFindCompanyState(_local_company).licence != GridLicence::Held) return;
	ShowGridEndWindow(GridEndMode::EndYear, GridLicence::Held);
}

/** Show the OpenGTD high score table (main menu and toolbar). */
void ShowGridHighScores()
{
	ShowGridEndWindow(GridEndMode::Table, GridLicence::Held);
}
