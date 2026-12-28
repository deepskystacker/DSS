#include "pch.h"
#include "catch_amalgamated.hpp"
#include <cmath>
#include <functional>
#include <random>
#include <QTemporaryDir>
#include <tiffio.h>
#include "FITSUtil.h"
#include "StackedBitmap.h"
#include "TIFFUtil.h"

namespace
{
	constexpr int Width = 600;
	constexpr int Height = 400;

	using Level = std::function<double(double x, double y, int channel)>;	// x and y are 0 to 1

	double slope(const double x, const double y, const int channel)
	{
		return 0.05 + 0.02 * x * (1 + channel) + 0.01 * y;
	}

	double nebula(const double x, const double y)
	{
		const double dx = (x - 0.3) / 0.08;
		const double dy = (y - 0.6) / 0.10;
		return 0.03 * std::exp(-0.5 * (dx * dx + dy * dy));
	}

	// An image with noise and stars.  The values are 0 to 1, so there is no need to normalise them.
	DSS::StackedBitmap createImage(const Level& level, const bool monochrome = false)
	{
		DSS::StackedBitmap image;
		image.SetNrStackedFrames(1);
		REQUIRE(image.Allocate(Width, Height, monochrome));
		std::mt19937 generator{ 12345 };
		std::normal_distribution noise{ 0.0, 0.002 };
		for (int y = 0; y < Height; ++y)
		{
			for (int x = 0; x < Width; ++x)
			{
				std::array<double, 3> value;
				for (int channel = 0; channel < 3; ++channel)
				{
					value[channel] = level(static_cast<double>(x) / Width, static_cast<double>(y) / Height, channel);
					if (value[channel] > 0.0)
						value[channel] += noise(generator);
				}
				image.SetPixel(x, y, value[0], value[1], value[2]);
			}
		}
		std::uniform_int_distribution<int> starX{ 3, Width - 4 };
		std::uniform_int_distribution<int> starY{ 3, Height - 4 };
		for (int star = 0; star < 300; ++star)
		{
			const int x = starX(generator);
			const int y = starY(generator);
			for (int dy = -2; dy <= 2; ++dy)
			{
				for (int dx = -2; dx <= 2; ++dx)
				{
					double red = 0, green = 0, blue = 0;
					image.GetPixel(x + dx, y + dy, red, green, blue);
					if (red <= 0.0)
						continue;
					const double light = 0.5 * std::exp(-0.5 * (dx * dx + dy * dy));
					image.SetPixel(x + dx, y + dy, std::min(1.0, red + light), std::min(1.0, green + light), std::min(1.0, blue + light));
				}
			}
		}
		return image;
	}

	// The median of a square of 40 x 40 pixels
	double level(const DSS::StackedBitmap& image, const double x, const double y, const int channel)
	{
		const int left = std::clamp(static_cast<int>(x * Width) - 20, 0, Width - 40);
		const int top = std::clamp(static_cast<int>(y * Height) - 20, 0, Height - 40);
		const auto& plane = channel == 0 ? image.getRedPixels() : channel == 1 ? image.getGreenPixels() : image.getBluePixels();
		std::vector<float> values;
		for (int row = top; row < top + 40; ++row)
		{
			for (int column = left; column < left + 40; ++column)
				values.push_back(plane[static_cast<size_t>(row * Width + column)]);
		}
		std::ranges::nth_element(values, values.begin() + 800);
		return values[800];
	}

	// The largest difference between the corners of the image
	double unevenness(const DSS::StackedBitmap& image, const int channel)
	{
		const auto [lowest, highest] = std::minmax({ level(image, 0, 0, channel), level(image, 1, 0, channel),
			level(image, 0, 1, channel), level(image, 1, 1, channel) });
		return highest - lowest;
	}

	const DSSRect NebulaRect{ 60, 100, 300, 380 };
}

TEST_CASE("Gradient removal makes the sky even", "[Gradient]")
{
	const bool monochrome = GENERATE(false, true);
	const int order = GENERATE(1, 2, 4);
	CAPTURE(monochrome, order);
	DSS::StackedBitmap image = createImage(slope, monochrome);
	const double before = level(image, 0.5, 0.5, 0);
	REQUIRE(unevenness(image, 0) > 0.025);

	REQUIRE(image.removeGradient({}, order));
	for (int channel = 0; channel < (monochrome ? 1 : 3); ++channel)
		CHECK(unevenness(image, channel) < 0.0008);
	CHECK(level(image, 0.5, 0.5, 0) == Catch::Approx(before).margin(0.001));
	CHECK(image.isLinear());
}

TEST_CASE("Gradient removal keeps an excluded nebula", "[Gradient]")
{
	DSS::StackedBitmap image = createImage([](double x, double y, int channel) { return slope(x, y, channel) + nebula(x, y); });
	REQUIRE(image.removeGradient({ NebulaRect }, 2));
	CHECK(unevenness(image, 0) < 0.001);
	CHECK(level(image, 0.3, 0.6, 0) - level(image, 0.9, 0.6, 0) == Catch::Approx(0.028).margin(0.002));
}

TEST_CASE("Gradient removal leaves empty borders empty", "[Gradient]")
{
	DSS::StackedBitmap image = createImage([](double x, double y, int channel) { return x < 0.2 ? 0.0 : slope(x, y, channel); });
	REQUIRE(image.removeGradient({}, 2));
	CHECK(level(image, 0.1, 0.5, 0) == 0.0);
	CHECK(level(image, 0.3, 0.1, 2) == Catch::Approx(level(image, 0.95, 0.9, 2)).margin(0.001));
}

TEST_CASE("Gradient removal needs enough sky", "[Gradient]")
{
	DSS::StackedBitmap image = createImage(slope);
	const std::vector<float> before = image.getRedPixels();
	CHECK_FALSE(image.removeGradient({ DSSRect{ 0, 0, Width, Height } }, 2));
	CHECK(image.getRedPixels() == before);
}

TEST_CASE("Nebulae are detected in spite of a gradient", "[Gradient]")
{
	// In all channels, or as for hydrogen in red only
	const bool redOnly = GENERATE(false, true);
	const DSS::StackedBitmap image = createImage([redOnly](double x, double y, int channel)
		{ return slope(x, y, channel) + (redOnly && channel > 0 ? 0.0 : nebula(x, y)); });
	bool limited = true;
	const auto found = image.detectNebulae(limited);
	CHECK_FALSE(limited);
	REQUIRE(found.size() == 1);
	// It must contain the bright part, but not much more than all of it
	CHECK(found[0].left < 130);
	CHECK(found[0].right > 230);
	CHECK(found[0].top < 200);
	CHECK(found[0].bottom > 280);
	CHECK(found[0].width() < 330);
}

TEST_CASE("No nebulae are detected if there are none", "[Gradient]")
{
	const double bend = GENERATE(0.0, 0.03);
	const bool monochrome = GENERATE(false, true);
	const DSS::StackedBitmap image = createImage([bend](double x, double y, int channel)
		{ return slope(x, y, channel) + bend * x * x; }, monochrome);
	bool limited = true;
	CHECK(image.detectNebulae(limited).empty());
	CHECK_FALSE(limited);
}

TEST_CASE("Only stretching makes an image non-linear", "[Gradient][Linear]")
{
	constexpr DSS::MTFStretchParameters None{ { 0.0f, 0.0f, 0.0f }, { 0.5f, 0.5f, 0.5f }, { 1.0f, 1.0f, 1.0f } };
	constexpr DSS::MTFStretchParameters Strong{ { 0.0f, 0.0f, 0.0f }, { 0.1f, 0.1f, 0.1f }, { 1.0f, 1.0f, 1.0f } };
	const DSS::StackedBitmap original = createImage(slope);
	REQUIRE(original.isLinear());

	DSS::StackedBitmap image = original;
	image.adjustColourBalance(0.1f, 0.0f, 0.0f);
	image.mtfStretch(None, 0.6f);
	image.asinhStretch(0.0f, 0.0f, 1.0f, true, true);
	image.adjustSaturation(0.0f, 0.0f);
	CHECK(image.isLinear());

	image.mtfStretch(Strong, 0.6f);
	CHECK_FALSE(image.isLinear());
	const DSS::StackedBitmap copy = image;
	CHECK_FALSE(copy.isLinear());

	image = original;
	image.asinhStretch(100.0f, 0.001f, 1.0f, true, true);
	CHECK_FALSE(image.isLinear());

	image = original;
	image.adjustSaturation(10.0f, 0.0f);
	CHECK_FALSE(image.isLinear());

	image.Clear();
	CHECK(image.isLinear());
}

TEST_CASE("A saved image remembers whether it is linear", "[Gradient][Linear]")
{
	const QTemporaryDir folder;
	REQUIRE(folder.isValid());
	const bool stretched = GENERATE(false, true);
	const bool fits = GENERATE(false, true);
	CAPTURE(stretched, fits);

	DSS::StackedBitmap image = createImage([](double x, double y, int channel) { return 100.0 * slope(x, y, channel); });
	if (stretched)
		image.adjustSaturation(10.0f, 0.0f);

	const fs::path file{ folder.filePath(fits ? "test.fits" : "test.tif").toStdU16String() };
	if (fits)
		image.SaveFITS32Bitmap(file, DSSRect{}, nullptr, true);
	else
		image.SaveTIFF32Bitmap(file, DSSRect{}, nullptr, true);

	DSS::StackedBitmap loaded;
	REQUIRE(loaded.Load(file));
	CHECK(loaded.isLinear() != stretched);
}

TEST_CASE("A TIFF file marked as LinearRaw is linear", "[Gradient][Linear]")
{
	const QTemporaryDir folder;
	REQUIRE(folder.isValid());
	const QString file = folder.filePath("linear.tif");
	{
		// As another program might write it
		TIFF* const tiff = TIFFOpen(QFile::encodeName(file).constData(), "w");
		REQUIRE(tiff != nullptr);
		TIFFSetField(tiff, TIFFTAG_IMAGEWIDTH, 16);
		TIFFSetField(tiff, TIFFTAG_IMAGELENGTH, 16);
		TIFFSetField(tiff, TIFFTAG_BITSPERSAMPLE, 16);
		TIFFSetField(tiff, TIFFTAG_SAMPLESPERPIXEL, 3);
		TIFFSetField(tiff, TIFFTAG_ROWSPERSTRIP, 16);
		TIFFSetField(tiff, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
		TIFFSetField(tiff, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
		TIFFSetField(tiff, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_UINT);
		TIFFSetField(tiff, TIFFTAG_PHOTOMETRIC, PhotometricLinearRaw);
		std::vector<std::uint16_t> line(16 * 3, 0x4000);
		for (std::uint32_t row = 0; row < 16; ++row)
			REQUIRE(TIFFWriteScanline(tiff, line.data(), row) == 1);
		TIFFClose(tiff);
	}
	DSS::StackedBitmap loaded;
	REQUIRE(loaded.Load(fs::path{ file.toStdU16String() }));
	CHECK(loaded.isLinear());
	CHECK(loaded.GetWidth() == 16);
	double red = 0, green = 0, blue = 0;
	loaded.GetPixel(5, 5, red, green, blue);
	CHECK(red == Catch::Approx(64.0).margin(0.01));
}

TEST_CASE("The colours of an unlinked autostretch don't depend on a gradient", "[Gradient][MtfAutostretch]")
{
	// The sky has a different level in each channel, and the gradient a different strength
	constexpr std::array<double, 3> Sky{ 0.03, 0.05, 0.04 };
	constexpr std::array<double, 3> Slope{ 0.002, 0.01, 0.03 };

	const auto check = [&](const double gradient)
	{
		DSS::StackedBitmap image = createImage([&](const double x, double, const int channel)
			{ return Sky[static_cast<size_t>(channel)] + gradient * Slope[static_cast<size_t>(channel)] * (x - 0.5); });
		DSS::MTFStretchParameters parameters{};
		image.mtfComputeAutoStretchParameters(false, parameters, 0.125f, 2.8f);

		// A grey object: the same light added to the sky of all channels
		std::array<double, 3> sky, object;
		for (size_t channel = 0; channel < 3; ++channel)
		{
			const auto stretched = [&](const double value)
			{
				const double x = (value - parameters.clipPoint[channel]) / (parameters.whitePoint[channel] - parameters.clipPoint[channel]);
				const double b = parameters.midtoneBalance[channel];
				return (b - 1.0) * x / ((2.0 * b - 1.0) * x - b);
			};
			sky[channel] = stretched(Sky[channel]);
			object[channel] = stretched(Sky[channel] + 0.05);
		}
		for (size_t channel = 0; channel < 3; ++channel)
		{
			REQUIRE(std::abs(sky[channel] - 0.125) < 0.01);
			REQUIRE(std::abs(object[channel] - object[1]) < 0.01);
		}
	};
	check(0.0);
	check(1.0);
}
