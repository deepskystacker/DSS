#include "pch.h"
#include "catch_amalgamated.hpp"

#include "ColorBitmap.h"
#include "GrayBitmap.h"
#include "StarFlux.h"
#include <numbers>

namespace
{
	constexpr int Size = 200;
	constexpr double Sky = 20.0;

	// The value of a Gaussian star with the given total flux at a distance from its centre
	double gaussian(const double flux, const double fwhm, const double dx, const double dy)
	{
		const double k = 4.0 * std::numbers::ln2 / (fwhm * fwhm);
		return flux * k / std::numbers::pi * std::exp(-k * (dx * dx + dy * dy));
	}

	C32BitFloatGrayBitmap makeStar(const double x, const double y, const double flux, const double fwhm, const double limit = 1000.0)
	{
		C32BitFloatGrayBitmap bitmap;
		REQUIRE(bitmap.Init(Size, Size));
		for (int j = 0; j < Size; ++j)
			for (int i = 0; i < Size; ++i)
				bitmap.SetPixel(i, j, std::min(limit, Sky + gaussian(flux, fwhm, i - x, j - y)));
		return bitmap;
	}
}

TEST_CASE("Star flux doesn't depend on the position or size of the star", "[StarFlux]")
{
	constexpr double Flux = 1000.0;	// So that the sharpest one stays below full scale
	const double fwhm = GENERATE(2.0, 3.5, 8.0);
	const double x = GENERATE(100.0, 100.3, 100.5);
	CAPTURE(fwhm, x);
	const auto bitmap = makeStar(x, 90.7, Flux, fwhm);

	const auto measured = DSS::measureStarFlux(bitmap, x, 90.7, fwhm);
	REQUIRE(measured);
	CHECK_FALSE(measured->saturated);
	for (const double flux : measured->flux)
		CHECK(flux == Catch::Approx(Flux).epsilon(0.01));
}

TEST_CASE("Star flux isn't upset by a star in the sky around it", "[StarFlux]")
{
	auto bitmap = makeStar(100.0, 100.0, 1500.0, 4.0);
	for (int j = 0; j < Size; ++j)
	{
		for (int i = 0; i < Size; ++i)
		{
			double value = 0.0;
			bitmap.GetPixel(i, j, value);
			bitmap.SetPixel(i, j, value + gaussian(3000.0, 4.0, i - 114.0, j - 100.0));
		}
	}
	const auto measured = DSS::measureStarFlux(bitmap, 100.0, 100.0, 4.0);
	REQUIRE(measured);
	CHECK(measured->flux[1] == Catch::Approx(1500.0).epsilon(0.02));
}

TEST_CASE("Star flux of each colour", "[StarFlux]")
{
	C96BitFloatColorBitmap bitmap;
	REQUIRE(bitmap.Init(Size, Size));
	for (int j = 0; j < Size; ++j)
	{
		for (int i = 0; i < Size; ++i)
		{
			const double value = gaussian(1000.0, 4.0, i - 100.0, j - 100.0);
			bitmap.SetPixel(i, j, 10.0 + value, 20.0 + 2.0 * value, 5.0 + 0.5 * value);
		}
	}
	const auto measured = DSS::measureStarFlux(bitmap, 100.0, 100.0, 4.0);
	REQUIRE(measured);
	CHECK(measured->flux[0] == Catch::Approx(1000.0).epsilon(0.01));
	CHECK(measured->flux[1] == Catch::Approx(2000.0).epsilon(0.01));
	CHECK(measured->flux[2] == Catch::Approx(500.0).epsilon(0.01));
}

TEST_CASE("Saturated stars are recognised", "[StarFlux]")
{
	const double fwhm = GENERATE(3.0, 6.0, 12.0);
	CAPTURE(fwhm);
	// The flux that makes the peak 200 above the sky
	const double flux = 200.0 / gaussian(1.0, fwhm, 0.0, 0.0);

	const auto full = DSS::measureStarFlux(makeStar(100.2, 100.4, flux, fwhm), 100.2, 100.4, fwhm);
	REQUIRE(full);
	CHECK_FALSE(full->saturated);

	// Cut off at less than half of that, as for a camera with fewer bits than the file
	const auto clipped = DSS::measureStarFlux(makeStar(100.2, 100.4, flux, fwhm, 90.0), 100.2, 100.4, fwhm);
	REQUIRE(clipped);
	CHECK(clipped->saturated);
}

TEST_CASE("Star flux isn't measured near the edge, or without a size", "[StarFlux]")
{
	const auto bitmap = makeStar(10.0, 100.0, 1500.0, 4.0);
	CHECK_FALSE(DSS::measureStarFlux(bitmap, 10.0, 100.0, 4.0));
	CHECK_FALSE(DSS::measureStarFlux(bitmap, 100.0, Size - 5.0, 4.0));
	CHECK_FALSE(DSS::measureStarFlux(bitmap, 100.0, 100.0, 0.0));
}

TEST_CASE("Star flux with a Bayer pattern", "[StarFlux]")
{
	// The same brightness in all the colours, in 16 bits
	constexpr double Flux = 3000.0;
	constexpr double Fwhm = 6.0;
	C16BitGrayBitmap bitmap;
	REQUIRE(bitmap.Init(Size, Size));
	for (int j = 0; j < Size; ++j)
		for (int i = 0; i < Size; ++i)
			bitmap.m_vPixels[static_cast<size_t>(j) * Size + i] = static_cast<std::uint16_t>(256.0 * (Sky + gaussian(Flux, Fwhm, i - 100.0, j - 100.0)));
	bitmap.SetCFAType(CFATYPE_RGGB);

	SECTION("Bilinear")
	{
		bitmap.UseBilinear(true);
		const auto measured = DSS::measureStarFlux(bitmap, 100.0, 100.0, Fwhm);
		REQUIRE(measured);
		for (const double flux : measured->flux)
			CHECK(flux == Catch::Approx(Flux).epsilon(0.02));
	}
	SECTION("Bayer drizzle, where each pixel has one colour")
	{
		bitmap.UseRawBayer(true);
		const auto measured = DSS::measureStarFlux(bitmap, 100.0, 100.0, Fwhm);
		REQUIRE(measured);
		for (const double flux : measured->flux)
			CHECK(flux == Catch::Approx(Flux).epsilon(0.03));
	}
	SECTION("Super-pixel, half the size")
	{
		bitmap.UseSuperPixels(true);
		REQUIRE(bitmap.Width() == Size / 2);
		const auto measured = DSS::measureStarFlux(bitmap, 49.75, 49.75, Fwhm / 2.0);
		REQUIRE(measured);
		// A quarter of the pixels, which registering corrects
		for (const double flux : measured->flux)
			CHECK(4.0 * flux == Catch::Approx(Flux).epsilon(0.03));
	}
}
