#include "pch.h"
#include "catch_amalgamated.hpp"
#include <numbers>
#include "BilinearParameters.h"
#include "wcsinfo.h"

namespace
{
	constexpr double width = 4788.0;
	constexpr double height = 3194.0;

	// Builds the bilinear parameters of the similarity transform that rotates
	// by rotDeg about the centre of the frame and then translates by (sx, sy).
	// The coefficients are determined from where the four corners land, which
	// is exact because that transform is affine.
	CBilinearParameters makeTransform(double rotDeg, double sx, double sy)
	{
		const double r = rotDeg * std::numbers::pi / 180.0;
		const double cx = width / 2.0;
		const double cy = height / 2.0;

		const auto map = [&](double X, double Y)
			{
				const double dx = X * width - cx;
				const double dy = Y * height - cy;
				return std::pair{
					(cx + dx * std::cos(r) - dy * std::sin(r) + sx) / width,
					(cy + dx * std::sin(r) + dy * std::cos(r) + sy) / height };
			};

		const auto [x00, y00] = map(0.0, 0.0);
		const auto [x10, y10] = map(1.0, 0.0);
		const auto [x01, y01] = map(0.0, 1.0);
		const auto [x11, y11] = map(1.0, 1.0);

		CBilinearParameters p;
		p.Type = TT_BILINEAR;
		p.fXWidth = width;
		p.fYWidth = height;
		p.a0 = x00;
		p.a1 = x10 - x00;
		p.a2 = x01 - x00;
		p.a3 = x11 - x10 - x01 + x00;
		p.b0 = y00;
		p.b1 = y10 - y00;
		p.b2 = y01 - y00;
		p.b3 = y11 - y10 - y01 + y00;
		return p;
	}
}

TEST_CASE("Offsets of the identity transform are zero", "[Bilinear]")
{
	const auto p = makeTransform(0.0, 0.0, 0.0);
	double dX = 1.0, dY = 1.0;
	p.Offsets(dX, dY);
	CHECK(dX == Catch::Approx(0.0).margin(1e-6));
	CHECK(dY == Catch::Approx(0.0).margin(1e-6));
}

TEST_CASE("Offsets of a pure translation are the translation", "[Bilinear]")
{
	const auto p = makeTransform(0.0, -3.054, 60.556);
	double dX = 0.0, dY = 0.0;
	p.Offsets(dX, dY);
	CHECK(dX == Catch::Approx(-3.054).margin(1e-6));
	CHECK(dY == Catch::Approx(60.556).margin(1e-6));
}

TEST_CASE("Offsets of a rotation about the centre are zero", "[Bilinear]")
{
	// The corner (0, 0) moves by hundreds of pixels for this rotation, but
	// the centre of the frame does not move at all.
	for (const double rotDeg : { 18.7, -18.7, 90.0, 180.0 })
	{
		const auto p = makeTransform(rotDeg, 0.0, 0.0);
		double dX = 1.0, dY = 1.0;
		p.Offsets(dX, dY);
		CHECK(dX == Catch::Approx(0.0).margin(1e-6));
		CHECK(dY == Catch::Approx(0.0).margin(1e-6));
	}
}

TEST_CASE("Offsets of a rotation plus translation are the translation", "[Bilinear]")
{
	const auto p = makeTransform(18.7, -3.054, 60.556);

	// Confirm the test would catch the old behaviour (offset of the origin).
	CHECK(std::fabs(p.a0 * p.fXWidth - -3.054) > 100.0);

	double dX = 0.0, dY = 0.0;
	p.Offsets(dX, dY);
	CHECK(dX == Catch::Approx(-3.054).margin(1e-6));
	CHECK(dY == Catch::Approx(60.556).margin(1e-6));
}

TEST_CASE("Offsets from a WCS transformation are the shift of the centre", "[Bilinear][WCS]")
{
	// Two frames with the same tangent point at their centre pixel, one
	// rotated by 18.7 degrees relative to the other: only a rotation.
	const auto makeWcs = [](double rotDeg)
		{
			const double scale = 1.5 / 3600.0;
			const double r = rotDeg * std::numbers::pi / 180.0;
			DSS::WCSInfo w;
			w.crval1 = 111.9;
			w.crval2 = 24.3;
			w.crpix1 = width / 2.0;
			w.crpix2 = height / 2.0;
			w.cd11 = -scale * std::cos(r);
			w.cd12 = -scale * std::sin(r);
			w.cd21 = -scale * std::sin(r);
			w.cd22 = scale * std::cos(r);
			w.ok = true;
			return w;
		};

	const auto reference = makeWcs(58.2);
	const auto frame = makeWcs(39.5);
	const auto t = frame.transformationTo(reference, static_cast<int>(width), static_cast<int>(height));
	REQUIRE(t.has_value());

	double dX = 1.0, dY = 1.0;
	t->Offsets(dX, dY);
	CHECK(std::fabs(dX) < 1.0);
	CHECK(std::fabs(dY) < 1.0);
}
