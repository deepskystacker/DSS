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
#include <algorithm>
#include <cmath>
#include "BrightnessMatch.h"
#include "ChannelCombine.h"
#include "ColorBitmap.h"
#include "GrayBitmap.h"
#include "RobustStatistics.h"
#include "ztrace.h"

namespace DSS
{
	namespace
	{
		// Logarithms, as factors are calculated, and so that a star that is twice as bright counts
		// as much as one that is half as bright
		using LogFlux = std::array<float, 3>;

		float medianOf(std::vector<float>& values)
		{
			return static_cast<float>(median(values));
		}

		// Red, green and blue.  They are all the same if the bitmap is monochrome.
		template <typename T>
		using Planes = std::array<std::span<T>, 3>;

		template <typename T, typename Bitmap>
		Planes<T> planesOf(Bitmap& bitmap)
		{
			constexpr bool IsConst = std::is_const_v<Bitmap>;
			if (auto* const colour = dynamic_cast<std::conditional_t<IsConst, const C96BitFloatColorBitmap, C96BitFloatColorBitmap>*>(&bitmap))
				return { std::span<T>{ colour->m_Red.m_vPixels }, std::span<T>{ colour->m_Green.m_vPixels }, std::span<T>{ colour->m_Blue.m_vPixels } };
			auto* const grey = dynamic_cast<std::conditional_t<IsConst, const C32BitFloatGrayBitmap, C32BitFloatGrayBitmap>*>(&bitmap);
			ZASSERTSTATE(grey != nullptr);
			const std::span<T> plane{ grey->m_vPixels };
			return { plane, plane, plane };
		}

		template <typename T>
		bool hasData(const Planes<T>& planes, const size_t i)
		{
			return planes[0][i] != 0.0f || planes[1][i] != 0.0f || planes[2][i] != 0.0f;
		}
	}

	std::vector<BrightnessFactors> measureBrightness(const WCSInfo& grid, const std::span<const LightStars> lights,
		const std::span<const size_t> groupOf, const size_t reference)
	{
		ZFUNCTRACE_RUNTIME();
		constexpr size_t FewestStars = 20;

		size_t nrGroups = reference + 1;
		for (const size_t group : groupOf)
			nrGroups = std::max(nrGroups, group + 1);
		std::vector<BrightnessFactors> result(nrGroups);
		result[reference].measured = true;

		const IdentifiedStars identified = identifyStars(grid, lights);

		//
		// The flux of each star in each group: the median of its lights.  This is for the result grid.
		// Resampling keeps the surface brightness, so the flux is multiplied by the area that a pixel of
		// the light has there.
		//
		std::vector<std::vector<std::optional<LogFlux>>> fluxes(nrGroups, std::vector<std::optional<LogFlux>>(identified.nrStars));
		{
			std::vector<std::vector<std::vector<LogFlux>>> samples(nrGroups, std::vector<std::vector<LogFlux>>(identified.nrStars));
			for (size_t n = 0; n < lights.size(); ++n)
			{
				for (const auto& [star, index, pixelArea] : identified.ofLight[n])
				{
					const auto& flux = lights[n].stars[index].flux;
					if (!(pixelArea > 0.0) || !std::ranges::all_of(flux, [](const double value) { return value > 0.0; }))
						continue;
					LogFlux sample;
					std::ranges::transform(flux, sample.begin(), [pixelArea](const double value) { return static_cast<float>(std::log(value * pixelArea)); });
					samples[groupOf[n]][star].push_back(sample);
				}
			}
			for (size_t group = 0; group < nrGroups; ++group)
			{
				for (size_t star = 0; star < identified.nrStars; ++star)
				{
					if (samples[group][star].empty())
						continue;
					LogFlux flux;
					for (size_t c = 0; c < flux.size(); ++c)
					{
						std::vector<float> values;
						for (const LogFlux& sample : samples[group][star])
							values.push_back(sample[c]);
						flux[c] = medianOf(values);
					}
					fluxes[group][star] = flux;
				}
			}
		}

		//
		// Start with the stars of the reference.  Then adjust the group that has the most stars in common with
		// those known so far, and add its other stars to them, until no group is left.
		//
		std::vector<std::optional<LogFlux>> known = fluxes[reference];
		while (true)
		{
			size_t best = nrGroups;
			size_t mostStars = 0;
			for (size_t group = 0; group < nrGroups; ++group)
			{
				if (result[group].measured)
					continue;
				size_t count = 0;
				for (size_t star = 0; star < identified.nrStars; ++star)
					if (known[star] && fluxes[group][star])
						++count;
				result[group].nrStars = count;
				if (count >= FewestStars && count > mostStars)
				{
					best = group;
					mostStars = count;
				}
			}
			if (best == nrGroups)
				break;

			LogFlux difference;
			for (size_t c = 0; c < difference.size(); ++c)
			{
				std::vector<float> values;
				for (size_t star = 0; star < identified.nrStars; ++star)
					if (known[star] && fluxes[best][star])
						values.push_back((*known[star])[c] - (*fluxes[best][star])[c]);
				difference[c] = medianOf(values);
				result[best].factors[c] = std::exp(static_cast<double>(difference[c]));
				result[best].spread = std::max(result[best].spread, MadToSigma * medianAbsoluteDeviation(values, difference[c]));
			}
			result[best].measured = true;
			for (size_t star = 0; star < identified.nrStars; ++star)
			{
				if (known[star] || !fluxes[best][star])
					continue;
				known[star] = fluxes[best][star];
				for (size_t c = 0; c < difference.size(); ++c)
					(*known[star])[c] += difference[c];
			}
		}
		return result;
	}

	std::array<double, 3> commonSkyLevel(const std::array<double, 3>& sky, const BACKGROUNDCALIBRATIONMODE mode, const RGBBACKGROUNDCALIBRATIONMETHOD rgbMethod)
	{
		if (mode != BCM_RGB)
			return sky;
		std::array<double, 3> sorted = sky;
		std::ranges::sort(sorted);
		std::array<double, 3> result;
		result.fill(rgbMethod == RBCM_MINIMUM ? sorted[0] : rgbMethod == RBCM_MAXIMUM ? sorted[2] : sorted[1]);
		return result;
	}

	std::array<double, 3> backgroundOffsets(const CMemoryBitmap& resampled, const std::array<double, 3>& factors, const BACKGROUNDCALIBRATIONMODE mode,
		const RGBBACKGROUNDCALIBRATIONMETHOD rgbMethod, std::optional<std::array<double, 3>>& referenceSky)
	{
		std::array<double, 3> offsets{};
		if (mode == BCM_NONE)
			return offsets;

		// The sky of the light after the multiplication, from the pixels that have data
		const Planes<const float> planes = planesOf<const float>(resampled);
		const size_t count = planes[0].size();
		const size_t step = std::max<size_t>(1, count / 1'000'000);
		std::array<double, 3> sky{};
		std::vector<float> values;
		for (size_t c = 0; c < planes.size(); ++c)
		{
			values.clear();
			for (size_t i = 0; i < count; i += step)
				if (hasData(planes, i))
					values.push_back(planes[c][i]);
			sky[c] = values.empty() ? 0.0 : factors[c] * median(values);
		}

		if (!referenceSky)
			referenceSky = commonSkyLevel(sky, mode, rgbMethod);
		for (size_t c = 0; c < offsets.size(); ++c)
			offsets[c] = (*referenceSky)[c] - sky[c];
		return offsets;
	}

	void applyBrightness(CMemoryBitmap& resampled, const std::array<double, 3>& factors, const std::array<double, 3>& offsets)
	{
		const auto isOne = [](const double factor) { return factor == 1.0; };
		const auto isZero = [](const double offset) { return offset == 0.0; };
		if (std::ranges::all_of(factors, isOne) && std::ranges::all_of(offsets, isZero))
			return;

		const Planes<float> planes = planesOf<float>(resampled);
		const size_t nrPlanes = resampled.IsMonochrome() ? 1 : 3;
		// A pixel that has data must not become 0, as that means "no data"
		constexpr double Smallest = 1e-3;
		const auto nrPixels = static_cast<std::ptrdiff_t>(planes[0].size());
#pragma omp parallel for schedule(static) default(shared)
		for (std::ptrdiff_t i = 0; i < nrPixels; ++i)
		{
			const auto pixel = static_cast<size_t>(i);
			if (!hasData(planes, pixel))
				continue;
			for (size_t c = 0; c < nrPlanes; ++c)
				planes[c][pixel] = static_cast<float>(std::max(factors[c] * planes[c][pixel] + offsets[c], Smallest));
		}
	}

	void limitToFullScale(CMemoryBitmap& bitmap)
	{
		const bool isGrey = bitmap.IsMonochrome();
		const int height = bitmap.Height();
#pragma omp parallel for schedule(static) default(shared)
		for (int y = 0; y < height; ++y)
		{
			for (int x = 0; x < bitmap.Width(); ++x)
			{
				const auto column = static_cast<size_t>(x);
				const auto row = static_cast<size_t>(y);
				double red = 0.0, green = 0.0, blue = 0.0;
				bitmap.GetPixel(column, row, red, green, blue);
				const double brightest = std::max({ red, green, blue });
				if (brightest <= FullScale)
					continue;
				const double scale = FullScale / brightest;
				if (isGrey)
					bitmap.SetPixel(column, row, scale * red);
				else
					bitmap.SetPixel(column, row, scale * red, scale * green, scale * blue);
			}
		}
	}
}
