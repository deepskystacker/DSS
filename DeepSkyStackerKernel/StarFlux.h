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

class CMemoryBitmap;

namespace DSS
{
	struct StarFlux
	{
		// Red, green and blue, all the same for a grey image.  It is the sum of the
		// pixel values, in the range [0, 256), less the sky background around the star.
		std::array<double, 3> flux{};
		bool saturated{ false };	// In any colour, so the flux is too low
	};

	// A star whose flux was measured, to compare the brightness of frames
	struct FluxStar
	{
		double x{ 0.0 };	// In pixels of the image file, as RegisteredFrame::solvedSip
		double y{ 0.0 };
		std::array<double, 3> flux{};
	};

	//
	// Measures the total brightness of the star at (x, y).  Unlike the value of its
	// brightest pixel this hardly depends on the focus and seeing, so it can be used to
	// compare images of different telescopes.
	// Returns nullopt if the star is too close to the edge of the image.
	//
	std::optional<StarFlux> measureStarFlux(const CMemoryBitmap& bitmap, double x, double y, double fwhm);
}
