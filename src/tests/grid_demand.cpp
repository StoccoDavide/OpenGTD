/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_demand.cpp Test the demand by era, the industry production drift, the carbon price and the regulator formula. */

#include "../stdafx.h"

#include "../3rdparty/catch2/catch.hpp"

#include "../grid/grid_type.h"
#include "../grid/grid_demand.h"
#include "../grid/grid_carbon.h"
#include "../grid/grid_plant_types.h"
#include "../grid/grid_prices.h"
#include "../grid/grid_sim.h"
#include "../grid/grid_interconnector.h"

#include "../safeguards.h"

/** The calibrated demand curve of the original game (permille of the peak). */
static const uint16_t _original_curve[GRID_HOURS_PER_DAY] = {
	600, 560, 540, 530, 540, 600, 720, 850, 900, 880, 860, 850,
	850, 840, 830, 840, 880, 950, 1000, 980, 920, 820, 720, 650,
};

TEST_CASE("GridDemand - 1950 to January 1955 reproduce the original curve exactly", "[grid]")
{
	for (int32_t year : { 1900, 1950, 1953, 1954, 1955 }) {
		for (uint month = 0; month < (year == 1955 ? 1u : 12u); month++) {
			for (uint climate = 0; climate < GRID_DEMAND_CLIMATES; climate++) {
				for (uint hour = 0; hour < GRID_HOURS_PER_DAY; hour++) {
					CHECK(GridDemandCurveAt(year, month, hour, climate) == FixFromRatio(_original_curve[hour], 1000));
				}
			}
		}
		CHECK(GridIndustryEraFactor(year, 0) == 1000);
	}
}

TEST_CASE("GridDemand - demand per inhabitant grows by era", "[grid]")
{
	Fix previous = 0;
	for (int32_t year : { 1950, 1970, 1990, 2020, 2050 }) {
		Fix peak = GridDemandDailyPeakAt(year, 0, 0);
		CHECK(peak > previous);
		previous = peak;
	}
	/* Daily energy per inhabitant 2020 vs 1950. */
	Fix e1950 = 0, e2020 = 0;
	for (uint h = 0; h < GRID_HOURS_PER_DAY; h++) {
		e1950 += GridDemandCurveAt(1950, 6, h, 0);
		e2020 += GridDemandCurveAt(2020, 6, h, 0);
	}
	CHECK(e2020 > e1950 * 2);
	/* Interpolation by month is monotonous between two nodes. */
	for (uint month = 1; month < 12; month++) {
		CHECK(GridDemandComponentWeight(GridDemandComponent::Appliances, 1965, month) >= GridDemandComponentWeight(GridDemandComponent::Appliances, 1965, month - 1));
	}
}

TEST_CASE("GridDemand - seasons and the peak hour", "[grid]")
{
	uint hour;
	GridDemandDailyPeakAt(1950, 0, 0, &hour);
	CHECK(hour == 18); // lighting: evening peak
	GridDemandDailyPeakAt(2050, 0, 0, &hour);
	CHECK(hour == 20); // electric vehicles move the winter peak later
	GridDemandDailyPeakAt(2050, 6, 2, &hour);
	CHECK(hour >= 13);
	CHECK(hour <= 16); // air conditioning: afternoon peak in a hot summer
	/* Electric heating: winter above summer from the 1970s in a temperate climate. */
	CHECK(GridDemandDailyPeakAt(1980, 0, 0) > GridDemandDailyPeakAt(1980, 6, 0));
	/* A sub-arctic winter needs more than a temperate one. */
	CHECK(GridDemandDailyPeakAt(1980, 0, 1) > GridDemandDailyPeakAt(1980, 0, 0));
}

TEST_CASE("GridDemand - industry production drift", "[grid]")
{
	/* Reliably supplied: up 2.5% per month up to 200%. */
	CHECK(GridIndustryNextFactor(1000, 1000) == 1025);
	CHECK(GridIndustryNextFactor(1000, 980) == 1025);
	CHECK(GridIndustryNextFactor(GRID_INDUSTRY_FACTOR_MAX, 1000) == GRID_INDUSTRY_FACTOR_MAX);
	/* Partly supplied: steady. */
	CHECK(GridIndustryNextFactor(1200, 900) == 1200);
	/* Badly supplied: down 2%; unconnected: down 0.5%; never below 50%. */
	CHECK(GridIndustryNextFactor(1000, 500) == 980);
	CHECK(GridIndustryNextFactor(1000, -1) == 995);
	CHECK(GridIndustryNextFactor(GRID_INDUSTRY_FACTOR_MIN, -1) == GRID_INDUSTRY_FACTOR_MIN);
	/* 40 supplied months double the production. */
	uint16_t f = 1000;
	for (int i = 0; i < 40; i++) f = GridIndustryNextFactor(f, 1000);
	CHECK(f == 2000);
	/* Original industry types: power stations have no demand, a steel mill uses more than a farm. */
	CHECK(GridIndustryTypeDemand(1) == 0);
	CHECK(GridIndustryTypeDemand(8) > GridIndustryTypeDemand(9));
}

TEST_CASE("GridCarbon - intensity and carbon price", "[grid]")
{
	/* Per technology from the plant table (the map power stations burn coal). */
	CHECK(GridPlantTypeCO2PerMWh(GridPlantType::IndustryThermal) == FixFromRatio(950, 1000));
	CHECK(GridPlantTypeCO2PerMWh(GridPlantType::Coal) == FixFromRatio(950, 1000));
	CHECK(GridPlantTypeCO2PerMWh(GridPlantType::Wind) == 0);
	CHECK(GridPlantTypeCO2PerMWh(GridPlantType::Solar) == 0);
	CHECK(GridPlantTypeCO2PerMWh(GridPlantType::Battery) == 0);
	CHECK(GridPlantTypeCO2PerMWh(GridPlantType::Hydro) == 0);
	CHECK(GridPlantTypeCO2PerMWh(GridPlantType::Nuclear) == 0);
	CHECK(GridPlantTypeCO2PerMWh(GridPlantType::PumpedHydro) == 0);
	CHECK(GridPlantTypeCO2PerMWh(GridPlantType::GasCCGT) < GridPlantTypeCO2PerMWh(GridPlantType::GasOCGT));
	CHECK(GridPlantTypeCO2PerMWh(GridPlantType::GasOCGT) < GridPlantTypeCO2PerMWh(GridPlantType::Oil));
	CHECK(GridPlantTypeCO2PerMWh(GridPlantType::Oil) < GridPlantTypeCO2PerMWh(GridPlantType::Coal));
	/* Batteries and pumped hydro are storage. */
	CHECK(GridPlantIsStorage(GridPlantKind::Battery));
	CHECK(GridPlantIsStorage(GetGridPlantTypeInfo(GridPlantType::PumpedHydro).kind));
	CHECK_FALSE(GridPlantIsStorage(GridPlantKind::Thermal));
	CHECK_FALSE(GridPlantIsStorage(GetGridPlantTypeInfo(GridPlantType::Hydro).kind));

	CHECK(GridCarbonPricePermille(1950, 0) == 0);
	CHECK(GridCarbonPricePermille(2004, 11) == 0);
	CHECK(GridCarbonPricePermille(2005, 0) > 0);
	CHECK(GridCarbonPricePermille(2030, 0) > GridCarbonPricePermille(2018, 0));
	CHECK(GridCarbonPricePermille(2100, 0) == GridCarbonPricePermille(2050, 0));

	/* Targets tighten. */
	for (uint i = 1; GridCarbonTargetAt(i) != nullptr; i++) {
		CHECK(GridCarbonTargetAt(i)->intensity < GridCarbonTargetAt(i - 1)->intensity);
		CHECK(GridCarbonTargetAt(i)->announce >= GridCarbonTargetAt(i - 1)->announce);
	}
}

TEST_CASE("GridRegulator - fines, bonuses and standards", "[grid]")
{
	/* DECISIONS 86: the standard is a yearly budget of energy not supplied (customer minutes lost times
	 * the demand), judged over a rolling 12 months; only the energy beyond the budget is fined, per MWh.
	 * The rules before (a monthly standard, fines as a share of the revenue per multiple of the standard
	 * and per event) fined a grid at 99.7 to 100 % reliability in 12 of 15 years (assessment 2). */
	GridRegulatorInput in;
	in.revenue = FixFromInt(10000);
	in.year_demand = FixFromInt(525600); // a budget of 1 MWh per allowed minute
	in.saidi_target = 60;
	in.events_allowed = 2;
	in.fine_price = FixFromInt(100);
	/* A perfect year: the full bonus of 3 %. */
	CHECK(GridRegulatorAmount(in) == -FixFromInt(300));
	/* Half the budget used earlier: half the bonus. */
	in.ens_before = FixFromInt(30);
	CHECK(GridRegulatorAmount(in) == -FixFromInt(150));
	/* Energy not supplied within what is left of the budget: neither fine nor bonus. */
	in.ens_month = FixFromInt(30);
	CHECK(GridRegulatorAmount(in) == 0);
	/* Beyond the budget: only the excess is fined, per MWh. */
	in.ens_month = FixFromInt(40);
	CHECK(GridRegulatorAmount(in) == FixFromInt(1000));
	/* Too many frequency events in 12 months: all energy not supplied this month is fined. */
	in.events = 3;
	CHECK(GridRegulatorAmount(in) == FixFromInt(4000));
	/* ... and there is no bonus for a clean month. */
	in.ens_month = 0;
	CHECK(GridRegulatorAmount(in) == 0);
	/* The fine of a month is at most half the revenue. */
	in.events = 0;
	in.ens_month = FixFromInt(100000);
	CHECK(GridRegulatorAmount(in) == FixFromInt(5000));
	/* No revenue, nothing to pay. */
	in.revenue = 0;
	CHECK(GridRegulatorAmount(in) == 0);

	/* Price cap: the excess over the cap is clawed back with a 20% surcharge; nothing at or below it. */
	const Fix revenue = FixFromInt(10000);
	CHECK(GridRegulatorPriceCapAmount(revenue, 150, 200) == 0);
	CHECK(GridRegulatorPriceCapAmount(revenue, 200, 200) == 0);
	CHECK(GridRegulatorPriceCapAmount(revenue, 300, 200) == FixFromInt(12000));
	CHECK(GridRegulatorPriceCap(1950) > GridRegulatorPriceCap(2020));
	CHECK(GridRegulatorPriceCap(2020) > 100);
	/* DECISIONS 88: the cap is low enough that the highest tariff is not the obvious best one. */
	CHECK(GridRegulatorPriceCap(1950) <= 150);

	/* Standards tighten over the years. */
	CHECK(GridRegulatorSaidiTarget(1950, 0) > GridRegulatorSaidiTarget(1980, 0));
	CHECK(GridRegulatorSaidiTarget(1980, 0) > GridRegulatorSaidiTarget(2020, 0));
	CHECK(GridRegulatorEventsAllowed(1950) > GridRegulatorEventsAllowed(2020));
}

TEST_CASE("GridFuel - market cost per MWh is positive and plausible for every fuel and year", "[grid]")
{
	/* 2020s pounds per MWh of electricity: from a few pounds (cheap nuclear fuel) to a few hundred
	 * (oil in the 1980 crisis, gas in 2022), never negative (nuclear fuel used to overflow). */
	for (int32_t year = 1950; year <= 2050; year++) {
		for (GridFuel fuel : { GridFuel::Coal, GridFuel::Oil, GridFuel::Gas, GridFuel::Uranium }) {
			for (uint eff : { 0u, 250u, 300u, 330u, 520u }) {
				Fix cost = GridFuelCostPerMWh(fuel, year, eff);
				CHECK(cost > FixFromInt(1));
				CHECK(cost < FixFromInt(500));
			}
		}
	}
	/* Nuclear fuel: 1.4 pounds per MWh of heat at index 100 (2015-2020: 80), efficiency 33 %. */
	CHECK(FixToInt(GridFuelCostPerMWh(GridFuel::Uranium, 2020, 330)) == 3);
	CHECK(GridFuelCostPerMWh(GridFuel::Uranium, 1950, 330) > GridFuelCostPerMWh(GridFuel::Uranium, 2020, 330));
}

TEST_CASE("GridTariff - price elasticity of demand", "[grid]")
{
	CHECK(GridTariffDemandPermille(100) == 1000);
	CHECK(GridTariffDemandPermille(50) > 1000);
	CHECK(GridTariffDemandPermille(20) == GridTariffDemandPermille(50));
	/* Demand falls with the price, and steeply far above the standard price. */
	for (uint t = 50; t < 300; t++) CHECK(GridTariffDemandPermille(t + 1) <= GridTariffDemandPermille(t));
	CHECK(GridTariffDemandPermille(300) == 400);
	/* Revenue (tariff times demand) peaks near twice the standard price and falls beyond it. */
	auto revenue = [](uint t) { return t * GridTariffDemandPermille(t); };
	CHECK(revenue(200) > revenue(150));
	CHECK(revenue(200) > revenue(250));
	CHECK(revenue(300) < revenue(150));
	CHECK(revenue(300) * 10 < revenue(100) * 13);
}

TEST_CASE("GridInterconnector - import scarcity price", "[grid]")
{
	const Fix load = FixFromInt(100);
	CHECK(GridImportScarcityPermille(0, load) == 1000);
	CHECK(GridImportScarcityPermille(FixFromInt(20), load) == 1000);
	CHECK(GridImportScarcityPermille(FixFromInt(50), load) > 1000);
	CHECK(GridImportScarcityPermille(FixFromInt(100), load) == 3000);
	CHECK(GridImportScarcityPermille(FixFromInt(150), load) == 3000);
	for (int mw = 0; mw < 100; mw++) CHECK(GridImportScarcityPermille(FixFromInt(mw + 1), load) >= GridImportScarcityPermille(FixFromInt(mw), load));
	/* Exports earn the market price. */
	CHECK(GridImportPrice(FixFromInt(50), -FixFromInt(10), load) == FixFromInt(50));
	CHECK(GridImportPrice(FixFromInt(50), load, load) == FixFromInt(150));
}
