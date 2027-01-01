/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file opengtd_logo.h OpenGTD title logo, drawn on the main menu and in the About window. */

#ifndef OPENGTD_LOGO_H
#define OPENGTD_LOGO_H

#include "core/geometry_type.hpp"

Dimension GetOpenGTDLogoSize(uint max_height);
void DrawOpenGTDLogo(int left, int top, uint max_height);

#endif /* OPENGTD_LOGO_H */
