/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_events_gui.cpp The Contracts window: requests and events of the local company, accept or decline. */

#include "../stdafx.h"
#include "../command_func.h"
#include "../company_base.h"
#include "../company_func.h"
#include "../zoom_func.h"
#include "../palette_func.h"
#include "../strings_func.h"
#include "../viewport_func.h"
#include "../window_gui.h"
#include "../window_func.h"
#include "../widgets/grid_widget.h"
#include "grid_base.h"
#include "grid_sim.h"
#include "grid_events.h"

#include "../table/strings.h"

#include "../safeguards.h"

/** Rows of the list shown by default. */
static constexpr uint GRID_CONTRACTS_ROWS = 8;
/** Rows of the terms of the selected request. */
static constexpr uint GRID_CONTRACTS_DETAIL_ROWS = 4;

/** Order of the states in the list: offers first, then running contracts, then the history. */
static int GridContractsRank(GridEventStatus status)
{
	switch (status) {
		case GridEventStatus::Offered: return 0;
		case GridEventStatus::Active: return 1;
		case GridEventStatus::Deferred: return 2;
		default: return 3;
	}
}

/** Requests, contracts and events of the local company. */
struct GridContractsWindow : Window {
	std::vector<uint16_t> ids; ///< Events shown, in list order.
	uint16_t selected = 0; ///< Selected event (0 = none).
	Scrollbar *vscroll = nullptr; ///< Scrollbar of the list.

	GridContractsWindow(WindowDesc &desc, WindowNumber number) : Window(desc)
	{
		this->CreateNestedTree();
		this->vscroll = this->GetScrollbar(WID_GRC_SCROLLBAR);
		this->FinishInitNested(number);
		this->BuildList();
	}

	/** Collect the events of the local company and keep a valid selection. */
	void BuildList()
	{
		this->ids.clear();
		std::vector<const GridEvent *> list;
		for (const GridEvent &e : _grid_events) {
			if (e.company == _local_company) list.push_back(&e);
		}
		std::stable_sort(list.begin(), list.end(), [](const GridEvent *a, const GridEvent *b) {
			int ra = GridContractsRank(a->status), rb = GridContractsRank(b->status);
			if (ra != rb) return ra < rb;
			return a->id > b->id; // newest first
		});
		for (const GridEvent *e : list) this->ids.push_back(e->id);
		if (std::find(this->ids.begin(), this->ids.end(), this->selected) == this->ids.end()) this->selected = this->ids.empty() ? 0 : this->ids.front();
		this->vscroll->SetCount(this->ids.size());
		const GridEvent *sel = GridFindEvent(this->selected);
		const bool offered = sel != nullptr && sel->status == GridEventStatus::Offered && Company::IsValidID(_local_company);
		this->SetWidgetDisabledState(WID_GRC_ACCEPT, !offered);
		this->SetWidgetDisabledState(WID_GRC_DECLINE, !offered);
		this->SetWidgetDisabledState(WID_GRC_LOCATION, sel == nullptr || GridEventTile(*sel) == INVALID_TILE);
	}

	void UpdateWidgetSize(WidgetID widget, Dimension &size, [[maybe_unused]] const Dimension &padding, [[maybe_unused]] Dimension &fill, Dimension &resize) override
	{
		const uint line = GetCharacterHeight(FontSize::Normal);
		switch (widget) {
			case WID_GRC_LEDGER:
				size.height = 2 * line + WidgetDimensions::scaled.framerect.Vertical();
				size.width = std::max<uint>(size.width, ScaleGUITrad(560));
				break;
			case WID_GRC_PANEL:
				resize.height = line;
				size.height = GRID_CONTRACTS_ROWS * line + WidgetDimensions::scaled.framerect.Vertical();
				break;
			case WID_GRC_DETAIL:
				size.height = GRID_CONTRACTS_DETAIL_ROWS * line + WidgetDimensions::scaled.framerect.Vertical();
				break;
			default: break;
		}
	}

	void DrawWidget(const Rect &r, WidgetID widget) const override
	{
		const Rect tr = r.Shrink(WidgetDimensions::scaled.framerect);
		const int line = GetCharacterHeight(FontSize::Normal);
		switch (widget) {
			case WID_GRC_LEDGER: {
				const GridCompanyState &cs = GridFindCompanyState(_local_company);
				DrawString(tr.left, tr.right, tr.top, GetString(STR_GRID_CONTRACTS_LEDGER, -cs.month_money[to_underlying(GridLedger::Contracts)], -cs.last_money[to_underlying(GridLedger::Contracts)]));
				if (!GridEventsEnabled()) DrawString(tr.left, tr.right, tr.top + line, STR_GRID_CONTRACTS_DISABLED);
				break;
			}
			case WID_GRC_PANEL: {
				if (this->ids.empty()) {
					DrawString(tr.left, tr.right, tr.top, STR_GRID_CONTRACTS_NONE);
					break;
				}
				int y = tr.top;
				auto [first, last] = this->vscroll->GetVisibleRangeIterators(this->ids);
				for (auto it = first; it != last; ++it) {
					const GridEvent *e = GridFindEvent(*it);
					if (e == nullptr) continue;
					if (*it == this->selected) GfxFillRect(r.left + 1, y, r.right - 1, y + line - 1, PC_DARK_GREY);
					std::string status = GridEventStatusText(*e);
					int status_width = GetStringBoundingBox(status).width;
					DrawString(tr.left, tr.right - status_width - WidgetDimensions::scaled.hsep_wide, y, GetString(*it == this->selected ? STR_GRID_CONTRACTS_ITEM_SELECTED : STR_GRID_CONTRACTS_ITEM_TITLE, GridEventTitle(*e)));
					DrawString(tr.left, tr.right, y, status, TextColour::FromString, AlignmentH::End);
					y += line;
				}
				break;
			}
			case WID_GRC_DETAIL: {
				const GridEvent *e = GridFindEvent(this->selected);
				if (e == nullptr) break;
				DrawStringMultiLine(tr, GridEventDetail(*e), TextColour::Black);
				break;
			}
			default: break;
		}
	}

	void OnClick([[maybe_unused]] Point pt, WidgetID widget, [[maybe_unused]] int click_count) override
	{
		switch (widget) {
			case WID_GRC_PANEL: {
				auto it = this->vscroll->GetScrolledItemFromWidget(this->ids, pt.y, this, WID_GRC_PANEL, WidgetDimensions::scaled.framerect.top);
				if (it == this->ids.end()) return;
				this->selected = *it;
				this->BuildList();
				this->SetDirty();
				break;
			}
			case WID_GRC_ACCEPT:
			case WID_GRC_DECLINE:
				if (this->selected != 0) Command<Commands::GridEventRespond>::Post(STR_ERROR_GRID_EVENT_CANT_ANSWER, this->selected, widget == WID_GRC_ACCEPT);
				break;
			case WID_GRC_LOCATION: {
				const GridEvent *e = GridFindEvent(this->selected);
				if (e != nullptr && GridEventTile(*e) != INVALID_TILE) ScrollMainWindowToTile(GridEventTile(*e));
				break;
			}
			default: break;
		}
	}

	void OnResize() override
	{
		this->vscroll->SetCapacityFromWidget(this, WID_GRC_PANEL, WidgetDimensions::scaled.framerect.Vertical());
	}

	void OnInvalidateData([[maybe_unused]] int data = 0, [[maybe_unused]] bool gui_scope = true) override
	{
		if (!gui_scope) return;
		this->BuildList();
		this->SetDirty();
	}
};

static constexpr std::initializer_list<NWidgetPart> _nested_grid_contracts_widgets = {
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_CLOSEBOX, Colours::Grey),
		NWidget(WWT_CAPTION, Colours::Grey, WID_GRC_CAPTION), SetStringTip(STR_GRID_CONTRACTS_CAPTION, STR_TOOLTIP_WINDOW_TITLE_DRAG_THIS),
		NWidget(WWT_SHADEBOX, Colours::Grey),
		NWidget(WWT_DEFSIZEBOX, Colours::Grey),
		NWidget(WWT_STICKYBOX, Colours::Grey),
	EndContainer(),
	NWidget(WWT_PANEL, Colours::Grey, WID_GRC_LEDGER), SetResize(1, 0), EndContainer(),
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_PANEL, Colours::Grey, WID_GRC_PANEL), SetResize(1, 1), SetScrollbar(WID_GRC_SCROLLBAR), SetToolTip(STR_GRID_CONTRACTS_LIST_TOOLTIP), EndContainer(),
		NWidget(NWID_VSCROLLBAR, Colours::Grey, WID_GRC_SCROLLBAR),
	EndContainer(),
	NWidget(WWT_PANEL, Colours::Grey, WID_GRC_DETAIL), SetResize(1, 0), EndContainer(),
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GRC_ACCEPT), SetFill(1, 1), SetStringTip(STR_GRID_CONTRACTS_ACCEPT, STR_GRID_CONTRACTS_ACCEPT_TOOLTIP),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GRC_DECLINE), SetFill(1, 1), SetStringTip(STR_GRID_CONTRACTS_DECLINE, STR_GRID_CONTRACTS_DECLINE_TOOLTIP),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GRC_LOCATION), SetFill(1, 1), SetStringTip(STR_GRID_CONTRACTS_LOCATION, STR_GRID_CONTRACTS_LOCATION_TOOLTIP),
		NWidget(WWT_RESIZEBOX, Colours::Grey),
	EndContainer(),
};

/** Window definition of the Contracts window. */
static WindowDesc _grid_contracts_desc(
	WindowPosition::Automatic, "grid_contracts", 0, 0,
	WindowClass::GridContracts, WindowClass::None,
	{},
	_nested_grid_contracts_widgets
);

/** Open the Contracts window. */
void ShowGridContractsWindow()
{
	AllocateWindowDescFront<GridContractsWindow>(_grid_contracts_desc, 0);
}
