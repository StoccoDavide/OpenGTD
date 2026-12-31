/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_flow.cpp Pure, deterministic DC power flow and cascading failure simulation. */

#include "../stdafx.h"
#include "grid_flow.h"

#include "../safeguards.h"

static constexpr int GRID_FLOW_MAX_REFINEMENTS = 10; ///< Maximum number of iterative refinement steps in GridFlowSolver::Solve.
static constexpr int GRID_FLOW_MAX_EXTRA_BITS = 12; ///< Maximum number of extra fractional angle bits used internally by GridFlowSolver::Solve.
static constexpr Fix GRID_FLOW_MAX_SCALED_RHS = Fix{1} << 40; ///< Scaled injections stay below this, keeping FixMul exact and products in range.

/**
 * Find the root of a bus in a union-find forest, with path halving.
 * @param parent Union-find parent array.
 * @param v Bus.
 * @return Root of the set containing \a v.
 */
static uint32_t IslandRoot(std::vector<uint32_t> &parent, uint32_t v)
{
	while (parent[v] != v) {
		parent[v] = parent[parent[v]];
		v = parent[v];
	}
	return v;
}

/**
 * Find the electrical islands: connected components over the in-service branches.
 * Branches referring to buses outside [0, num_buses) are ignored.
 * @param num_buses Number of buses.
 * @param branches All branches.
 * @return The islands, sorted by their smallest bus; buses inside an island are ascending.
 */
std::vector<std::vector<uint32_t>> GridFindIslands(uint32_t num_buses, std::span<const GridFlowBranch> branches)
{
	std::vector<uint32_t> parent(num_buses);
	for (uint32_t i = 0; i < num_buses; i++) parent[i] = i;

	for (const GridFlowBranch &b : branches) {
		if (!b.in_service || b.from >= num_buses || b.to >= num_buses) continue;
		uint32_t ra = IslandRoot(parent, b.from);
		uint32_t rb = IslandRoot(parent, b.to);
		/* Always keep the smallest bus as root, so roots are the island minima. */
		if (ra < rb) {
			parent[rb] = ra;
		} else if (rb < ra) {
			parent[ra] = rb;
		}
	}

	/* Iterating buses in ascending order yields islands ordered by their minimum and sorted buses. */
	std::vector<std::vector<uint32_t>> islands;
	std::vector<uint32_t> island_of(num_buses, UINT32_MAX);
	for (uint32_t i = 0; i < num_buses; i++) {
		uint32_t r = IslandRoot(parent, i);
		if (island_of[r] == UINT32_MAX) {
			island_of[r] = static_cast<uint32_t>(islands.size());
			islands.emplace_back();
		}
		islands[island_of[r]].push_back(i);
	}
	return islands;
}

/**
 * Build and factorize the reduced susceptance matrix of one island.
 *
 * The matrix is a weighted graph Laplacian with the slack row and column
 * removed, so it is a symmetric diagonally dominant M-matrix. Gaussian
 * elimination without pivoting is stable for it, and every elimination
 * factor l = a_ik / a_kk lies in [-1, 0], which keeps all products small.
 * @param island_buses Global indices of the buses of the island.
 * @param branches All branches; only in-service branches with positive susceptance and both ends in the island are used.
 * @param slack_bus Global index of the slack (reference) bus, must be part of the island.
 * @return True on success; false when the slack is not in the island or the island is not connected.
 */
bool GridFlowSolver::Factorize(const std::vector<uint32_t> &island_buses, std::span<const GridFlowBranch> branches, uint32_t slack_bus)
{
	this->valid = false;
	this->slack = slack_bus;
	this->buses = island_buses;
	std::sort(this->buses.begin(), this->buses.end());
	this->reduced_bus.clear();
	this->reduced_index.clear();
	this->island_branches.clear();
	this->lu.clear();
	this->size = 0;

	if (this->buses.empty() || !std::binary_search(this->buses.begin(), this->buses.end(), slack_bus)) return false;

	this->reduced_index.assign(this->buses.back() + 1, -1);
	std::vector<bool> in_island(this->buses.back() + 1, false);
	for (uint32_t bus : this->buses) {
		in_island[bus] = true;
		if (bus == slack_bus) continue;
		this->reduced_index[bus] = static_cast<int32_t>(this->reduced_bus.size());
		this->reduced_bus.push_back(bus);
	}
	const uint32_t n = static_cast<uint32_t>(this->reduced_bus.size());
	this->size = n;

	for (const GridFlowBranch &b : branches) {
		if (!b.in_service || b.from == b.to) continue;
		if (b.susceptance <= 0) continue;
		if (b.from >= in_island.size() || b.to >= in_island.size() || !in_island[b.from] || !in_island[b.to]) continue;
		this->island_branches.push_back({b.from, b.to, b.susceptance, b.phase_shift});
	}

	/* The island must be connected, otherwise the matrix is singular (rounding could hide a zero pivot). */
	std::vector<uint32_t> parent(this->buses.back() + 1);
	for (uint32_t bus : this->buses) parent[bus] = bus;
	uint32_t components = static_cast<uint32_t>(this->buses.size());
	for (const Branch &b : this->island_branches) {
		const uint32_t ra = IslandRoot(parent, b.from);
		const uint32_t rb = IslandRoot(parent, b.to);
		if (ra == rb) continue;
		parent[std::max(ra, rb)] = std::min(ra, rb);
		components--;
	}
	if (components != 1) return false;

	/* Assemble the reduced matrix. */
	std::vector<Fix> &a = this->lu;
	a.assign(static_cast<size_t>(n) * n, 0);
	for (const Branch &b : this->island_branches) {
		const int32_t i = this->reduced_index[b.from];
		const int32_t j = this->reduced_index[b.to];
		if (i >= 0) a[static_cast<size_t>(i) * n + i] += b.susceptance;
		if (j >= 0) a[static_cast<size_t>(j) * n + j] += b.susceptance;
		if (i >= 0 && j >= 0) {
			a[static_cast<size_t>(i) * n + j] -= b.susceptance;
			a[static_cast<size_t>(j) * n + i] -= b.susceptance;
		}
	}

	/* In-place Gaussian elimination without pivoting; zero entries are skipped to profit from sparsity. */
	for (uint32_t k = 0; k < n; k++) {
		const Fix *row_k = &a[static_cast<size_t>(k) * n];
		const Fix pivot = row_k[k];
		if (pivot <= 0) return false;
		for (uint32_t i = k + 1; i < n; i++) {
			Fix *row_i = &a[static_cast<size_t>(i) * n];
			if (row_i[k] == 0) continue;
			const Fix l = FixDiv(row_i[k], pivot);
			row_i[k] = l;
			if (l == 0) continue;
			for (uint32_t j = k + 1; j < n; j++) {
				if (row_k[j] == 0) continue;
				row_i[j] -= FixMul(l, row_k[j]);
			}
		}
	}

	this->valid = true;
	return true;
}

/**
 * Solve the factorized reduced system in place.
 * @param[in,out] x Right hand side on input (MW), solution on output (rad); indexed by reduced row.
 */
void GridFlowSolver::SolveReduced(std::vector<Fix> &x) const
{
	const uint32_t n = this->size;
	const std::vector<Fix> &a = this->lu;

	/* Forward substitution with the unit lower triangular factor. */
	for (uint32_t k = 0; k < n; k++) {
		const Fix xk = x[k];
		if (xk == 0) continue;
		for (uint32_t i = k + 1; i < n; i++) {
			const Fix l = a[static_cast<size_t>(i) * n + k];
			if (l != 0) x[i] -= FixMul(l, xk);
		}
	}

	/* Back substitution with the upper triangular factor. */
	for (uint32_t k = n; k-- > 0;) {
		const Fix *row_k = &a[static_cast<size_t>(k) * n];
		Fix s = x[k];
		for (uint32_t j = k + 1; j < n; j++) {
			if (row_k[j] != 0 && x[j] != 0) s -= FixMul(x[j], row_k[j]);
		}
		x[k] = FixDiv(s, row_k[k]);
	}
}

/**
 * Compute the node balance mismatch of every non-slack bus in the scaled
 * domain: (injection - sum of flows leaving the bus) * 2^scale, with the
 * angles given in units of 2^-(20 + scale) rad.
 * @param rhs Scaled injections per reduced row (phase shifts not included).
 * @param theta Scaled voltage angles per reduced row.
 * @param scale Number of extra fractional bits of the angles.
 * @param[out] residual Scaled mismatch per reduced row.
 * @return Whether any mismatch is non zero.
 */
bool GridFlowSolver::Residuals(const std::vector<Fix> &rhs, const std::vector<Fix> &theta, int scale, std::vector<Fix> &residual) const
{
	residual = rhs;
	for (const Branch &b : this->island_branches) {
		const int32_t i = this->reduced_index[b.from];
		const int32_t j = this->reduced_index[b.to];
		const Fix ti = i >= 0 ? theta[i] : 0;
		const Fix tj = j >= 0 ? theta[j] : 0;
		const Fix flow = FixMul(b.susceptance, ti - tj - (b.phase_shift << scale));
		if (i >= 0) residual[i] -= flow;
		if (j >= 0) residual[j] += flow;
	}
	for (Fix r : residual) {
		if (r != 0) return true;
	}
	return false;
}

/**
 * Compute the voltage angles of the island for the given injections.
 *
 * Phase shifters enter the system as equivalent injections (+b*phi at the
 * 'from' bus, -b*phi at the 'to' bus). Internally the system is solved for
 * angles with up to #GRID_FLOW_MAX_EXTRA_BITS extra fractional bits (by scaling
 * the injections), followed by iterative refinement on the exact node balance
 * mismatch. The result is then rounded to the nearest representable angle,
 * so it is accurate to about one raw unit regardless of how stiff the network is.
 * Only the entries of the island buses in \a theta are written; the slack gets 0.
 * @param injections_mw Net injection (generation - load) in MW, indexed by global bus.
 * @param[in,out] theta Voltage angles in rad, indexed by global bus; grown when too small.
 */
void GridFlowSolver::Solve(std::span<const Fix> injections_mw, std::vector<Fix> &theta) const
{
	if (!this->valid) return;
	if (theta.size() < this->reduced_index.size()) theta.resize(this->reduced_index.size(), 0);
	for (uint32_t bus : this->buses) theta[bus] = 0;

	const uint32_t n = this->size;
	if (n == 0) return;

	/* Injections per reduced row, plus the phase shifter equivalent injections, to pick the scale. */
	std::vector<Fix> inj(n, 0);
	for (uint32_t i = 0; i < n; i++) {
		const uint32_t bus = this->reduced_bus[i];
		inj[i] = bus < injections_mw.size() ? injections_mw[bus] : 0;
	}
	std::vector<Fix> x = inj;
	for (const Branch &b : this->island_branches) {
		if (b.phase_shift == 0) continue;
		const Fix shift = FixMul(b.susceptance, b.phase_shift);
		const int32_t i = this->reduced_index[b.from];
		const int32_t j = this->reduced_index[b.to];
		if (i >= 0) x[i] += shift;
		if (j >= 0) x[j] -= shift;
	}
	/* Forward substitution accumulates injections (the factors of an M-matrix are in [-1, 0]),
	 * so bound the scaled sum of all of them, not just the largest. */
	Fix largest = 0;
	for (Fix v : x) largest += FixAbs(v);
	for (const Branch &b : this->island_branches) largest = std::max(largest, FixAbs(b.phase_shift));
	int scale = 0;
	while (scale < GRID_FLOW_MAX_EXTRA_BITS && (largest << (scale + 1)) < GRID_FLOW_MAX_SCALED_RHS) scale++;

	for (Fix &v : x) v <<= scale;
	for (Fix &v : inj) v <<= scale;
	this->SolveReduced(x);

	/* Iterative refinement: correct the angles by the solution for the remaining mismatch. */
	std::vector<Fix> residual;
	for (int iter = 0; iter < GRID_FLOW_MAX_REFINEMENTS; iter++) {
		if (!this->Residuals(inj, x, scale, residual)) break;
		this->SolveReduced(residual);
		bool changed = false;
		for (uint32_t i = 0; i < n; i++) {
			if (residual[i] == 0) continue;
			changed = true;
			x[i] += residual[i];
		}
		if (!changed) break;
	}

	/* Round to nearest (halves up) back to the normal fixed point scale. */
	const Fix half = scale > 0 ? Fix{1} << (scale - 1) : 0;
	for (uint32_t i = 0; i < n; i++) theta[this->reduced_bus[i]] = (x[i] + half) >> scale;
}

/**
 * Compute the flow over a branch.
 * @param b The branch.
 * @param theta Voltage angles in rad, indexed by global bus.
 * @return Flow in MW from 'from' to 'to'; 0 when the branch is out of service.
 */
Fix GridBranchFlow(const GridFlowBranch &b, std::span<const Fix> theta)
{
	if (!b.in_service) return 0;
	return FixMul(b.susceptance, theta[b.from] - theta[b.to] - b.phase_shift);
}

/**
 * Dispatch generation and serve load within one island.
 *
 * With total load L and capacity C: if C >= L, all load is served and every
 * generator produces gen_capacity * L / C. Otherwise every generator runs at
 * capacity and every load is served load * C / L (load shedding). An island
 * without generation serves nothing. The fixed point rounding remainder is put
 * on the generation of the slack bus, so generation and served load of the
 * island sum to exactly the same value. Shares are computed as (x * total) / total
 * to keep rounding at a raw unit or two; island totals must stay below about 10^6 MW.
 * @param buses All buses.
 * @param island Global indices of the buses of the island.
 * @param[out] served_load Served load per global bus; only island entries are written. Must be large enough.
 * @param[out] generation Generation per global bus; only island entries are written. Must be large enough.
 * @return The slack bus: the bus with the largest generation capacity, lowest index on ties.
 */
uint32_t GridDispatchIsland(std::span<const GridCascadeBus> buses, const std::vector<uint32_t> &island, std::vector<Fix> &served_load, std::vector<Fix> &generation)
{
	if (island.empty()) return 0;

	Fix total_load = 0;
	Fix total_cap = 0;
	uint32_t slack = island.front();
	for (uint32_t bus : island) {
		const GridCascadeBus &b = buses[bus];
		total_load += std::max<Fix>(b.load, 0);
		total_cap += std::max<Fix>(b.gen_capacity, 0);
		const Fix cap = buses[bus].gen_capacity;
		const Fix best = buses[slack].gen_capacity;
		if (cap > best || (cap == best && bus < slack)) slack = bus;
	}

	if (total_cap <= 0 || total_load <= 0) {
		/* Nothing to serve, or nothing to serve it with. */
		for (uint32_t bus : island) {
			served_load[bus] = 0;
			generation[bus] = 0;
		}
		return slack;
	}

	Fix sum_served = 0;
	Fix sum_gen = 0;
	if (total_cap >= total_load) {
		for (uint32_t bus : island) {
			served_load[bus] = std::max<Fix>(buses[bus].load, 0);
			generation[bus] = FixDiv(FixMul(std::max<Fix>(buses[bus].gen_capacity, 0), total_load), total_cap);
			sum_served += served_load[bus];
			sum_gen += generation[bus];
		}
	} else {
		for (uint32_t bus : island) {
			served_load[bus] = FixDiv(FixMul(std::max<Fix>(buses[bus].load, 0), total_cap), total_load);
			generation[bus] = std::max<Fix>(buses[bus].gen_capacity, 0);
			sum_served += served_load[bus];
			sum_gen += generation[bus];
		}
	}
	generation[slack] += sum_served - sum_gen;
	return slack;
}

/**
 * Simulate a cascading failure.
 *
 * Each round the islands are determined, generation is dispatched per island
 * (see #GridDispatchIsland), the DC power flow is solved and all branches
 * loaded above trip_ratio * rating are tripped at once, in branch index order.
 * This repeats until no more branches trip or \a max_rounds rounds with trips
 * have happened. The returned dispatch and flows always belong to the final
 * topology (a solve is done after the last trips).
 * @param buses Load and generation capacity per bus.
 * @param branches All branches; in_service is updated on this copy.
 * @param trip_ratio Overload ratio at which branches trip, e.g. 1.5 for 150% of rating.
 * @param max_rounds Maximum number of tripping rounds; 0 just solves the initial state.
 * @return The final state and the trip sequence.
 */
GridCascadeResult GridRunCascade(std::span<const GridCascadeBus> buses, std::vector<GridFlowBranch> branches, Fix trip_ratio, uint32_t max_rounds)
{
	const uint32_t num_buses = static_cast<uint32_t>(buses.size());
	GridCascadeResult result;
	result.rounds = 0;

	std::vector<Fix> injections(num_buses, 0);
	std::vector<Fix> theta(num_buses, 0);
	GridFlowSolver solver;

	for (;;) {
		result.served_load.assign(num_buses, 0);
		result.generation.assign(num_buses, 0);
		std::fill(theta.begin(), theta.end(), 0);

		for (const std::vector<uint32_t> &island : GridFindIslands(num_buses, branches)) {
			const uint32_t slack = GridDispatchIsland(buses, island, result.served_load, result.generation);
			if (island.size() < 2) continue;
			for (uint32_t bus : island) injections[bus] = result.generation[bus] - result.served_load[bus];
			if (solver.Factorize(island, branches, slack)) solver.Solve(injections, theta);
		}

		result.flows.assign(branches.size(), 0);
		for (size_t i = 0; i < branches.size(); i++) {
			const GridFlowBranch &b = branches[i];
			if (!b.in_service || b.from >= num_buses || b.to >= num_buses) continue;
			result.flows[i] = GridBranchFlow(b, theta);
		}

		if (result.rounds >= max_rounds) break;

		bool tripped = false;
		for (size_t i = 0; i < branches.size(); i++) {
			GridFlowBranch &b = branches[i];
			if (!b.in_service) continue;
			if (FixAbs(result.flows[i]) > FixMul(trip_ratio, b.rating)) {
				b.in_service = false;
				result.trip_order.push_back(static_cast<uint32_t>(i));
				tripped = true;
			}
		}
		if (!tripped) break;
		result.rounds++;
	}

	return result;
}
