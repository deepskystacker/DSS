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
#include <filesystem>
#include <vector>
#include "wcsinfo.h"

//
// Photometric colour calibration: finding the true balance of red, green and blue from stars whose
// colours are known.
//
namespace DSS
{
	class StackedBitmap;

	struct CatalogueStar
	{
		double ra{ 0.0 };			// In degrees
		double dec{ 0.0 };
		double magnitude{ 0.0 };	// Gaia G
		double colour{ 0.0 };		// Gaia BP - RP: the larger, the redder
	};

	//
	// The file of star colours, which is an extract from Gaia Data Release 4: the stars brighter than
	// magnitude 13.  It is created by gaiastarcolours.py, which is in the repository
	// https://github.com/deepskystacker/GaiaStarColours
	//
	// The sky is divided into cells of one degree of RA by one degree of Dec.  The file has a header, the
	// number of the first star of each cell (and one more for the end), and then eight bytes for each star:
	// the position in the cell, the magnitude and the colour.  All numbers are little endian.
	//
	namespace StarColours
	{
		// Where the file is expected, which is shared by all users of the computer
		std::filesystem::path defaultFile();

		// Whether the file is present and complete
		bool isUsable(const std::filesystem::path& file);

		// The stars within radius degrees of a position, the brightest first.
		// Throws std::runtime_error if the file can't be used.
		std::vector<CatalogueStar> read(const std::filesystem::path& file, double ra, double dec, double radius);

		// Create the file.  Throws std::runtime_error if that fails.
		void write(const std::filesystem::path& file, const std::vector<CatalogueStar>& stars);
	}

	struct ColourCalibration
	{
		bool ok{ false };						// False if there were too few usable stars
		std::array<double, 3> gains{ 1.0, 1.0, 1.0 };	// For red, green and blue.  The lowest is 1
		int starsMeasured{ 0 };
		int starsUsed{ 0 };						// Without those that didn't fit
		double scatter{ 0.0 };					// Of the stars used about the fit, as a fraction
	};

	// The centre of an image, and the distance to its furthest corner, in degrees
	struct SkyArea
	{
		double ra{ 0.0 };
		double dec{ 0.0 };
		double radius{ 0.0 };
	};
	SkyArea skyArea(const TanSipSolution& solution, int width, int height);

	//
	// Compare the colours of the stars in the image with those in the catalogue.  The gains make a star like
	// the Sun white.
	//
	// The image must be linear, in colour, and normalised to the range [0.0, 1.0].
	//
	ColourCalibration calibrateColour(const StackedBitmap& bitmap, const TanSipSolution& solution,
		const std::vector<CatalogueStar>& catalogue);
}
