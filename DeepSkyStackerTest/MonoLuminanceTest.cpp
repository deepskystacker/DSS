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
#include "catch_amalgamated.hpp"
#include <array>
#include <cmath>
#include <functional>
#include <random>
#include "ColorBitmap.h"
#include "GrayBitmap.h"
#include "MonoLuminance.h"

namespace
{
	constexpr int Width = 400;
	constexpr int Height = 200;
	constexpr std::array<double, 3> Sky{ 12.0, 9.0, 7.0 };
	constexpr std::array<double, 3> Colours{ 1.5, 1.0, 0.5 };

	// A nebula, the same in the left half and the right half, which has a bright star in each
	double signalAt(const int x, const int y)
	{
		const double dx = x % (Width / 2) - 100.0;
		const double dy = y - 100.0;
		const double squared = dx * dx + dy * dy;
		return 20.0 * std::exp(-squared / 800.0) + 100.0 * std::exp(-((dx - 50) * (dx - 50) + dy * dy) / 18.0);
	}

	struct Stacks
	{
		C96BitFloatColorBitmap colour;
		C32BitFloatGrayBitmap mono;
		std::mt19937 random{ 99 };

		Stacks(const double colourNoise, const double monoNoise, const double monoScale, const std::function<bool(int, int)>& hasColour,
			const std::function<bool(int, int)>& hasMono, const double monoLimit = 1e9)
		{
			REQUIRE(colour.Init(Width, Height));
			REQUIRE(mono.Init(Width, Height));
			std::normal_distribution<double> noise{ 0.0, 1.0 };
			for (int y = 0; y < Height; ++y)
			{
				for (int x = 0; x < Width; ++x)
				{
					const double signal = signalAt(x, y);
					std::array<double, 3> value{};
					for (size_t c = 0; c < 3; ++c)
						value[c] = Sky[c] + Colours[c] * signal + colourNoise * noise(random);
					const double grey = std::min(5.0 + monoScale * signal, monoLimit) + monoNoise * noise(random);
					if (hasColour(x, y))
						colour.SetPixel(static_cast<size_t>(x), static_cast<size_t>(y), value[0], value[1], value[2]);
					else
						colour.SetPixel(static_cast<size_t>(x), static_cast<size_t>(y), 0.0, 0.0, 0.0);
					mono.SetPixel(static_cast<size_t>(x), static_cast<size_t>(y), hasMono(x, y) ? grey : 0.0);
				}
			}
		}

		std::array<double, 3> at(const int x, const int y) const
		{
			std::array<double, 3> value{};
			colour.GetPixel(static_cast<size_t>(x), static_cast<size_t>(y), value[0], value[1], value[2]);
			return value;
		}
	};

	constexpr auto Everywhere = [](int, int) { return true; };
	constexpr auto RightHalf = [](const int x, int) { return x >= Width / 2; };

	// Mean and rms error of the brightness of the nebula, without the stars, compared with what it should be
	std::pair<double, double> errors(const Stacks& stacks, const int left)
	{
		double sum = 0.0, squares = 0.0;
		int count = 0;
		for (int y = 70; y < 130; ++y)
		{
			for (int x = left + 60; x < left + 130; ++x)
			{
				const auto [red, green, blue] = stacks.at(x, y);
				const double error = (red + green + blue - Sky[0] - Sky[1] - Sky[2]) / 3.0 - signalAt(x, y);
				sum += error;
				squares += error * error;
				++count;
			}
		}
		return { sum / count, std::sqrt(squares / count) };
	}
}

TEST_CASE("Mono lights that cover half of the field reduce its noise", "[MonoLuminance]")
{
	Stacks stacks{ 1.0, 0.3, 2.5, Everywhere, RightHalf };
	const Stacks before = stacks;
	REQUIRE(DSS::applyMonoLuminance(stacks.colour, stacks.mono));

	// Nothing changes where there are no mono lights
	bool same = true;
	for (int y = 0; y < Height; ++y)
		for (int x = 0; x < Width / 2; ++x)
			same = same && stacks.at(x, y) == before.at(x, y);
	CHECK(same);

	const auto [leftMean, leftNoise] = errors(stacks, 0);
	const auto [rightMean, rightNoise] = errors(stacks, Width / 2);
	CHECK(rightNoise < 0.5 * leftNoise);
	// No step in brightness: both are within 2 % of the nebula
	CHECK(std::abs(leftMean) < 0.3);
	CHECK(std::abs(rightMean) < 0.3);

	// The sky is as it was, and so are the colours
	std::array<double, 3> sky{}, nebula{};
	double expected = 0.0;
	int nrSky = 0;
	for (int y = 0; y < Height; ++y)
	{
		for (int x = Width / 2; x < Width; ++x)
		{
			const double signal = signalAt(x, y);
			const auto value = stacks.at(x, y);
			for (size_t c = 0; c < 3; ++c)
			{
				if (signal < 0.05)
					sky[c] += value[c];
				else if (signal > 10.0)
					nebula[c] += value[c] - Sky[c];
			}
			nrSky += signal < 0.05 ? 1 : 0;
			expected += signal > 10.0 ? signal : 0.0;
		}
	}
	REQUIRE(nrSky > 100);
	for (size_t c = 0; c < 3; ++c)
	{
		CHECK(sky[c] / nrSky == Catch::Approx(Sky[c]).margin(0.15));
		CHECK(nebula[c] / expected == Catch::Approx(Colours[c]).epsilon(0.02));
	}
}

TEST_CASE("A noisy mono stack doesn't spoil a good colour stack", "[MonoLuminance]")
{
	Stacks stacks{ 0.3, 5.0, 1.0, Everywhere, RightHalf };
	REQUIRE(DSS::applyMonoLuminance(stacks.colour, stacks.mono));
	CHECK(errors(stacks, Width / 2).second < 1.2 * errors(stacks, 0).second);
}

TEST_CASE("Pixels that only mono lights have are grey", "[MonoLuminance]")
{
	// The colours end in the middle of the nebula on the right
	const auto hasColour = [](const int x, int) { return x < 300; };
	Stacks stacks{ 0.2, 0.2, 2.5, hasColour, Everywhere };
	REQUIRE(DSS::applyMonoLuminance(stacks.colour, stacks.mono));
	for (const auto& [x, y] : { std::pair{ 305, 100 }, std::pair{ 310, 80 }, std::pair{ 350, 101 }, std::pair{ 395, 5 } })
	{
		CAPTURE(x, y);
		const auto value = stacks.at(x, y);
		const double signal = signalAt(x, y);
		for (size_t c = 0; c < 3; ++c)
			CHECK(value[c] - Sky[c] == Catch::Approx(signal).epsilon(0.03).margin(0.4));
	}
}

TEST_CASE("Stars that are saturated in the mono stack aren't darkened", "[MonoLuminance]")
{
	// The stars are more than twice as bright as this
	Stacks stacks{ 0.2, 0.2, 2.5, Everywhere, Everywhere, 130.0 };
	REQUIRE(DSS::applyMonoLuminance(stacks.colour, stacks.mono));
	const double signal = signalAt(150, 100);
	const auto value = stacks.at(150, 100);
	for (size_t c = 0; c < 3; ++c)
		CHECK(value[c] - Sky[c] == Catch::Approx(Colours[c] * signal).epsilon(0.05));
}

TEST_CASE("Mono lights that can't be compared with the colours aren't used", "[MonoLuminance]")
{
	const auto nowhere = [](int, int) { return false; };
	const auto corner = [](const int x, const int y) { return x < 20 && y < 20; };
	const bool overlap = GENERATE(true, false);
	Stacks stacks{ 1.0, 1.0, 1.0, Everywhere, overlap ? std::function<bool(int, int)>{ corner } : std::function<bool(int, int)>{ nowhere } };
	const Stacks before = stacks;
	CHECK_FALSE(DSS::applyMonoLuminance(stacks.colour, stacks.mono));
	CHECK(stacks.at(10, 10) == before.at(10, 10));

	C32BitFloatGrayBitmap other;
	REQUIRE(other.Init(50, 50));
	CHECK_FALSE(DSS::applyMonoLuminance(stacks.colour, other));
}
