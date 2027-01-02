/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_flow.cpp Test the DC power flow and cascade simulation of grid/grid_flow. */

#include "../stdafx.h"

#include "../3rdparty/catch2/catch.hpp"

#include "../grid/grid_flow.h"

#include "../safeguards.h"

/** Deterministic linear congruential generator for test networks. */
struct TestLCG {
	uint64_t state; ///< Current state.

	/**
	 * Create the generator.
	 * @param seed Initial state.
	 */
	explicit TestLCG(uint64_t seed) : state(seed) {}

	/**
	 * Next random 32 bit value.
	 * @return The value.
	 */
	uint32_t Next()
	{
		this->state = this->state * 6364136223846793005ULL + 1442695040888963407ULL;
		return static_cast<uint32_t>(this->state >> 33);
	}

	/**
	 * Random value in [lo, hi].
	 * @param lo Lower bound.
	 * @param hi Upper bound.
	 * @return The value.
	 */
	int64_t Range(int64_t lo, int64_t hi)
	{
		return lo + static_cast<int64_t>(this->Next() % static_cast<uint64_t>(hi - lo + 1));
	}
};

/**
 * Convert a fixed point value to double.
 * @param v Fixed point value.
 * @return The value as double.
 */
static double ToDouble(Fix v)
{
	return static_cast<double>(v) / static_cast<double>(FIX_ONE);
}

/**
 * Create an in-service branch.
 * @param from From bus.
 * @param to To bus.
 * @param b Susceptance in MW/rad (integer).
 * @param rating Rating in MW (integer).
 * @return The branch.
 */
static GridFlowBranch MakeBranch(uint32_t from, uint32_t to, int64_t b, int64_t rating = 1000)
{
	return GridFlowBranch{from, to, FixFromInt(b), 0, FixFromInt(rating), true};
}

/**
 * Solve the whole network as one island with the given slack.
 * @param num_buses Number of buses.
 * @param branches Branches.
 * @param injections Injections per bus.
 * @param slack Slack bus.
 * @return Angles per bus.
 */
static std::vector<Fix> SolveAll(uint32_t num_buses, std::span<const GridFlowBranch> branches, std::span<const Fix> injections, uint32_t slack)
{
	std::vector<uint32_t> all(num_buses);
	for (uint32_t i = 0; i < num_buses; i++) all[i] = i;
	GridFlowSolver solver;
	REQUIRE(solver.Factorize(all, branches, slack));
	std::vector<Fix> theta;
	solver.Solve(injections, theta);
	REQUIRE(theta.size() == num_buses);
	return theta;
}

/**
 * Reference DC power flow in double precision (Gaussian elimination with partial pivoting).
 * @param num_buses Number of buses.
 * @param branches Branches.
 * @param injections Injections per bus.
 * @param slack Slack bus.
 * @return Angles per bus in rad.
 */
static std::vector<double> ReferenceSolve(uint32_t num_buses, std::span<const GridFlowBranch> branches, std::span<const Fix> injections, uint32_t slack)
{
	const size_t n = num_buses;
	std::vector<std::vector<double>> a(n, std::vector<double>(n + 1, 0.0));
	for (size_t i = 0; i < n; i++) a[i][n] = ToDouble(injections[i]);
	for (const GridFlowBranch &br : branches) {
		if (!br.in_service) continue;
		const double b = ToDouble(br.susceptance);
		a[br.from][br.from] += b;
		a[br.to][br.to] += b;
		a[br.from][br.to] -= b;
		a[br.to][br.from] -= b;
		a[br.from][n] += b * ToDouble(br.phase_shift);
		a[br.to][n] -= b * ToDouble(br.phase_shift);
	}
	/* Replace the slack equation by theta_slack = 0. */
	for (size_t j = 0; j <= n; j++) a[slack][j] = 0.0;
	a[slack][slack] = 1.0;

	for (size_t k = 0; k < n; k++) {
		size_t p = k;
		for (size_t i = k + 1; i < n; i++) if (std::abs(a[i][k]) > std::abs(a[p][k])) p = i;
		std::swap(a[k], a[p]);
		for (size_t i = k + 1; i < n; i++) {
			const double l = a[i][k] / a[k][k];
			if (l == 0.0) continue;
			for (size_t j = k; j <= n; j++) a[i][j] -= l * a[k][j];
		}
	}
	std::vector<double> x(n, 0.0);
	for (size_t k = n; k-- > 0;) {
		double s = a[k][n];
		for (size_t j = k + 1; j < n; j++) s -= a[k][j] * x[j];
		x[k] = s / a[k][k];
	}
	return x;
}

/**
 * Check node balance: at every bus the sum of flows leaving equals the injection.
 * Angles are quantised to one raw unit (2^-20 rad), so a flow over a branch can
 * only be resolved to susceptance * 2^-20 MW. The tolerance per bus is therefore
 * a few raw angle units times the incident susceptance (in MW/rad), plus a few
 * raw units per branch for the flooring in FixMul.
 * @param num_buses Number of buses.
 * @param branches Branches.
 * @param injections Injections per bus.
 * @param theta Angles per bus.
 */
static void CheckNodeBalance(uint32_t num_buses, std::span<const GridFlowBranch> branches, std::span<const Fix> injections, std::span<const Fix> theta)
{
	std::vector<Fix> leaving(num_buses, 0);
	std::vector<Fix> tolerance(num_buses, 0);
	for (const GridFlowBranch &br : branches) {
		const Fix f = GridBranchFlow(br, theta);
		leaving[br.from] += f;
		leaving[br.to] -= f;
		if (!br.in_service) continue;
		/* With an integer susceptance b, FixMul(b, dtheta) == b * dtheta_raw, so every flow is a
		 * multiple of b raw units and a smaller mismatch is unreachable with Q20 angles.
		 * Allow two raw units of angle difference error per branch, plus flooring. */
		const Fix per_branch = 2 * ((br.susceptance >> FIX_FRAC_BITS) + 1) + 4;
		tolerance[br.from] += per_branch;
		tolerance[br.to] += per_branch;
	}
	for (uint32_t i = 0; i < num_buses; i++) {
		INFO("bus " << i << " injection " << injections[i] << " leaving " << leaving[i] << " tolerance " << tolerance[i]);
		CHECK(FixAbs(leaving[i] - injections[i]) <= tolerance[i]);
	}
}

/**
 * Build a random connected network: a random spanning tree plus extra branches.
 * @param rng Random generator.
 * @param num_buses Number of buses.
 * @param extra Number of extra branches.
 * @param min_b Minimum susceptance (MW/rad).
 * @param max_b Maximum susceptance (MW/rad).
 * @param phase_shifters Whether some branches get a phase shift.
 * @return The branches.
 */
static std::vector<GridFlowBranch> RandomNetwork(TestLCG &rng, uint32_t num_buses, uint32_t extra, int64_t min_b, int64_t max_b, bool phase_shifters)
{
	std::vector<GridFlowBranch> branches;
	for (uint32_t i = 1; i < num_buses; i++) {
		const uint32_t j = static_cast<uint32_t>(rng.Range(0, i - 1));
		branches.push_back(MakeBranch(j, i, rng.Range(min_b, max_b)));
	}
	for (uint32_t e = 0; e < extra; e++) {
		const uint32_t i = static_cast<uint32_t>(rng.Range(0, num_buses - 1));
		const uint32_t j = static_cast<uint32_t>(rng.Range(0, num_buses - 1));
		if (i == j) continue;
		branches.push_back(MakeBranch(i, j, rng.Range(min_b, max_b)));
	}
	if (phase_shifters) {
		for (GridFlowBranch &br : branches) {
			/* About one in five branches gets a shift of up to +-0.05 rad. */
			if (rng.Range(0, 4) == 0) br.phase_shift = FixFromRatio(rng.Range(-50, 50), 1000);
		}
	}
	return branches;
}

/**
 * Random injections that sum to exactly zero (slack absorbs the balance).
 * @param rng Random generator.
 * @param num_buses Number of buses.
 * @param slack Slack bus.
 * @param max_mw Maximum absolute injection in MW.
 * @return The injections.
 */
static std::vector<Fix> RandomInjections(TestLCG &rng, uint32_t num_buses, uint32_t slack, int64_t max_mw)
{
	std::vector<Fix> inj(num_buses, 0);
	Fix sum = 0;
	for (uint32_t i = 0; i < num_buses; i++) {
		if (i == slack) continue;
		inj[i] = rng.Range(-max_mw * FIX_ONE, max_mw * FIX_ONE);
		sum += inj[i];
	}
	inj[slack] = -sum;
	return inj;
}

TEST_CASE("GridFlow - fixed point helpers", "[grid]")
{
	CHECK(FixFromInt(3) == 3 * FIX_ONE);
	CHECK(FixFromInt(-7) == -7 * FIX_ONE);
	CHECK(FixFromRatio(1, 2) == FIX_HALF);
	CHECK(FixFromRatio(-1, 4) == -FIX_ONE / 4);
	CHECK(FixToInt(FixFromRatio(5, 2)) == 3);
	CHECK(FixToInt(FixFromRatio(-5, 2)) == -3);
	CHECK(FixToInt(FixFromRatio(-12, 10)) == -1);
	CHECK(FixAbs(-FIX_ONE) == FIX_ONE);

	CHECK(FixMul(FixFromInt(3), FixFromInt(-4)) == FixFromInt(-12));
	CHECK(FixMul(FixFromInt(-3), FixFromInt(-4)) == FixFromInt(12));
	CHECK(FixMul(FIX_HALF, FIX_HALF) == FIX_ONE / 4);
	CHECK(FixDiv(FixFromInt(-12), FixFromInt(4)) == FixFromInt(-3));
	CHECK(FixDiv(FixFromInt(1), FixFromInt(-4)) == -FIX_ONE / 4);

	TestLCG rng(12345);
	for (int i = 0; i < 20000; i++) {
		/* 'a' up to +-2^40 raw, 'b' up to +-2^39 raw; quotients stay below 2^52 so double is exact enough. */
		/* One draw per statement: the evaluation order of the operands of '|' is unspecified. */
		const Fix a_hi = static_cast<Fix>(rng.Next());
		const Fix a = (a_hi << 20 | rng.Next()) % (Fix{1} << 41) - (Fix{1} << 40);
		const Fix b_hi = static_cast<Fix>(rng.Next());
		const Fix b = (b_hi << 10 | (rng.Next() & 0x3FF)) % (Fix{1} << 40) - (Fix{1} << 39);
		const Fix small = static_cast<Fix>(rng.Next() % (1U << 24)) - (1 << 23);

		/* Product: keep magnitudes such that the result fits in int64 comfortably. */
		const double prod = static_cast<double>(small) * static_cast<double>(b) / static_cast<double>(FIX_ONE);
		const Fix m = FixMul(small, b);
		INFO("FixMul(" << small << ", " << b << ") = " << m << " expected " << prod);
		CHECK(std::abs(static_cast<double>(m) - prod) <= 1.0);
		CHECK(FixMul(small, b) == FixMul(b, small));

		if (FixAbs(b) < FIX_ONE) continue;
		const double quot = static_cast<double>(a) * static_cast<double>(FIX_ONE) / static_cast<double>(b);
		const Fix d = FixDiv(a, b);
		INFO("FixDiv(" << a << ", " << b << ") = " << d << " expected " << quot);
		CHECK(std::abs(static_cast<double>(d) - quot) <= 1.0);
		/* Truncation towards zero: the sign is symmetric. */
		CHECK(FixDiv(-a, b) == -d);
		CHECK(FixDiv(a, -b) == -d);
	}
}

TEST_CASE("GridFlow - islands", "[grid]")
{
	/* 0-1, 2 isolated, 3-4-5, branch 1-3 out of service, 6 only reachable over an out of service branch. */
	std::vector<GridFlowBranch> branches = {
		MakeBranch(4, 5, 100),
		MakeBranch(1, 0, 100),
		MakeBranch(3, 4, 100),
		MakeBranch(1, 3, 100),
		MakeBranch(6, 5, 100),
	};
	branches[3].in_service = false;
	branches[4].in_service = false;

	auto islands = GridFindIslands(7, branches);
	REQUIRE(islands.size() == 4);
	CHECK(islands[0] == std::vector<uint32_t>{0, 1});
	CHECK(islands[1] == std::vector<uint32_t>{2});
	CHECK(islands[2] == std::vector<uint32_t>{3, 4, 5});
	CHECK(islands[3] == std::vector<uint32_t>{6});

	branches[3].in_service = true;
	islands = GridFindIslands(7, branches);
	REQUIRE(islands.size() == 3);
	CHECK(islands[0] == std::vector<uint32_t>{0, 1, 3, 4, 5});
	CHECK(islands[1] == std::vector<uint32_t>{2});
	CHECK(islands[2] == std::vector<uint32_t>{6});

	/* Solving a multi-island network island by island balances every island. */
	branches[3].in_service = false;
	islands = GridFindIslands(7, branches);
	std::vector<Fix> inj = {FixFromInt(30), FixFromInt(-30), 0, FixFromInt(-10), FixFromInt(25), FixFromInt(-15), 0};
	std::vector<Fix> theta(7, 0);
	for (const auto &island : islands) {
		GridFlowSolver solver;
		REQUIRE(solver.Factorize(island, branches, island.back()));
		solver.Solve(inj, theta);
	}
	CHECK(theta[1] == 0);
	CHECK(theta[5] == 0);
	CHECK(theta[2] == 0);
	CheckNodeBalance(7, branches, inj, theta);

	/* Factorizing the whole set as one island fails: it is not connected. */
	std::vector<uint32_t> all = {0, 1, 2, 3, 4, 5, 6};
	GridFlowSolver solver;
	CHECK_FALSE(solver.Factorize(all, branches, 0));
	CHECK_FALSE(solver.IsValid());
	/* A slack outside the island is rejected. */
	CHECK_FALSE(solver.Factorize(islands[0], branches, 4));
}

TEST_CASE("GridFlow - hand computed 3 bus case", "[grid]")
{
	/*
	 * Buses 1, 2, 3 (indices 0, 1, 2), fully connected, 100 MW base:
	 *   x12 = 0.1  -> b12 = 1000 MW/rad
	 *   x13 = 0.2  -> b13 =  500 MW/rad
	 *   x23 = 0.25 -> b23 =  400 MW/rad
	 * Bus 1 is the slack, P2 = -100 MW, P3 = 0 MW (so bus 1 injects +100 MW).
	 *
	 * Reduced B (buses 2, 3):
	 *   [ b12+b23   -b23    ]   [ 1400  -400 ]
	 *   [ -b23      b13+b23 ] = [ -400   900 ]
	 * det = 1400 * 900 - 400 * 400 = 1100000
	 * theta2 = ( 900 * -100 + 400 * 0) / 1100000 = -0.0818181... rad
	 * theta3 = ( 400 * -100 + 1400 * 0) / 1100000 = -0.0363636... rad
	 * Flows:
	 *   f12 = 1000 * (0 - theta2)       =  81.8181... MW
	 *   f13 =  500 * (0 - theta3)       =  18.1818... MW
	 *   f23 =  400 * (theta2 - theta3)  = -18.1818... MW (18.18 MW from bus 3 to bus 2)
	 * Check: bus 2 receives 81.82 + 18.18 = 100 MW.
	 */
	const std::vector<GridFlowBranch> branches = {
		MakeBranch(0, 1, 1000),
		MakeBranch(0, 2, 500),
		MakeBranch(1, 2, 400),
	};
	const std::vector<Fix> inj = {FixFromInt(100), FixFromInt(-100), 0};
	const std::vector<Fix> theta = SolveAll(3, branches, inj, 0);

	CHECK(theta[0] == 0);
	CHECK(std::abs(ToDouble(theta[1]) - (-90000.0 / 1100000.0)) < 1e-5);
	CHECK(std::abs(ToDouble(theta[2]) - (-40000.0 / 1100000.0)) < 1e-5);

	CHECK(std::abs(ToDouble(GridBranchFlow(branches[0], theta)) - 900.0 / 11.0) < 0.01);
	CHECK(std::abs(ToDouble(GridBranchFlow(branches[1], theta)) - 200.0 / 11.0) < 0.01);
	CHECK(std::abs(ToDouble(GridBranchFlow(branches[2], theta)) - (-200.0 / 11.0)) < 0.01);
	CheckNodeBalance(3, branches, inj, theta);

	/* Reusing the factorization with other injections: P2 = -100, P3 = -50 gives theta2 = theta3 = -0.1 and no flow on 2-3. */
	std::vector<uint32_t> all = {0, 1, 2};
	GridFlowSolver solver;
	REQUIRE(solver.Factorize(all, branches, 0));
	const std::vector<Fix> inj2 = {FixFromInt(150), FixFromInt(-100), FixFromInt(-50)};
	std::vector<Fix> theta2;
	solver.Solve(inj2, theta2);
	CHECK(std::abs(ToDouble(GridBranchFlow(branches[0], theta2)) - 100.0) < 0.01);
	CHECK(std::abs(ToDouble(GridBranchFlow(branches[1], theta2)) - 50.0) < 0.01);
	CHECK(std::abs(ToDouble(GridBranchFlow(branches[2], theta2))) < 0.01);
	solver.Solve(inj, theta2);
	CHECK(theta2 == theta);
}

TEST_CASE("GridFlow - phase shifter", "[grid]")
{
	/*
	 * Two parallel lines 0-1 with b = 1000 MW/rad each, 100 MW from 0 to 1.
	 * Line A has phase shift phi: fA = 1000 * (-theta1 - phi), fB = -1000 * theta1, fA + fB = 100
	 * => theta1 = -(100 + 1000 phi) / 2000, fA = 50 - 500 phi, fB = 50 + 500 phi.
	 * With phi = 0.02 rad: fA = 40 MW, fB = 60 MW.
	 */
	std::vector<GridFlowBranch> branches = {
		MakeBranch(0, 1, 1000),
		MakeBranch(0, 1, 1000),
	};
	const std::vector<Fix> inj = {FixFromInt(100), FixFromInt(-100)};

	std::vector<Fix> theta = SolveAll(2, branches, inj, 0);
	CHECK(std::abs(ToDouble(GridBranchFlow(branches[0], theta)) - 50.0) < 0.01);
	CHECK(std::abs(ToDouble(GridBranchFlow(branches[1], theta)) - 50.0) < 0.01);

	branches[0].phase_shift = FixFromRatio(2, 100);
	theta = SolveAll(2, branches, inj, 0);
	CHECK(std::abs(ToDouble(GridBranchFlow(branches[0], theta)) - 40.0) < 0.01);
	CHECK(std::abs(ToDouble(GridBranchFlow(branches[1], theta)) - 60.0) < 0.01);
	CheckNodeBalance(2, branches, inj, theta);

	/* A negative shift pushes more power over line A. */
	branches[0].phase_shift = -FixFromRatio(4, 100);
	theta = SolveAll(2, branches, inj, 0);
	CHECK(std::abs(ToDouble(GridBranchFlow(branches[0], theta)) - 70.0) < 0.01);
	CHECK(std::abs(ToDouble(GridBranchFlow(branches[1], theta)) - 30.0) < 0.01);

	/*
	 * Two different paths: direct 0-2 (b = 500) and 0-1-2 (b = 1000 each, so 500 in series).
	 * Without shift 100 MW splits 50/50; a shift of 0.05 rad on 0-2 moves
	 * 0.05 * (500 * 500 / 1000) = 12.5 MW to the other path.
	 */
	std::vector<GridFlowBranch> paths = {
		MakeBranch(0, 2, 500),
		MakeBranch(0, 1, 1000),
		MakeBranch(1, 2, 1000),
	};
	const std::vector<Fix> inj3 = {FixFromInt(100), 0, FixFromInt(-100)};
	theta = SolveAll(3, paths, inj3, 0);
	CHECK(std::abs(ToDouble(GridBranchFlow(paths[0], theta)) - 50.0) < 0.01);
	paths[0].phase_shift = FixFromRatio(5, 100);
	theta = SolveAll(3, paths, inj3, 0);
	CHECK(std::abs(ToDouble(GridBranchFlow(paths[0], theta)) - 37.5) < 0.01);
	CHECK(std::abs(ToDouble(GridBranchFlow(paths[1], theta)) - 62.5) < 0.01);
	CHECK(std::abs(ToDouble(GridBranchFlow(paths[2], theta)) - 62.5) < 0.01);
	CheckNodeBalance(3, paths, inj3, theta);
}

TEST_CASE("GridFlow - node balance on random networks", "[grid]")
{
	TestLCG rng(0xC0FFEE);
	for (int net = 0; net < 20; net++) {
		const uint32_t n = static_cast<uint32_t>(rng.Range(2, 40));
		const uint32_t extra = static_cast<uint32_t>(rng.Range(0, 2 * n));
		const std::vector<GridFlowBranch> branches = RandomNetwork(rng, n, extra, 50, 5000, net % 2 == 1);
		const uint32_t slack = static_cast<uint32_t>(rng.Range(0, n - 1));
		const std::vector<Fix> inj = RandomInjections(rng, n, slack, 500);

		INFO("network " << net << " buses " << n << " branches " << branches.size());
		const std::vector<Fix> theta = SolveAll(n, branches, inj, slack);
		CHECK(theta[slack] == 0);
		CheckNodeBalance(n, branches, inj, theta);

		/* Compare with a double precision reference: within four raw angle units. */
		const std::vector<double> ref = ReferenceSolve(n, branches, inj, slack);
		for (uint32_t i = 0; i < n; i++) {
			INFO("bus " << i << " theta " << ToDouble(theta[i]) << " reference " << ref[i]);
			CHECK(std::abs(ToDouble(theta[i]) - ref[i]) <= 4.0 / FIX_ONE);
		}
	}
}

TEST_CASE("GridFlow - overflow guard on a large stiff network", "[grid]")
{
	/* 200 buses: a chain plus cross links (a 20 x 10 mesh), all at 1e5 MW/rad. */
	const uint32_t w = 20;
	const uint32_t h = 10;
	const uint32_t n = w * h;
	std::vector<GridFlowBranch> branches;
	for (uint32_t i = 0; i + 1 < n; i++) branches.push_back(MakeBranch(i, i + 1, 100000, 100000));
	for (uint32_t i = 0; i + w < n; i++) branches.push_back(MakeBranch(i, i + w, 100000, 100000));

	TestLCG rng(42);
	const std::vector<Fix> inj = RandomInjections(rng, n, 0, 2000);
	const std::vector<Fix> theta = SolveAll(n, branches, inj, 0);
	CheckNodeBalance(n, branches, inj, theta);
	const std::vector<double> ref = ReferenceSolve(n, branches, inj, 0);
	for (uint32_t i = 0; i < n; i++) {
		INFO("bus " << i << " theta " << ToDouble(theta[i]) << " reference " << ref[i]);
		CHECK(std::abs(ToDouble(theta[i]) - ref[i]) <= 4.0 / FIX_ONE);
	}

	/* Pure 200 bus chain, slack at one end, one big load at the far end: every link carries the full load. */
	std::vector<GridFlowBranch> chain;
	for (uint32_t i = 0; i + 1 < n; i++) chain.push_back(MakeBranch(i, i + 1, 100000, 100000));
	std::vector<Fix> chain_inj(n, 0);
	chain_inj[0] = FixFromInt(5000);
	chain_inj[n - 1] = FixFromInt(-5000);
	const std::vector<Fix> chain_theta = SolveAll(n, chain, chain_inj, 0);
	CheckNodeBalance(n, chain, chain_inj, chain_theta);
	/* theta at the end: -5000 * 199 / 1e5 = -9.95 rad. */
	CHECK(std::abs(ToDouble(chain_theta[n - 1]) + 9.95) < 4e-6);
	for (const GridFlowBranch &br : chain) {
		CHECK(std::abs(ToDouble(GridBranchFlow(br, chain_theta)) - 5000.0) < 0.2);
	}
}

TEST_CASE("GridFlow - dispatch", "[grid]")
{
	/* Enough capacity: proportional dispatch, exact balance. */
	std::vector<GridCascadeBus> buses = {
		{0, FixFromInt(300)},
		{FixFromInt(100), FixFromInt(100)},
		{FixFromInt(33), 0},
		{FixFromInt(1), FixFromInt(300)},
	};
	std::vector<uint32_t> island = {0, 1, 2, 3};
	std::vector<Fix> served(4, 0);
	std::vector<Fix> gen(4, 0);
	uint32_t slack = GridDispatchIsland(buses, island, served, gen);
	CHECK(slack == 0); // ties broken by lowest index
	CHECK(served[1] == FixFromInt(100));
	CHECK(served[2] == FixFromInt(33));
	CHECK(gen[0] + gen[1] + gen[2] + gen[3] == served[0] + served[1] + served[2] + served[3]);
	CHECK(std::abs(ToDouble(gen[1]) - 134.0 / 7.0) < 1e-4);
	CHECK(std::abs(ToDouble(gen[3]) - 134.0 * 3.0 / 7.0) < 1e-4);

	/* Not enough capacity: load shedding proportional to demand. */
	buses = {
		{FixFromInt(150), 0},
		{FixFromInt(50), FixFromInt(30)},
		{FixFromRatio(1, 3), FixFromInt(70)},
	};
	island = {0, 1, 2};
	served.assign(3, 0);
	gen.assign(3, 0);
	slack = GridDispatchIsland(buses, island, served, gen);
	CHECK(slack == 2);
	CHECK(gen[0] == 0);
	CHECK(gen[1] == FixFromInt(30));
	CHECK(gen[0] + gen[1] + gen[2] == served[0] + served[1] + served[2]);
	CHECK(std::abs(ToDouble(gen[2]) - 70.0) < 1e-4);
	const double total = 200.0 + 1.0 / 3.0;
	CHECK(std::abs(ToDouble(served[0]) - 150.0 * 100.0 / total) < 1e-4);
	CHECK(std::abs(ToDouble(served[1]) - 50.0 * 100.0 / total) < 1e-4);

	/* No generation at all: nothing served. */
	buses = {{FixFromInt(10), 0}, {FixFromInt(20), 0}};
	island = {0, 1};
	served.assign(2, 1);
	gen.assign(2, 1);
	GridDispatchIsland(buses, island, served, gen);
	CHECK(served == std::vector<Fix>{0, 0});
	CHECK(gen == std::vector<Fix>{0, 0});
}

TEST_CASE("GridFlow - cascade over parallel lines", "[grid]")
{
	/*
	 * Bus 0: 300 MW generation, bus 1: 150 MW load, three parallel lines with
	 * equal susceptance and ratings 40, 60 and 200 MW; trips above 120%.
	 * Round 1: 50 MW each; line 0 (50 > 48) trips.
	 * Round 2: 75 MW each; line 1 (75 > 72) trips.
	 * Then line 2 carries 150 MW < 240 MW: stable.
	 */
	const std::vector<GridCascadeBus> buses = {
		{0, FixFromInt(300)},
		{FixFromInt(150), 0},
	};
	const std::vector<GridFlowBranch> branches = {
		MakeBranch(0, 1, 1000, 40),
		MakeBranch(0, 1, 1000, 60),
		MakeBranch(0, 1, 1000, 200),
	};
	const Fix ratio = FixFromRatio(12, 10);

	GridCascadeResult res = GridRunCascade(buses, branches, ratio, 10);
	CHECK(res.trip_order == std::vector<uint32_t>{0, 1});
	CHECK(res.rounds == 2);
	CHECK(res.flows[0] == 0);
	CHECK(res.flows[1] == 0);
	CHECK(std::abs(ToDouble(res.flows[2]) - 150.0) < 0.01);
	CHECK(res.served_load[1] == FixFromInt(150));
	CHECK(res.generation[0] == FixFromInt(150));

	/* Limited rounds: only the first trip happens, flows belong to the resulting topology. */
	res = GridRunCascade(buses, branches, ratio, 1);
	CHECK(res.trip_order == std::vector<uint32_t>{0});
	CHECK(res.rounds == 1);
	CHECK(std::abs(ToDouble(res.flows[1]) - 75.0) < 0.01);
	CHECK(std::abs(ToDouble(res.flows[2]) - 75.0) < 0.01);

	/* Zero rounds: plain power flow. */
	res = GridRunCascade(buses, branches, ratio, 0);
	CHECK(res.trip_order.empty());
	CHECK(res.rounds == 0);
	CHECK(std::abs(ToDouble(res.flows[0]) - 50.0) < 0.01);
}

TEST_CASE("GridFlow - cascade islanding and load shedding", "[grid]")
{
	/*
	 * Ring 0-1-2-3-0. Bus 0: 400 MW generation, bus 2: 20 MW generation,
	 * bus 1 and 3: 100 MW load each, bus 2: 80 MW load.
	 * Branch 1 (1-2) and branch 2 (2-3) have small ratings and trip in the
	 * same round (order by index), which leaves bus 2 on its own with 20 MW
	 * of generation for 80 MW of load.
	 */
	const std::vector<GridCascadeBus> buses = {
		{0, FixFromInt(400)},
		{FixFromInt(100), 0},
		{FixFromInt(80), FixFromInt(20)},
		{FixFromInt(100), 0},
	};
	const std::vector<GridFlowBranch> branches = {
		MakeBranch(0, 1, 1000, 1000),
		MakeBranch(1, 2, 1000, 10),
		MakeBranch(2, 3, 1000, 10),
		MakeBranch(3, 0, 1000, 1000),
	};
	GridCascadeResult res = GridRunCascade(buses, branches, FIX_ONE, 10);
	CHECK(res.trip_order == std::vector<uint32_t>{1, 2});
	CHECK(res.rounds == 1);
	CHECK(res.served_load[1] == FixFromInt(100));
	CHECK(res.served_load[3] == FixFromInt(100));
	CHECK(res.served_load[2] == FixFromInt(20));
	CHECK(res.generation[2] == FixFromInt(20));
	CHECK(res.generation[0] == FixFromInt(200));
	CHECK(std::abs(ToDouble(res.flows[0]) - 100.0) < 0.01);
	CHECK(std::abs(ToDouble(res.flows[3]) + 100.0) < 0.01);

	/*
	 * Losing the generator: bus 0 (generation) feeds buses 1 and 2 (load) over
	 * a chain. The line 0-1 is overloaded and trips; the island {1, 2} has no
	 * generation and serves nothing.
	 */
	const std::vector<GridCascadeBus> radial = {
		{0, FixFromInt(500)},
		{FixFromInt(100), 0},
		{FixFromInt(50), 0},
	};
	const std::vector<GridFlowBranch> radial_branches = {
		MakeBranch(0, 1, 1000, 100),
		MakeBranch(1, 2, 1000, 100),
	};
	res = GridRunCascade(radial, radial_branches, FixFromRatio(3, 2), 10);
	/* Round 1: flows 150 and 50; 150 is not above 150 (1.5 * 100), so nothing trips. */
	CHECK(res.trip_order.empty());
	CHECK(std::abs(ToDouble(res.flows[0]) - 150.0) < 0.01);

	res = GridRunCascade(radial, radial_branches, FixFromRatio(14, 10), 10);
	CHECK(res.trip_order == std::vector<uint32_t>{0});
	CHECK(res.served_load == std::vector<Fix>{0, 0, 0});
	CHECK(res.generation == std::vector<Fix>{0, 0, 0});
	CHECK(res.flows == std::vector<Fix>{0, 0});
}

TEST_CASE("GridFlow - determinism", "[grid]")
{
	TestLCG rng(777);
	const uint32_t n = 60;
	std::vector<GridFlowBranch> branches = RandomNetwork(rng, n, 80, 100, 20000, true);
	for (GridFlowBranch &br : branches) br.rating = FixFromInt(rng.Range(20, 400));
	std::vector<GridCascadeBus> buses(n);
	for (GridCascadeBus &b : buses) {
		b.load = rng.Range(0, 200 * FIX_ONE);
		b.gen_capacity = rng.Range(0, 3) == 0 ? rng.Range(0, 800 * FIX_ONE) : 0;
	}

	const GridCascadeResult a = GridRunCascade(buses, branches, FixFromRatio(3, 2), 50);
	const GridCascadeResult b = GridRunCascade(buses, branches, FixFromRatio(3, 2), 50);
	CHECK(a.served_load == b.served_load);
	CHECK(a.generation == b.generation);
	CHECK(a.flows == b.flows);
	CHECK(a.trip_order == b.trip_order);
	CHECK(a.rounds == b.rounds);

	/* Every island is exactly balanced. */
	std::vector<GridFlowBranch> final_branches = branches;
	for (uint32_t i : a.trip_order) final_branches[i].in_service = false;
	for (const auto &island : GridFindIslands(n, final_branches)) {
		Fix gen = 0;
		Fix served = 0;
		for (uint32_t bus : island) {
			gen += a.generation[bus];
			served += a.served_load[bus];
			CHECK(a.served_load[bus] <= buses[bus].load);
		}
		CHECK(gen == served);
	}

	const std::vector<Fix> inj = RandomInjections(rng, n, 0, 300);
	const std::vector<Fix> t1 = SolveAll(n, branches, inj, 0);
	const std::vector<Fix> t2 = SolveAll(n, branches, inj, 0);
	CHECK(t1 == t2);
}
