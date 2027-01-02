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
#include "FineAlignment.h"

namespace
{
	constexpr double Scale = 2.0;		// Arc seconds per pixel of the grid
	constexpr int Width = 3000;
	constexpr int Height = 2000;

	DSS::WCSInfo makeSolution(const double scale, const double degrees, const int width, const int height, const double north = 0.0)
	{
		const double s = scale / 3600.0;
		const double angle = degrees * std::numbers::pi / 180.0;
		DSS::WCSInfo wcs;
		wcs.crval1 = 20.0;
		wcs.crval2 = 58.0 + north;
		wcs.crpix1 = 0.5 * (width - 1);
		wcs.crpix2 = 0.5 * (height - 1);
		wcs.cd11 = -s * std::cos(angle);
		wcs.cd12 = s * std::sin(angle);
		wcs.cd21 = -s * std::sin(angle);
		wcs.cd22 = -s * std::cos(angle);
		wcs.ok = true;
		return wcs;
	}

	// Lights of the same random stars, whose plate solutions aren't quite right
	struct Lights
	{
		DSS::WCSInfo grid{ makeSolution(Scale, 0.0, Width, Height) };
		std::vector<std::pair<double, double>> sky;
		std::vector<DSS::WCSInfo> right;
		std::vector<DSS::LightArea> areas;
		std::vector<std::vector<DSS::FluxStar>> stars;
		std::mt19937 random{ 12345 };

		explicit Lights(const int nrStars = 300)
		{
			std::uniform_real_distribution<double> x{ -500.0, Width + 500.0 }, y{ -500.0, Height + 500.0 };
			for (int i = 0; i < nrStars; ++i)
			{
				const double starX = x(random);
				sky.push_back(grid.pixelToWorld(starX, y(random)));
			}
		}

		// The errors are in pixels of the light and in degrees.  noise is that of the stars.
		void add(const DSS::WCSInfo& solution, const int width, const int height, const double errorX, const double errorY,
			const double turned = 0.0, const double noise = 0.0, const double scaleError = 1.0)
		{
			std::normal_distribution<double> error{ 0.0, 1.0 };
			std::vector<DSS::FluxStar> found;
			for (const auto& [ra, dec] : sky)
			{
				const auto position = solution.worldToPixel(ra, dec);
				REQUIRE(position.has_value());
				const double x = std::get<0>(*position) + noise * error(random);
				const double y = std::get<1>(*position) + noise * error(random);
				if (x >= 0.0 && y >= 0.0 && x < width && y < height)
					found.push_back({ x, y, {} });
			}
			DSS::WCSInfo wrong = solution;
			wrong.crpix1 += errorX;
			wrong.crpix2 += errorY;
			const double c = std::cos(turned * std::numbers::pi / 180.0) * scaleError;
			const double s = std::sin(turned * std::numbers::pi / 180.0) * scaleError;
			wrong.cd11 = solution.cd11 * c + solution.cd12 * s;
			wrong.cd12 = solution.cd12 * c - solution.cd11 * s;
			wrong.cd21 = solution.cd21 * c + solution.cd22 * s;
			wrong.cd22 = solution.cd22 * c - solution.cd21 * s;
			right.push_back(solution);
			areas.push_back({ wrong, width, height });
			stars.push_back(std::move(found));
		}

		std::vector<DSS::GridCorrection> measure() const
		{
			std::vector<DSS::LightStars> input;
			for (size_t n = 0; n < areas.size(); ++n)
				input.push_back({ areas[n], stars[n] });
			return DSS::measureGridCorrections(grid, input);
		}

		//
		// Where a pixel of the light is put in a result with the given grid, less where it belongs.  The
		// resampler goes the other way, from the grid to the light.
		//
		std::pair<double, double> errorAt(const DSS::GridCorrection& correction, const size_t light, const double x, const double y, const DSS::WCSInfo& result) const
		{
			const auto [ra, dec] = areas[light].solution.pixelToWorld(x, y);
			const auto put = correction.applyTo(result).worldToPixel(ra, dec);
			const auto [rightRa, rightDec] = right[light].pixelToWorld(x, y);
			const auto belongs = result.worldToPixel(rightRa, rightDec);
			REQUIRE(put.has_value());
			REQUIRE(belongs.has_value());
			return { std::get<0>(*put) - std::get<0>(*belongs), std::get<1>(*put) - std::get<1>(*belongs) };
		}

		// The largest distance between what should be the same place, in the corners and the centre
		// of two lights that have the same right solution
		double difference(const std::vector<DSS::GridCorrection>& corrections, const size_t first, const size_t second, const DSS::WCSInfo& result) const
		{
			double largest = 0.0;
			for (const double u : { 0.0, 0.5, 1.0 })
			{
				for (const double v : { 0.0, 0.5, 1.0 })
				{
					const auto [x1, y1] = errorAt(corrections[first], first, u * (areas[first].width - 1), v * (areas[first].height - 1), result);
					const auto [x2, y2] = errorAt(corrections[second], second, u * (areas[second].width - 1), v * (areas[second].height - 1), result);
					largest = std::max(largest, std::hypot(x1 - x2, y1 - y2));
				}
			}
			return largest;
		}
	};
}

TEST_CASE("Errors of plate solutions are found with the stars", "[FineAlignment]")
{
	Lights lights;
	const DSS::WCSInfo fine = lights.grid;
	// Another scale, turned, and a smaller field
	const DSS::WCSInfo coarse = makeSolution(3.0, 77.0, 1500, 1200);
	lights.add(fine, Width, Height, 0.4, -0.3, 0.01);
	lights.add(fine, Width, Height, -0.5, 0.2, -0.008, 0.0, 1.0002);
	lights.add(coarse, 1500, 1200, 0.3, 0.6, 0.01);
	lights.add(coarse, 1500, 1200, -0.4, -0.2);
	lights.add(fine, Width, Height, 0.1, 0.1);

	const auto corrections = lights.measure();
	REQUIRE(corrections.size() == 5);
	for (const auto& correction : corrections)
		CHECK(correction.measured);

	// Also with 3x drizzle and another origin
	DSS::WCSInfo drizzled = lights.grid;
	drizzled.cd11 /= 3.0;
	drizzled.cd12 /= 3.0;
	drizzled.cd21 /= 3.0;
	drizzled.cd22 /= 3.0;
	drizzled.crpix1 = 3.0 * (lights.grid.crpix1 + 0.5) - 0.5 - 700.0;
	drizzled.crpix2 = 3.0 * (lights.grid.crpix2 + 0.5) - 0.5 + 100.0;
	for (const auto& [grid, limit] : { std::pair{ lights.grid, 0.02 }, std::pair{ drizzled, 0.06 } })
	{
		CHECK(lights.difference(corrections, 0, 1, grid) < limit);
		CHECK(lights.difference(corrections, 0, 4, grid) < limit);
		CHECK(lights.difference(corrections, 2, 3, grid) < limit);
		// The centres of both setups are at the same place on the sky
		const auto [x1, y1] = lights.errorAt(corrections[0], 0, 0.5 * (Width - 1), 0.5 * (Height - 1), grid);
		const auto [x2, y2] = lights.errorAt(corrections[2], 2, 0.5 * 1499, 0.5 * 1199, grid);
		CHECK(std::hypot(x1 - x2, y1 - y2) < limit);
		// The average of lights with such errors can't be far from the right position
		CHECK(std::hypot(x1, y1) < 20.0 * limit);
	}
	CHECK(lights.difference(std::vector<DSS::GridCorrection>(5), 0, 1, lights.grid) > 0.8);
}

TEST_CASE("Inaccurate and wrong stars hardly affect the correction", "[FineAlignment]")
{
	Lights lights;
	const int nrLights = GENERATE(2, 3, 8);
	CAPTURE(nrLights);
	for (int i = 0; i < nrLights; ++i)
		lights.add(lights.grid, Width, Height, 0.4 * (i % 3 - 1), 0.3 * (i % 2), 0.0, 0.15);
	// Every 8th star of a light is somewhere near another one
	std::uniform_real_distribution<double> error{ -2.5, 2.5 };
	for (size_t i = 0; i < lights.stars[0].size(); i += 8)
	{
		lights.stars[0][i].x += error(lights.random);
		lights.stars[0][i].y += error(lights.random);
	}
	const auto corrections = lights.measure();
	for (size_t n = 1; n < corrections.size(); ++n)
	{
		REQUIRE(corrections[n].measured);
		CHECK(lights.difference(corrections, 0, n, lights.grid) < 0.12);
	}
}

TEST_CASE("Lights that can't be corrected are left as they are", "[FineAlignment]")
{
	Lights lights;
	for (const double shift : { 0.3, -0.2, 0.1, -0.1 })
		lights.add(lights.grid, Width, Height, shift, 0.0);

	SECTION("Too far away")
	{
		lights.add(lights.grid, Width, Height, 2.6, 0.5);
	}
	SECTION("Too few stars")
	{
		lights.add(lights.grid, Width, Height, 0.5, 0.5);
		lights.stars.back().resize(15);
	}
	SECTION("No stars")
	{
		lights.add(lights.grid, Width, Height, 0.5, 0.5);
		lights.stars.back().clear();
	}
	SECTION("Somewhere else")
	{
		lights.add(makeSolution(Scale, 0.0, Width, Height, 3.0), Width, Height, 0.5, 0.5);
	}
	SECTION("Not solved")
	{
		lights.add(lights.grid, Width, Height, 0.5, 0.5);
		lights.areas.back().solution.ok = false;
	}
	const auto corrections = lights.measure();
	REQUIRE(corrections.size() == 5);
	CHECK_FALSE(corrections[4].measured);
	const DSS::WCSInfo same = corrections[4].applyTo(lights.grid);
	CHECK(same.crpix1 == lights.grid.crpix1);
	CHECK(same.cd11 == lights.grid.cd11);
	for (size_t n = 0; n < 4; ++n)
		CHECK(corrections[n].measured);
	// The others aren't affected
	CHECK(lights.difference(corrections, 0, 1, lights.grid) < 0.02);
	const auto [x, y] = lights.errorAt(corrections[0], 0, 1000.0, 1000.0, lights.grid);
	CHECK(std::hypot(x, y) < 0.1);
}

TEST_CASE("A light that overlaps the others a little is only shifted", "[FineAlignment]")
{
	Lights lights{ 1500 };
	for (const double shift : { 0.3, -0.3, 0.1, -0.1 })
		lights.add(lights.grid, Width, Height, shift, 0.0, 0.0, 0.3);
	// All but the last 200 rows are outside of the others
	const double north = (Height - 200) * Scale / 3600.0;
	lights.add(makeSolution(Scale, 0.0, Width, Height, north), Width, Height, 0.8, -0.6, 0.0, 0.3);
	const auto corrections = lights.measure();
	REQUIRE(corrections[4].measured);
	for (const double y : { 0.0, Height - 1.0 })
	{
		const auto [errorX, errorY] = lights.errorAt(corrections[4], 4, 0.5 * Width, y, lights.grid);
		CHECK(std::hypot(errorX, errorY) < 0.3);
	}
}

TEST_CASE("Nothing is corrected without other lights", "[FineAlignment]")
{
	Lights lights;
	CHECK(lights.measure().empty());
	lights.add(lights.grid, Width, Height, 0.5, 0.5);
	CHECK_FALSE(lights.measure().front().measured);
}
