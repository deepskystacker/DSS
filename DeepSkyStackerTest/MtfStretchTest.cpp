#include "pch.h"
#include "catch_amalgamated.hpp"
#include <array>
#include "StackedBitmap.h"

namespace
{
	using Colour = std::array<float, 3>;

	// What Autostretch might set for an image with a colour cast, with the channels not linked
	constexpr DSS::MTFStretchParameters Separate{ { 0.010f, 0.015f, 0.009f }, { 0.004f, 0.006f, 0.008f }, { 1.0f, 1.0f, 1.0f } };
	constexpr DSS::MTFStretchParameters Linked{ { 0.0f, 0.0f, 0.0f }, { 0.01f, 0.01f, 0.01f }, { 1.0f, 1.0f, 1.0f } };

	Colour stretch(const Colour& colour, const DSS::MTFStretchParameters& parameters, const float preserveColour)
	{
		// The pixel values are 0 to 1 already, so there is no need to normalise them
		DSS::StackedBitmap pixel;
		pixel.SetNrStackedFrames(1);
		REQUIRE(pixel.Allocate(1, 1, false));
		pixel.SetPixel(0, 0, colour[0], colour[1], colour[2]);
		pixel.mtfStretch(parameters, preserveColour);
		return { pixel.getRedPixels()[0], pixel.getGreenPixels()[0], pixel.getBluePixels()[0] };
	}

	float mtf(const float b, const float x)
	{
		return (b - 1.0f) * x / ((2.0f * b - 1.0f) * x - b);
	}
}

TEST_CASE("MTF stretch without preserving colour stretches the channels separately", "[MtfStretch]")
{
	const Colour colour{ 0.1f, 0.05f, 0.03f };
	const Colour result = stretch(colour, Separate, 0.0f);
	for (size_t i = 0; i < 3; ++i)
		CHECK(result[i] == Catch::Approx(mtf(Separate.midtoneBalance[i], (colour[i] - Separate.clipPoint[i]) / (1.0f - Separate.clipPoint[i]))));

	// There must be no jump when the slider leaves zero.  This also shows that splitting the curves is exact.
	const Colour nearly = stretch(colour, Separate, 1.0e-6f);
	for (size_t i = 0; i < 3; ++i)
		CHECK(nearly[i] == Catch::Approx(result[i]).margin(1.0e-4));
}

TEST_CASE("MTF stretch preserves the ratios of the channels", "[MtfStretch]")
{
	const Colour colour{ 0.012f, 0.008f, 0.004f };
	const Colour full = stretch(colour, Linked, 1.0f);
	CHECK(full[0] / full[2] == Catch::Approx(3.0).epsilon(0.001));
	CHECK(full[1] / full[2] == Catch::Approx(2.0).epsilon(0.001));

	// More of it means more colour
	const Colour none = stretch(colour, Linked, 0.0f);
	const Colour half = stretch(colour, Linked, 0.5f);
	CHECK(none[0] / none[2] < half[0] / half[2]);
	CHECK(half[0] / half[2] < full[0] / full[2]);
}

TEST_CASE("MTF stretch keeps grey neutral", "[MtfStretch]")
{
	const float amount = GENERATE(0.0f, 0.5f, 1.0f);
	const float level = GENERATE(0.0f, 0.001f, 0.1f, 0.9f, 1.0f);
	CAPTURE(amount, level);
	const Colour grey = stretch({ level, level, level }, Linked, amount);
	for (const float value : grey)
		CHECK(value == Catch::Approx(mtf(0.01f, level)).margin(1.0e-5));
}

TEST_CASE("MTF stretch keeps the sky neutral that the separate curves made neutral", "[MtfStretch]")
{
	// The sky level of each channel that its own curve puts at 0.125
	Colour sky;
	for (size_t i = 0; i < 3; ++i)
	{
		const float clip = Separate.clipPoint[i];
		sky[i] = clip + (1.0f - clip) * mtf(1.0f - Separate.midtoneBalance[i], 0.125f);
	}
	const float amount = GENERATE(0.0f, 0.5f, 1.0f);
	for (const float value : stretch(sky, Separate, amount))
		CHECK(value == Catch::Approx(0.125).margin(0.001));
}

TEST_CASE("MTF stretch of extreme pixels stays in range", "[MtfStretch]")
{
	const float red = GENERATE(0.0f, 0.005f, 0.3f, 1.0f);
	const float green = GENERATE(0.0f, 0.005f, 0.3f, 1.0f);
	const float blue = GENERATE(0.0f, 0.005f, 0.3f, 1.0f);
	const float midtone = GENERATE(0.0f, 0.002f, 0.5f, 1.0f);
	const float amount = GENERATE(0.0f, 0.5f, 1.0f);
	CAPTURE(red, green, blue, midtone, amount);
	const Colour result = stretch({ red, green, blue }, { { 0.0f, 0.01f, 0.0f }, { midtone, 0.01f, 0.5f }, { 1.0f, 1.0f, 0.9f } }, amount);
	for (const float value : result)
	{
		CHECK(value >= 0.0f);	// Also fails if it is not a number
		CHECK(value <= 1.0f);
	}
}

TEST_CASE("Preserving colour doesn't affect a monochrome MTF stretch", "[MtfStretch]")
{
	DSS::StackedBitmap pixel;
	pixel.SetNrStackedFrames(1);
	REQUIRE(pixel.Allocate(1, 1, true));
	pixel.SetPixel(0, 0, 0.05, 0.05, 0.05);
	pixel.mtfStretch(Linked, 1.0f);
	CHECK(pixel.getRedPixels()[0] == Catch::Approx(mtf(0.01f, 0.05f)));
}
