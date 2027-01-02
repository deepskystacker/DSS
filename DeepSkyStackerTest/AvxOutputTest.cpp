#include "pch.h"
#include "catch_amalgamated.hpp"

#include <random>
#include "GrayBitmap.h"
#include "GreyMultiBitmap.h"

// Tests of the code that combines the pixels of all the frames, see avx_output.cpp

TEST_CASE("Kappa-sigma clipping doesn't reject all of the values if they are close together", "[AVX][Output]")
{
	// The variance of these values is about as large as the error that it has if it is calculated from
	// a sum with the precision of a float.  If that made it nearly 0, all the values were rejected and
	// the pixel was black.  A range of two sigma always contains some of them.
	constexpr int Width = 1000 + 7;		// Not a multiple of 16, as the last pixels have their own code
	constexpr int NrFrames = 4;
	const auto method = GENERATE(MBP_SIGMACLIP, MBP_MEDIANSIGMACLIP);
	CAPTURE(method);
	CGrayMultiBitmapT<float, float> frames;
	frames.SetNrBitmaps(NrFrames);
	frames.SetProcessingMethod(method, 2.0, 5);
	const auto valueOf = [](const int x) { return 20000.0f + 31.37f * static_cast<float>(x); };
	for (int n = 0; n < NrFrames; ++n)
	{
		C32BitFloatGrayBitmap frame;
		REQUIRE(frame.Init(Width, 1));
		if (n == 0)
			frames.SetBitmapModel(&frame);
		for (int x = 0; x < Width; ++x)
			frame.m_vPixels[static_cast<size_t>(x)] = valueOf(x) + (n < NrFrames / 2 ? 0.0f : 2.37f * static_cast<float>(x % 16));
		REQUIRE(frames.AddBitmap(&frame));
	}
	const auto result = frames.GetResult();
	const auto* const output = dynamic_cast<const C32BitFloatGrayBitmap*>(result.get());
	REQUIRE(output != nullptr);
	float largest = 0.0f;
	for (int x = 0; x < Width; ++x)
		largest = std::max(largest, std::abs(output->m_vPixels[static_cast<size_t>(x)] - valueOf(x)));
	CHECK(largest < 40.0f);
}

TEMPLATE_TEST_CASE("The last columns of a row are stacked like the others", "[AVX][Output]", C16BitGrayBitmap, C32BitFloatGrayBitmap)
{
	using Value = typename decltype(TestType::m_vPixels)::value_type;
	// 16 pixels are processed at once, and those that are left over have their own code.  So give
	// these the same values as the first ones.
	constexpr int NrColumns = 16;
	constexpr int NrLeft = NrColumns - 1;
	constexpr int NrRows = 20;
	constexpr int NrFrames = 12;

	const auto method = GENERATE(MBP_MEDIAN, MBP_SIGMACLIP, MBP_MEDIANSIGMACLIP, MBP_AUTOADAPTIVE);
	const double kappa = GENERATE(1.5, 2.0);
	CAPTURE(method, kappa);
	CGrayMultiBitmapT<Value, float> frames;
	frames.SetNrBitmaps(NrFrames);
	frames.SetProcessingMethod(method, kappa, 5);

	std::mt19937 random{ 4711 };
	std::normal_distribution<double> noise{ 20000.0, 50.0 };
	for (int n = 0; n < NrFrames; ++n)
	{
		TestType frame;
		REQUIRE(frame.Init(NrColumns + NrLeft, NrRows));
		if (n == 0)
			frames.SetBitmapModel(&frame);
		for (int y = 0; y < NrRows; ++y)
		{
			for (int x = 0; x < NrColumns; ++x)
			{
				double value = noise(random);
				if (n == x % NrFrames)
					value = 60000.0;	// A satellite
				else if (n < y % 4)
					value = 0.0;		// No data.  In every 4th row all the frames have data.
				else if (y == NrRows - 1)
					value = 0.0;		// In this row there is at most the satellite
				const size_t first = static_cast<size_t>(y) * (NrColumns + NrLeft);
				frame.m_vPixels[first + x] = static_cast<Value>(value);
				if (x < NrLeft)
					frame.m_vPixels[first + NrColumns + x] = static_cast<Value>(value);
			}
		}
		REQUIRE(frames.AddBitmap(&frame));
	}

	const auto result = frames.GetResult();
	const auto* const output = dynamic_cast<const C32BitFloatGrayBitmap*>(result.get());
	REQUIRE(output != nullptr);
	for (int y = 0; y < NrRows; ++y)
	{
		for (int x = 0; x < NrLeft; ++x)
		{
			CAPTURE(x, y);
			const size_t first = static_cast<size_t>(y) * (NrColumns + NrLeft);
			const float value = output->m_vPixels[first + NrColumns + x];
			CHECK(value == Catch::Approx(output->m_vPixels[first + x]).epsilon(1e-6));
			// The satellite is clipped
			if (y < NrRows - 1 && method != MBP_AUTOADAPTIVE)
				CHECK(value == Catch::Approx(20000.0f).margin(100.0));
		}
	}
}
