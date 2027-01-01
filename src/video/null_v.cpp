/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file null_v.cpp The video driver that doesn't blit. */

#include "../stdafx.h"
#include "../gfx_func.h"
#include "../blitter/factory.hpp"
#include "../saveload/saveload_func.h"
#include "../window_func.h"
#include "../openttd.h"
#include "../console_func.h"
#include "null_v.h"
#include <thread>
#include <chrono>

#include "../safeguards.h"

/** Factory for the null video driver. */
static FVideoDriver_Null iFVideoDriver_Null;

std::optional<std::string_view> VideoDriver_Null::Start(const StringList &parm)
{
#ifdef _MSC_VER
	/* Disable the MSVC assertion message box. */
	_set_error_mode(_OUT_TO_STDERR);
	_CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
	_CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
#endif

	this->UpdateAutoResolution();

	this->ticks = GetDriverParamInt(parm, "ticks", 1000);
	/* OpenGTD test option: sleep this many milliseconds per loop, so that a network client
	 * keeps pace with the server instead of spinning through its ticks. */
	this->sleep_ms = GetDriverParamInt(parm, "sleep", 0);
	/* OpenGTD test option: execute scripts/<name> after the last tick; the main menu has no
	 * game calendar, so 'schedule' cannot be used there for screenshots. */
	if (auto script = GetDriverParam(parm, "endscript"); script.has_value()) this->end_script = *script;
	_screen.width  = _screen.pitch = _cur_resolution.width;
	_screen.height = _cur_resolution.height;
	_screen.dst_ptr = nullptr;
	ScreenSizeChanged();

	if (GetDriverParamBool(parm, "blit")) {
		/* OpenGTD test option: keep the selected blitter and render into an off-screen buffer,
		 * so that console screenshots can be made in headless runs. */
		this->blit = true;
		this->AfterBlitterChange();
		return std::nullopt;
	}

	/* Do not render, nor blit */
	Debug(Facility::Misc, Severity::Error, "Forcing blitter 'null'...");
	BlitterFactory::SelectBlitter("null");
	return std::nullopt;
}

void VideoDriver_Null::Stop() { }

void VideoDriver_Null::MakeDirty(int, int, int, int) {}

bool VideoDriver_Null::AfterBlitterChange()
{
	if (!this->blit) return true;

	/* (Re)allocate the off-screen buffer; large enough for any blitter depth. */
	static std::vector<uint32_t> buffer;
	buffer.assign(static_cast<size_t>(_screen.pitch) * _screen.height, 0);
	_screen.dst_ptr = buffer.data();
	/* Animated blitters keep their own screen sized buffers; size them for this screen. */
	BlitterFactory::GetCurrentBlitter()->PostResize();
	return true;
}

void VideoDriver_Null::MainLoop()
{
	uint i;

	for (i = 0; i < this->ticks && !_exit_game; i++) {
		if (this->sleep_ms != 0) std::this_thread::sleep_for(std::chrono::milliseconds(this->sleep_ms));
		::GameLoop();
		::InputLoop();
		::UpdateWindows();
		/* Execute queued main thread work, such as console screenshots (OpenGTD headless tests). */
		this->DrainCommandQueue();
	}

	if (!this->end_script.empty()) {
		IConsoleCmdExec(fmt::format("exec scripts/{}", this->end_script));
		::UpdateWindows();
		this->DrainCommandQueue();
	}

	/* If requested, make a save just before exit. The normal exit-flow is
	 * not triggered from this driver, so we have to do this manually. */
	if (_settings_client.gui.autosave_on_exit) {
		DoExitSave();
	}
}

bool VideoDriver_Null::ChangeResolution(int, int) { return false; }

bool VideoDriver_Null::ToggleFullscreen(bool) { return false; }
