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
#include <complex>
#include <span>
#include <vector>
#include "SkyResampler.h"
#include "StarFlux.h"
#include "wcsinfo.h"

//
// The lights of a mixed stack are aligned by their plate solutions.  These are accurate to a few
// tenths of a pixel, and the error is different for each light, so the stacked stars would be a
// bit too large.  This measures the remaining errors with the stars that the lights have in common.
//
namespace DSS
{
	//
	// The remaining shift, rotation and error in scale of a light.  It applies to positions relative
	// to the reference point of the grid, as complex numbers x + iy:
	//    right position = factor * position by the plate solution + shift
	//
	// It doesn't depend on the scale or the origin of the grid, so it can be measured with one and
	// applied to another, if only these two are different.
	//
	struct GridCorrection
	{
		std::complex<double> factor{ 1.0, 0.0 };
		std::complex<double> shift{ 0.0, 0.0 };		// In arc seconds
		bool measured{ false };						// Otherwise this doesn't change anything

		//
		// The grid to resample this light to, in place of the real one.  It has the position of each
		// pixel of the result on the sky according to the plate solution of the light.
		//
		WCSInfo applyTo(const WCSInfo& grid) const;
	};

	struct LightStars
	{
		LightArea area;
		std::span<const FluxStar> stars;
	};

	// Which stars of the lights are the same
	struct IdentifiedStars
	{
		struct Star
		{
			size_t star;		// The same number for the same star in all the lights
			size_t index;		// Of the star in LightStars::stars
			double pixelArea;	// Of a pixel of the light at this place, in pixels of the grid
		};
		size_t nrStars{ 0 };	// Different ones, in all the lights together
		std::vector<std::vector<Star>> ofLight;
	};
	IdentifiedStars identifyStars(const WCSInfo& grid, std::span<const LightStars> lights);

	//
	// Returns the correction of each light.  They are adjusted to the average positions of the stars,
	// not to those of the reference frame, whose own errors would be passed on to all the others.
	//
	// A light isn't corrected if it has too few stars in common with the others, or if the correction
	// is so large that something must be wrong.
	//
	std::vector<GridCorrection> measureGridCorrections(const WCSInfo& grid, std::span<const LightStars> lights);
}
