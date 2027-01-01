/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_object_convert.cpp Tests for the conversion of NewGRF object types in old savegames.
 * Savegames from before the power grid objects go through the code paths used by object_sl.cpp and afterload.cpp.
 */

#include "../stdafx.h"

#include "../3rdparty/catch2/catch.hpp"

#include "../saveload/object_sl_grid.h"

#include "../safeguards.h"

TEST_CASE("GridObjectConvert - object types", "[grid]")
{
	/* Original object types (transmitter, lighthouse, statue, owned land, HQ) keep their numbers. */
	for (ObjectType t = 0; t < OLD_NEW_OBJECT_OFFSET; t++) CHECK(ConvertPreGridObjectType(t) == t);
	/* NewGRF object types move past the grid types. */
	CHECK(ConvertPreGridObjectType(5) == NEW_OBJECT_OFFSET);
	CHECK(ConvertPreGridObjectType(6) == NEW_OBJECT_OFFSET + 1);
	CHECK(ConvertPreGridObjectType(1000) == 1000 + (NEW_OBJECT_OFFSET - OLD_NEW_OBJECT_OFFSET));
	CHECK(ConvertPreGridObjectType(NUM_OBJECTS - 1 - (NEW_OBJECT_OFFSET - OLD_NEW_OBJECT_OFFSET)) == NUM_OBJECTS - 1);
	/* Converted NewGRF types never land on a grid type. */
	for (ObjectType t = OLD_NEW_OBJECT_OFFSET; t < 100; t++) CHECK(ConvertPreGridObjectType(t) >= NEW_OBJECT_OFFSET);
	CHECK(ConvertPreGridObjectType(INVALID_OBJECT_TYPE) == INVALID_OBJECT_TYPE);
}

TEST_CASE("GridObjectConvert - NewGRF id mappings", "[grid]")
{
	/* A manager like the object one, with the mapping of an OpenTTD 16.0 savegame: three objects of two GRFs at 5, 6 and 7. */
	OverrideManagerBase mngr(NEW_OBJECT_OFFSET, NUM_OBJECTS, INVALID_OBJECT_TYPE);
	mngr.ResetMapping();
	REQUIRE(mngr.mappings.size() == NUM_OBJECTS);
	const GrfID grf_a{"ABCD"};
	const GrfID grf_b{"WXYZ"};
	mngr.mappings[5] = {grf_a, 0, 0};
	mngr.mappings[6] = {grf_a, 7, 0};
	mngr.mappings[7] = {grf_b, 0, 0};
	mngr.mappings[NUM_OBJECTS - 1] = {grf_b, 9, 0}; // would move past the end: dropped

	ShiftPreGridObjectMappings(mngr.mappings);

	CHECK(mngr.mappings.size() == NUM_OBJECTS);
	/* The slots of the grid types and the old NewGRF slots are free. */
	for (ObjectType t = 0; t < NEW_OBJECT_OFFSET; t++) {
		CHECK(mngr.mappings[t].grfid.Empty());
		CHECK(mngr.mappings[t].entity_id == 0);
	}
	/* The NewGRF objects are found at the converted types, which ConvertPreGridObjectType gives for the objects on the map. */
	CHECK(mngr.GetID(0, grf_a) == ConvertPreGridObjectType(5));
	CHECK(mngr.GetID(7, grf_a) == ConvertPreGridObjectType(6));
	CHECK(mngr.GetID(0, grf_b) == ConvertPreGridObjectType(7));
	CHECK(mngr.GetID(9, grf_b) == INVALID_OBJECT_TYPE);
	/* An object of a GRF added after loading gets a new slot that does not collide. */
	CHECK(mngr.AddEntityID(3, grf_a, 0) == NEW_OBJECT_OFFSET + 3);
	/* Loading the GRF again resolves to the same types. */
	CHECK(mngr.AddEntityID(7, grf_a, 0) == NEW_OBJECT_OFFSET + 1);
}

TEST_CASE("GridObjectConvert - object types from GridBase to GridPlayerPlants", "[grid]")
{
	/* Original and grid object types (0-9) keep their numbers. */
	for (ObjectType t = 0; t < GRID_BASE_NEW_OBJECT_OFFSET; t++) CHECK(ConvertPrePlantsObjectType(t) == t);
	/* NewGRF object types move past the plant types and the reserved ones. */
	CHECK(ConvertPrePlantsObjectType(GRID_BASE_NEW_OBJECT_OFFSET) == NEW_OBJECT_OFFSET);
	CHECK(ConvertPrePlantsObjectType(GRID_BASE_NEW_OBJECT_OFFSET + 1) == NEW_OBJECT_OFFSET + 1);
	CHECK(ConvertPrePlantsObjectType(1000) == 1000 + (NEW_OBJECT_OFFSET - GRID_BASE_NEW_OBJECT_OFFSET));
	for (ObjectType t = GRID_BASE_NEW_OBJECT_OFFSET; t < 100; t++) CHECK(ConvertPrePlantsObjectType(t) >= NEW_OBJECT_OFFSET);
	CHECK(ConvertPrePlantsObjectType(INVALID_OBJECT_TYPE) == INVALID_OBJECT_TYPE);
	/* The general form matches both named conversions. */
	CHECK(ConvertSavegameObjectType(7, OLD_NEW_OBJECT_OFFSET) == ConvertPreGridObjectType(7));
	CHECK(ConvertSavegameObjectType(12, GRID_BASE_NEW_OBJECT_OFFSET) == ConvertPrePlantsObjectType(12));
}

TEST_CASE("GridObjectConvert - NewGRF id mappings from GridBase to GridPlayerPlants", "[grid]")
{
	/* The mapping of a GridBase savegame: NewGRF objects at 10, 11 and 12. */
	OverrideManagerBase mngr(NEW_OBJECT_OFFSET, NUM_OBJECTS, INVALID_OBJECT_TYPE);
	mngr.ResetMapping();
	REQUIRE(mngr.mappings.size() == NUM_OBJECTS);
	const GrfID grf_a{"ABCD"};
	const GrfID grf_b{"WXYZ"};
	mngr.mappings[10] = {grf_a, 0, 0};
	mngr.mappings[11] = {grf_a, 7, 0};
	mngr.mappings[12] = {grf_b, 0, 0};
	mngr.mappings[NUM_OBJECTS - 1] = {grf_b, 9, 0}; // would move past the end: dropped

	ShiftPrePlantsObjectMappings(mngr.mappings);

	CHECK(mngr.mappings.size() == NUM_OBJECTS);
	/* The slots of the plant types, the reserved types and the old NewGRF slots are free. */
	for (ObjectType t = 0; t < NEW_OBJECT_OFFSET; t++) {
		CHECK(mngr.mappings[t].grfid.Empty());
		CHECK(mngr.mappings[t].entity_id == 0);
	}
	CHECK(mngr.GetID(0, grf_a) == ConvertPrePlantsObjectType(10));
	CHECK(mngr.GetID(7, grf_a) == ConvertPrePlantsObjectType(11));
	CHECK(mngr.GetID(0, grf_b) == ConvertPrePlantsObjectType(12));
	CHECK(mngr.GetID(9, grf_b) == INVALID_OBJECT_TYPE);
	CHECK(mngr.AddEntityID(3, grf_a, 0) == NEW_OBJECT_OFFSET + 3);
	CHECK(mngr.AddEntityID(7, grf_a, 0) == NEW_OBJECT_OFFSET + 1);
}
