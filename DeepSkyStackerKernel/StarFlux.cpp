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
#include "pch.h"
#include <cmath>
#include "StarFlux.h"
#include "MemoryBitmap.h"
#include "CFABitmapInfo.h"
#include "RobustStatistics.h"

namespace DSS
{
	//
	// Aperture photometry: the sum of the pixels within a circle around the star, less
	// the sky, which is the median of a ring further out.  The median isn't upset by other
	// stars in the ring.
	//
	std::optional<StarFlux> measureStarFlux(const CMemoryBitmap& bitmap, const double x, const double y, const double fwhm)
	{
		// The circle holds practically all the light of a star, also when its wings
		// are wider than those of a Gaussian
		const double radius = std::max(3.0, 2.0 * fwhm);
		const double skyInner = radius + std::max(2.0, fwhm);
		const double skyOuter = skyInner + std::max(3.0, fwhm);

		const int left = static_cast<int>(std::floor(x - skyOuter));
		const int top = static_cast<int>(std::floor(y - skyOuter));
		const int right = static_cast<int>(std::ceil(x + skyOuter));
		const int bottom = static_cast<int>(std::ceil(y + skyOuter));
		// Written so that NaN is refused too
		if (!(fwhm > 0.0) || !(x - skyOuter >= 0.0) || !(y - skyOuter >= 0.0) || right >= bitmap.Width() || bottom >= bitmap.Height())
			return std::nullopt;

		// For Bayer drizzle a pixel has a value for its own colour only, and the others are 0
		const auto* const cfa = dynamic_cast<const CCFABitmapInfo*>(&bitmap);
		const bool oneColourPerPixel = cfa != nullptr && cfa->GetCFATransformation() == CFAT_RAWBAYER;

		struct Pixel
		{
			double weight;
			double value;
		};
		std::array<std::vector<Pixel>, 3> starPixels;
		std::array<std::vector<float>, 3> skyPixels;
		double area = 0.0;

		for (int j = top; j <= bottom; ++j)
		{
			for (int i = left; i <= right; ++i)
			{
				const double distance = std::hypot(i - x, j - y);
				// Pixels on the edge of the circle count in part, which makes the result
				// independent of where in its pixel the star is
				const double weight = std::clamp(radius + 0.5 - distance, 0.0, 1.0);
				const bool isSky = distance >= skyInner && distance <= skyOuter;
				if (weight <= 0.0 && !isSky)
					continue;

				std::array<double, 3> colours{};
				bitmap.GetPixel(static_cast<size_t>(i), static_cast<size_t>(j), colours[0], colours[1], colours[2]);
				area += weight;
				for (size_t c = 0; c < colours.size(); ++c)
				{
					if (oneColourPerPixel && colours[c] == 0.0)
						continue;
					if (isSky)
						skyPixels[c].push_back(static_cast<float>(colours[c]));
					else
						starPixels[c].emplace_back(weight, colours[c]);
				}
			}
		}

		StarFlux result;
		for (size_t c = 0; c < result.flux.size(); ++c)
		{
			if (skyPixels[c].empty() || starPixels[c].empty())
				return std::nullopt;
			const double sky = median(skyPixels[c]);
			double sum = 0.0, covered = 0.0, peak = 0.0;
			for (const auto& [weight, value] : starPixels[c])
			{
				sum += weight * (value - sky);
				covered += weight;
				peak = std::max(peak, value);
			}
			// The same as the sum if every pixel has this colour
			result.flux[c] = sum * area / covered;

			//
			// The level at which a camera saturates isn't known, as it depends on its
			// number of bits, the black point, and the calibration.  But the top of a
			// saturated star is flat.  Only about 0.02 * fwhm^2 pixels of a Gaussian are
			// within 2 % of its peak.
			//
			constexpr double FullScale = 255.0;
			const double flatLevel = sky + 0.98 * (peak - sky);
			const auto nrFlat = std::ranges::count_if(starPixels[c], [flatLevel](const Pixel& pixel) { return pixel.value >= flatLevel; });
			if (peak >= FullScale || (peak > sky && static_cast<double>(nrFlat) > 4.0 + 0.1 * fwhm * fwhm))
				result.saturated = true;
		}
		return result;
	}
}
