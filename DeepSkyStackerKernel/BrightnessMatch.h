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
#include <span>
#include <vector>
#include "DSSCommon.h"
#include "FineAlignment.h"

class CMemoryBitmap;

//
// Different cameras and telescopes record different values for the same star.  So before the lights
// of a mixed stack are combined, their values are multiplied by factors that make the stars
// equally bright.  Otherwise kappa-sigma clipping would reject some of the lights only for being different.
//
namespace DSS
{
	struct BrightnessFactors
	{
		std::array<double, 3> factors{ 1.0, 1.0, 1.0 };		// For red, green and blue
		size_t nrStars{ 0 };		// That were compared
		double spread{ 0.0 };		// Of the ratios of single stars, as the part of the factor (the worst colour)
		bool measured{ false };		// False if there were too few stars.  Then the factors are 1.
	};

	//
	// Compares the saved fluxes of the stars.  The lights are divided into groups, each with the same camera,
	// telescope and exposure.  There is one result for each group and not for each light, so that a light
	// that is dimmed by clouds isn't brightened together with its noise.
	//
	// groupOf    the number of the group of each light, counted from 0
	// reference  the group that the others are adjusted to, whose factors are 1
	//
	// A group needn't have stars in common with the reference, if it has with another group.
	//
	std::vector<BrightnessFactors> measureBrightness(const WCSInfo& grid, std::span<const LightStars> lights,
		std::span<const size_t> groupOf, size_t reference);

	//
	// The background calibration of a mixed stack: the offsets that give a resampled light the sky level of the
	// reference, after it has been multiplied by the factors.  The other kinds of background calibration
	// aren't used, as they change the scale again so that the brightest pixels match.
	//
	// referenceSky is set by the first light, so it must be empty for that one.
	//
	std::array<double, 3> backgroundOffsets(const CMemoryBitmap& resampled, const std::array<double, 3>& factors, BACKGROUNDCALIBRATIONMODE mode,
		RGBBACKGROUNDCALIBRATIONMETHOD rgbMethod, std::optional<std::array<double, 3>>& referenceSky);

	// The sky level that all the lights get if that of the reference is as given: the same, or with BCM_RGB
	// one of its colours for all three
	std::array<double, 3> commonSkyLevel(const std::array<double, 3>& sky, BACKGROUNDCALIBRATIONMODE mode, RGBBACKGROUNDCALIBRATIONMETHOD rgbMethod);

	// Multiplies a resampled light by the factors, and then adds the offsets.  Pixels without data (zeros)
	// are left alone.
	void applyBrightness(CMemoryBitmap& resampled, const std::array<double, 3>& factors, const std::array<double, 3>& offsets);

	// The factors can take bright stars above the largest value that a file can have.  This reduces such
	// pixels to that value, and keeps their colour.
	void limitToFullScale(CMemoryBitmap& bitmap);
}
