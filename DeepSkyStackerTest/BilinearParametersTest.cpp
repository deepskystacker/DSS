#include "pch.h"
#include "catch_amalgamated.hpp"
#include <numbers>
#include "BilinearParameters.h"
#include "wcsinfo.h"
#include "avx.h"
#include "avx_entropy.h"
#include "BackgroundCalibration.h"
#include "ColorBitmap.h"
#include "EntropyInfo.h"
#include "GrayBitmap.h"
#include "PixelTransform.h"
#include "StackingEngine.h"
#include "TaskInfo.h"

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

// An even grey frame has to be even after Bayer drizzle.  That needs the coverage to be
// added up in the same way as the pixels, so the stacking itself is used here.
TEST_CASE("The coverage of Bayer drizzle matches the stacking", "[Stacking][BayerDrizzle]")
{
	constexpr int W = 60;
	constexpr int H = 44;
	constexpr std::uint16_t Value = 6000;
	const int drizzle = GENERATE(1, 2, 3);
	const int xBayerOffset = GENERATE(0, 1);
	// The size of the output compared with the frame: smaller as in intersection
	// mode, the same, and larger as in mosaic mode
	const int border = GENERATE(-6, 0, 6);
	CAPTURE(drizzle, xBayerOffset, border);

	const auto frame = std::make_shared<C16BitGrayBitmap>();
	REQUIRE(frame->Init(W, H));
	frame->m_vPixels.assign(W * H, Value);
	frame->SetCFAType(CFATYPE_RGGB);
	frame->setXoffset(xBayerOffset);
	frame->UseRawBayer(true);

	const int outputWidth = (W + 2 * border) * drizzle;
	const int outputHeight = (H + 2 * border) * drizzle;
	C96BitFloatColorBitmap sum, coverage;
	REQUIRE(sum.Init(outputWidth, outputHeight));
	REQUIRE(coverage.Init(outputWidth, outputHeight));

	CTaskInfo taskInfo;
	taskInfo.m_Method = MBP_FASTAVERAGE;
	const auto backgroundCalib = makeBackgroundCalibrator(BCI_OFFSET, BCM_NONE, RBCM_MIDDLE, 1);
	CEntropyInfo entropyInfo;
	entropyInfo.Init(frame, 10, nullptr);
	AvxEntropy avxEntropy(*frame, entropyInfo, nullptr);

	// Two frames, neither of which is aligned with the output pixels
	for (const QPointF shift : { QPointF{ 0.3, 0.6 }, QPointF{ 1.45, -0.8 } })
	{
		CPixelTransform transform;
		transform.SetPixelSizeMultiplier(drizzle);
		transform.SetShift((border + shift.x()) * drizzle, (border + shift.y()) * drizzle);

		AvxStacking stacking(0, H, *frame, sum, DSSRect{ 0, 0, outputWidth, outputHeight }, avxEntropy);
		REQUIRE(stacking.stack(transform, taskInfo, backgroundCalib, std::shared_ptr<CMemoryBitmap>{}, drizzle) == 0);
		DSS::addBayerDrizzleCoverage(coverage, DSS::BayerDrizzleFrame{ transform, W, H, CFATYPE_RGGB, xBayerOffset, 0 });
	}

	std::array<int, 3> covered{};
	int wrong = 0;
	for (int y = 0; y < outputHeight; ++y)
	{
		for (int x = 0; x < outputWidth; ++x)
		{
			std::array<double, 3> value{}, cover{};
			sum.GetPixel(x, y, value[0], value[1], value[2]);
			// GetValue(), as the coverage is stored without the scale factor of the bitmap
			coverage.GetValue(x, y, cover[0], cover[1], cover[2]);
			for (const size_t channel : { 0, 1, 2 })
			{
				if (cover[channel] > 0)
					++covered[channel];
				// The sums are in units of 1/256 of the 16 bit values
				if (std::abs(value[channel] - cover[channel] * Value / 256.0) > 1e-3)
					++wrong;
			}
		}
	}
	REQUIRE(wrong == 0);
	// Each colour must have been there, or nothing was tested
	for (const int count : covered)
		REQUIRE(count > outputWidth * outputHeight / 10);
}
