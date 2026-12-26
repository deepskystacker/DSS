#include "pch.h"
#include "catch_amalgamated.hpp"
#include <random>
#include "StackedBitmap.h"

namespace
{
	constexpr int Width = 300;
	constexpr int Height = 200;

	struct Result
	{
		float beta;
		float blackPoint;
		float whitePoint;
		double sky;		// Brightness of the sky after the stretch
	};

	// Autostretch an image with noise around the sky level.  A part of it is covered by a nebula
	// of up to 40 sigma, and another part isn't covered by any frame, so is black.
	Result autoStretch(const float sky, const float sigma, const double nebula, const double empty, const bool monochrome)
	{
		std::mt19937 generator{ 1 };
		// Scale unit noise, as a normal_distribution must not have a sigma of zero
		std::normal_distribution<float> noise{ 0.0f, 1.0f };
		std::uniform_real_distribution<float> brightness{ 0.0f, 40.0f * sigma };

		// The pixel values are 0 to 1 already, so there is no need to normalise them
		DSS::StackedBitmap bitmap;
		bitmap.SetNrStackedFrames(1);
		REQUIRE(bitmap.Allocate(Width, Height, monochrome));
		for (int y = 0; y < Height; ++y)
		{
			for (int x = 0; x < Width; ++x)
			{
				double value = 0.0;
				if (x >= empty * Width)
				{
					value = sky + sigma * noise(generator);
					if (y < nebula * Height)
						value += brightness(generator);
				}
				bitmap.SetPixel(x, y, value, value, value);
			}
		}

		Result result{};
		bitmap.asinhComputeAutoStretchParameters(true, result.beta, result.blackPoint, result.whitePoint);

		DSS::StackedBitmap pixel;
		pixel.SetNrStackedFrames(1);
		REQUIRE(pixel.Allocate(1, 1, monochrome));
		pixel.SetPixel(0, 0, sky, sky, sky);
		pixel.asinhStretch(result.beta, result.blackPoint, result.whitePoint, true, false);
		result.sky = pixel.getRedPixels()[0];
		return result;
	}
}

TEST_CASE("Asinh autostretch puts the sky at the target", "[AsinhStretch]")
{
	const bool monochrome = GENERATE(true, false);
	const auto [sky, sigma] = GENERATE(table<float, float>({ { 0.02f, 0.002f }, { 0.02f, 0.0001f }, { 0.1f, 0.002f }, { 0.3f, 0.002f } }));
	const double nebula = GENERATE(0.0, 0.15, 0.4);
	const double empty = GENERATE(0.0, 0.6);
	CAPTURE(monochrome, sky, sigma, nebula, empty);

	const Result result = autoStretch(sky, sigma, nebula, empty, monochrome);
	CHECK(result.blackPoint < sky);
	CHECK(result.blackPoint > sky - 4.0f * sigma);
	CHECK(result.beta > 0.0f);
	CHECK(result.beta < DSS::StackedBitmap::MaxAsinhBeta);
	// The nebula is up to 40 sigma, but if there is none the noise must not be stretched to fill the range.  A large
	// nebula makes the measured noise higher, and with it the least distance to the white point.
	CHECK(result.whitePoint > sky + 40.0f * sigma);
	CHECK(result.whitePoint < sky + 130.0f * sigma);
	// The nebula raises the median a bit, which makes the sky darker
	CHECK(result.sky > 0.08);
	CHECK(result.sky < 0.135);
}

TEST_CASE("Asinh autostretch of unusual images", "[AsinhStretch]")
{
	// No noise: the black point stays at zero, and the sky must not become black
	const Result flat = autoStretch(0.02f, 0.0f, 0.0, 0.0, true);
	CHECK(flat.blackPoint == 0.0f);
	CHECK(flat.sky == Catch::Approx(0.125).margin(0.001));

	// Nothing in it at all
	const Result black = autoStretch(0.02f, 0.002f, 0.0, 1.0, true);
	CHECK(black.beta == 0.0f);
	CHECK(black.blackPoint == 0.0f);
	CHECK(black.whitePoint == 1.0f);

	// Brighter than the target already
	const Result bright = autoStretch(0.5f, 0.1f, 0.0, 0.0, true);
	CHECK(bright.beta == 0.0f);
}

// The stars of a cluster must not put the white point near full scale, as that makes most of them dim
TEST_CASE("Asinh autostretch of a star field", "[AsinhStretch]")
{
	std::mt19937 generator{ 1 };
	std::normal_distribution<float> noise{ 0.06f, 0.002f };
	DSS::StackedBitmap bitmap;
	bitmap.SetNrStackedFrames(1);
	REQUIRE(bitmap.Allocate(Width, Height, true));
	for (int y = 0; y < Height; ++y)
	{
		for (int x = 0; x < Width; ++x)
		{
			const double value = x % 20 == 0 && y % 20 == 0 ? 0.9 : noise(generator);	// 0.25% are stars
			bitmap.SetPixel(x, y, value, value, value);
		}
	}

	float beta{}, blackPoint{}, whitePoint{};
	bitmap.asinhComputeAutoStretchParameters(true, beta, blackPoint, whitePoint);
	CHECK(whitePoint == Catch::Approx(blackPoint + 0.2f * (1.0f - blackPoint)).epsilon(1e-4));
	CHECK(beta > 0.0f);
}

TEST_CASE("Asinh white point", "[AsinhStretch]")
{
	const auto stretch = [](const std::array<double, 3>& colour, const float beta, const float blackPoint, const float whitePoint)
	{
		DSS::StackedBitmap pixel;
		pixel.SetNrStackedFrames(1);
		REQUIRE(pixel.Allocate(1, 1, false));
		pixel.SetPixel(0, 0, colour[0], colour[1], colour[2]);
		pixel.asinhStretch(beta, blackPoint, whitePoint, true, false);
		return std::array{ pixel.getRedPixels()[0], pixel.getGreenPixels()[0], pixel.getBluePixels()[0] };
	};
	const float beta = GENERATE(0.0f, 50.0f);
	CAPTURE(beta);

	// Nothing is clipped: brighter pixels are always brighter afterwards too, and only full scale becomes 1.
	// The steps must be smooth, so there is no kink where the compression starts.
	double previous = 0.0, previousStep = 0.0;
	for (int i = 1; i <= 100; ++i)
	{
		const double level = 0.01 * std::pow(100.0, i / 100.0);
		const double value = stretch({ level, level, level }, beta, 0.01f, 0.1f)[0];
		CAPTURE(level);
		CHECK(value > previous);
		CHECK(value <= 1.0);
		if (i > 1)
			CHECK(std::abs(value - previous - previousStep) < 0.01);
		previousStep = value - previous;
		previous = value;
	}
	CHECK(previous == Catch::Approx(1.0).margin(1e-5));

	// At the white point the image must still be bright
	CHECK(stretch({ 0.1, 0.1, 0.1 }, beta, 0.01f, 0.1f)[0] > 0.8f);

	// With the white point at full scale it is the plain asinh function
	if (beta > 0.0f)
		CHECK(stretch({ 0.5, 0.5, 0.5 }, beta, 0.0f, 1.0f)[0] == Catch::Approx(std::asinh(beta * 0.5) / std::asinh(beta)).epsilon(1e-4));

	// Below it, the ratio of the colours is kept
	const auto faint = stretch({ 0.03, 0.02, 0.01 }, beta, 0.0f, 0.1f);
	CHECK(faint[0] / faint[2] == Catch::Approx(3.0).epsilon(1e-3));
	CHECK(faint[1] / faint[2] == Catch::Approx(2.0).epsilon(1e-3));

	// A bright, strongly coloured pixel isn't over 1, and keeps the order of its colours
	const auto red = stretch({ 0.9, 0.2, 0.05 }, beta, 0.0f, 0.1f);
	CHECK(red[0] <= 1.0f);
	CHECK(red[1] < red[0]);
	CHECK(red[2] < red[1]);

	// A white point below the black point must not give anything invalid
	for (const float value : stretch({ 0.3, 0.2, 0.1 }, beta, 0.2f, 0.1f))
	{
		CHECK(value >= 0.0f);
		CHECK(value <= 1.0f);
	}
}

TEST_CASE("Asinh stretch with a neutral sky", "[AsinhStretch]")
{
	// A strong colour cast, compared with the noise.  The left quarter isn't covered by any frame, and the
	// top fifth has a red nebula.
	constexpr std::array sky{ 0.0117f, 0.0185f, 0.0109f };
	std::mt19937 generator{ 1 };
	std::normal_distribution<float> noise{ 0.0f, 0.0002f };
	DSS::StackedBitmap bitmap;
	bitmap.SetNrStackedFrames(1);
	REQUIRE(bitmap.Allocate(Width, Height, false));
	for (int y = 0; y < Height; ++y)
		for (int x = Width / 4; x < Width; ++x)
			bitmap.SetPixel(x, y, sky[0] + noise(generator) + (y < Height / 5 ? 0.003 : 0.0), sky[1] + noise(generator), sky[2] + noise(generator));

	float beta{}, blackPoint{}, whitePoint{};
	bitmap.asinhComputeAutoStretchParameters(true, beta, blackPoint, whitePoint);
	bitmap.asinhStretch(beta, blackPoint, whitePoint, true, true);

	const auto mean = [](const std::vector<float>& plane, const int firstRow, const int lastRow)
	{
		double sum = 0.0;
		for (int y = firstRow; y < lastRow; ++y)
			for (int x = Width / 4; x < Width; ++x)
				sum += plane[static_cast<size_t>(y) * Width + x];
		return sum / ((lastRow - firstRow) * (Width - Width / 4));
	};
	const double red = mean(bitmap.getRedPixels(), Height / 5, Height);
	const double green = mean(bitmap.getGreenPixels(), Height / 5, Height);
	const double blue = mean(bitmap.getBluePixels(), Height / 5, Height);
	CHECK(green > 0.08);
	CHECK(green < 0.16);
	CHECK(red == Catch::Approx(green).margin(0.02));
	CHECK(blue == Catch::Approx(green).margin(0.02));

	// The nebula must still be red
	CHECK(mean(bitmap.getRedPixels(), 0, Height / 5) > 2.0 * mean(bitmap.getGreenPixels(), 0, Height / 5));

	// The empty part must stay black
	CHECK(bitmap.getRedPixels()[0] == 0.0f);
	CHECK(bitmap.getGreenPixels()[0] == 0.0f);
	CHECK(bitmap.getBluePixels()[0] == 0.0f);
}
