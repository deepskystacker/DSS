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
#include <array>
#include <vector>
#include "MonoLuminance.h"
#include "ChannelCombinationSettings.h"
#include "ChannelCombine.h"
#include "MemoryBitmap.h"
#include "ztrace.h"

namespace DSS
{
	bool isLuminanceFilter(const QString& filter)
	{
		// Names that are in use, whatever the settings of the channel combination are
		for (const char* const name : { "L", "Lum", "Luminance", "Clear" })
			if (ChannelCombinationSettings::sameFilter(filter, QString{ name }))
				return true;
		ChannelCombinationSettings settings = ChannelCombinationSettings::load();
		settings.useLuminance = true;	// Otherwise it has no luminance filters
		return settings.isLuminance(filter);
	}

	bool applyMonoLuminance(CMemoryBitmap& colour, const CMemoryBitmap& mono)
	{
		ZFUNCTRACE_RUNTIME();
		const int width = colour.Width();
		const int height = colour.Height();
		if (mono.Width() != width || mono.Height() != height)
			return false;

		const auto colourAt = [&colour](const int x, const int y)
		{
			std::array<double, 3> value{};
			colour.GetPixel(static_cast<size_t>(x), static_cast<size_t>(y), value[0], value[1], value[2]);
			return value;
		};
		const auto monoAt = [&mono](const int x, const int y)
		{
			double value = 0.0;
			mono.GetPixel(static_cast<size_t>(x), static_cast<size_t>(y), value);
			return value;
		};
		const auto hasData = [](const std::array<double, 3>& value) { return value[0] > 0.0 || value[1] > 0.0 || value[2] > 0.0; };

		//
		// Only the pixels that both stacks have are compared.  They are collected without any gaps, as
		// the missing ones would spoil the sky level and the noise.  begins has the index of the
		// first one of each row.
		//
		std::vector<size_t> begins(static_cast<size_t>(height) + 1, 0);
#pragma omp parallel for schedule(static) default(shared)
		for (int y = 0; y < height; ++y)
		{
			size_t count = 0;
			for (int x = 0; x < width; ++x)
				if (monoAt(x, y) > 0.0 && hasData(colourAt(x, y)))
					++count;
			begins[static_cast<size_t>(y) + 1] = count;
		}
		for (size_t y = 0; y < static_cast<size_t>(height); ++y)
			begins[y + 1] += begins[y];
		const size_t count = begins.back();
		constexpr size_t Fewest = 1000;
		if (count < Fewest)
			return false;

		std::array<std::vector<float>, 3> planes;
		for (auto& plane : planes)
			plane.resize(count);
		std::vector<float> light(count);
#pragma omp parallel for schedule(static) default(shared)
		for (int y = 0; y < height; ++y)
		{
			size_t i = begins[static_cast<size_t>(y)];
			for (int x = 0; x < width; ++x)
			{
				const double value = monoAt(x, y);
				const auto rgb = colourAt(x, y);
				if (!(value > 0.0) || !hasData(rgb))
					continue;
				for (size_t c = 0; c < 3; ++c)
					planes[c][i] = static_cast<float>(rgb[c]);
				light[i++] = static_cast<float>(value);
			}
		}

		// The sky isn't part of the colours.  It is added again in the end.
		const auto subtractSky = [](std::vector<float>& plane)
		{
			const double sky = skyLevel(plane);
			for (float& value : plane)
				value -= static_cast<float>(sky);
			return sky;
		};
		const std::array<double, 3> sky{ subtractSky(planes[0]), subtractSky(planes[1]), subtractSky(planes[2]) };
		const double monoSky = subtractSky(light);

		// Without a filter all the colours count the same
		constexpr std::array<double, 3> Coefficients{ 1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0 };
		std::vector<float> brightness(count);
		for (size_t i = 0; i < count; ++i)
			brightness[i] = (planes[0][i] + planes[1][i] + planes[2][i]) / 3.0f;

		// What the mono stack has to be multiplied by to be as bright as the colours
		const double factor = signalRatio(brightness, skyNoise(brightness, 0.0), light, skyNoise(light, 0.0));
		if (!(factor > 0.0))
			return false;
		ZTRACE_RUNTIME("Mono lights as luminance: %zu pixels in common, multiplied by %.4f", count, factor);

		//
		// The cores of bright stars may be saturated in the mono stack, which collects more light, but not
		// in the colours.  They would become too dark.  So change over to the brightness of the colours
		// close to the largest value of the mono stack.  If that isn't saturated this does no harm.
		//
		std::vector<float> luminance = syntheticLuminance({ brightness, light });
		const double largest = std::ranges::max(light);
		for (size_t i = 0; i < count; ++i)
		{
			const double t = std::clamp((light[i] / largest - 0.8) / 0.15, 0.0, 1.0);
			luminance[i] = static_cast<float>(luminance[i] + t * (brightness[i] - luminance[i]));
		}
		scaleToLuminance(planes, luminance, Coefficients, 1.0);

#pragma omp parallel for schedule(static) default(shared)
		for (int y = 0; y < height; ++y)
		{
			size_t i = begins[static_cast<size_t>(y)];
			for (int x = 0; x < width; ++x)
			{
				const double value = monoAt(x, y);
				if (!(value > 0.0))
					continue;
				std::array<double, 3> rgb;
				if (hasData(colourAt(x, y)))
				{
					for (size_t c = 0; c < 3; ++c)
						rgb[c] = planes[c][i] + sky[c];
					++i;
				}
				else
					// Grey, on the same sky as the rest
					for (size_t c = 0; c < 3; ++c)
						rgb[c] = factor * (value - monoSky) + sky[c];

				// Keep the colour of pixels that are too bright for a file
				const double brightest = std::ranges::max(rgb);
				const double scale = brightest > FullScale ? FullScale / brightest : 1.0;
				colour.SetPixel(static_cast<size_t>(x), static_cast<size_t>(y),
					std::max(scale * rgb[0], 0.0), std::max(scale * rgb[1], 0.0), std::max(scale * rgb[2], 0.0));
			}
		}
		return true;
	}
}
