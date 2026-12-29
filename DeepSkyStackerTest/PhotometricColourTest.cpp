#include "pch.h"
#include "catch_amalgamated.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <functional>
#include <numbers>
#include <random>
#include <QTemporaryDir>
#include "PhotometricColour.h"
#include "StackedBitmap.h"

namespace
{
	constexpr int Width = 1200;
	constexpr int Height = 900;
	constexpr double Sun = 0.825;
	constexpr std::array<double, 3> Sky{ 0.030, 0.020, 0.025 };
	constexpr std::array<double, 3> Camera{ 0.8, 1.0, 0.6 };	// The sensitivity that has to be corrected

	fs::path inDirectory(const QTemporaryDir& directory, const char* name)
	{
		return fs::path{ directory.path().toStdU16String() } / name;
	}

	DSS::TanSipSolution createSolution()
	{
		DSS::TanSipSolution solution;
		solution.linear.crval1 = 359.9;		// So that the image includes RA 0
		solution.linear.crval2 = 40.0;
		solution.linear.crpix1 = 0.5 * Width;
		solution.linear.crpix2 = 0.5 * Height;
		solution.linear.cd11 = -0.0005;
		solution.linear.cd22 = 0.0005;
		solution.linear.ok = true;
		return solution;
	}

	struct Scene
	{
		DSS::StackedBitmap image;
		std::vector<DSS::CatalogueStar> catalogue;
	};

	// Stars on a grid.  A star like the Sun has the colour of Camera, and the others depend on BP-RP
	Scene createScene(const int columns, const int rows, const double brightness, const bool wrongStars = false, const bool monochrome = false)
	{
		std::mt19937 generator{ 4321 };
		std::normal_distribution noise{ 0.0, 0.0003 };
		std::uniform_real_distribution colour{ 0.45, 1.5 };
		std::uniform_real_distribution offset{ -0.5, 0.5 };
		std::array<std::vector<double>, 3> planes;
		for (size_t channel = 0; channel < 3; ++channel)
		{
			planes[channel].resize(static_cast<size_t>(Width) * Height);
			for (double& value : planes[channel])
				value = Sky[channel] + noise(generator);
		}

		Scene scene;
		const DSS::TanSipSolution solution = createSolution();
		int number = 0;
		for (int row = 0; row < rows; ++row)
		{
			for (int column = 0; column < columns; ++column, ++number)
			{
				const double x = (column + 0.5) * Width / columns + offset(generator);
				const double y = (row + 0.5) * Height / rows + offset(generator);
				const double bpRp = colour(generator);
				const double peak = brightness / (1.0 + number % 5);
				std::array<double, 3> light{ Camera[0] * std::exp(0.4 * (bpRp - Sun)), Camera[1], Camera[2] * std::exp(-0.4 * (bpRp - Sun)) };
				// Such as a variable star, or one with the wrong colour in the catalogue
				if (wrongStars && number % 6 == 0)
					light[0] *= 1.8;
				for (int dy = -14; dy <= 14; ++dy)
				{
					for (int dx = -14; dx <= 14; ++dx)
					{
						const int px = static_cast<int>(x) + dx;
						const int py = static_cast<int>(y) + dy;
						if (px < 0 || py < 0 || px >= Width || py >= Height)
							continue;
						const double profile = std::exp(-0.5 * ((px - x) * (px - x) + (py - y) * (py - y)) / (2.0 * 2.0));
						for (size_t channel = 0; channel < 3; ++channel)
							planes[channel][static_cast<size_t>(py) * Width + static_cast<size_t>(px)] += peak * light[channel] * profile;
					}
				}
				const auto [ra, dec] = solution.linear.pixelToWorld(x, y);
				scene.catalogue.push_back({ ra, dec, 10.0 - 2.5 * std::log10(peak), bpRp });
			}
		}

		scene.image.SetNrStackedFrames(1);
		REQUIRE(scene.image.Allocate(Width, Height, monochrome));
		for (int y = 0; y < Height; ++y)
		{
			for (int x = 0; x < Width; ++x)
			{
				const size_t pixel = static_cast<size_t>(y) * Width + static_cast<size_t>(x);
				scene.image.SetPixel(x, y, std::min(1.0, planes[0][pixel]), std::min(1.0, planes[1][pixel]), std::min(1.0, planes[2][pixel]));
			}
		}
		return scene;
	}

	void checkGains(const DSS::ColourCalibration& calibration)
	{
		REQUIRE(calibration.ok);
		REQUIRE(*std::ranges::min_element(calibration.gains) == Catch::Approx(1.0));
		REQUIRE(calibration.gains[0] / calibration.gains[1] == Catch::Approx(Camera[1] / Camera[0]).epsilon(0.01));
		REQUIRE(calibration.gains[2] / calibration.gains[1] == Catch::Approx(Camera[1] / Camera[2]).epsilon(0.01));
	}
}

TEST_CASE("Colour calibration finds the gains", "[Photometric]")
{
	const Scene scene = createScene(12, 9, 0.5);
	const auto calibration = DSS::calibrateColour(scene.image, createSolution(), scene.catalogue);
	checkGains(calibration);
	// The brightest fifth are left out, as they might be saturated
	REQUIRE(calibration.starsMeasured > 80);
	REQUIRE(calibration.starsUsed > 70);
	REQUIRE(calibration.scatter < 0.03);
}

TEST_CASE("Colour calibration ignores stars that don't fit", "[Photometric]")
{
	const Scene scene = createScene(12, 9, 0.5, true);
	const auto calibration = DSS::calibrateColour(scene.image, createSolution(), scene.catalogue);
	checkGains(calibration);
	REQUIRE(calibration.starsUsed <= calibration.starsMeasured - 15);
}

TEST_CASE("Colour calibration ignores saturated stars", "[Photometric]")
{
	// The brightest two of every five are clipped, or nearly so
	const Scene scene = createScene(12, 9, 1.5);
	const auto calibration = DSS::calibrateColour(scene.image, createSolution(), scene.catalogue);
	REQUIRE(calibration.starsMeasured <= 66);
	checkGains(calibration);
}

TEST_CASE("Colour calibration uses the distortion of the optics", "[Photometric]")
{
	const Scene scene = createScene(12, 9, 0.5);
	// The plain projection is 20 pixels out, which the distortion terms correct
	DSS::TanSipSolution solution = createSolution();
	solution.linear.crpix1 -= 20.0;
	REQUIRE_FALSE(DSS::calibrateColour(scene.image, solution, scene.catalogue).ok);
	solution.inverse.push_back({ 0, 0, 20.0, 0.0 });
	checkGains(DSS::calibrateColour(scene.image, solution, scene.catalogue));
}

TEST_CASE("Colour calibration fails when it can't work", "[Photometric]")
{
	SECTION("Too few stars")
	{
		const Scene scene = createScene(3, 2, 0.5);
		REQUIRE_FALSE(DSS::calibrateColour(scene.image, createSolution(), scene.catalogue).ok);
	}
	SECTION("Not solved")
	{
		const Scene scene = createScene(12, 9, 0.5);
		REQUIRE_FALSE(DSS::calibrateColour(scene.image, {}, scene.catalogue).ok);
	}
	SECTION("No catalogue")
	{
		const Scene scene = createScene(12, 9, 0.5);
		REQUIRE_FALSE(DSS::calibrateColour(scene.image, createSolution(), {}).ok);
	}
	SECTION("Monochrome")
	{
		const Scene scene = createScene(12, 9, 0.5, false, true);
		REQUIRE_FALSE(DSS::calibrateColour(scene.image, createSolution(), scene.catalogue).ok);
	}
}

TEST_CASE("Applying colour gains", "[Photometric]")
{
	Scene scene = createScene(12, 9, 0.5);
	const auto calibration = DSS::calibrateColour(scene.image, createSolution(), scene.catalogue);
	REQUIRE(calibration.ok);
	const auto at = [&scene](const int x, const int y)
	{
		std::array<double, 3> value{};
		scene.image.GetPixel(x, y, value[0], value[1], value[2]);
		return value;
	};
	scene.image.SetPixel(5, 5, 0.0, 0.0, 0.0);			// Outside the image
	scene.image.SetPixel(300, 200, 1.0, 1.0, 1.0);		// The middle of a saturated star
	scene.image.applyColourGains(calibration.gains);

	REQUIRE(at(5, 5) == std::array{ 0.0, 0.0, 0.0 });
	REQUIRE(at(300, 200) == std::array{ 1.0, 1.0, 1.0 });

	std::array<double, 3> sky{};
	int count = 0;
	for (int y = 95; y < 105; ++y)
	{
		for (int x = 95; x < 105; ++x, ++count)
		{
			const auto value = at(x, y);
			for (size_t channel = 0; channel < 3; ++channel)
				sky[channel] += value[channel];
		}
	}
	for (double& value : sky)
		value /= count;
	REQUIRE(sky[0] == Catch::Approx(sky[1]).margin(0.0004));
	REQUIRE(sky[2] == Catch::Approx(sky[1]).margin(0.0004));

	// It is right now, so doing it again has nothing to correct
	const auto again = DSS::calibrateColour(scene.image, createSolution(), scene.catalogue);
	REQUIRE(again.ok);
	for (const double gain : again.gains)
		REQUIRE(gain == Catch::Approx(1.0).epsilon(0.015));
}

TEST_CASE("Applying colour gains after a stretch", "[Photometric]")
{
	const std::array<double, 3> gains{ 1.25, 1.0, 1.6 };
	const DSS::StackedBitmap image = createScene(12, 9, 0.5).image;
	DSS::MTFStretchParameters stretch{ { 0.0f, 0.0f, 0.0f }, { 0.1f, 0.1f, 0.1f }, { 1.0f, 1.0f, 1.0f } };

	DSS::StackedBitmap before{ image };
	before.applyColourGains(gains);
	REQUIRE_FALSE(before.isStretchedColourCorrected());
	before.mtfStretch(stretch, 0.0f);
	DSS::StackedBitmap after{ image };
	after.mtfStretch(stretch, 0.0f);
	after.applyColourGains(gains);
	REQUIRE(after.isStretchedColourCorrected());

	// Without a black point it makes little difference which is done first
	double largest = 0.0;
	const auto compare = [&largest](const std::vector<float>& a, const std::vector<float>& b)
	{
		for (size_t i = 0; i < a.size(); ++i)
			largest = std::max(largest, static_cast<double>(std::abs(a[i] - b[i])));
	};
	compare(before.getRedPixels(), after.getRedPixels());
	compare(before.getGreenPixels(), after.getGreenPixels());
	compare(before.getBluePixels(), after.getBluePixels());
	REQUIRE(largest < 0.06);
}

TEST_CASE("The file of star colours", "[Photometric]")
{
	const QTemporaryDir directory;
	REQUIRE(directory.isValid());
	const fs::path file = inDirectory(directory, "stars.bin");

	// All over the sky, including both poles and either side of RA 0
	std::mt19937 generator{ 99 };
	std::uniform_real_distribution unit{ 0.0, 1.0 };
	std::vector<DSS::CatalogueStar> stars;
	for (int i = 0; i < 40000; ++i)
	{
		stars.push_back({ 360.0 * unit(generator), std::asin(2.0 * unit(generator) - 1.0) * 180.0 / std::numbers::pi,
			5.0 + 8.0 * unit(generator), -0.5 + 4.0 * unit(generator) });
	}
	stars.push_back({ 0.0, 90.0, 6.0, 1.0 });
	stars.push_back({ 0.0, -90.0, 6.0, 1.0 });
	DSS::StarColours::write(file, stars);

	const auto separation = [](const DSS::CatalogueStar& star, const double ra, const double dec)
	{
		constexpr double Degree = std::numbers::pi / 180.0;
		const double cosine = std::sin(star.dec * Degree) * std::sin(dec * Degree)
			+ std::cos(star.dec * Degree) * std::cos(dec * Degree) * std::cos((star.ra - ra) * Degree);
		return std::acos(std::clamp(cosine, -1.0, 1.0)) / Degree;
	};

	const auto [ra, dec, radius] = GENERATE(table<double, double, double>({
		{ 150.0, 20.0, 5.0 }, { 0.2, -35.0, 4.0 }, { 359.9, 60.0, 6.0 }, { 80.0, 88.0, 5.0 }, { 200.0, -90.0, 3.0 }, { 10.0, 0.0, 40.0 } }));
	const auto found = DSS::StarColours::read(file, ra, dec, radius);

	// The positions are rounded, so stars close to the limit may be on either side of it
	constexpr double Tolerance = 0.0001;
	const auto nearerThan = [&](const double limit)
		{ return std::ranges::count_if(stars, [&](const auto& star) { return separation(star, ra, dec) <= limit; }); };
	REQUIRE(std::ssize(found) >= nearerThan(radius - Tolerance));
	REQUIRE(std::ssize(found) <= nearerThan(radius + Tolerance));
	REQUIRE(found.size() > 10);
	REQUIRE(std::ranges::is_sorted(found, {}, &DSS::CatalogueStar::magnitude));

	const DSS::CatalogueStar& star = found[found.size() / 2];
	REQUIRE(std::ranges::any_of(stars, [&](const DSS::CatalogueStar& original)
		{
			return separation(star, original.ra, original.dec) < Tolerance && std::abs(star.magnitude - original.magnitude) < 0.001
				&& std::abs(star.colour - original.colour) < 0.001;
		}));
}

TEST_CASE("A damaged file of star colours", "[Photometric]")
{
	const QTemporaryDir directory;
	REQUIRE(directory.isValid());
	const fs::path file = inDirectory(directory, "stars.bin");
	REQUIRE_THROWS_AS(DSS::StarColours::read(file, 10.0, 10.0, 1.0), std::runtime_error);
	REQUIRE_FALSE(DSS::StarColours::isUsable(file));

	DSS::StarColours::write(file, { { 10.0, 10.0, 8.0, 1.0 }, { 10.1, 10.1, 9.0, 1.0 } });
	REQUIRE(DSS::StarColours::read(file, 10.0, 10.0, 1.0).size() == 2);
	REQUIRE(DSS::StarColours::isUsable(file));
	fs::resize_file(file, fs::file_size(file) - 4);
	REQUIRE_FALSE(DSS::StarColours::isUsable(file));
	REQUIRE_THROWS_AS(DSS::StarColours::read(file, 10.0, 10.0, 1.0), std::runtime_error);
	std::ofstream{ file } << "Something else";
	REQUIRE_THROWS_AS(DSS::StarColours::read(file, 10.0, 10.0, 1.0), std::runtime_error);
}
