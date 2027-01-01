/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_flow.h Pure, deterministic DC power flow and cascading failure simulation.
 *
 * Nothing in here touches game state; all inputs are plain containers so the
 * code can be unit tested. All arithmetic is done with the fixed point
 * helpers of grid_fixed.h, so results are bit identical on every platform.
 *
 * Units: power in MW, angles in radians, susceptances in MW per radian.
 */

#ifndef GRID_FLOW_H
#define GRID_FLOW_H

#include "grid_fixed.h"

/** A branch (line, transformer) between two buses for the DC power flow. */
struct GridFlowBranch {
	uint32_t from = 0; ///< Bus at the 'from' end.
	uint32_t to = 0; ///< Bus at the 'to' end.
	Fix susceptance = 0; ///< Susceptance in MW per radian, must be positive.
	Fix phase_shift = 0; ///< Phase shift in radians; flow = susceptance * (theta_from - theta_to - phase_shift).
	Fix rating = 0; ///< Thermal limit in MW.
	bool in_service = false; ///< Whether the branch is in service (closed).
};

std::vector<std::vector<uint32_t>> GridFindIslands(uint32_t num_buses, std::span<const GridFlowBranch> branches);

/**
 * DC power flow solver for one island.
 *
 * The reduced susceptance matrix (slack row and column removed) is factorized
 * once with #Factorize; after that #Solve can be called any number of times
 * with different injections, as long as the topology stays the same.
 */
class GridFlowSolver {
public:
	bool Factorize(const std::vector<uint32_t> &island_buses, std::span<const GridFlowBranch> branches, uint32_t slack_bus);
	void Solve(std::span<const Fix> injections_mw, std::vector<Fix> &theta) const;

	/**
	 * Whether the last call to #Factorize succeeded.
	 * @return True when #Solve may be used.
	 */
	bool IsValid() const { return this->valid; }

private:
	/** Compact copy of an in-service branch inside the island. */
	struct Branch {
		uint32_t from = 0; ///< Global 'from' bus.
		uint32_t to = 0; ///< Global 'to' bus.
		Fix susceptance = 0; ///< Susceptance in MW/rad.
		Fix phase_shift = 0; ///< Phase shift in rad.
	};

	void SolveReduced(std::vector<Fix> &x) const;
	bool Residuals(const std::vector<Fix> &rhs, const std::vector<Fix> &theta, int scale, std::vector<Fix> &residual) const;

	bool valid = false; ///< Whether the factorization is usable.
	uint32_t slack = 0; ///< Global index of the slack bus.
	std::vector<uint32_t> buses; ///< Global indices of the island buses (ascending), slack included.
	std::vector<uint32_t> reduced_bus; ///< Global bus of every reduced matrix row.
	std::vector<int32_t> reduced_index; ///< Global bus -> reduced row, -1 for slack / foreign buses.
	std::vector<Branch> island_branches; ///< In-service branches inside the island.
	uint32_t size = 0; ///< Dimension of the reduced matrix.
	std::vector<Fix> lu; ///< Dense row-major LU factors: elimination factors below, U on and above the diagonal.
};

Fix GridBranchFlow(const GridFlowBranch &b, std::span<const Fix> theta);

/** Load and generation of one bus for the cascade simulation. */
struct GridCascadeBus {
	Fix load = 0; ///< Demand in MW.
	Fix gen_capacity = 0; ///< Available generation in MW.
};

/** Result of #GridRunCascade. All vectors are indexed by global bus or branch index. */
struct GridCascadeResult {
	std::vector<Fix> served_load; ///< Served demand per bus, MW.
	std::vector<Fix> generation; ///< Generation per bus, MW.
	std::vector<Fix> flows; ///< Flow per branch in MW ('from' to 'to'), 0 when out of service.
	std::vector<uint32_t> trip_order; ///< Branch indices in the order they tripped.
	uint32_t rounds = 0; ///< Number of rounds in which at least one branch tripped.
};

uint32_t GridDispatchIsland(std::span<const GridCascadeBus> buses, const std::vector<uint32_t> &island, std::vector<Fix> &served_load, std::vector<Fix> &generation);

GridCascadeResult GridRunCascade(std::span<const GridCascadeBus> buses, std::vector<GridFlowBranch> branches, Fix trip_ratio, uint32_t max_rounds);

#endif /* GRID_FLOW_H */
