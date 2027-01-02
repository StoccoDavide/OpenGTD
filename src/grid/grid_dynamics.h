/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_dynamics.h Deterministic power system frequency / swing dynamics simulator.
 *
 * Linearised (DC) network model in MW, rad and s. Every bus that holds at
 * least one machine is a generator bus with one aggregated rotor whose angle is
 * the bus angle; all other buses are load buses whose angles are eliminated in
 * every step. The simulator is pure (no game state) and uses only the integer
 * fixed point helpers of grid_fixed.h, so results are bit identical on every
 * platform.
 */

#ifndef GRID_DYNAMICS_H
#define GRID_DYNAMICS_H

#include "grid_fixed.h"

#include <span>
#include <vector>

static constexpr Fix FIX_PI = 3294199; ///< pi in fixed point (rounded).
static constexpr Fix FIX_TWO_PI = 6588397; ///< 2 * pi in fixed point (rounded).

static constexpr int GRID_DYN_MAX_SUBSTEPS = 8; ///< Most sub-steps per integration step on stiff networks (see GridSimulateDynamics).

/** A branch (line or transformer) of the DC network. */
struct GridDynBranch {
	int from = 0; ///< First bus.
	int to = 0; ///< Second bus.
	Fix b = 0; ///< Susceptance in MW per rad; non positive values are treated as open.
	bool in_service = true; ///< Branch is closed in the initial steady state.
	bool trip_at_start = false; ///< Branch opens at t = 0 (disturbance); only meaningful when #in_service.
};

/** A synchronous machine (or aggregated group) with its governor. */
struct GridDynMachine {
	int bus = 0; ///< Bus the machine is connected to; machines on the same bus share one rotor.
	Fix M = FIX_ONE; ///< Inertia constant in MW s^2 / rad (MW per rad/s^2); must be positive.
	Fix D = 0; ///< Mechanical damping in MW per rad/s.
	Fix Pm0 = 0; ///< Mechanical power (dispatch) of the initial steady state in MW.
	Fix Pref = 0; ///< Governor set point in MW; normally equal to #Pm0.
	Fix Pmax = 0; ///< Upper limit of the mechanical power in MW (lower limit is zero).
	Fix K = 0; ///< Governor gain in MW per rad/s (zero: no frequency response).
	Fix T = FIX_ONE; ///< Governor lag in s; zero or negative means an instantaneous governor.
	int delay_steps = 0; ///< Governor dead time in integration steps.
};

/** Fast frequency response of inverter based resources at a bus. */
struct GridDynFfr {
	int bus = 0; ///< Bus of the injection.
	Fix R = 0; ///< Droop gain in MW per rad/s of centre of inertia speed deviation.
	Fix limit = 0; ///< Maximum absolute injection in MW.
};

/** Simulation settings. */
struct GridDynConfig {
	Fix h = FixFromRatio(1, 100); ///< Integration step in s.
	int steps = 1000; ///< Number of integration steps.
	int record_every = 10; ///< Sample the recorded traces every this many steps (the initial state is always sampled).
	Fix load_damping = 0; ///< Frequency dependence of the loads in MW per rad/s, spread over the rotors by inertia.
	Fix w_limit = 3 * FIX_TWO_PI; ///< Speed deviation (rad/s) above which the system is unstable and the run stops.
	std::vector<GridDynFfr> ffr; ///< Fast frequency response injections.
	std::vector<Fix> machine_angle_offset; ///< Optional initial rotor angle offset in rad per machine (empty: none).
	bool record_machines = false; ///< Record the per machine speed deviation traces in GridDynResult::machine_w.
};

/** Result of a dynamics simulation. */
struct GridDynResult {
	std::vector<Fix> coi_freq_dev; ///< Sampled centre of inertia frequency deviation in Hz.
	std::vector<std::vector<Fix>> machine_w; ///< Per machine sampled speed deviation in rad/s (only with GridDynConfig::record_machines).
	Fix nadir = 0; ///< Lowest centre of inertia frequency deviation in Hz.
	Fix zenith = 0; ///< Highest centre of inertia frequency deviation in Hz.
	Fix final_dev = 0; ///< Centre of inertia frequency deviation at the end of the run in Hz.
	std::vector<Fix> max_abs_w; ///< Per machine largest absolute speed deviation in rad/s.
	std::vector<Fix> max_angle_dev; ///< Per bus largest change of the angle relative to the centre of inertia angle in rad.
	bool unstable = false; ///< The speed limit was exceeded or a growing oscillation was detected.
	Fix damping_ratio_estimate = FIX_ONE; ///< Damping ratio of the dominant oscillation from successive peak amplitudes (FIX_ONE if none, negative if growing).
	int steps_done = 0; ///< Number of steps simulated (less than requested when the run stopped early).
};

GridDynResult GridSimulateDynamics(int num_buses, std::span<const GridDynBranch> branches, std::span<const GridDynMachine> machines,
		std::span<const Fix> load_before, std::span<const Fix> load_after, const GridDynConfig &cfg);

Fix GridDynFixLn(Fix x);

#endif /* GRID_DYNAMICS_H */
