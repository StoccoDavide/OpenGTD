/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file opengtd_logo.cpp OpenGTD title logo (original artwork, media/opengtd/), drawn on the main menu and in the About window. */

#include "stdafx.h"
#include "opengtd_logo.h"
#include "gfx_func.h"
#include "palette_func.h"

#include "safeguards.h"

/** One size of the logo: rows of (length, colour) runs, colour 0 is transparent. */
struct OpenGTDLogoImage {
	uint width; ///< Width in pixels.
	uint height; ///< Height in pixels.
	std::span<const uint8_t> runs; ///< Runs of all rows, top to bottom.
};

#include "table/opengtd_logo_data.h"

/**
 * Get the largest size of the logo that fits in a height.
 * @param max_height Available height in pixels.
 * @return The logo image, or nullptr when even the smallest one does not fit.
 */
static const OpenGTDLogoImage *GetOpenGTDLogoImage(uint max_height)
{
	const OpenGTDLogoImage *best = nullptr;
	for (const OpenGTDLogoImage &image : _opengtd_logo_images) {
		if (image.height <= max_height) best = &image;
	}
	return best;
}

/**
 * Get the size of the logo drawn by #DrawOpenGTDLogo.
 * @param max_height Available height in pixels.
 * @return Size of the largest logo that fits, or 0x0 when none fits.
 */
Dimension GetOpenGTDLogoSize(uint max_height)
{
	const OpenGTDLogoImage *image = GetOpenGTDLogoImage(max_height);
	if (image == nullptr) return {0, 0};
	return {image->width, image->height};
}

/**
 * Draw the largest logo that fits in a height. The logo is drawn unscaled with the nearest
 * colours of the game palette, so it works with every blitter.
 * @param left Left edge of the logo.
 * @param top Top edge of the logo.
 * @param max_height Available height in pixels.
 */
void DrawOpenGTDLogo(int left, int top, uint max_height)
{
	const OpenGTDLogoImage *image = GetOpenGTDLogoImage(max_height);
	if (image == nullptr) return;

	std::array<PixelColour, std::size(_opengtd_logo_colours) + 1> colours{};
	for (size_t i = 0; i < std::size(_opengtd_logo_colours); i++) {
		const auto &rgb = _opengtd_logo_colours[i];
		colours[i + 1] = PixelColour{GetNearestColourIndex(rgb[0], rgb[1], rgb[2])};
	}

	size_t run = 0;
	for (uint y = 0; y < image->height; y++) {
		for (uint x = 0; x < image->width && run + 1 < image->runs.size(); run += 2) {
			uint length = image->runs[run];
			uint colour = image->runs[run + 1];
			if (colour != 0) GfxFillRect(left + x, top + y, left + x + length - 1, top + y, colours[colour]);
			x += length;
		}
	}
}
