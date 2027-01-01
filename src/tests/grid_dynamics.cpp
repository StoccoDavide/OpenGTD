/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_dynamics.cpp Test the power system frequency / swing dynamics simulator. */

#include "../stdafx.h"

#include "../3rdparty/catch2/catch.hpp"

#include "../grid/grid_dynamics.h"
#include "../grid/grid_plant_types.h"

#include <cmath>
#include <numbers>

#include "../safeguards.h"

/**
 * Convert a double to fixed point (test helper only).
 * @param v Value.
 * @return Fixed point value.
 */
static Fix F(double v)
{
	return static_cast<Fix>(std::llround(v * FIX_ONE));
}

/**
 * Convert fixed point to double (test helper only).
 * @param v Fixed point value.
 * @return Double value.
 */
static double D(Fix v)
{
	return static_cast<double>(v) / FIX_ONE;
}

/**
 * Build a machine without governor action.
 * @param bus Bus of the machine.
 * @param m Inertia.
 * @param d Damping.
 * @param pm Dispatch.
 * @return The machine.
 */
static GridDynMachine Machine(int bus, double m, double d, double pm)
{
	GridDynMachine mc;
	mc.bus = bus;
	mc.M = F(m);
	mc.D = F(d);
	mc.Pm0 = F(pm);
	mc.Pref = F(pm);
	mc.Pmax = F(pm * 2 + 1);
	mc.K = 0;
	mc.T = F(1);
	mc.delay_steps = 0;
	return mc;
}

/**
 * Relative speed signal of two machines.
 * @param res Simulation result with recorded machine traces.
 * @param a First machine.
 * @param b Second machine.
 * @return Samples of w_a - w_b in rad/s.
 */
static std::vector<double> Relative(const GridDynResult &res, size_t a, size_t b)
{
	std::vector<double> s;
	for (size_t k = 0; k < res.machine_w[a].size(); k++) s.push_back(D(res.machine_w[a][k] - res.machine_w[b][k]));
	return s;
}

/**
 * Measure the oscillation period from interpolated zero crossings.
 * @param s Signal samples.
 * @param dt Sample interval in s.
 * @return Period in s, or 0 if fewer than two crossings.
 */
static double MeasurePeriod(const std::vector<double> &s, double dt)
{
	std::vector<double> crossings;
	for (size_t k = 1; k < s.size(); k++) {
		if ((s[k - 1] < 0) != (s[k] < 0) && s[k - 1] != s[k]) {
			crossings.push_back(dt * (static_cast<double>(k - 1) + s[k - 1] / (s[k - 1] - s[k])));
		}
	}
	if (crossings.size() < 2) return 0;
	return 2 * (crossings.back() - crossings.front()) / static_cast<double>(crossings.size() - 1);
}

/**
 * Largest absolute value of a slice of a signal.
 * @param s Signal.
 * @param from First sample.
 * @param to One past the last sample.
 * @return max |s| in [from, to).
 */
static double MaxAbs(const std::vector<double> &s, size_t from, size_t to)
{
	double m = 0;
	for (size_t k = from; k < to && k < s.size(); k++) m = std::max(m, std::abs(s[k]));
	return m;
}

/**
 * Convert a fixed point trace to doubles.
 * @param v Trace.
 * @return Doubles.
 */
static std::vector<double> ToDouble(const std::vector<Fix> &v)
{
	std::vector<double> s;
	for (Fix x : v) s.push_back(D(x));
	return s;
}

static constexpr double SWING_B = 100.0; ///< Susceptance of the swing tests in MW/rad.
static constexpr double SWING_M = 10.0; ///< Inertia of the small machine in the swing tests.
static constexpr double SWING_H = 0.005; ///< Step of the swing tests in s.
static constexpr double SWING_OFFSET = 0.02; ///< Initial angle offset in rad.

/**
 * One machine against an (almost) infinite bus with an initial angle offset.
 * @param d Damping of the small machine.
 * @param steps Number of steps.
 * @return The simulation result.
 */
static GridDynResult InfiniteBus(double d, int steps)
{
	std::vector<GridDynBranch> branches = {{0, 1, F(SWING_B), true, false}};
	std::vector<GridDynMachine> machines = {Machine(0, SWING_M, d, 0), Machine(1, SWING_M * 1e4, 0, 0)};
	std::vector<Fix> load = {0, 0};
	GridDynConfig cfg;
	cfg.h = F(SWING_H);
	cfg.steps = steps;
	cfg.record_every = 1;
	cfg.record_machines = true;
	cfg.machine_angle_offset = {F(SWING_OFFSET), 0};
	return GridSimulateDynamics(2, branches, machines, load, load, cfg);
}

TEST_CASE("GridDynamics - fixed point logarithm", "[grid]")
{
	for (double x : {0.01, 0.5, 1.0, 1.5, 2.0, 3.7, 100.0, 12345.0}) {
		CHECK(std::abs(D(GridDynFixLn(F(x))) - std::log(x)) < 1e-4);
	}
}

TEST_CASE("GridDynamics - balanced steady state does not move", "[grid]")
{
	/* Mesh: generators on 0 and 3, loads on 1 and 2. */
	std::vector<GridDynBranch> branches = {
		{0, 1, F(300), true, false}, {1, 2, F(150), true, false}, {2, 3, F(250), true, false},
		{0, 2, F(120), true, false}, {1, 3, F(90), true, false},
	};
	std::vector<GridDynMachine> machines = {Machine(0, 12.3, 1.1, 140.3), Machine(3, 7.7, 0.53, 63.47)};
	for (GridDynMachine &mc : machines) {
		mc.K = F(40);
		mc.T = F(0.4);
		mc.delay_steps = 7;
	}
	/* Exactly balanced in fixed point: the last load takes the remainder. */
	std::vector<Fix> load = {F(3.13), F(120.37), F(77.71), 0};
	load[3] = machines[0].Pm0 + machines[1].Pm0 - load[0] - load[1] - load[2];
	GridDynConfig cfg;
	cfg.h = F(0.01);
	cfg.steps = 3000;
	cfg.load_damping = F(2);
	cfg.ffr = {{2, F(10), F(5)}};
	GridDynResult res = GridSimulateDynamics(4, branches, machines, load, load, cfg);

	CHECK_FALSE(res.unstable);
	CHECK(res.steps_done == 3000);
	CHECK(res.nadir == 0);
	CHECK(res.zenith == 0);
	CHECK(res.final_dev == 0);
	for (Fix x : res.coi_freq_dev) CHECK(x == 0);
	for (Fix x : res.max_abs_w) CHECK(x == 0);
	for (Fix x : res.max_angle_dev) CHECK(x == 0);
}

TEST_CASE("GridDynamics - oscillation frequency against an infinite bus", "[grid]")
{
	const double m2 = SWING_M * 1e4;
	const double m_eff = SWING_M * m2 / (SWING_M + m2);
	const double omega = std::sqrt(SWING_B / m_eff);
	REQUIRE(omega * SWING_H < 0.05);
	const double period = 2 * std::numbers::pi / omega;
	const int steps = static_cast<int>(10.5 * period / SWING_H);

	GridDynResult res = InfiniteBus(0, steps);
	CHECK_FALSE(res.unstable);
	const double measured = MeasurePeriod(Relative(res, 0, 1), SWING_H);
	INFO("analytic period " << period << " s, measured " << measured << " s");
	CHECK(std::abs(measured - period) / period < 0.02);
}

TEST_CASE("GridDynamics - oscillation frequency of two machines through a load bus", "[grid]")
{
	/* Two series branches of 200 MW/rad act as one branch of 100 MW/rad. */
	std::vector<GridDynBranch> branches = {{0, 1, F(200), true, false}, {1, 2, F(200), true, false}};
	std::vector<GridDynMachine> machines = {Machine(0, 10, 0, 0), Machine(2, 20, 0, 0)};
	std::vector<Fix> load = {0, 0, 0};
	const double m_eff = 10.0 * 20.0 / 30.0;
	const double omega = std::sqrt(100.0 / m_eff);
	const double period = 2 * std::numbers::pi / omega;
	REQUIRE(omega * SWING_H < 0.05);

	GridDynConfig cfg;
	cfg.h = F(SWING_H);
	cfg.steps = static_cast<int>(10.5 * period / SWING_H);
	cfg.record_every = 1;
	cfg.record_machines = true;
	cfg.machine_angle_offset = {F(SWING_OFFSET), 0};
	GridDynResult res = GridSimulateDynamics(3, branches, machines, load, load, cfg);

	CHECK_FALSE(res.unstable);
	const double measured = MeasurePeriod(Relative(res, 0, 1), SWING_H);
	INFO("analytic period " << period << " s, measured " << measured << " s");
	CHECK(std::abs(measured - period) / period < 0.02);
	/* Momentum is conserved: the centre of inertia does not accelerate. */
	CHECK(std::abs(D(res.zenith)) < 1e-4);
	CHECK(std::abs(D(res.nadir)) < 1e-4);
}

TEST_CASE("GridDynamics - undamped amplitude is conserved", "[grid]")
{
	const double omega = std::sqrt(SWING_B / SWING_M);
	const double period = 2 * std::numbers::pi / omega;
	const size_t per = static_cast<size_t>(period / SWING_H);
	GridDynResult res = InfiniteBus(0, static_cast<int>(11 * per));
	const std::vector<double> s = Relative(res, 0, 1);

	/* Speed amplitude of a pure oscillation with angle amplitude a: omega * a. */
	const double expected = omega * SWING_OFFSET;
	const double first = MaxAbs(s, 0, per);
	const double last = MaxAbs(s, 10 * per, 11 * per);
	INFO("expected amplitude " << expected << ", first period " << first << ", 11th period " << last);
	CHECK(std::abs(first - expected) / expected < 0.03);
	CHECK(std::abs(last - expected) / expected < 0.03);
	CHECK(std::abs(last - first) / first < 0.02);
	CHECK_FALSE(res.unstable);
	CHECK(std::abs(D(res.damping_ratio_estimate)) < 0.005);
}

TEST_CASE("GridDynamics - damped oscillation decays", "[grid]")
{
	const double zeta = 0.05;
	const double d = zeta * 2 * std::sqrt(SWING_B * SWING_M);
	const double omega = std::sqrt(SWING_B / SWING_M);
	const size_t per = static_cast<size_t>(2 * std::numbers::pi / omega / SWING_H);
	GridDynResult res = InfiniteBus(d, static_cast<int>(10 * per));
	const std::vector<double> s = Relative(res, 0, 1);

	const double first = MaxAbs(s, 0, per);
	const double later = MaxAbs(s, 5 * per, 6 * per);
	INFO("analytic zeta " << zeta << ", estimated " << D(res.damping_ratio_estimate) << "; amplitudes " << first << " -> " << later);
	CHECK(later < first * 0.3);
	CHECK_FALSE(res.unstable);
	CHECK(std::abs(D(res.damping_ratio_estimate) - zeta) / zeta < 0.2);
}

/**
 * Two area system with governors and a load step at the middle bus.
 * @param step Load increase in MW.
 * @param steps Number of steps.
 * @return The simulation result.
 */
static GridDynResult LoadStep(double step, int steps)
{
	std::vector<GridDynBranch> branches = {{0, 1, F(400), true, false}, {1, 2, F(300), true, false}, {0, 2, F(100), true, false}};
	std::vector<GridDynMachine> machines = {Machine(0, 10, 1, 120), Machine(2, 15, 0.5, 80)};
	machines[0].K = F(30);
	machines[0].T = F(0.5);
	machines[0].Pmax = F(300);
	machines[1].K = F(20);
	machines[1].T = F(0.8);
	machines[1].delay_steps = 10;
	machines[1].Pmax = F(300);
	std::vector<Fix> before = {F(10), F(160), F(30)};
	std::vector<Fix> after = before;
	after[1] += F(step);
	GridDynConfig cfg;
	cfg.h = F(0.01);
	cfg.steps = steps;
	cfg.record_every = 10;
	cfg.load_damping = F(2);
	return GridSimulateDynamics(3, branches, machines, before, after, cfg);
}

TEST_CASE("GridDynamics - load step settles at the droop steady state", "[grid]")
{
	const double dp = 10;
	GridDynResult res = LoadStep(dp, 6000);
	const double k_total = 30 + 20;
	const double d_total = 1 + 0.5 + 2;
	const double expected_hz = -dp / (k_total + d_total) / (2 * std::numbers::pi);
	INFO("expected " << expected_hz << " Hz, final " << D(res.final_dev) << " Hz, nadir " << D(res.nadir) << " Hz");
	CHECK_FALSE(res.unstable);
	CHECK(res.nadir < 0);
	CHECK(res.nadir < res.final_dev);
	CHECK(std::abs(D(res.final_dev) - expected_hz) / std::abs(expected_hz) < 0.05);
	CHECK(D(res.damping_ratio_estimate) > 0);
	CHECK(res.max_abs_w[0] > 0);
	CHECK(res.max_abs_w[1] > 0);
	CHECK(res.max_angle_dev[1] > 0);
}

/**
 * Single machine feeding a load bus, with a 5 MW load step.
 * @param k Governor gain.
 * @param delay Governor dead time in steps.
 * @return The simulation result.
 */
static GridDynResult GovernorLoop(double k, int delay)
{
	std::vector<GridDynBranch> branches = {{0, 1, F(500), true, false}};
	std::vector<GridDynMachine> machines = {Machine(0, 10, 1, 100)};
	machines[0].K = F(k);
	machines[0].T = F(0.5);
	machines[0].delay_steps = delay;
	machines[0].Pmax = F(1000);
	std::vector<Fix> before = {0, F(100)};
	std::vector<Fix> after = {0, F(105)};
	GridDynConfig cfg;
	cfg.h = F(0.01);
	cfg.steps = 6000;
	cfg.record_every = 5;
	return GridSimulateDynamics(2, branches, machines, before, after, cfg);
}

TEST_CASE("GridDynamics - high gain with dead time is unstable", "[grid]")
{
	GridDynResult stable = GovernorLoop(5, 0);
	INFO("stable: zeta " << D(stable.damping_ratio_estimate) << ", final " << D(stable.final_dev) << " Hz");
	CHECK_FALSE(stable.unstable);
	CHECK(stable.steps_done == 6000);
	CHECK(D(stable.final_dev) == Approx(-5.0 / 6.0 / (2 * std::numbers::pi)).epsilon(0.05));

	GridDynResult unstable = GovernorLoop(50, 50);
	const std::vector<double> s = ToDouble(unstable.coi_freq_dev);
	const size_t n = s.size();
	/* Samples every 0.05 s: the first two seconds hold the initial dip, the oscillation then grows. */
	const double early = MaxAbs(s, 0, 40);
	const double late = MaxAbs(s, n / 2, n);
	INFO("unstable: zeta " << D(unstable.damping_ratio_estimate) << ", steps " << unstable.steps_done << ", early " << early << " Hz, late " << late << " Hz");
	CHECK(unstable.unstable);
	CHECK(D(unstable.damping_ratio_estimate) < 0);
	CHECK(late > 3 * early);

	/* The same gain without dead time, and the same dead time with low gain, are fine. */
	CHECK_FALSE(GovernorLoop(50, 0).unstable);
	CHECK_FALSE(GovernorLoop(5, 50).unstable);
}

/**
 * A load step on an island of default tuned plants, built like the hourly simulation builds its
 * machines (grid_sim.cpp: H = 4 s, damper windings 2 per unit, governor lag 0.5 s, h = 0.02 s).
 * @param types Technologies on the island, one unit each, all on bus 0 feeding the load on bus 1.
 * @param gain_factor Multiple of the default governor gain.
 * @param delay Governor delay in tenths of a second.
 * @return The simulation result.
 */
static GridDynResult DefaultGovernorIsland(std::vector<GridPlantType> types, double gain_factor, int delay)
{
	std::vector<GridDynMachine> machines;
	double total = 0;
	for (GridPlantType type : types) {
		double cap = GetGridPlantTypeInfo(type).capacity;
		GridDynMachine m = Machine(0, cap * 8 / 314, cap * 2 / 314, cap * 0.7);
		m.Pmax = F(cap);
		m.K = F(D(GridPlantDefaultGovernorGain(type)) * gain_factor / (2 * std::numbers::pi));
		m.T = F(0.5);
		m.delay_steps = delay * 5;
		machines.push_back(m);
		total += cap;
	}
	std::vector<GridDynBranch> branches = {{0, 1, F(total * 10), true, false}};
	/* The load rises by 10 % of the capacity within the hour. */
	std::vector<Fix> before = {0, F(total * 0.7)};
	std::vector<Fix> after = {0, F(total * 0.8)};
	GridDynConfig cfg;
	cfg.h = F(0.02);
	cfg.steps = 750;
	cfg.record_every = 25;
	cfg.load_damping = F(total * 0.8 * 3 / 628);
	return GridSimulateDynamics(2, branches, machines, before, after, cfg);
}

TEST_CASE("GridDynamics - default governor of new plants is stable for every unit size", "[grid]")
{
	/* 30 MW/Hz per 80 MW and 0.2 s: a 150 MW nuclear plant gets 56 MW/Hz (gain x delay about 11,
	 * above the manual's rule of thumb of 6 for the 80 MW map plants), but its inertia is larger in
	 * the same proportion, so it is as stable as an 80 MW plant at 30 MW/Hz (decision 70). */
	CHECK(FixToInt(GridPlantDefaultGovernorGain(GridPlantType::Nuclear)) == 56);
	CHECK(FixToInt(GridPlantDefaultGovernorGain(GridPlantType::Coal)) == 11);
	for (GridPlantType type : { GridPlantType::Coal, GridPlantType::Oil, GridPlantType::GasOCGT, GridPlantType::GasCCGT, GridPlantType::Hydro, GridPlantType::Nuclear }) {
		INFO("technology " << GetGridPlantTypeInfo(type).console_name);
		GridDynResult res = DefaultGovernorIsland({ type }, 1, GRID_DEFAULT_GOV_DELAY);
		CHECK_FALSE(res.unstable);
		/* The governor holds the frequency well above the load shedding threshold (-0.8 Hz). */
		CHECK(D(res.nadir) > -0.8);
	}
	/* Mixed islands of default tuned plants. */
	CHECK_FALSE(DefaultGovernorIsland({ GridPlantType::Nuclear, GridPlantType::Coal }, 1, GRID_DEFAULT_GOV_DELAY).unstable);
	CHECK_FALSE(DefaultGovernorIsland({ GridPlantType::Nuclear, GridPlantType::Nuclear, GridPlantType::GasOCGT }, 1, GRID_DEFAULT_GOV_DELAY).unstable);
	/* The same island does collapse when the player raises gain and delay far enough. */
	CHECK(DefaultGovernorIsland({ GridPlantType::Nuclear }, 4, 6).unstable);
}

TEST_CASE("GridDynamics - islanded load is disconnected", "[grid]")
{
	/* Bus 2 hangs off bus 1 and is cut away at t = 0; its load is lost so frequency rises. */
	std::vector<GridDynBranch> branches = {{0, 1, F(300), true, false}, {1, 2, F(200), true, true}, {3, 4, F(50), true, false}};
	std::vector<GridDynMachine> machines = {Machine(0, 10, 1, 100)};
	machines[0].K = F(20);
	machines[0].T = F(0.5);
	std::vector<Fix> load = {0, F(80), F(20), F(5), F(5)};
	GridDynConfig cfg;
	cfg.h = F(0.01);
	cfg.steps = 4000;
	GridDynResult res = GridSimulateDynamics(5, branches, machines, load, load, cfg);
	CHECK_FALSE(res.unstable);
	CHECK(res.zenith > 0);
	CHECK(D(res.final_dev) == Approx(20.0 / 21.0 / (2 * std::numbers::pi)).epsilon(0.05));
	CHECK(res.max_angle_dev[2] == 0);
	CHECK(res.max_angle_dev[3] == 0);
}

TEST_CASE("GridDynamics - deterministic", "[grid]")
{
	GridDynResult a = LoadStep(25, 3000);
	GridDynResult b = LoadStep(25, 3000);
	CHECK(a.coi_freq_dev == b.coi_freq_dev);
	CHECK(a.max_abs_w == b.max_abs_w);
	CHECK(a.max_angle_dev == b.max_angle_dev);
	CHECK(a.nadir == b.nadir);
	CHECK(a.zenith == b.zenith);
	CHECK(a.final_dev == b.final_dev);
	CHECK(a.damping_ratio_estimate == b.damping_ratio_estimate);
	CHECK(a.unstable == b.unstable);
}

TEST_CASE("GridDynamics - stiff short line between small machines stays accurate (sub-steps)", "[grid]")
{
	/* Two 30 MW machines (M = 0.76) on a short heavy line (20000 MW/rad): omega = 229 rad/s, omega * h = 4.6 at the game's
	 * step of 0.02 s, far beyond the stability limit of 2 of one semi-implicit Euler step. */
	const double b = 20000, m = 0.76, h = 0.02;
	const double omega = std::sqrt(b / (m / 2));
	REQUIRE(omega * h > 2);
	std::vector<GridDynBranch> branches = {{0, 1, F(b), true, false}};
	std::vector<GridDynMachine> machines = {Machine(0, m, 0, 0), Machine(1, m, 0, 0)};
	std::vector<Fix> load = {0, 0};
	GridDynConfig cfg;
	cfg.h = F(h);
	cfg.steps = 100;
	cfg.record_every = 1;
	cfg.record_machines = true;
	cfg.machine_angle_offset = {F(0.001), 0};
	GridDynResult res = GridSimulateDynamics(2, branches, machines, load, load, cfg);
	CHECK_FALSE(res.unstable);
	CHECK(res.steps_done == 100);
	/* The undamped swing keeps its energy: the relative speed amplitude stays near omega times the angle offset. */
	const std::vector<double> s = Relative(res, 0, 1);
	const double expected = omega * 0.001;
	const double last = MaxAbs(s, 50, 100);
	INFO("expected relative speed amplitude " << expected << ", measured " << last);
	CHECK(last < 1.3 * expected);
	CHECK(last > 0.7 * expected);
}
