/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file grid_sl.cpp Code handling saving and loading of the power grid. */

#include "../stdafx.h"

#include "saveload.h"

#include "../grid/grid_base.h"
#include "../grid/grid.h"

#include "../safeguards.h"

static const SaveLoad _grid_span_desc[] = {
	SaveLoad::Variable<VarFileType::U32>("tile_a", SLE_OBJECT_ADDRESS(GridSpan, tile_a), SaveLoadVersion::GridBase),
	SaveLoad::Variable<VarFileType::U32>("tile_b", SLE_OBJECT_ADDRESS(GridSpan, tile_b), SaveLoadVersion::GridBase),
	SaveLoad::Variable<VarFileType::U8>("owner", SLE_OBJECT_ADDRESS(GridSpan, owner), SaveLoadVersion::GridBase),
	SaveLoad::Variable<VarFileType::U8>("flags", SLE_OBJECT_ADDRESS(GridSpan, flags), SaveLoadVersion::GridBase),
	SaveLoad::Variable<VarFileType::U16>("reclose_hours", SLE_OBJECT_ADDRESS(GridSpan, reclose_hours), SaveLoadVersion::GridBase),
	SaveLoad::Variable<VarFileType::I16>("phase_shift", SLE_OBJECT_ADDRESS(GridSpan, phase_shift), SaveLoadVersion::GridBase),
	SaveLoad::Variable<VarFileType::I64>("temperature", SLE_OBJECT_ADDRESS(GridSpan, temperature), SaveLoadVersion::GridBase),
	SaveLoad::Variable<VarFileType::I64>("flow", SLE_OBJECT_ADDRESS(GridSpan, flow), SaveLoadVersion::GridBase),
};

/** Power line spans. */
struct GSPNChunkHandler : ChunkHandler {
	GSPNChunkHandler() : ChunkHandler("GSPN", ChunkType::Table) {}

	void Save() const override
	{
		SlTableHeader(_grid_span_desc);

		for (GridSpan *s : GridSpan::Iterate()) {
			SlSetArrayIndex(s->index);
			SlObject(s, _grid_span_desc);
		}
	}

	void Load() const override
	{
		const std::vector<SaveLoad> slt = SlTableHeader(_grid_span_desc);

		int index;
		while ((index = SlIterateArray()) != -1) {
			GridSpan *s = GridSpan::CreateAtIndex(GridSpanID(index));
			SlObject(s, slt);
		}
		GridMarkTopologyDirty();
	}
};

static const GSPNChunkHandler GSPN;
static const ChunkHandlerRef grid_chunk_handlers[] = {
	GSPN,
};

extern const ChunkHandlerTable _grid_chunk_handlers(grid_chunk_handlers);
