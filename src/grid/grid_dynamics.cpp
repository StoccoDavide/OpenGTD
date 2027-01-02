/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_dynamics.cpp Deterministic power system frequency / swing dynamics simulator.
 *
 * Model (linearised DC network, MW, rad, s):
 *  - Load bus angles follow from B_LL theta_L = -P_L + B_LG delta_G (P_L = load).
 *  - Rotor swing: M dw/dt = Pm - Pe - D w, d delta/dt = w.
 *  - Governor: T dPm/dt = Pref - K w(t - tau) - Pm, Pm limited.
 * Integration is semi-implicit (symplectic) Euler, so an undamped oscillation
 * keeps its energy. Only integer arithmetic is used.
 */

#include "../stdafx.h"
#include "grid_dynamics.h"

#include <algorithm>

#include "../safeguards.h"

namespace {

static constexpr Fix FIX_LN2 = 726817; ///< ln(2) in fixed point (rounded).
static constexpr Fix PEAK_HYSTERESIS = 16; ///< Reversal (rad/s, raw units) needed to confirm an extremum.
static constexpr Fix PEAK_FLOOR = 64; ///< Peak to peak amplitude (rad/s, raw units) below which oscillations are ignored.
static constexpr Fix PIVOT_EPSILON = FIX_ONE / 1024; ///< Smallest usable pivot (MW per rad) of the network factorisation.
static constexpr int DAMPING_PEAKS = 8; ///< Maximum number of peak to peak amplitudes used for the damping estimate.
static constexpr int GROWTH_PERIODS = 3; ///< Minimum number of periods (times four half cycles) needed before growth is judged.

/**
 * Multiply two fixed point numbers, rounding to nearest.
 * @param a First factor.
 * @param b Second factor, |b| < 2^43.
 * @return The rounded product.
 */
Fix MulR(Fix a, Fix b)
{
	const Fix hi = a >> FIX_FRAC_BITS;
	const Fix lo = a & FIX_FRAC_MASK;
	return hi * b + ((lo * b + FIX_HALF) >> FIX_FRAC_BITS);
}

/**
 * Divide two fixed point numbers, rounding to nearest (halves away from zero).
 * @param a Dividend.
 * @param b Divisor, not zero, |b| < 2^43.
 * @return The rounded quotient.
 */
Fix DivR(Fix a, Fix b)
{
	if (b < 0) {
		a = -a;
		b = -b;
	}
	const Fix q = a / b;
	const Fix t = (a % b) * FIX_ONE;
	const Fix f = t >= 0 ? (t + b / 2) / b : -((-t + b / 2) / b);
	return q * FIX_ONE + f;
}

/** A closed branch of the network. */
struct Edge {
	int a = 0; ///< First bus.
	int b = 0; ///< Second bus.
	Fix s = 0; ///< Susceptance in MW per rad.
};

/**
 * Collect the closed branches of a network state.
 * @param num_buses Number of buses.
 * @param branches All branches.
 * @param after True for the state after the disturbance (tripped branches removed).
 * @return The closed branches with valid buses and positive susceptance.
 */
std::vector<Edge> CollectEdges(int num_buses, std::span<const GridDynBranch> branches, bool after)
{
	std::vector<Edge> edges;
	for (const GridDynBranch &br : branches) {
		if (!br.in_service || (after && br.trip_at_start)) continue;
		if (br.b <= 0 || br.from == br.to) continue;
		if (br.from < 0 || br.to < 0 || br.from >= num_buses || br.to >= num_buses) continue;
		edges.push_back({br.from, br.to, br.b});
	}
	return edges;
}

/**
 * Label the connected components (islands) of a network.
 * @param num_buses Number of buses.
 * @param edges Closed branches.
 * @return Component number of every bus.
 */
std::vector<int> Components(int num_buses, const std::vector<Edge> &edges)
{
	std::vector<std::vector<int>> adj(num_buses);
	for (const Edge &e : edges) {
		adj[e.a].push_back(e.b);
		adj[e.b].push_back(e.a);
	}
	std::vector<int> comp(num_buses, -1);
	std::vector<int> stack;
	int next = 0;
	for (int start = 0; start < num_buses; start++) {
		if (comp[start] >= 0) continue;
		comp[start] = next;
		stack.push_back(start);
		while (!stack.empty()) {
			int v = stack.back();
			stack.pop_back();
			for (int w : adj[v]) {
				if (comp[w] >= 0) continue;
				comp[w] = next;
				stack.push_back(w);
			}
		}
		next++;
	}
	return comp;
}

/** Dense LDL^T factorisation of a symmetric positive definite matrix. */
struct DenseLdl {
	int n = 0; ///< Dimension.
	std::vector<Fix> l; ///< Unit lower triangular factor, row major n x n.
	std::vector<Fix> d; ///< Diagonal factor.
	std::vector<bool> ok; ///< Pivot is usable; unusable pivots give a zero solution component.

	/**
	 * Factorise a matrix.
	 * @param dim Dimension.
	 * @param a Row major dim x dim symmetric matrix.
	 */
	void Factor(int dim, const std::vector<Fix> &a)
	{
		this->n = dim;
		this->l.assign(static_cast<size_t>(dim) * dim, 0);
		this->d.assign(dim, 0);
		this->ok.assign(dim, false);
		std::vector<Fix> ld(dim, 0); // L_jk * d_k of the current row j
		for (int j = 0; j < dim; j++) {
			Fix dj = a[static_cast<size_t>(j) * dim + j];
			for (int k = 0; k < j; k++) {
				ld[k] = MulR(this->L(j, k), this->d[k]);
				dj -= MulR(this->L(j, k), ld[k]);
			}
			this->L(j, j) = FIX_ONE;
			if (dj < PIVOT_EPSILON) continue; // singular direction: leave the column empty
			this->d[j] = dj;
			this->ok[j] = true;
			for (int i = j + 1; i < dim; i++) {
				Fix s = a[static_cast<size_t>(i) * dim + j];
				for (int k = 0; k < j; k++) s -= MulR(this->L(i, k), ld[k]);
				this->L(i, j) = DivR(s, dj);
			}
		}
	}

	/**
	 * Solve L D L^T x = rhs in place.
	 * @param x Right hand side on input, solution on output.
	 */
	void Solve(std::vector<Fix> &x) const
	{
		for (int i = 0; i < this->n; i++) {
			Fix s = x[i];
			for (int k = 0; k < i; k++) s -= MulR(this->L(i, k), x[k]);
			x[i] = s;
		}
		for (int i = 0; i < this->n; i++) x[i] = this->ok[i] ? DivR(x[i], this->d[i]) : 0;
		for (int i = this->n - 1; i >= 0; i--) {
			Fix s = x[i];
			for (int k = i + 1; k < this->n; k++) s -= MulR(this->L(k, i), x[k]);
			x[i] = s;
		}
	}

	/**
	 * Access an element of the lower factor.
	 * @param i Row.
	 * @param j Column.
	 * @return Reference to the element.
	 */
	Fix &L(int i, int j)
	{
		return this->l[static_cast<size_t>(i) * this->n + j];
	}

	/**
	 * Read an element of the lower factor.
	 * @param i Row.
	 * @param j Column.
	 * @return The element.
	 */
	Fix L(int i, int j) const
	{
		return this->l[static_cast<size_t>(i) * this->n + j];
	}
};

/** Elimination of the unknown bus angles given the angles of the fixed buses. */
struct Reduction {
	std::vector<int> unk_of_bus; ///< Index of the bus among the unknowns, or -1.
	std::vector<int> bus_of_unk; ///< Bus of every unknown.
	std::vector<std::vector<std::pair<int, Fix>>> coupling; ///< Per unknown: fixed neighbour bus and susceptance.
	DenseLdl ldl; ///< Factorised reduced susceptance matrix.

	/**
	 * Build and factorise the reduced matrix.
	 * @param num_buses Number of buses.
	 * @param edges Closed branches.
	 * @param unknown Per bus: its angle is solved for. Every unknown must be connected to a known bus.
	 */
	void Build(int num_buses, const std::vector<Edge> &edges, const std::vector<bool> &unknown)
	{
		this->unk_of_bus.assign(num_buses, -1);
		this->bus_of_unk.clear();
		for (int bus = 0; bus < num_buses; bus++) {
			if (!unknown[bus]) continue;
			this->unk_of_bus[bus] = static_cast<int>(this->bus_of_unk.size());
			this->bus_of_unk.push_back(bus);
		}
		const int n = static_cast<int>(this->bus_of_unk.size());
		this->coupling.assign(n, {});
		std::vector<Fix> a(static_cast<size_t>(n) * n, 0);
		for (const Edge &e : edges) {
			const int ua = this->unk_of_bus[e.a];
			const int ub = this->unk_of_bus[e.b];
			if (ua >= 0) a[static_cast<size_t>(ua) * n + ua] += e.s;
			if (ub >= 0) a[static_cast<size_t>(ub) * n + ub] += e.s;
			if (ua >= 0 && ub >= 0) {
				a[static_cast<size_t>(ua) * n + ub] -= e.s;
				a[static_cast<size_t>(ub) * n + ua] -= e.s;
			} else if (ua >= 0) {
				this->coupling[ua].emplace_back(e.b, e.s);
			} else if (ub >= 0) {
				this->coupling[ub].emplace_back(e.a, e.s);
			}
		}
		this->ldl.Factor(n, a);
	}

	/**
	 * Solve the angles of the unknown buses.
	 * @param theta Per bus angle; read for known buses, written for unknown buses.
	 * @param inj Per bus net injection in MW (generation minus load).
	 */
	void Solve(std::vector<Fix> &theta, const std::vector<Fix> &inj) const
	{
		const size_t n = this->bus_of_unk.size();
		std::vector<Fix> x(n);
		for (size_t u = 0; u < n; u++) {
			Fix s = inj[this->bus_of_unk[u]];
			for (const auto &[bus, b] : this->coupling[u]) s += MulR(b, theta[bus]);
			x[u] = s;
		}
		this->ldl.Solve(x);
		for (size_t u = 0; u < n; u++) theta[this->bus_of_unk[u]] = x[u];
	}
};

/**
 * Electrical power flowing out of a bus into the network.
 * @param adj Per bus list of (neighbour, susceptance).
 * @param theta Bus angles.
 * @param bus The bus.
 * @return Sum of b * (theta_bus - theta_other) in MW.
 */
Fix NetworkOutflow(const std::vector<std::vector<std::pair<int, Fix>>> &adj, const std::vector<Fix> &theta, int bus)
{
	Fix p = 0;
	for (const auto &[other, b] : adj[bus]) p += MulR(b, theta[bus] - theta[other]);
	return p;
}

/**
 * Build the per bus adjacency list of closed branches.
 * @param num_buses Number of buses.
 * @param edges Closed branches.
 * @return Per bus list of (neighbour, susceptance).
 */
std::vector<std::vector<std::pair<int, Fix>>> Adjacency(int num_buses, const std::vector<Edge> &edges)
{
	std::vector<std::vector<std::pair<int, Fix>>> adj(num_buses);
	for (const Edge &e : edges) {
		adj[e.a].emplace_back(e.b, e.s);
		adj[e.b].emplace_back(e.a, e.s);
	}
	return adj;
}

/** Detects the extrema of a signal with hysteresis. */
struct PeakTracker {
	int dir = 0; ///< Current direction: +1 rising, -1 falling, 0 unknown.
	Fix start = 0; ///< First value seen.
	Fix run = 0; ///< Running extremum in the current direction.
	bool started = false; ///< A value has been seen.
	std::vector<Fix> ext; ///< Confirmed extrema.

	/**
	 * Feed the next sample.
	 * @param v Sample value.
	 */
	void Add(Fix v)
	{
		if (!this->started) {
			this->started = true;
			this->start = v;
			this->run = v;
			return;
		}
		if (this->dir == 0) {
			if (v > this->start + PEAK_HYSTERESIS) {
				this->dir = 1;
				this->run = v;
			} else if (v < this->start - PEAK_HYSTERESIS) {
				this->dir = -1;
				this->run = v;
			}
			return;
		}
		if (this->dir > 0) {
			if (v > this->run) {
				this->run = v;
			} else if (v < this->run - PEAK_HYSTERESIS) {
				this->ext.push_back(this->run);
				this->dir = -1;
				this->run = v;
			}
		} else {
			if (v < this->run) {
				this->run = v;
			} else if (v > this->run + PEAK_HYSTERESIS) {
				this->ext.push_back(this->run);
				this->dir = 1;
				this->run = v;
			}
		}
	}

	/**
	 * Peak to peak amplitudes of successive half cycles.
	 * @return Amplitudes in raw rad/s.
	 */
	std::vector<Fix> PeakToPeak() const
	{
		std::vector<Fix> pp;
		for (size_t k = 1; k < this->ext.size(); k++) pp.push_back(FixAbs(this->ext[k] - this->ext[k - 1]));
		return pp;
	}
};

/**
 * Damping ratio from successive half cycle amplitudes (logarithmic decrement).
 * @param pp Peak to peak amplitudes of successive half cycles.
 * @param[out] zeta Damping ratio estimate.
 * @return True if enough oscillation was present for an estimate.
 */
bool EstimateDamping(const std::vector<Fix> &pp, Fix &zeta)
{
	size_t m = 0;
	while (m < pp.size() && m < static_cast<size_t>(DAMPING_PEAKS) && pp[m] >= PEAK_FLOOR) m++;
	if (m < 2) return false;
	/* Per half cycle: pp_{k+1} / pp_k = exp(-pi zeta / sqrt(1 - zeta^2)). */
	const Fix delta = DivR(GridDynFixLn(DivR(pp[0], pp[m - 1])), FixFromInt(static_cast<int64_t>(m) - 1));
	zeta = DivR(delta, FixSqrt(MulR(FIX_PI, FIX_PI) + MulR(delta, delta)));
	return true;
}

/**
 * Detect a growing oscillation: the envelope at the end of the run is more than twice the envelope after the first transient.
 * A late envelope below 1/32 of the first swing is rounding noise of the fixed point solution after a decayed
 * transient (seen as false collapses of well damped single machine islands), not growth.
 * @param pp Peak to peak amplitudes of successive half cycles.
 * @return True if the oscillation grows.
 */
bool IsGrowing(const std::vector<Fix> &pp)
{
	/* Compare the oscillation envelope late in the run with the envelope after the first transient.
	 * Two modes beating against each other make the amplitude rise and fall for a few periods;
	 * a real instability keeps growing, so require the late amplitude to be clearly larger. */
	const size_t n = pp.size();
	if (n < 4 * GROWTH_PERIODS) return false;
	Fix early = 0, late = 0;
	for (size_t k = n / 4; k < n / 2; k++) early = std::max(early, pp[k]);
	for (size_t k = 3 * n / 4; k < n; k++) late = std::max(late, pp[k]);
	if (late < PEAK_FLOOR || late < pp[0] / 32) return false;
	return late > 2 * early;
}

} // namespace

/**
 * Natural logarithm in fixed point.
 * @param x Positive fixed point value.
 * @return ln(x) in fixed point; 0 for non positive input.
 */
Fix GridDynFixLn(Fix x)
{
	if (x <= 0) return 0;
	int k = 0;
	while (x >= 2 * FIX_ONE) {
		x >>= 1;
		k++;
	}
	while (x < FIX_ONE) {
		x <<= 1;
		k--;
	}
	/* ln(x) = 2 atanh(z) with z = (x - 1) / (x + 1) in [0, 1/3). */
	const Fix z = DivR(x - FIX_ONE, x + FIX_ONE);
	const Fix z2 = MulR(z, z);
	Fix term = z;
	Fix sum = 0;
	for (int i = 1; term != 0; i += 2) {
		sum += term / i;
		term = MulR(term, z2);
	}
	return 2 * sum + k * FIX_LN2;
}

/**
 * Simulate the frequency and swing dynamics after a disturbance.
 *
 * The initial state is the steady state of the network before the
 * disturbance: rotor angles come from a DC load flow with the dispatch
 * #GridDynMachine::Pm0 and \a load_before on the closed branches (any
 * imbalance of an island is shared by its rotors in proportion to inertia),
 * and the electrical power is calibrated so this state is an exact
 * equilibrium in fixed point. At t = 0 the loads change to \a load_after and
 * branches marked GridDynBranch::trip_at_start open. Load buses that are not
 * connected to any machine after the disturbance are disconnected; their load
 * is lost.
 *
 * The governor limits are widened to contain Pm0, so a consistent steady state
 * never jumps at the first step.
 *
 * The semi-implicit Euler step is only stable for swings faster than 2 / h
 * rad/s. Short lines of low reactance between machines of small inertia swing
 * faster than that, so when a bound of the fastest swing (from the
 * susceptance at each machine bus and its inertia, with two rotors on the
 * line) exceeds 1.5 / h, every step is split into as many equal sub-steps as
 * needed (at most #GRID_DYN_MAX_SUBSTEPS). Without stiff lines there is one
 * sub-step and the result is unchanged.
 *
 * @param num_buses Number of buses.
 * @param branches Network branches.
 * @param machines Machines; those on an invalid bus are ignored.
 * @param load_before Per bus load (MW) of the initial steady state; missing entries are zero.
 * @param load_after Per bus load (MW) after the disturbance; missing entries are zero.
 * @param cfg Simulation settings.
 * @return The simulation result.
 */
GridDynResult GridSimulateDynamics(int num_buses, std::span<const GridDynBranch> branches, std::span<const GridDynMachine> machines,
		std::span<const Fix> load_before, std::span<const Fix> load_after, const GridDynConfig &cfg)
{
	GridDynResult res;
	const int nb = std::max(num_buses, 0);
	const int nm = static_cast<int>(machines.size());
	const Fix h = std::max<Fix>(cfg.h, 1);
	const int record_every = std::max(cfg.record_every, 1);

	res.max_abs_w.assign(nm, 0);
	res.max_angle_dev.assign(nb, 0);
	if (cfg.record_machines) res.machine_w.assign(nm, {});

	/* Rotors: one per bus holding machines. */
	std::vector<int> rotor_of_bus(nb, -1);
	std::vector<int> rotor_bus;
	std::vector<int> rotor_of_machine(nm, -1);
	std::vector<Fix> rotor_m, rotor_d, rotor_pm0;
	for (int i = 0; i < nm; i++) {
		const GridDynMachine &mc = machines[i];
		if (mc.bus < 0 || mc.bus >= nb) continue;
		int r = rotor_of_bus[mc.bus];
		if (r < 0) {
			r = static_cast<int>(rotor_bus.size());
			rotor_of_bus[mc.bus] = r;
			rotor_bus.push_back(mc.bus);
			rotor_m.push_back(0);
			rotor_d.push_back(0);
			rotor_pm0.push_back(0);
		}
		rotor_of_machine[i] = r;
		rotor_m[r] += std::max<Fix>(mc.M, 0);
		rotor_d[r] += std::max<Fix>(mc.D, 0);
		rotor_pm0[r] += mc.Pm0;
	}
	const int nr = static_cast<int>(rotor_bus.size());
	Fix m_total = 0;
	for (int r = 0; r < nr; r++) {
		if (rotor_m[r] <= 0) rotor_m[r] = FIX_ONE; // guard against division by zero
		m_total += rotor_m[r];
	}
	if (m_total > 0 && cfg.load_damping > 0) {
		for (int r = 0; r < nr; r++) rotor_d[r] += DivR(MulR(cfg.load_damping, rotor_m[r]), m_total);
	}

	std::vector<Fix> lb(nb, 0), la(nb, 0);
	for (int bus = 0; bus < nb; bus++) {
		if (static_cast<size_t>(bus) < load_before.size()) lb[bus] = load_before[bus];
		if (static_cast<size_t>(bus) < load_after.size()) la[bus] = load_after[bus];
	}

	/* Initial steady state: DC load flow per island with one reference rotor. */
	const std::vector<Edge> edges_before = CollectEdges(nb, branches, false);
	const std::vector<int> comp_before = Components(nb, edges_before);
	std::vector<int> ref_of_comp(nb, -1);
	std::vector<Fix> comp_imbalance(nb, 0), comp_m(nb, 0);
	for (int r = 0; r < nr; r++) {
		const int c = comp_before[rotor_bus[r]];
		if (ref_of_comp[c] < 0) ref_of_comp[c] = rotor_bus[r];
		comp_imbalance[c] += rotor_pm0[r];
		comp_m[c] += rotor_m[r];
	}
	for (int bus = 0; bus < nb; bus++) {
		if (ref_of_comp[comp_before[bus]] >= 0) comp_imbalance[comp_before[bus]] -= lb[bus];
	}
	std::vector<Fix> share(nr, 0); // part of the island imbalance taken by each rotor
	std::vector<bool> unknown(nb, false);
	std::vector<Fix> inj(nb, 0);
	for (int bus = 0; bus < nb; bus++) {
		const int c = comp_before[bus];
		if (ref_of_comp[c] < 0) continue;
		unknown[bus] = ref_of_comp[c] != bus;
		inj[bus] = -lb[bus];
	}
	for (int r = 0; r < nr; r++) {
		const int c = comp_before[rotor_bus[r]];
		share[r] = DivR(MulR(comp_imbalance[c], rotor_m[r]), comp_m[c]);
		inj[rotor_bus[r]] += rotor_pm0[r] - share[r];
	}
	std::vector<Fix> theta(nb, 0);
	{
		Reduction init;
		init.Build(nb, edges_before, unknown);
		init.Solve(theta, inj);
	}
	std::vector<Fix> delta(nr), w(nr, 0);
	for (int r = 0; r < nr; r++) delta[r] = theta[rotor_bus[r]];

	/* Calibrate the electrical power so the initial state is an exact equilibrium. */
	std::vector<Fix> pe_corr(nr, 0);
	std::vector<Fix> theta_ref(nb, 0); // pre-disturbance angles relative to the centre of inertia
	{
		const auto adj = Adjacency(nb, edges_before);
		std::fill(unknown.begin(), unknown.end(), false);
		for (int bus = 0; bus < nb; bus++) unknown[bus] = rotor_of_bus[bus] < 0 && ref_of_comp[comp_before[bus]] >= 0;
		Reduction before;
		before.Build(nb, edges_before, unknown);
		std::fill(theta.begin(), theta.end(), 0);
		for (int r = 0; r < nr; r++) theta[rotor_bus[r]] = delta[r];
		for (int bus = 0; bus < nb; bus++) inj[bus] = -lb[bus];
		before.Solve(theta, inj);
		for (int r = 0; r < nr; r++) {
			const Fix pe = NetworkOutflow(adj, theta, rotor_bus[r]) + lb[rotor_bus[r]];
			pe_corr[r] = rotor_pm0[r] - share[r] - pe;
		}
		Fix coi = 0;
		for (int r = 0; r < nr; r++) coi += MulR(rotor_m[r], delta[r]);
		if (m_total > 0) coi = DivR(coi, m_total);
		for (int bus = 0; bus < nb; bus++) theta_ref[bus] = theta[bus] - coi;
	}

	/* Disturbance: initial angle offsets, new topology and loads. */
	for (int i = 0; i < nm && static_cast<size_t>(i) < cfg.machine_angle_offset.size(); i++) {
		if (rotor_of_machine[i] >= 0) delta[rotor_of_machine[i]] += cfg.machine_angle_offset[i];
	}
	const std::vector<Edge> edges = CollectEdges(nb, branches, true);
	const auto adj = Adjacency(nb, edges);
	const std::vector<int> comp = Components(nb, edges);
	std::vector<bool> comp_has_rotor(nb, false);
	for (int r = 0; r < nr; r++) comp_has_rotor[comp[rotor_bus[r]]] = true;
	std::vector<bool> energised(nb, false);
	for (int bus = 0; bus < nb; bus++) {
		energised[bus] = comp_has_rotor[comp[bus]];
		unknown[bus] = energised[bus] && rotor_of_bus[bus] < 0;
	}
	Reduction red;
	red.Build(nb, edges, unknown);

	/* Sub-steps for stiff networks: omega^2 <= 2 * (sum of the susceptances at the rotor bus) / M, and omega * h must stay below 1.5. */
	int substeps = 1;
	if (nr >= 2) {
		std::vector<Fix> bsum(nb, 0);
		for (const Edge &e : edges) {
			bsum[e.a] += e.s;
			bsum[e.b] += e.s;
		}
		Fix w2max = 0;
		for (int r = 0; r < nr; r++) w2max = std::max(w2max, DivR(2 * bsum[rotor_bus[r]], rotor_m[r]));
		/* (omega h)^2 against 1.5^2 = 2.25 per sub-step. */
		const Fix wh2 = MulR(MulR(w2max, h), h);
		while (substeps < GRID_DYN_MAX_SUBSTEPS && wh2 > FixFromRatio(225, 100) * substeps * substeps) substeps++;
	}
	const Fix hs = h / substeps;

	/* Machine states. */
	std::vector<Fix> pm(nm, 0), pm_lo(nm, 0), pm_hi(nm, 0);
	std::vector<std::vector<Fix>> hist(nm);
	std::vector<int> hist_pos(nm, 0);
	for (int i = 0; i < nm; i++) {
		const GridDynMachine &mc = machines[i];
		pm[i] = mc.Pm0;
		pm_lo[i] = std::min<Fix>(0, mc.Pm0);
		pm_hi[i] = std::max(mc.Pmax, mc.Pm0);
		hist[i].assign(std::max(mc.delay_steps, 0) * substeps + 1, 0);
	}

	std::vector<PeakTracker> trackers(nr >= 2 ? nr + 1 : 1);
	std::vector<Fix> load(nb, 0);
	std::vector<Fix> rotor_pm(nr, 0);

	auto coi_of = [&](const std::vector<Fix> &v) -> Fix {
		if (m_total <= 0) return 0;
		Fix s = 0;
		for (int r = 0; r < nr; r++) s += MulR(rotor_m[r], v[r]);
		return DivR(s, m_total);
	};
	auto record = [&](Fix w_coi) {
		res.coi_freq_dev.push_back(DivR(w_coi, FIX_TWO_PI));
		if (!cfg.record_machines) return;
		for (int i = 0; i < nm; i++) res.machine_w[i].push_back(rotor_of_machine[i] >= 0 ? w[rotor_of_machine[i]] : 0);
	};

	Fix w_coi = 0;
	record(w_coi);
	int step = 0;
	bool over = false;
	for (; step < cfg.steps && !over; step++) {
		for (int sub = 0; sub < substeps && !over; sub++) {
			/* Loads including fast frequency response, using the present speed. */
			load = la;
			for (const GridDynFfr &f : cfg.ffr) {
				if (f.bus < 0 || f.bus >= nb) continue;
				const Fix lim = FixAbs(f.limit);
				load[f.bus] -= std::clamp<Fix>(-MulR(f.R, w_coi), -lim, lim);
			}

			/* Network: eliminate the load bus angles. */
			for (int bus = 0; bus < nb; bus++) {
				theta[bus] = 0;
				inj[bus] = -load[bus];
			}
			for (int r = 0; r < nr; r++) theta[rotor_bus[r]] = delta[r];
			red.Solve(theta, inj);

			const Fix delta_coi = coi_of(delta);
			for (int bus = 0; bus < nb; bus++) {
				if (!energised[bus]) continue;
				res.max_angle_dev[bus] = std::max(res.max_angle_dev[bus], FixAbs(theta[bus] - delta_coi - theta_ref[bus]));
			}

			/* Swing equation, semi-implicit Euler. */
			std::fill(rotor_pm.begin(), rotor_pm.end(), 0);
			for (int i = 0; i < nm; i++) {
				if (rotor_of_machine[i] >= 0) rotor_pm[rotor_of_machine[i]] += pm[i];
			}
			for (int r = 0; r < nr; r++) {
				const int bus = rotor_bus[r];
				const Fix pe = NetworkOutflow(adj, theta, bus) + load[bus] + pe_corr[r];
				w[r] = DivR(MulR(rotor_m[r], w[r]) + MulR(hs, rotor_pm[r] - pe), rotor_m[r] + MulR(hs, rotor_d[r]));
				delta[r] += MulR(hs, w[r]);
			}

			/* Governors with dead time and lag (backward Euler on the lag). */
			for (int i = 0; i < nm; i++) {
				const int r = rotor_of_machine[i];
				if (r < 0) continue;
				const GridDynMachine &mc = machines[i];
				std::vector<Fix> &buf = hist[i];
				const int size = static_cast<int>(buf.size());
				buf[hist_pos[i]] = w[r];
				hist_pos[i] = (hist_pos[i] + 1) % size;
				const Fix w_delayed = buf[hist_pos[i]]; // oldest entry: delay_steps steps ago
				const Fix target = mc.Pref - MulR(mc.K, w_delayed);
				const Fix p = mc.T > 0 ? pm[i] + DivR(MulR(hs, target - pm[i]), mc.T + hs) : target;
				pm[i] = std::clamp(p, pm_lo[i], pm_hi[i]);
				res.max_abs_w[i] = std::max(res.max_abs_w[i], FixAbs(w[r]));
			}

			/* Monitoring. */
			w_coi = coi_of(w);
			const Fix hz = DivR(w_coi, FIX_TWO_PI);
			res.nadir = std::min(res.nadir, hz);
			res.zenith = std::max(res.zenith, hz);
			res.final_dev = hz;
			trackers[0].Add(w_coi);
			if (nr >= 2) {
				for (int r = 0; r < nr; r++) trackers[r + 1].Add(w[r] - w_coi);
			}

			for (int r = 0; r < nr; r++) over |= FixAbs(w[r]) > cfg.w_limit;
		}
		if ((step + 1) % record_every == 0) record(w_coi);
		if (over) res.unstable = true;
	}
	res.steps_done = step;

	/* Oscillation analysis: dominant signal gives the damping estimate. */
	Fix best_amplitude = 0;
	for (const PeakTracker &t : trackers) {
		const std::vector<Fix> pp = t.PeakToPeak();
		if (IsGrowing(pp)) res.unstable = true;
		if (pp.empty() || pp[0] < PEAK_FLOOR) continue;
		const Fix amplitude = *std::max_element(pp.begin(), pp.end());
		Fix zeta = 0;
		if (amplitude > best_amplitude && EstimateDamping(pp, zeta)) {
			best_amplitude = amplitude;
			res.damping_ratio_estimate = zeta;
		}
	}
	if (res.damping_ratio_estimate < -FIX_ONE / 100) res.unstable = true;
	return res;
}
