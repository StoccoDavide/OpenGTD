/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_widget.h Types related to the power grid widgets. */

#ifndef WIDGETS_GRID_WIDGET_H
#define WIDGETS_GRID_WIDGET_H

/** Widgets of the #GridToolbarWindow class. */
enum GridToolbarWidgets : WidgetID {
	WID_GRT_CAPTION, ///< Caption.
	WID_GRT_PYLON, ///< Build pylon.
	WID_GRT_SUBSTATION, ///< Build substation.
	WID_GRT_LINE, ///< Build line spans (and pylons on empty land).
	WID_GRT_REMOVE_LINE, ///< Remove a line span.
	WID_GRT_WIND, ///< Build wind turbine.
	WID_GRT_SOLAR, ///< Build solar farm.
	WID_GRT_BATTERY, ///< Build battery.
	WID_GRT_PLANNER, ///< Open the route planner.
	WID_GRT_DEMOLISH, ///< Demolish.
	WID_GRT_OVERLAY, ///< Cycle the grid overlay mode.
	WID_GRT_OVERVIEW, ///< Open the grid overview.
	WID_GRT_PROBE, ///< Probe tool: measure angles and flows at a structure.
	WID_GRT_HELP, ///< Open the OpenGTD manual.
	WID_GRT_STATISTICS, ///< Open the grid statistics graph.
	WID_GRT_LINE_TYPE, ///< Select the line type of the line tool, the planner and the upgrade tool.
	WID_GRT_UPGRADE_LINE, ///< Rebuild a span as the selected line type.
	WID_GRT_INTERCONNECTOR, ///< Build or upgrade an interconnector at a substation near the map edge.
	WID_GRT_PLANT, ///< Choose and build a power plant.
	WID_GRT_CONTRACTS, ///< Open the requests, contracts and events.
};

enum GridContractsWidgets : WidgetID {
	WID_GRC_CAPTION, ///< Caption.
	WID_GRC_LEDGER, ///< Contracts line of the ledger and the state of the setting.
	WID_GRC_DETAIL, ///< Terms of the selected request.
	WID_GRC_PANEL, ///< List of the offers, contracts and events.
	WID_GRC_SCROLLBAR, ///< Scrollbar of the list.
	WID_GRC_ACCEPT, ///< Accept the selected offer.
	WID_GRC_DECLINE, ///< Decline the selected offer.
	WID_GRC_LOCATION, ///< Centre the view on the selected request.
};

/** Widgets of the #GridOverviewWindow class. */
enum GridOverviewWidgets : WidgetID {
	WID_GRO_CAPTION, ///< Caption.
	WID_GRO_PANEL, ///< Main text panel.
	WID_GRO_SCROLLBAR, ///< Scrollbar of the panel.
	WID_GRO_TARIFF_DOWN, ///< Lower the tariff.
	WID_GRO_TARIFF_UP, ///< Raise the tariff.
	WID_GRO_STATISTICS, ///< Open the grid statistics graph.
	WID_GRO_DASHBOARD, ///< Key figures of the sections with sparklines.
};

/** Widgets of the #GridStructureWindow class. */
enum GridStructureWidgets : WidgetID {
	WID_GRS_CAPTION, ///< Caption.
	WID_GRS_PANEL, ///< Main text panel.
	WID_GRS_GOV_GAIN_DOWN, ///< Decrease governor gain.
	WID_GRS_GOV_GAIN_UP, ///< Increase governor gain.
	WID_GRS_GOV_DELAY_DOWN, ///< Decrease governor delay.
	WID_GRS_GOV_DELAY_UP, ///< Increase governor delay.
	WID_GRS_PST_DOWN, ///< Decrease phase shift of the selected line.
	WID_GRS_PST_UP, ///< Increase phase shift of the selected line.
	WID_GRS_PST_LINE, ///< Select line for the phase shifter.
	WID_GRS_RECLOSE, ///< Reclose tripped lines.
	WID_GRS_LOCATION, ///< Centre view on the structure.
	WID_GRS_SEL_GOV, ///< Selection showing the governor buttons (substations only).
	WID_GRS_SEL_PST, ///< Selection showing the phase shifter buttons (pylons and substations only).
	WID_GRS_SEL_PLANT, ///< Selection showing the plant card (player-built plants only).
	WID_GRS_PLANT_CARD, ///< Picture, status and key figures of a player-built plant.
};

/** Widgets of the #GridPlantPickerWindow class. */
enum GridPlantPickerWidgets : WidgetID {
	WID_GPP_CAPTION, ///< Caption.
	WID_GPP_LIST, ///< List of the technologies.
	WID_GPP_SCROLLBAR, ///< Scrollbar of the list.
	WID_GPP_INFO, ///< Details of the selected technology.
	WID_GPP_STATUS, ///< Siting check of the tile under the cursor.
};

/** Widgets of the #GridPlannerWindow class. */
enum GridPlannerWidgets : WidgetID {
	WID_GRP_CAPTION, ///< Caption.
	WID_GRP_PANEL, ///< Option list.
	WID_GRP_CHEAP, ///< Build the cheap route.
	WID_GRP_BALANCED, ///< Build the balanced route.
	WID_GRP_ACCEPTED, ///< Build the accepted route.
};

/** Widgets of the #GridProbeWindow class. */
enum GridProbeWidgets : WidgetID {
	WID_GPR_CAPTION, ///< Caption.
	WID_GPR_LOCATION, ///< Centre view on the probed bus.
	WID_GPR_PANEL, ///< Measurements.
	WID_GPR_SCROLLBAR, ///< Scrollbar of the measurements.
	WID_GPR_EXPLAIN, ///< Plain words explanation.
};

#endif /* WIDGETS_GRID_WIDGET_H */
