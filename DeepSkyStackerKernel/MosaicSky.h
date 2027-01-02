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
#include <array>
#include <optional>
#include <vector>

class CMemoryBitmap;
class CPixelTransform;

namespace DSS
{
	class WCSInfo;
}

//
// Matching of the sky background of the frames of a mosaic.
//
// The normal background calibration gives all the frames the same median. That is right
// if they show the same part of the sky, but not in a mosaic: a panel that is full of
// nebulosity has a higher median than its neighbours, so it would become too dark, and
// its edges would show as steps in the background.
//
// Where two frames overlap, they show the same sky. So the difference between them there
// is the difference of the sky background (light pollution, moonlight...), whatever is in
// the rest of the frames. This is how it is done:
//
// 1. The area of the mosaic is divided into square cells, and the brightness of the cells
//    is measured in each frame.
// 2. The difference between two frames is the average difference of the cells that both
//    of them cover.
// 3. The offsets of the frames are chosen such that all these differences vanish as well
//    as possible (least squares), with the reference frame unchanged. As in the alignment,
//    a frame doesn't need to overlap the reference frame itself.
//
// All values are in the range of 16 bit pixels, as in the background calibration.
//
namespace DSS
{
	struct SkyCell
	{
		int row;
		int column;
		std::array<double, 3> level;	// Red, green, blue. All the same if the frame is monochrome.
	};

	// The cells that a frame covers, sorted by row and column. Empty if the frame wasn't measured.
	using SkyMap = std::vector<SkyCell>;

	// To be added to the red, green and blue values of a frame
	using SkyOffset = std::array<double, 3>;

	// The size of the cells for a reference frame of this size. It must be the same for all the frames.
	int skyCellSize(int width, int height);

	// transform: from the frame to the reference frame, without any shift or drizzle
	SkyMap measureSky(const CMemoryBitmap& bitmap, const CPixelTransform& transform, int cellSize);

	//
	// The same for a light of a mixed stack, by way of the sky.
	//
	// grid, solution  see SkyResampler.h.  The cells are counted from pixel (0, 0) of the grid.
	// binning         pixels of the file per pixel of the bitmap along each axis
	// factors         what the light will be multiplied by, see BrightnessMatch.h
	//
	SkyMap measureSky(const CMemoryBitmap& bitmap, const WCSInfo& grid, const WCSInfo& solution, int binning,
		const std::array<double, 3>& factors, int cellSize);

	// The median of the cells
	std::array<double, 3> skyLevel(const SkyMap& map);

	// frames[0] is the reference frame. The result has one element for each frame, which is
	// empty if the frame isn't connected to the reference frame by large enough overlaps.
	std::vector<std::optional<SkyOffset>> matchSky(const std::vector<SkyMap>& frames);
}
