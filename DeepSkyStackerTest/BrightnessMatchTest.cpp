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
#include <cmath>
#include <numbers>
#include <random>
#include <vector>
#include "BrightnessMatch.h"
#include "ColorBitmap.h"
#include "GrayBitmap.h"

namespace
{
	// What the stacking engine does with each light
	void match(CMemoryBitmap& light, const std::array<double, 3>& factors, const BACKGROUNDCALIBRATIONMODE mode,
		const RGBBACKGROUNDCALIBRATIONMETHOD rgbMethod, std::optional<std::array<double, 3>>& referenceSky)
	{
		DSS::applyBrightness(light, factors, DSS::backgroundOffsets(light, factors, mode, rgbMethod, referenceSky));
	}

	// North is up, and the pixels have the given size in arc seconds
	DSS::WCSInfo makeSolution(const double scale, const int width, const int height, const double east = 0.0)
	{
		DSS::WCSInfo wcs;
		wcs.crval1 = 20.0 + east / std::cos(58.0 * std::numbers::pi / 180.0);
		wcs.crval2 = 58.0;
		wcs.crpix1 = 0.5 * (width - 1);
		wcs.crpix2 = 0.5 * (height - 1);
		wcs.cd11 = wcs.cd22 = -scale / 3600.0;
		wcs.ok = true;
		return wcs;
	}

	struct Field
	{
		struct Star
		{
			double ra;
			double dec;
			double flux;	// Per square arc second
		};
		std::vector<Star> stars;
		std::vector<std::vector<DSS::FluxStar>> lists;
		std::vector<DSS::LightArea> areas;
		std::vector<size_t> groupOf;
		std::mt19937 random{ 321 };
		DSS::WCSInfo grid{ makeSolution(2.0, 2000, 1500) };

		Field()
		{
			std::uniform_real_distribution<double> x{ -3000.0, 5000.0 }, y{ -1000.0, 2500.0 }, magnitude{ 0.0, 4.0 };
			for (int i = 0; i < 1000; ++i)
			{
				const double column = x(random);
				const auto [ra, dec] = grid.pixelToWorld(column, y(random));
				stars.push_back({ ra, dec, 1000.0 * std::pow(10.0, -0.4 * magnitude(random)) });
			}
		}

		void add(const size_t group, const DSS::WCSInfo& solution, const int width, const int height, const std::array<double, 3>& brightness, const double noise = 0.02)
		{
			std::normal_distribution<double> error{ 1.0, noise };
			std::vector<DSS::FluxStar> list;
			for (const auto& [ra, dec, flux] : stars)
			{
				const auto position = solution.worldToPixel(ra, dec);
				if (!position)
					continue;
				const auto [x, y] = *position;
				if (x < 0.0 || y < 0.0 || x >= width || y >= height)
					continue;
				DSS::FluxStar star{ x, y };
				for (size_t c = 0; c < 3; ++c)
					star.flux[c] = brightness[c] * flux * error(random) / (solution.pixelScale() * solution.pixelScale());
				list.push_back(star);
			}
			lists.push_back(list);
			areas.push_back({ solution, width, height });
			groupOf.push_back(group);
		}

		std::vector<DSS::BrightnessFactors> measure(const size_t reference = 0) const
		{
			std::vector<DSS::LightStars> lights;
			for (size_t i = 0; i < lists.size(); ++i)
				lights.push_back({ areas[i], lists[i] });
			return DSS::measureBrightness(grid, lights, groupOf, reference);
		}
	};
}

TEST_CASE("The brightness of two setups is matched with their stars", "[BrightnessMatch]")
{
	Field field;
	for (int i = 0; i < 3; ++i)
	{
		field.add(0, field.grid, 2000, 1500, { 1.0, 1.0, 1.0 });
		field.add(1, makeSolution(3.5, 1500, 1200), 1500, 1200, { 0.5, 0.8, 1.6 });
	}
	// A wrong flux in every tenth star, e.g. because there is another one behind it
	for (size_t i = 0; i < field.lists[1].size(); i += 10)
		for (size_t light : { 1, 3, 5 })
			field.lists[light][i].flux = { 1e4, 1e4, 1e4 };
	const auto result = field.measure();
	REQUIRE(result.size() == 2);
	CHECK(result[0].factors == std::array<double, 3>{ 1.0, 1.0, 1.0 });
	REQUIRE(result[1].measured);
	CHECK(result[1].nrStars > 50);
	CHECK(result[1].spread < 0.1);
	// Resampling keeps the surface brightness, so the sizes of the pixels must not matter
	CHECK(result[1].factors[0] == Catch::Approx(1.0 / 0.5).epsilon(0.02));
	CHECK(result[1].factors[1] == Catch::Approx(1.0 / 0.8).epsilon(0.02));
	CHECK(result[1].factors[2] == Catch::Approx(1.0 / 1.6).epsilon(0.02));
}

TEST_CASE("Setups can be matched by way of another one", "[BrightnessMatch]")
{
	Field field;
	// Each overlaps the next, but the first and the last have nothing in common
	field.add(0, makeSolution(2.0, 2000, 1500, 0.0), 2000, 1500, { 1.0, 1.0, 1.0 });
	field.add(1, makeSolution(2.0, 2000, 1500, -0.7), 2000, 1500, { 2.0, 2.0, 2.0 });
	field.add(2, makeSolution(2.0, 2000, 1500, -1.4), 2000, 1500, { 4.0, 4.0, 4.0 });
	const auto result = field.measure();
	REQUIRE(result[2].measured);
	CHECK(result[1].factors[0] == Catch::Approx(0.5).epsilon(0.02));
	CHECK(result[2].factors[0] == Catch::Approx(0.25).epsilon(0.02));
}

TEST_CASE("Setups with too few common stars aren't matched", "[BrightnessMatch]")
{
	Field field;
	field.add(0, field.grid, 2000, 1500, { 1.0, 1.0, 1.0 });
	field.add(1, field.grid, 2000, 1500, { 3.0, 3.0, 3.0 });
	field.lists[1].resize(15);
	const auto result = field.measure();
	CHECK_FALSE(result[1].measured);
	CHECK(result[1].nrStars == 15);
	CHECK(result[1].factors == std::array<double, 3>{ 1.0, 1.0, 1.0 });
}

TEST_CASE("Applying the brightness leaves missing pixels alone", "[BrightnessMatch]")
{
	std::optional<std::array<double, 3>> referenceSky;
	const auto make = [](C96BitFloatColorBitmap& bitmap, const std::array<float, 3>& sky, const float star)
	{
		REQUIRE(bitmap.Init(100, 1));
		for (size_t c = 0; c < 3; ++c)
		{
			auto& pixels = (c == 0 ? bitmap.m_Red : c == 1 ? bitmap.m_Green : bitmap.m_Blue).m_vPixels;
			std::ranges::fill(pixels, sky[c]);
			// More than half have no data, which must not count for the sky
			std::fill_n(pixels.begin(), 60, 0.0f);
			pixels[99] = sky[c] + star;
			pixels[98] = 1.0f;
		}
	};
	C96BitFloatColorBitmap first, second;
	make(first, { 1000.0f, 1200.0f, 800.0f }, 5000.0f);
	make(second, { 3000.0f, 3000.0f, 3000.0f }, 10000.0f);

	SECTION("Without background calibration")
	{
		match(second, { 0.5, 1.0, 2.0 }, BCM_NONE, RBCM_MAXIMUM, referenceSky);
		CHECK_FALSE(referenceSky.has_value());
		CHECK(second.m_Red.m_vPixels[70] == Catch::Approx(1500.0));
		CHECK(second.m_Blue.m_vPixels[99] == Catch::Approx(26000.0));
		CHECK(second.m_Red.m_vPixels[10] == 0.0f);
	}
	SECTION("For each channel")
	{
		const auto before = first.m_Green.m_vPixels;
		match(first, { 1.0, 1.0, 1.0 }, BCM_PERCHANNEL, RBCM_MAXIMUM, referenceSky);
		CHECK(first.m_Green.m_vPixels == before);
		match(second, { 0.5, 0.5, 0.5 }, BCM_PERCHANNEL, RBCM_MAXIMUM, referenceSky);
		CHECK(second.m_Red.m_vPixels[70] == Catch::Approx(1000.0));
		CHECK(second.m_Green.m_vPixels[70] == Catch::Approx(1200.0));
		CHECK(second.m_Blue.m_vPixels[99] == Catch::Approx(5800.0));
		CHECK(second.m_Blue.m_vPixels[10] == 0.0f);
		// Dark pixels still have data
		CHECK(second.m_Blue.m_vPixels[98] > 0.0f);
	}
	SECTION("For all channels together")
	{
		const auto [method, sky] = GENERATE(std::pair{ RBCM_MINIMUM, 800.0 }, std::pair{ RBCM_MIDDLE, 1000.0 }, std::pair{ RBCM_MAXIMUM, 1200.0 });
		match(first, { 1.0, 1.0, 1.0 }, BCM_RGB, method, referenceSky);
		match(second, { 0.5, 0.5, 0.5 }, BCM_RGB, method, referenceSky);
		for (const auto* const bitmap : { &first, &second })
		{
			CHECK(bitmap->m_Red.m_vPixels[70] == Catch::Approx(sky));
			CHECK(bitmap->m_Blue.m_vPixels[99] == Catch::Approx(sky + 5000.0));
		}
	}
}

TEST_CASE("Pixels above full scale keep their colour", "[BrightnessMatch]")
{
	C96BitFloatColorBitmap bitmap;
	REQUIRE(bitmap.Init(2, 1));
	bitmap.SetPixel(size_t{ 0 }, size_t{ 0 }, 512.0, 256.0, 128.0);
	bitmap.SetPixel(size_t{ 1 }, size_t{ 0 }, 200.0, 100.0, 50.0);
	DSS::limitToFullScale(bitmap);
	double red = 0.0, green = 0.0, blue = 0.0;
	bitmap.GetPixel(size_t{ 0 }, size_t{ 0 }, red, green, blue);
	CHECK(red <= 256.0);
	CHECK(red > 255.0);
	CHECK(red / green == Catch::Approx(2.0));
	CHECK(red / blue == Catch::Approx(4.0));
	bitmap.GetPixel(size_t{ 1 }, size_t{ 0 }, red, green, blue);
	CHECK(red == Catch::Approx(200.0));
}
