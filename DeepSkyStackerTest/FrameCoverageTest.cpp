#include "pch.h"
#include "catch_amalgamated.hpp"

#include <numbers>
#include <QAbstractTableModel>	// FrameList.h needs it
#include <QTemporaryDir>
#include "DSSProgress.h"
#include "FrameCoverage.h"
#include "FrameList.h"
#include "GrayBitmap.h"
#include "ColorBitmap.h"
#include "GreyMultiBitmap.h"
#include "PixelTransform.h"
#include "RegisterEngine.h"
#include "RunningStackingEngine.h"
#include "StackingEngine.h"
#include "StackingTasks.h"
#include "TIFFUtil.h"
#include "Workspace.h"

// Tests that the averages only use the frames that cover a pixel, and which pixels these are

using DSS::FrameCoverage;

namespace
{
	// A transformation that turns by the angle in degrees and shifts
	CPixelTransform makeTransform(const double angle, const double shiftX, const double shiftY, const int drizzle = 1)
	{
		const double a = angle * std::numbers::pi / 180.0;
		CBilinearParameters parameters;
		parameters.Type = TT_BILINEAR;
		// With a size of 1 the parameters are in pixels
		parameters.fXWidth = 1.0;
		parameters.fYWidth = 1.0;
		parameters.a0 = 0.0;
		parameters.a1 = std::cos(a);
		parameters.a2 = -std::sin(a);
		parameters.a3 = 0.0;
		parameters.b0 = 0.0;
		parameters.b1 = std::sin(a);
		parameters.b2 = std::cos(a);
		parameters.b3 = 0.0;
		CPixelTransform transform{ parameters };
		transform.SetPixelSizeMultiplier(drizzle);
		transform.SetShift(shiftX, shiftY);
		return transform;
	}

	double pixel(const CMemoryBitmap& bitmap, const int x, const int y)
	{
		double value = 0.0;
		bitmap.GetPixel(static_cast<size_t>(x), static_cast<size_t>(y), value);
		return value;
	}
}

TEST_CASE("The coverage of a frame has all its complete pixels and no others", "[Coverage]")
{
	constexpr int W = 90, H = 70;
	constexpr int OutputWidth = 130, OutputHeight = 120;
	const double angle = GENERATE(0.0, 90.0, 180.0, 0.4, 33.0, -140.0);
	const double shift = GENERATE(0.0, 0.3, 17.0);
	const int drizzle = GENERATE(1, 2);
	CAPTURE(angle, shift, drizzle);
	// Keep the centre of the frame near that of the output
	const double a = angle * std::numbers::pi / 180.0;
	const double centreX = drizzle * 0.5 * (std::cos(a) * W - std::sin(a) * H);
	const double centreY = drizzle * 0.5 * (std::sin(a) * W + std::cos(a) * H);
	const CPixelTransform transform = makeTransform(angle, std::round(0.5 * OutputWidth - centreX) + shift, std::round(0.5 * OutputHeight - centreY), drizzle);

	// Spread the pixels of the frame, and those of a much larger one.  Where both give the same
	// weight, nothing is missing.
	std::vector<double> weights(OutputWidth * OutputHeight, 0.0);
	std::vector<double> outside(OutputWidth * OutputHeight, 0.0);
	PIXELDISPATCHVECTOR dispatches;
	for (int y = -150; y < H + 150; ++y)
	{
		for (int x = -150; x < W + 150; ++x)
		{
			const bool isInside = x >= 0 && x < W && y >= 0 && y < H;
			dispatches.clear();
			ComputePixelDispatch(transform.transform(QPointF(x, y)), drizzle, dispatches);
			for (const CPixelDispatch& p : dispatches)
				if (p.m_lX >= 0 && p.m_lX < OutputWidth && p.m_lY >= 0 && p.m_lY < OutputHeight)
					(isInside ? weights : outside)[static_cast<size_t>(p.m_lY) * OutputWidth + p.m_lX] += p.m_fPercentage;
		}
	}

	const auto coverage = FrameCoverage::ofFrame(transform, W, H, 0, OutputWidth, OutputHeight);
	int covered = 0, wrong = 0;
	for (int y = 0; y < OutputHeight; ++y)
	{
		for (int x = 0; x < OutputWidth; ++x)
		{
			const size_t i = static_cast<size_t>(y) * OutputWidth + x;
			// The code ignores amounts below 0.001 of each pixel
			const bool isComplete = weights[i] > 0.0 && outside[i] < 1e-3;
			const bool isIncomplete = weights[i] < 1e-9 || outside[i] > 5e-3;
			const bool result = coverage.contains(x, y);
			covered += result ? 1 : 0;
			if ((isComplete && !result) || (isIncomplete && result))
				++wrong;
		}
	}
	CHECK(wrong == 0);
	CHECK(covered > 2000);
}

TEST_CASE("The coverage of special frames", "[Coverage]")
{
	SECTION("A frame without any overlap")
	{
		const auto coverage = FrameCoverage::ofFrame(makeTransform(10.0, 500.0, 0.0), 50, 40, 0, 100, 80);
		for (int y = 0; y < 80; ++y)
			CHECK(coverage.row(y).empty());
	}
	SECTION("A margin")
	{
		const auto coverage = FrameCoverage::ofFrame(makeTransform(0.0, 10.0, 20.0), 50, 40, 1, 100, 80);
		CHECK(coverage.row(20).empty());
		REQUIRE(coverage.row(21).size() == 1);
		CHECK(coverage.row(21)[0].begin == 11);
		CHECK(coverage.row(21)[0].end == 59);
		CHECK_FALSE(coverage.row(58).empty());
		CHECK(coverage.row(59).empty());
	}
	SECTION("From the pixels of a bitmap")
	{
		C96BitFloatColorBitmap bitmap;
		REQUIRE(bitmap.Init(6, 3));
		bitmap.SetPixel(1, 1, 0.0, 1.0, 0.0);	// One colour is enough
		bitmap.SetPixel(2, 1, 1.0, 0.0, 0.0);
		bitmap.SetPixel(5, 1, 0.0, 0.0, 1.0);
		const auto coverage = FrameCoverage::ofPixels(bitmap);
		CHECK(coverage.row(0).empty());
		REQUIRE(coverage.row(1).size() == 2);
		CHECK((coverage.contains(1, 1) && coverage.contains(2, 1) && coverage.contains(5, 1)));
		CHECK_FALSE((coverage.contains(0, 1) || coverage.contains(3, 1) || coverage.contains(4, 1)));
		CHECK(coverage.row(2).empty());
	}
}

TEST_CASE("The auto-adaptive average leaves out frames that don't cover a pixel, but not black pixels", "[Coverage][AVX]")
{
	constexpr int Width = 40 + 7;
	constexpr int NrFrames = 6;
	CGrayMultiBitmapT<std::uint16_t, float> frames;
	frames.SetNrBitmaps(NrFrames);
	frames.SetProcessingMethod(MBP_AUTOADAPTIVE, 2.0, 5);
	const bool withCoverage = GENERATE(true, false);
	CAPTURE(withCoverage);
	for (int n = 0; n < NrFrames; ++n)
	{
		C16BitGrayBitmap frame;
		REQUIRE(frame.Init(Width, 1));
		if (n == 0)
			frames.SetBitmapModel(&frame);
		// The frames cover everything from column 5 * n on, except the last column
		const int begin = 5 * n;
		const CPixelTransform transform = makeTransform(0.0, begin, -2.0);
		for (int x = begin; x < Width - 1; ++x)
			frame.m_vPixels[static_cast<size_t>(x)] = x % 2 == 0 ? 1000 : 0;
		if (withCoverage)
			frames.addCoverage(FrameCoverage::ofFrame(transform, Width - 1 - begin, 5, 0, Width, 1));
		REQUIRE(frames.AddBitmap(&frame));
	}
	const auto result = frames.GetResult();
	const auto* const output = dynamic_cast<const C32BitFloatGrayBitmap*>(result.get());
	REQUIRE(output != nullptr);
	for (int x = 0; x < Width; ++x)
	{
		CAPTURE(x);
		const float value = output->m_vPixels[static_cast<size_t>(x)];
		const bool isBlack = x % 2 != 0 || x == Width - 1;
		if (withCoverage || isBlack || x >= 25)
			CHECK(value == Catch::Approx(isBlack ? 0.0f : 1000.0f).margin(0.01));
		else
			CHECK(value < 980.0f);	// The missing frames are taken for black ones
	}
}

// Runs the stacking engine for lights that only overlap partly.  Their sky is the same everywhere, so
// the result must be too, wherever there is a light that covers it.
TEST_CASE("Averages aren't darker where only some of the lights are", "[Coverage][Stacking]")
{
	constexpr int W = 130, H = 110;
	constexpr double Sky = 40.0;
	QTemporaryDir directory;
	REQUIRE(directory.isValid());
	Workspace workspace;
	workspace.Push();
	const auto method = GENERATE(MBP_AVERAGE, MBP_AUTOADAPTIVE, MBP_MEDIAN);
	const auto mode = GENERATE(SM_NORMAL, SM_MOSAIC);
	CAPTURE(method, mode);
	auto channels = DSS::ChannelCombinationSettings::load();
	channels.enabled = false;
	channels.save();
	workspace.setValue("Stacking/MixedImages", false);
	workspace.setValue("Register/PlateSolve", true);
	workspace.setValue("Stacking/Mosaic", static_cast<uint>(mode));
	workspace.setValue("Stacking/Light_Method", static_cast<uint>(method));
	workspace.setValue("Stacking/Light_Iteration", 5U);
	workspace.setValue("Stacking/BackgroundCalibration", false);
	workspace.setValue("Stacking/PerChannelBackgroundCalibration", false);
	workspace.setValue("Stacking/PixelSizeMultiplier", 1);

	{
		DSS::FrameList list;
		const fs::path folder{ directory.path().toStdU16String() };
		// Offsets in pixels, and rotations in degrees
		const std::vector<std::array<double, 3>> positions{ { 0.0, 0.0, 0.0 }, { 20.4, 10.7, 0.0 }, { -30.0, 15.0, 7.0 }, { 5.5, -24.3, 0.0 } };
		for (int count = 0; const auto& [x, y, angle] : positions)
		{
			const std::string name = "light" + std::to_string(++count);
			C32BitFloatGrayBitmap bitmap;
			REQUIRE(bitmap.Init(W, H));
			for (int j = 0; j < H; ++j)
				for (int i = 0; i < W; ++i)
					bitmap.SetPixel(static_cast<size_t>(i), static_cast<size_t>(j), Sky);
			REQUIRE(WriteTIFF(folder / (name + ".tif"), &bitmap, nullptr, TF_32BITGRAYFLOAT, TC_NONE));

			RegisteredFrame registered;
			registered.quality = 1000.0 - count;	// The first is the reference frame
			registered.plateSolveTried = true;
			DSS::WCSInfo& wcs = registered.solvedWCS;
			const double scale = 2.0 / 3600.0;
			const double a = angle * std::numbers::pi / 180.0;
			wcs.crval1 = 100.0;
			wcs.crval2 = 0.0;
			wcs.crpix1 = 0.5 * W + x;
			wcs.crpix2 = 0.5 * H + y;
			wcs.cd11 = -scale * std::cos(a);
			wcs.cd12 = scale * std::sin(a);
			wcs.cd21 = -scale * std::sin(a);
			wcs.cd22 = -scale * std::cos(a);
			wcs.ok = true;
			REQUIRE(registered.SaveRegisteringInfo(folder / (name + ".info.txt")));
			list.beginInsertRows(1);
			list.addFile(folder / (name + ".tif"), PICTURETYPE_LIGHTFRAME, true);
			list.endInsertRows();
		}

		CAllStackingTasks tasks;
		list.fillTasks(tasks);
		tasks.ResolveTasks();
		CStackingEngine engine;
		std::shared_ptr<CMemoryBitmap> result;
		REQUIRE(engine.StackLightFrames(tasks, nullptr, result));
		REQUIRE(result != nullptr);
		int nrStacked = 0;
		for (const LightFrameInfo& light : engine.LightFrames())
			nrStacked += light.m_bDisabled ? 0 : 1;
		REQUIRE(nrStacked == 4);
		if (mode == SM_NORMAL)
			REQUIRE((result->Width() == W && result->Height() == H));
		else
			REQUIRE((result->Width() > W + 30 && result->Height() > H + 20));

		int wrong = 0, black = 0;
		for (int j = 1; j < result->Height() - 1; ++j)
		{
			for (int i = 1; i < result->Width() - 1; ++i)
			{
				const double value = pixel(*result, i, j);
				if (value == 0.0)
					++black;
				// A rotated light isn't completely even, as its pixels are spread over those of the result
				else if (std::abs(value - Sky) > 0.05 * Sky)
					++wrong;
			}
		}
		CHECK(wrong == 0);
		if (mode == SM_NORMAL)
			CHECK(black == 0);
		list.clear();	// Which files are loaded is remembered outside the list
	}
	workspace.Pop();
}

TEST_CASE("Live stacking isn't darker where only some of the images are", "[Coverage][Stacking]")
{
	constexpr int W = 60, H = 50;
	QTemporaryDir directory;
	REQUIRE(directory.isValid());
	const fs::path file = fs::path{ directory.path().toStdU16String() } / "live.tif";
	C16BitGrayBitmap bitmap;
	REQUIRE(bitmap.Init(W, H));
	bitmap.m_vPixels.assign(W * H, 10000);
	REQUIRE(WriteTIFF(file, &bitmap, nullptr, TF_16BITGRAY, TC_NONE));
	Workspace workspace;
	workspace.Push();
	workspace.setValue("Stacking/BackgroundCalibration", false);
	workspace.setValue("Stacking/PerChannelBackgroundCalibration", false);

	// Writing and reading the file may change the value a little
	std::shared_ptr<CMemoryBitmap> loaded;
	REQUIRE(::LoadFrame(file, PICTURETYPE_LIGHTFRAME, nullptr, loaded));
	const double expected = pixel(*loaded, 30, 25);
	REQUIRE(expected == Catch::Approx(10000.0 / 256.0).epsilon(0.005));

	CRunningStackingEngine engine;
	for (const auto& [x, y] : { std::pair{ 0.0, 0.0 }, { 12.4, 3.0 }, { -7.0, 20.6 } })
	{
		LightFrameInfo light;
		light.SetBitmap(file);
		light.filePath = file;
		light.m_lNrChannels = 1;
		light.m_BilinearParameters = makeTransform(0.0, 0.0, 0.0).m_BilinearParameters;
		light.m_BilinearParameters.a0 = x;
		light.m_BilinearParameters.b0 = y;
		REQUIRE(engine.AddImage(light, nullptr));
	}
	workspace.Pop();
	const auto result = engine.getStackedImage();
	REQUIRE(result != nullptr);
	int wrong = 0;
	for (int j = 1; j < H - 1; ++j)
		for (int i = 1; i < W - 1; ++i)
			wrong += std::abs(pixel(*result, i, j) - expected) > 0.01 ? 1 : 0;
	CHECK(wrong == 0);
}
