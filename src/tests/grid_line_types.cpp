/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_line_types.cpp Test the voltage classes of the line types: capacity, cost and losses (DECISIONS 71). */

#include "../stdafx.h"

#include "../3rdparty/catch2/catch.hpp"

#include "../grid/grid_line_types.h"

#include "../safeguards.h"

/**
 * Losses in MW of a run of line carrying a flow.
 * @param type Line type.
 * @param length Length in tiles.
 * @param mw Flow in MW.
 * @return Losses in MW.
 */
static double Loss(GridLineType type, uint length, double mw)
{
	return static_cast<double>(GridLineLossCoefficient(type, length)) / static_cast<double>(GRID_LOSS_COEFF_SCALE) * mw * mw;
}

TEST_CASE("GridLineTypes - voltage classes", "[grid]")
{
	const GridLineTypeSpec &light = GetGridLineTypeSpec(GridLineType::Light);
	const GridLineTypeSpec &standard = GetGridLineTypeSpec(GridLineType::Standard);
	const GridLineTypeSpec &heavy = GetGridLineTypeSpec(GridLineType::Heavy);
	const GridLineTypeSpec &cable = GetGridLineTypeSpec(GridLineType::Cable);

	CHECK(GetGridLineElectrical(GridLineType::Light).kv == 33);
	CHECK(GetGridLineElectrical(GridLineType::Standard).kv == 132);
	CHECK(GetGridLineElectrical(GridLineType::Heavy).kv == 400);
	CHECK(GetGridLineElectrical(GridLineType::Cable).kv == 132);

	/* The standard line is unchanged: old saves and the calibration of the economy keep their numbers. */
	CHECK(standard.rating == 200);
	CHECK(standard.reactance == 1000);

	/* Per km: light cheapest, heavy dearest overhead line, the cable dearest of all. */
	CHECK(light.cost < standard.cost);
	CHECK(standard.cost < heavy.cost);
	CHECK(heavy.cost < cable.cost);
	/* Per MW and km: the other way round for the overhead lines; heavy only pays for bulk transfer. */
	CHECK(light.cost * standard.rating > standard.cost * light.rating);
	CHECK(standard.cost * heavy.rating > heavy.cost * standard.rating);
	/* A heavy line costs more than two standard lines, which carry 400 MW. */
	CHECK(heavy.cost > 2 * standard.cost);
	/* Higher voltage: lower reactance per tile. */
	CHECK(light.reactance > standard.reactance);
	CHECK(standard.reactance > heavy.reactance);
}

TEST_CASE("GridLineTypes - I2R losses fall with the square of the voltage", "[grid]")
{
	/* 132 kV: 200 MW over 45 tiles (22.5 km) loses about 2 %. */
	double standard = Loss(GridLineType::Standard, 45, 200);
	INFO("standard loss " << standard << " MW");
	CHECK(standard > 0.015 * 200);
	CHECK(standard < 0.03 * 200);

	/* 33 kV: 40 MW over 10 tiles (5 km) loses about 3 %; 400 kV: 1000 MW over 100 tiles loses well below 1 %. */
	double light = Loss(GridLineType::Light, 10, 40);
	double heavy = Loss(GridLineType::Heavy, 100, 1000);
	INFO("light loss " << light << " MW, heavy loss " << heavy << " MW");
	CHECK(light > 0.02 * 40);
	CHECK(light < 0.05 * 40);
	CHECK(heavy < 0.01 * 1000);

	/* Same flow and length: the losses order by voltage class. */
	CHECK(Loss(GridLineType::Light, 20, 40) > Loss(GridLineType::Standard, 20, 40));
	CHECK(Loss(GridLineType::Standard, 20, 40) > Loss(GridLineType::Cable, 20, 40));
	CHECK(Loss(GridLineType::Cable, 20, 40) > Loss(GridLineType::Heavy, 20, 40));

	/* Linear in the length. */
	CHECK(GridLineLossCoefficient(GridLineType::Standard, 40) == 4 * GridLineLossCoefficient(GridLineType::Standard, 10));
}
