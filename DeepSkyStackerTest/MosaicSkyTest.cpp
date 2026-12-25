#include "pch.h"
#include "catch_amalgamated.hpp"
#include <random>
#include "MosaicSky.h"
#include "avx.h"
#include "avx_entropy.h"
#include "BackgroundCalibration.h"
#include "ColorBitmap.h"
#include "dssrect.h"
#include "EntropyInfo.h"
#include "GrayBitmap.h"
#include "PixelTransform.h"
#include "TaskInfo.h"

namespace
{
	constexpr int Width = 600;
	constexpr int Height = 400;

	// A nebula that covers the right part of the mosaic: this is what the medians are misled by
	double nebula(const double x)
	{
		return 300.0 / (1.0 + std::exp((500.0 - x) / 60.0));
	}

	// A Bayer frame whose upper left corner is at (left, top) in the mosaic
	std::shared_ptr<C16BitGrayBitmap> makeFrame(const int left, const int top, const std::array<double, 3>& sky, const bool isCfa)
	{
		std::mt19937 generator{ static_cast<std::uint32_t>(left * 1000 + top) };
		const auto frame = std::make_shared<C16BitGrayBitmap>();
		REQUIRE(frame->Init(Width, Height));
		if (isCfa)
		{
			frame->SetCFAType(CFATYPE_RGGB);
			frame->UseBilinear(true);
		}
		for (int y = 0; y < Height; ++y)
		{
			for (int x = 0; x < Width; ++x)
			{
				const size_t channel = isCfa ? static_cast<size_t>(y % 2 + x % 2) : 0;	// RGGB: 0 = red, 1 = green, 2 = blue
				const double noise = static_cast<double>(generator() % 41) - 20.0;
				frame->m_vPixels[y * Width + x] = static_cast<std::uint16_t>(sky[channel] + nebula(left + x) + noise);
			}
		}
		// Some stars, as the calibration curves depend on the brightest pixel of the frame
		for (int y = 50; y < Height; y += 100)
		{
			for (int x = 50; x < Width; x += 100)
			{
				for (const int offset : { 0, 1, Width, Width + 1 })
					frame->m_vPixels[y * Width + x + offset] = 60000;
			}
		}
		return frame;
	}

	CPixelTransform shiftBy(const int x, const int y)
	{
		CPixelTransform transform;
		transform.SetShift(x, y);
		return transform;
	}
}

TEST_CASE("Sky background of a mosaic", "[MosaicSky]")
{
	const int cellSize = DSS::skyCellSize(Width, Height);
	const bool isCfa = GENERATE(false, true);
	CAPTURE(isCfa);

	// A chain: the third frame doesn't overlap the first one
	const std::array<std::array<int, 2>, 3> positions{ { { 0, 0 }, { 480, 10 }, { 960, -15 } } };
	const std::array<std::array<double, 3>, 3> skies{ { { 700, 1100, 600 }, { 640, 1040, 605 }, { 600, 960, 550 } } };

	std::vector<std::shared_ptr<C16BitGrayBitmap>> frames;
	std::vector<DSS::SkyMap> maps;
	for (size_t i = 0; i < 3; ++i)
	{
		frames.push_back(makeFrame(positions[i][0], positions[i][1], skies[i], isCfa));
		maps.push_back(DSS::measureSky(*frames[i], shiftBy(positions[i][0], positions[i][1]), cellSize));
		REQUIRE(maps[i].size() > 200);
	}

	SECTION("The offsets are the differences of the sky, whatever the nebula")
	{
		const auto offsets = DSS::matchSky(maps);
		REQUIRE(offsets.size() == 3);
		for (size_t i = 0; i < 3; ++i)
		{
			REQUIRE(offsets[i].has_value());
			for (size_t channel = 0; channel < 3; ++channel)
			{
				CAPTURE(i, channel);
				const size_t c = isCfa ? channel : 0;
				REQUIRE(std::abs((*offsets[i])[channel] - (skies[0][c] - skies[i][c])) < 2.0);
			}
		}
	}

	SECTION("A frame without an overlap has no offset")
	{
		const auto offsets = DSS::matchSky({ maps[0], maps[2] });
		REQUIRE(offsets[0].has_value());
		REQUIRE_FALSE(offsets[1].has_value());
	}

	SECTION("Nor does any frame if the reference frame wasn't measured")
	{
		const auto offsets = DSS::matchSky({ {}, maps[1], maps[2] });
		REQUIRE(std::ranges::none_of(offsets, [](const auto& offset) { return offset.has_value(); }));
	}

	SECTION("The calibrated frames are equal in the overlaps")
	{
		const auto interpolation = GENERATE(BCI_LINEAR, BCI_RATIONAL, BCI_OFFSET);
		const auto mode = GENERATE(BCM_PERCHANNEL, BCM_RGB);
		CAPTURE(static_cast<int>(interpolation), static_cast<int>(mode));

		auto calibrator = makeBackgroundCalibrator(interpolation, mode, RBCM_MAXIMUM, 1.0);
		calibrator.calculateModelParameters(*frames[0], true, nullptr);
		const auto offsets = DSS::matchSky(maps);

		CTaskInfo taskInfo;
		taskInfo.m_Method = MBP_MEDIAN;

		// Stack the frames in their own coordinates, and compare the results in the first overlap
		const auto calibratedMaps = [&](const bool matched)
		{
			std::vector<DSS::SkyMap> result;
			for (size_t i = 0; i < 2; ++i)
			{
				if (matched)
					calibrator.setSkyOffsets((*offsets[i])[0], (*offsets[i])[1], (*offsets[i])[2]);
				else
					calibrator.calculateModelParameters(*frames[i], false, nullptr);

				const std::shared_ptr<CMemoryBitmap> output = isCfa
					? std::shared_ptr<CMemoryBitmap>{ std::make_shared<C48BitColorBitmap>() } : std::make_shared<C16BitGrayBitmap>();
				REQUIRE(output->Init(Width, Height));
				CEntropyInfo entropyInfo;
				entropyInfo.Init(frames[i], 10, nullptr);
				AvxEntropy avxEntropy(*frames[i], entropyInfo, nullptr);
				AvxStacking stacking(0, Height, *frames[i], *output, DSSRect{ 0, 0, Width, Height }, avxEntropy);
				REQUIRE(stacking.stack(CPixelTransform{}, taskInfo, calibrator, std::shared_ptr<CMemoryBitmap>{}, 1) == 0);

				// The scalar code must give the same as the AVX code
				COLORREF16 input;
				frames[i]->GetPixel16(301, 203, input);
				const auto [red, green, blue] = calibrator.calibratePixel(input.red, input.green, input.blue);
				double outRed, outGreen, outBlue;
				output->GetPixel(301, 203, outRed, outGreen, outBlue);
				REQUIRE(std::abs(outRed * 256.0 - red) < 2.0);
				REQUIRE(std::abs(outBlue * 256.0 - blue) < 2.0);

				result.push_back(DSS::measureSky(*output, shiftBy(positions[i][0], positions[i][1]), cellSize));
			}
			return result;
		};
		const auto largestStep = [](const std::vector<DSS::SkyMap>& calibrated)
		{
			const auto steps = DSS::matchSky(calibrated);
			return std::max({ std::abs((*steps[1])[0]), std::abs((*steps[1])[1]), std::abs((*steps[1])[2]) });
		};

		// With the medians there must be a step, or nothing is tested
		REQUIRE(largestStep(calibratedMaps(false)) > 50.0);
		REQUIRE(largestStep(calibratedMaps(true)) < 2.5);
	}
}
