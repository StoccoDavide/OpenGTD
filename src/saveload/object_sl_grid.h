/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file object_sl_grid.h Conversion of object types in savegames from before the current OpenGTD object types.
 *
 * OpenGTD inserted its object types before the NewGRF object types twice, so the first NewGRF
 * object type moved: savegames from before SaveLoadVersion::GridBase (OpenTTD 16.0 and older) start
 * the NewGRF objects at #OLD_NEW_OBJECT_OFFSET (5), savegames from GridBase to before
 * SaveLoadVersion::GridPlayerPlants at #GRID_BASE_NEW_OBJECT_OFFSET (10), current ones at
 * #NEW_OBJECT_OFFSET.
 */

#ifndef SAVELOAD_OBJECT_SL_GRID_H
#define SAVELOAD_OBJECT_SL_GRID_H

#include "../object_type.h"
#include "../newgrf_commons.h"

/**
 * Convert an object type of a savegame with an older first NewGRF object type.
 * @param type Object type in the old numbering.
 * @param old_offset First NewGRF object type of the savegame.
 * @return Object type in the current numbering.
 */
inline ObjectType ConvertSavegameObjectType(ObjectType type, ObjectType old_offset)
{
	if (type < old_offset || type == INVALID_OBJECT_TYPE) return type;
	return static_cast<ObjectType>(type + (NEW_OBJECT_OFFSET - old_offset));
}

/**
 * Move the NewGRF object id mappings of a savegame with an older first NewGRF object type to the
 * current numbering. The slots between the old and the new offset are cleared.
 * @param mappings Mappings as loaded (indexed by object type in the old numbering).
 * @param old_offset First NewGRF object type of the savegame.
 */
inline void ShiftSavegameObjectMappings(std::vector<EntityIDMapping> &mappings, ObjectType old_offset)
{
	const size_t shift = NEW_OBJECT_OFFSET - old_offset;
	for (size_t i = mappings.size(); i-- > old_offset;) {
		if (i + shift < mappings.size()) mappings[i + shift] = mappings[i];
		mappings[i] = {};
	}
}

/**
 * Convert an object type of a savegame from before the power grid objects (before GridBase).
 * @param type Object type in the old numbering.
 * @return Object type in the current numbering.
 */
inline ObjectType ConvertPreGridObjectType(ObjectType type)
{
	return ConvertSavegameObjectType(type, OLD_NEW_OBJECT_OFFSET);
}

/**
 * Move the NewGRF object id mappings of a savegame from before the power grid objects (before GridBase).
 * @param mappings Mappings as loaded (indexed by object type in the old numbering).
 */
inline void ShiftPreGridObjectMappings(std::vector<EntityIDMapping> &mappings)
{
	ShiftSavegameObjectMappings(mappings, OLD_NEW_OBJECT_OFFSET);
}

/**
 * Convert an object type of a savegame from GridBase to before the player-built plants (GridPlayerPlants).
 * @param type Object type in the old numbering.
 * @return Object type in the current numbering.
 */
inline ObjectType ConvertPrePlantsObjectType(ObjectType type)
{
	return ConvertSavegameObjectType(type, GRID_BASE_NEW_OBJECT_OFFSET);
}

/**
 * Move the NewGRF object id mappings of a savegame from GridBase to before the player-built plants (GridPlayerPlants).
 * @param mappings Mappings as loaded (indexed by object type in the old numbering).
 */
inline void ShiftPrePlantsObjectMappings(std::vector<EntityIDMapping> &mappings)
{
	ShiftSavegameObjectMappings(mappings, GRID_BASE_NEW_OBJECT_OFFSET);
}

#endif /* SAVELOAD_OBJECT_SL_GRID_H */
