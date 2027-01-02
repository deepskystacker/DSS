#pragma once
/****************************************************************************
**
** Copyright (C) 2026 David C. Partridge
**
** BSD License Usage
** You may use this file under the terms of the BSD license as follows:
**
** "Redistribution and use in source and binary forms, with or without
** modification, are permitted provided that the following conditions are
** met:
**   * Redistributions of source code must retain the above copyright
**     notice, this list of conditions and the following disclaimer.
**   * Redistributions in binary form must reproduce the above copyright
**     notice, this list of conditions and the following disclaimer in
**     the documentation and/or other materials provided with the
**     distribution.
**   * Neither the name of DeepSkyStacker nor the names of its
**     contributors may be used to endorse or promote products derived
**     from this software without specific prior written permission.
**
**
** THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
** "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
** LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
** A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
** OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
** SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
** LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
** DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
** THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
** (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
** OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE."
**
**
****************************************************************************/
#include <optional>
#include <span>
#include "dssrect.h"
#include "wcsinfo.h"

class CMemoryBitmap;

namespace DSS
{
	//
	// The pixel grid of the result of a mixed stack.  It is a TAN projection without
	// distortion and with exactly square pixels, so each of its pixels has an exact
	// position on the sky.  Centre, rotation, scale and parity (mirrored or not) are
	// those of the reference frame.
	//
	// reference      solution of the reference frame, in pixels of the image file
	// width, height  size of the reference frame, also in pixels of the file
	// drizzle        pixels of the result per pixel of the file, along each axis.  It is
	//                0.5 if the reference frame is in super-pixel mode.
	// result         the part of the grid that is wanted, in pixels of the result.
	//                (0, 0) is the top left corner of the reference frame.
	//
	// ok is false in the returned value if the reference frame has no solution.
	//
	WCSInfo makeResultGrid(const WCSInfo& reference, int width, int height, double drizzle, const DSSRect& result);

	// The area of the sky that a light covers
	struct LightArea
	{
		WCSInfo solution;	// In pixels of the image file
		int width{ 0 };		// Of the file too
		int height{ 0 };
	};

	// Whether any of the width x height pixels of the grid is covered by the light.  It looks at
	// a sample of them, so an overlap that is too narrow to be of use may not be noticed.
	bool overlapsGrid(const WCSInfo& grid, int width, int height, const LightArea& light);

	//
	// The smallest rectangle of the grid that contains all of the lights, for a mosaic.  Its pixels have the
	// same coordinates as those of the grid, so they can be negative.
	//
	// nullopt if it would be far too large, or if a light is more than 80 degrees from the reference point of
	// the grid: a TAN projection stretches the sky there so much that it is useless.
	//
	std::optional<DSSRect> boundingRectangle(const WCSInfo& grid, std::span<const LightArea> lights);

	// The largest rectangle within the width x height pixels of the grid that is completely
	// covered by all of the lights, or nullopt if there is none of a usable size
	std::optional<DSSRect> commonRectangle(const WCSInfo& grid, int width, int height, std::span<const LightArea> lights);

	//
	// Transfers a light to the grid of the result by way of the sky, whatever its
	// scale, rotation, parity and distortion.
	//
	// The bitmap must have a value for every colour in every pixel, so the raw image
	// of Bayer drizzle can't be used.
	//
	class SkyResampler
	{
	public:
		//
		// solution  of the light, in pixels of the image file
		// binning   pixels of the file per pixel of the bitmap along each axis: 2 for
		//           super-pixel mode, otherwise 1
		// margin    number of pixels along the edges of the bitmap that aren't usable
		//
		SkyResampler(const WCSInfo& grid, const WCSInfo& solution, int binning = 1, int margin = 0);

		//
		// Fills all of the target, whose pixel (0, 0) is that of the grid.
		//
		// The values are treated as surface brightness: a flat image keeps its value,
		// and the flux of a star changes with the square of the scale.  A target pixel
		// that isn't completely inside the light is set to 0, which means "no data" when
		// stacking.  All the others are greater than 0.
		//
		// Returns false if there is no valid solution, or if the light is in colour and
		// the target isn't.
		//
		bool resample(const CMemoryBitmap& light, CMemoryBitmap& target) const;

	private:
		WCSInfo grid;
		WCSInfo solution;
		int binning;
		int margin;
	};
}
