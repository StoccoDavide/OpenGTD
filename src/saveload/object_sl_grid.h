/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file object_sl_grid.h Conversion of object types in savegames from before the power grid objects.
 *
 * OpenGTD inserted its power grid object types (5-9) before the NewGRF object types, so the first
 * NewGRF object type moved from #OLD_NEW_OBJECT_OFFSET to #NEW_OBJECT_OFFSET. Savegames from
 * before SaveLoadVersion::GridBase (OpenTTD 16.0 and older) store the old numbering.
 */

#ifndef SAVELOAD_OBJECT_SL_GRID_H
#define SAVELOAD_OBJECT_SL_GRID_H

#include "../object_type.h"
#include "../newgrf_commons.h"

/**
 * Convert an object type of a savegame from before the power grid objects.
 * @param type Object type in the old numbering.
 * @return Object type in the current numbering.
 */
inline ObjectType ConvertPreGridObjectType(ObjectType type)
{
	if (type < OLD_NEW_OBJECT_OFFSET || type == INVALID_OBJECT_TYPE) return type;
	return static_cast<ObjectType>(type + (NEW_OBJECT_OFFSET - OLD_NEW_OBJECT_OFFSET));
}

/**
 * Move the NewGRF object id mappings of a savegame from before the power grid objects to the
 * current numbering. The slots of the power grid object types are cleared.
 * @param mappings Mappings as loaded (indexed by object type in the old numbering).
 */
inline void ShiftPreGridObjectMappings(std::vector<EntityIDMapping> &mappings)
{
	const size_t shift = NEW_OBJECT_OFFSET - OLD_NEW_OBJECT_OFFSET;
	for (size_t i = mappings.size(); i-- > OLD_NEW_OBJECT_OFFSET;) {
		if (i + shift < mappings.size()) mappings[i + shift] = mappings[i];
		mappings[i] = {};
	}
}

#endif /* SAVELOAD_OBJECT_SL_GRID_H */
