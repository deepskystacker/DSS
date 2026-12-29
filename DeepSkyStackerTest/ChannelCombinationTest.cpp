#include "pch.h"
#include "catch_amalgamated.hpp"
#include "ChannelCombinationSettings.h"
#include "ChannelCombine.h"
#include "ChannelStackingEngine.h"
#include "StackingTasks.h"
#include "StackingEngine.h"
#include "GrayBitmap.h"
#include "ColorBitmap.h"
#include "TIFFUtil.h"
#include "BitmapInfo.h"
#include "Workspace.h"
#include <QFile>
#include <QTemporaryDir>

// Tests of channel combination (RGB and LRGB):
//   - the settings: filter name matching, the matrix and its storage;
//   - the image maths: resampling, sky statistics and combining stacks,
//     with small synthetic images whose right answers are known;
//   - the matching of calibration frames to the filters of the lights.
// Only small files made by the tests are read, and nothing needs the GUI.  The end
// to end stacking of real frames isn't covered, as it needs plate solved images.

using namespace DSS;

namespace
{
	// A grey image with the given filter, whose pixels come from value(x, y)
	std::shared_ptr<CMemoryBitmap> makeGreyImage(const QString& filter, const int width, const int height, const std::function<double(int, int)>& value)
	{
		auto bitmap = std::make_shared<C32BitFloatGrayBitmap>();
		bitmap->Init(width, height);
		for (int y = 0; y < height; ++y)
			for (int x = 0; x < width; ++x)
				bitmap->SetPixel(x, y, value(x, y));
		bitmap->setFilterName(filter);
		return bitmap;
	}

	// Deterministic noise, so the tests don't vary (a hash of x and y, scaled to +/- amplitude / 2)
	double noise(const int x, const int y, const double amplitude)
	{
		const unsigned int h = static_cast<unsigned int>(x) * 73856093u ^ static_cast<unsigned int>(y) * 19349663u;
		return amplitude * (static_cast<double>((h * 2654435761u) >> 8 & 0xffff) / 65535.0 - 0.5);
	}

	// The description of a frame as the file list would give it, as it is added to the
	// tasks.  Everything but the type, filter and size is the same, so frames match.
	CFrameInfo makeFrame(const PICTURETYPE type, const QString& filter, const int width = 100, const int height = 100)
	{
		CFrameInfo frame;
		frame.filePath = fs::path{ L"frame.fits" };
		frame.m_PictureType = type;
		frame.m_filterName = filter;
		frame.m_lWidth = width;
		frame.m_lHeight = height;
		frame.m_lNrChannels = 1;
		frame.m_fExposure = 60.0;
		frame.m_lISOSpeed = 0;
		frame.m_lGain = 100;
		return frame;
	}

	// The colour of a pixel of a result, in the range of the images combined
	std::array<float, 3> pixel(const CMemoryBitmap& bitmap, const int x, const int y)
	{
		double r = 0, g = 0, b = 0;
		bitmap.GetPixel(x, y, r, g, b);
		return { static_cast<float>(r), static_cast<float>(g), static_cast<float>(b) };
	}
}

// FITS headers and users are not consistent about case or spaces, so "red" and " RED " are one filter.
TEST_CASE("Filter names are matched ignoring case and spaces", "[Channel]")
{
	ChannelCombinationSettings settings;
	settings.useLuminance = true;
	CHECK(ChannelCombinationSettings::sameFilter(" red ", "RED"));
	CHECK_FALSE(ChannelCombinationSettings::sameFilter("R", "G"));
	CHECK(settings.mappingFor("sii") != nullptr);
	CHECK(settings.mappingFor("H-beta") == nullptr);
}

// Unfiltered frames are luminance, but only if luminance is wanted: otherwise they are not used.
TEST_CASE("An empty filter name is luminance only when luminance is used", "[Channel]")
{
	ChannelCombinationSettings settings;
	settings.useLuminance = false;
	CHECK_FALSE(settings.isLuminance(""));
	CHECK_FALSE(settings.isLuminance("L"));
	CHECK_FALSE(settings.isUsed(""));

	settings.useLuminance = true;
	CHECK(settings.isLuminance(""));
	CHECK(settings.isLuminance("l"));
	CHECK_FALSE(settings.isLuminance("R"));

	settings.luminanceFilter[1] = "Clear";
	CHECK(settings.isLuminance("CLEAR"));
	CHECK(settings.isUsed("Clear"));
	CHECK(settings.isUsed("R"));
	CHECK_FALSE(settings.isUsed("H-beta"));
}

// This is the mistake the tab refuses to accept: frames would be used as luminance and colour.
TEST_CASE("A luminance filter that is also in the matrix is found", "[Channel]")
{
	ChannelCombinationSettings settings;
	settings.useLuminance = true;
	settings.luminanceFilter = { "L", "ha" };
	CHECK(settings.luminanceFiltersInMatrix() == QStringList{ "ha" });

	// A row with every multiplier at zero is allowed
	for (auto& row : settings.matrix)
		if (row.filterName == "Ha")
			row.red = row.green = row.blue = 0.0;
	CHECK(settings.luminanceFiltersInMatrix().isEmpty());
	for (auto& row : settings.matrix)
		if (row.filterName == "Ha")
			row.blue = 0.1;
	CHECK(settings.luminanceFiltersInMatrix() == QStringList{ "ha" });

	settings.matrix.erase(std::ranges::find_if(settings.matrix, [](const FilterMapping& m) { return m.filterName == "Ha"; }));
	CHECK(settings.luminanceFiltersInMatrix().isEmpty());

	// Not a problem if luminance isn't used
	settings.luminanceFilter = { "L", "R" };
	settings.useLuminance = false;
	CHECK(settings.luminanceFiltersInMatrix().isEmpty());
}

// Frames with no filter name are luminance, so a row with no name would use them twice.  The
// row that Add filter makes has no name, but it has zero multipliers until they are set.
TEST_CASE("A row with no name is a luminance filter in the matrix", "[Channel]")
{
	ChannelCombinationSettings settings;
	settings.enabled = true;
	settings.useLuminance = true;
	settings.matrix.push_back({ "", 0.0, 0.0, 0.0 });
	CHECK(settings.luminanceFiltersInMatrix().isEmpty());

	settings.matrix.back() = { "  ", 0.0, 0.5, 0.0 };
	CHECK(settings.luminanceFiltersInMatrix() == QStringList{ QString{} });

	// Without luminance the row says where the frames with no name go, which is allowed
	settings.useLuminance = false;
	CHECK(settings.luminanceFiltersInMatrix().isEmpty());
}

// The matrix is stored as JSON in the Workspace, so names with quotes and commas must round trip.
TEST_CASE("The filter matrix survives being turned into a string", "[Channel]")
{
	auto matrix = ChannelCombinationSettings::defaultMatrix();
	matrix.push_back({ "Ha, \"narrow\"", 0.25, 1.5, 0.0 });
	const auto text = ChannelCombinationSettings::matrixToString(matrix);
	CHECK_FALSE(text.contains('\n'));
	CHECK(ChannelCombinationSettings::matrixFromString(text) == matrix);
	CHECK(ChannelCombinationSettings::matrixFromString("not json").empty());
}

// The matrix can make a line longer than any buffer.  A damaged file can have NUL characters in
// it, which must not cause a crash or lose the settings on the lines that follow.
TEST_CASE("Settings are read from long lines and after NUL characters", "[Channel]")
{
	std::vector<FilterMapping> matrix;
	for (int i = 0; i < 100; ++i)
		matrix.push_back({ QString("Filter number %1").arg(i), 1.0, 0.0, 0.5 });
	const QString text = ChannelCombinationSettings::matrixToString(matrix);
	REQUIRE(text.size() > 2000);

	QTemporaryDir directory;
	REQUIRE(directory.isValid());
	const QString path = directory.filePath("test.settings");
	QFile file{ path };
	REQUIRE(file.open(QIODevice::WriteOnly));
	file.write("#V5WS#Stacking/Channel_Matrix#" + text.toUtf8() + "\n");
	file.write(QByteArray(1, '\0') + "damaged\n");
	file.write("#V5WS#Stacking/Channel_LuminanceFilter1#First\n");
	file.write("dam" + QByteArray(1, '\0') + "aged\n");
	file.write("#V5WS#Stacking/Channel_LuminanceFilter2#Second");		// No end of line
	file.close();

	// Push and Pop so that the settings of the other tests aren't changed
	Workspace workspace;
	workspace.Push();
	workspace.ReadFromFile(fs::path{ path.toStdU16String() });
	const QString matrixRead = workspace.value("Stacking/Channel_Matrix").toString();
	const QString first = workspace.value("Stacking/Channel_LuminanceFilter1").toString();
	const QString second = workspace.value("Stacking/Channel_LuminanceFilter2").toString();
	workspace.Pop();

	CHECK(ChannelCombinationSettings::matrixFromString(matrixRead) == matrix);
	CHECK(first == "First");
	CHECK(second == "Second");
}

// Values from a hand edited file list are forced into range, as the GUI would not allow them.
TEST_CASE("Luminance coefficients are limited to 30% of their defaults", "[Channel]")
{
	ChannelCombinationSettings settings;
	settings.luminanceCoefficients = { 0.0, 5.0, 0.0722 };
	settings.luminanceBlend = 3.0;
	settings.clamp();
	CHECK(settings.luminanceCoefficients[0] == Catch::Approx(0.2126 * 0.7));
	CHECK(settings.luminanceCoefficients[1] == Catch::Approx(0.7152 * 1.3));
	CHECK(settings.luminanceCoefficients[2] == Catch::Approx(0.0722));
	CHECK(settings.luminanceBlend == Catch::Approx(1.0));
}

// A flat image must stay flat, and a straight ramp stay straight (so the pixel centres line up and nothing is shifted).
TEST_CASE("Resampling keeps constants and ramps", "[Channel]")
{
	constexpr int w = 8, h = 6;
	std::vector<float> flat(static_cast<size_t>(w) * h, 7.0f);
	const auto big = resamplePlane(flat, w, h, 16, 12);
	REQUIRE(big.size() == 16u * 12u);
	for (const float v : big)
		CHECK(v == Catch::Approx(7.0f));

	// A ramp is reproduced exactly away from the edges: pixel x of the big image is at source x/2 - 0.25
	std::vector<float> ramp(static_cast<size_t>(w) * h);
	for (int y = 0; y < h; ++y)
		for (int x = 0; x < w; ++x)
			ramp[static_cast<size_t>(y) * w + x] = static_cast<float>(x);
	const auto bigRamp = resamplePlane(ramp, w, h, 16, 12);
	for (int x = 3; x < 12; ++x)
		CHECK(bigRamp[static_cast<size_t>(5) * 16 + x] == Catch::Approx(x / 2.0 - 0.25).margin(1e-4));
}

// Catmull-Rom alone overshoots beside a star, giving negative pixels: the clamp must stop that.
TEST_CASE("Resampling does not ring around a star", "[Channel]")
{
	constexpr int w = 16, h = 16;
	std::vector<float> star(static_cast<size_t>(w) * h, 0.0f);
	star[static_cast<size_t>(8) * w + 8] = 100.0f;
	const auto big = resamplePlane(star, w, h, 32, 32);
	const auto [lowest, highest] = std::minmax_element(big.begin(), big.end());
	CHECK(*lowest >= 0.0f);
	CHECK(*highest <= 100.0f);
}

// Stars at 60000 on a sky of 500 must not move the median, or the MAD noise.
TEST_CASE("Sky level and noise are robust to stars", "[Channel]")
{
	std::vector<float> plane(100u * 100u);
	for (int y = 0; y < 100; ++y)
		for (int x = 0; x < 100; ++x)
			plane[static_cast<size_t>(y) * 100 + x] = static_cast<float>(500.0 + noise(x, y, 10.0));
	for (size_t i = 0; i < 50; ++i)
		plane[i * 7] = 60000.0f;
	const double level = skyLevel(plane);
	CHECK(level == Catch::Approx(500.0).margin(1.0));
	const double sigma = skyNoise(plane, level);
	CHECK(sigma > 1.0);
	CHECK(sigma < 10.0);
}

// Two copies of one signal, one half as bright and ten times as noisy: the result is at the level of
// the first, and no noisier than it, which a plain average would be.
TEST_CASE("Synthetic luminance favours the cleaner stack", "[Channel]")
{
	constexpr int w = 200, h = 200;
	std::vector<float> clean(static_cast<size_t>(w) * h), dirty(clean.size());
	for (int y = 0; y < h; ++y)
	{
		for (int x = 0; x < w; ++x)
		{
			const double signal = (x > 50 && x < 150 && y > 50 && y < 150) ? 1000.0 : 0.0;
			clean[static_cast<size_t>(y) * w + x] = static_cast<float>(signal + noise(x, y, 2.0));
			// The second is half as bright and ten times as noisy
			dirty[static_cast<size_t>(y) * w + x] = static_cast<float>(signal / 2.0 + noise(y, x, 20.0));
		}
	}
	const auto result = syntheticLuminance({ clean, dirty });
	REQUIRE(result.size() == clean.size());
	// Scaled to the first: the signal level is that of the first
	CHECK(result[static_cast<size_t>(100) * w + 100] == Catch::Approx(1000.0).margin(30.0));
	// And it is not noisier than the cleaner of the two
	const double resultNoise = skyNoise(std::span<const float>{ result.data(), static_cast<size_t>(w) * 40 }, 0.0);
	const double cleanNoise = skyNoise(std::span<const float>{ clean.data(), static_cast<size_t>(w) * 40 }, 0.0);
	CHECK(resultNoise <= cleanNoise * 1.05);
}

// Each output is the sum of multiplier x stack, whatever the sky of each stack was, with the
// blue made of two filters with different multipliers (1 and 2).
TEST_CASE("RGB combination is a weighted sum with the sky removed", "[Channel]")
{
	ChannelCombinationSettings settings;
	settings.enabled = true;
	settings.useLuminance = false;
	settings.matrix = { { "R", 1.0, 0.0, 0.0 }, { "G", 0.0, 1.0, 0.0 }, { "B", 0.0, 0.0, 1.0 }, { "B2", 0.0, 0.0, 2.0 } };

	// A star of 100 on a sky of 50 in the red, 200 on 80 in the green, and the blue from two filters
	const auto star = [](const int x, const int y) { return x == 10 && y == 10; };
	std::vector<FilterStack> filterStacks{
		{ "R", makeGreyImage("R", 21, 21, [&](int x, int y) { return star(x, y) ? 150.0 : 50.0; }) },
		{ "G", makeGreyImage("G", 21, 21, [&](int x, int y) { return star(x, y) ? 280.0 : 80.0; }) },
		{ "B", makeGreyImage("B", 21, 21, [&](int x, int y) { return star(x, y) ? 130.0 : 30.0; }) },
		{ "B2", makeGreyImage("B2", 21, 21, [&](int x, int y) { return star(x, y) ? 40.0 : 20.0; }) },
	};
	std::shared_ptr<CMemoryBitmap> synthetic;
	const auto result = combineChannels(settings, filterStacks, synthetic);
	REQUIRE(result);
	CHECK_FALSE(synthetic);
	CHECK(result->Width() == 21);

	const auto sky = pixel(*result, 3, 3);
	const auto peak = pixel(*result, 10, 10);
	// The sky is the same in every channel after its removal, whatever it was before
	CHECK(sky[0] == Catch::Approx(sky[1]).margin(1e-3));
	CHECK(sky[1] == Catch::Approx(sky[2]).margin(1e-3));
	CHECK(peak[0] - sky[0] == Catch::Approx(100.0).margin(0.5));
	CHECK(peak[1] - sky[1] == Catch::Approx(200.0).margin(0.5));
	// 100 from B plus 2 x 20 from B2
	CHECK(peak[2] - sky[2] == Catch::Approx(140.0).margin(0.5));
}

// A blend of 0 uses none of the luminance, so LRGB must give the RGB result, even if L is on a
// quite different scale.
TEST_CASE("Luminance with a blend of zero leaves the colour as it was", "[Channel]")
{
	ChannelCombinationSettings settings;
	settings.enabled = true;
	settings.useLuminance = true;
	settings.luminanceBlend = 0.0;
	settings.matrix = { { "R", 1.0, 0.0, 0.0 }, { "G", 0.0, 1.0, 0.0 }, { "B", 0.0, 0.0, 1.0 } };

	const auto blob = [](int x, int y) { return 120.0 * std::exp(-((x - 20) * (x - 20) + (y - 20) * (y - 20)) / 40.0); };
	std::vector<FilterStack> filterStacks{
		{ "R", makeGreyImage("R", 41, 41, [&](int x, int y) { return 100.0 + blob(x, y) + noise(x, y, 1.0); }) },
		{ "G", makeGreyImage("G", 41, 41, [&](int x, int y) { return 100.0 + blob(x, y) / 2.0 + noise(y, x, 1.0); }) },
		{ "B", makeGreyImage("B", 41, 41, [&](int x, int y) { return 100.0 + blob(x, y) / 4.0 + noise(x + 1, y, 1.0); }) },
		{ "L", makeGreyImage("L", 41, 41, [&](int x, int y) { return 20.0 + 1.5 * blob(x, y); }) },
	};
	std::shared_ptr<CMemoryBitmap> synthetic;
	const auto withL = combineChannels(settings, filterStacks, synthetic);
	CHECK_FALSE(synthetic);

	settings.useLuminance = false;
	const auto without = combineChannels(settings, filterStacks, synthetic);
	REQUIRE(withL);
	REQUIRE(without);
	for (const auto [x, y] : { std::pair{ 20, 20 }, std::pair{ 25, 18 }, std::pair{ 3, 3 } })
	{
		const auto a = pixel(*withL, x, y);
		const auto b = pixel(*without, x, y);
		for (size_t c = 0; c < 3; ++c)
			CHECK(a[c] == Catch::Approx(b[c]).margin(0.01));
	}
}

// If L is wanted but not supplied it is made from the colours, and equal colours stay equal.
TEST_CASE("Luminance that is missing is made from the colours", "[Channel]")
{
	ChannelCombinationSettings settings;
	settings.enabled = true;
	settings.useLuminance = true;
	settings.matrix = { { "R", 1.0, 0.0, 0.0 }, { "G", 0.0, 1.0, 0.0 }, { "B", 0.0, 0.0, 1.0 } };
	const auto blob = [](int x, int y) { return 120.0 * std::exp(-((x - 20) * (x - 20) + (y - 20) * (y - 20)) / 40.0); };
	std::vector<FilterStack> filterStacks{
		{ "R", makeGreyImage("R", 41, 41, [&](int x, int y) { return 100.0 + blob(x, y) + noise(x, y, 4.0); }) },
		{ "G", makeGreyImage("G", 41, 41, [&](int x, int y) { return 100.0 + blob(x, y) + noise(y, x, 4.0); }) },
		{ "B", makeGreyImage("B", 41, 41, [&](int x, int y) { return 100.0 + blob(x, y) + noise(x + 1, y, 4.0); }) },
	};
	std::shared_ptr<CMemoryBitmap> synthetic;
	const auto result = combineChannels(settings, filterStacks, synthetic);
	REQUIRE(result);
	// The luminance that was made is returned, so that it can be saved.  It has the signal of the
	// colours, less noise than any of them (4 / sqrt(12) = 1.15), and its sky isn't cut off at 0.
	REQUIRE(synthetic);
	CHECK(synthetic->Width() == 41);
	CHECK(synthetic->Height() == 41);
	std::vector<float> plane;
	for (int y = 0; y < 41; ++y)
	{
		for (int x = 0; x < 41; ++x)
		{
			double value = 0.0;
			synthetic->GetPixel(x, y, value);
			plane.push_back(static_cast<float>(value));
		}
	}
	const double sky = skyLevel(plane);
	CHECK(sky > 0.0);
	CHECK(plane[20 * 41 + 20] - sky == Catch::Approx(120.0).epsilon(0.05));
	CHECK(std::ranges::min(plane) >= 0.0f);
	// Equal colours stay equal
	const auto peak = pixel(*result, 20, 20);
	CHECK(peak[0] == Catch::Approx(peak[1]).epsilon(0.05));
	CHECK(peak[1] == Catch::Approx(peak[2]).epsilon(0.05));
}

// A picture that is over full scale can't be saved as a valid FITS file (its DATAMAX is 1.0).  Both
// ways of getting there are tested: a multiplier of more than 1, and a luminance much
// brighter than the colour.  The star must be brought down to full scale with its colour kept.
// The synthetic luminance, which is saved as well, has only one channel so is just limited.
TEST_CASE("Combined pixels are kept within full scale", "[Channel]")
{
	constexpr double fullScale = 65535.0 / 256.0;
	ChannelCombinationSettings settings;
	settings.enabled = true;
	settings.matrix = { { "R", 1.0, 0.0, 0.0 }, { "G", 0.0, 1.0, 0.0 }, { "B", 0.0, 0.0, 1.0 } };

	// No noise, so there is no pedestal, and the sky is removed: a star is just its own colour
	const auto star = [](const int x, const int y) { return x == 10 && y == 10; };
	const auto faint = [](const int x, const int y) { return x == 5 && y == 5; };
	const auto image = [&](const QString& name, const double bright, const double dim)
	{
		return makeGreyImage(name, 21, 21, [=](int x, int y) { return 10.0 + (star(x, y) ? bright : faint(x, y) ? dim : 0.0); });
	};
	std::vector<FilterStack> filterStacks{
		{ "R", image("R", 240.0, 40.0) }, { "G", image("G", 120.0, 20.0) }, { "B", image("B", 60.0, 10.0) }
	};
	std::shared_ptr<CMemoryBitmap> synthetic;

	SECTION("multiplier")
	{
		settings.useLuminance = false;
		settings.matrix[0].red = 1.5;		// The red of the star would be 360
		const auto result = combineChannels(settings, filterStacks, synthetic);
		REQUIRE(result);
		const auto peak = pixel(*result, 10, 10);
		CHECK(peak[0] == Catch::Approx(fullScale).margin(0.01));
		CHECK(peak[1] == Catch::Approx(fullScale / 3.0).margin(0.01));
		CHECK(peak[2] == Catch::Approx(fullScale / 6.0).margin(0.01));
		// One that fits isn't changed
		const auto dim = pixel(*result, 5, 5);
		CHECK(dim[0] == Catch::Approx(60.0).margin(0.01));
		CHECK(dim[1] == Catch::Approx(20.0).margin(0.01));
	}

	SECTION("luminance")
	{
		settings.useLuminance = true;
		// The faint star is as bright in L as the bright one is, so the fit makes it much brighter
		// than its colour.  The third, white, star keeps the slope of the fit up.
		const auto white = [](const int x, const int y) { return x == 15 && y == 15; };
		const auto add = [&](const QString& name, const double bright, const double dim)
		{
			return makeGreyImage(name, 21, 21, [=](int x, int y) { return 10.0 + (star(x, y) ? bright : faint(x, y) ? dim : white(x, y) ? 240.0 : 0.0); });
		};
		filterStacks = { { "R", add("R", 240.0, 240.0) }, { "G", add("G", 120.0, 24.0) }, { "B", add("B", 60.0, 24.0) }, { "L", add("L", 240.0, 240.0) } };
		const auto result = combineChannels(settings, filterStacks, synthetic);
		REQUIRE(result);
		for (int y = 0; y < 21; ++y)
			for (int x = 0; x < 21; ++x)
				CHECK(std::ranges::max(pixel(*result, x, y)) <= fullScale + 0.01);
		// Over full scale before it was limited, and the colour is still 10 : 1 : 1
		const auto peak = pixel(*result, 5, 5);
		CHECK(peak[0] == Catch::Approx(fullScale).margin(0.01));
		CHECK(peak[0] / peak[1] == Catch::Approx(10.0).epsilon(0.01));
		CHECK(peak[1] == Catch::Approx(peak[2]).margin(0.01));
	}

	SECTION("synthetic luminance")
	{
		settings.useLuminance = true;
		// The noise is needed, as a stack without any is taken to be empty.  The 3 sigma that is
		// added to the sky is what takes the star over full scale.
		const auto noisy = [&](const QString& name, const int shift)
		{
			return makeGreyImage(name, 21, 21, [=](int x, int y) { return 10.0 + (star(x, y) ? 255.0 : noise(x + shift, y, 4.0)); });
		};
		filterStacks = { { "R", noisy("R", 0) }, { "G", noisy("G", 1) }, { "B", noisy("B", 2) } };
		REQUIRE(combineChannels(settings, filterStacks, synthetic));
		REQUIRE(synthetic);
		double peak = 0.0;
		synthetic->GetPixel(10, 10, peak);
		CHECK(peak == Catch::Approx(fullScale).margin(0.01));
	}
}

// Super pixel data of known colours (R 3000, G 1500 and 900, B 600) gives (R + G + B) / 3, with G the mean
// of its two pixels, at half the size.
TEST_CASE("A Bayer frame becomes grey as the mean of its colours", "[Channel]")
{
	auto frame = std::make_shared<C16BitGrayBitmap>();
	frame->Init(8, 8);
	frame->UseSuperPixels(true);
	frame->SetCFAType(CFATYPE_RGGB);
	// Super pixels: red 3000, greens 1500 and 900, blue 600
	for (int y = 0; y < 8; y += 2)
	{
		for (int x = 0; x < 8; x += 2)
		{
			frame->SetValue(x, y, 3000.0);
			frame->SetValue(x + 1, y, 1500.0);
			frame->SetValue(x, y + 1, 900.0);
			frame->SetValue(x + 1, y + 1, 600.0);
		}
	}
	const auto grey = makeStackingGrey(frame, 0, 0, nullptr);
	REQUIRE(grey);
	CHECK(grey->Width() == 4);
	CHECK(grey->Height() == 4);
	CHECK(grey->IsMonochrome());
	double value = 0;
	grey->GetPixel(1, 1, value);
	// (3000 + (1500 + 900) / 2 + 600) / 3, in the 0..255 scale DSS uses for 16 bit data
	CHECK(value == Catch::Approx((3000.0 + 1200.0 + 600.0) / 3.0 / 256.0).epsilon(0.01));
}

// A frame can be brought to the size of the reference (for binned colour with unbinned luminance), and
// keeps its filter name, which is how the stacks are told apart.
TEST_CASE("A binned frame is resampled to the size of the reference", "[Channel]")
{
	auto frame = makeGreyImage("R", 10, 10, [](int, int) { return 1.0; });
	const auto grey = makeStackingGrey(frame, 20, 20, nullptr);
	REQUIRE(grey);
	CHECK(grey->Width() == 20);
	CHECK(grey->Height() == 20);
	CHECK(grey->filterName() == "R");
}

// Flats are per filter: with flats for some filters but not all, the missing ones are reported,
// and only those.
TEST_CASE("Flats are matched to the lights of their own filter", "[Channel]")
{
	ChannelCombinationSettings settings;
	settings.enabled = true;
	settings.useLuminance = true;

	CAllStackingTasks tasks;
	tasks.setChannelSettings(settings);
	tasks.AddFileToTask(makeFrame(PICTURETYPE_LIGHTFRAME, "R"), 0);
	tasks.AddFileToTask(makeFrame(PICTURETYPE_LIGHTFRAME, "G"), 0);
	tasks.AddFileToTask(makeFrame(PICTURETYPE_FLATFRAME, "R"), 0);
	tasks.ResolveTasks();

	CHECK(tasks.lightFilters().size() == 2u);
	// Green has no flat while red does
	const auto problems = validateChannelCombination(tasks);
	CHECK(std::ranges::any_of(problems, [](const QString& p) { return p.contains("\"G\""); }));
	CHECK_FALSE(std::ranges::any_of(problems, [](const QString& p) { return p.contains("\"R\""); }));

	// With a flat for each, nothing is said about flats
	tasks.AddFileToTask(makeFrame(PICTURETYPE_FLATFRAME, "G"), 0);
	tasks.ResolveTasks();
	const auto fixed = validateChannelCombination(tasks);
	CHECK_FALSE(std::ranges::any_of(fixed, [](const QString& p) { return p.contains("flat"); }));
}

// The filters are stacked in the order of the settings, whatever order the files were added in.
TEST_CASE("Filters are stacked in the order of the table, after luminance", "[Channel]")
{
	ChannelCombinationSettings settings;
	settings.enabled = true;
	settings.useLuminance = true;
	settings.luminanceFilter = { "Lum", "Clear" };
	settings.matrix = { { "Ha", 0.0, 0.0, 0.0 }, { "R", 1.0, 0.0, 0.0 }, { "G", 0.0, 1.0, 0.0 }, { "B", 0.0, 0.0, 1.0 } };

	const auto filtersOf = [&settings](const QStringList& added)
	{
		CAllStackingTasks tasks;
		tasks.setChannelSettings(settings);
		for (const QString& filter : added)
			tasks.AddFileToTask(makeFrame(PICTURETYPE_LIGHTFRAME, filter), 0);
		tasks.ResolveTasks();

		// The recap has a list of the filters, and a step for each stack, so they must agree
		QStringList filters;
		for (const QString& filter : tasks.lightFilters())
			filters << filter;
		QStringList stacks;
		for (const auto& stack : tasks.m_vStacks)
			stacks << stack.m_pLightTask->m_filterName;
		CHECK(filters == stacks);

		// The copy that is stacked has the same order
		QStringList subset;
		for (const QString& filter : tasks.subsetForFilters(tasks.lightFilters()).lightFilters())
			subset << filter;
		CHECK(filters == subset);
		return filters;
	};

	// Unused filters (no row, or a row with only zeros) come last, in the order they were added
	CHECK(filtersOf({ "B", "Clear", "G", "Ha", "", "lum", "OIII", "r" }) == QStringList{ "lum", "Clear", "", "r", "G", "B", "Ha", "OIII" });
	// With no luminance frames a synthetic one is built, for which the first row is the reference
	CHECK(filtersOf({ "B", "G", "R" }) == QStringList{ "R", "G", "B" });
	// Moving a row changes the order
	std::swap(settings.matrix[1], settings.matrix[3]);
	CHECK(filtersOf({ "G", "R", "B" }) == QStringList{ "B", "G", "R" });
	// Without luminance the frames of its filters aren't used
	settings.useLuminance = false;
	CHECK(filtersOf({ "Lum", "R", "B" }) == QStringList{ "B", "R", "Lum" });
	// Without channel combination the filter makes no difference to the tasks
	settings.enabled = false;
	CAllStackingTasks tasks;
	tasks.setChannelSettings(settings);
	tasks.AddFileToTask(makeFrame(PICTURETYPE_LIGHTFRAME, "R"), 0);
	tasks.AddFileToTask(makeFrame(PICTURETYPE_LIGHTFRAME, "B"), 0);
	tasks.ResolveTasks();
	CHECK(tasks.m_vStacks.size() == 1u);
}

TEST_CASE("The filter being worked on is described by name and number", "[Channel]")
{
	const std::vector<QString> filters{ "Lum", "Red", "", "100%2" };
	CHECK(filterSubject("Lum", filters) == "Lum (1/4)");
	// Tasks of different groups may have the name in a different case
	CHECK(filterSubject("red", filters) == "red (2/4)");
	CHECK(filterSubject("", filters) == "(none) (3/4)");
	CHECK(filterSubject("100%2", filters) == "100%2 (4/4)");
}

// An output channel with no lights is reported by its letter, as in the headings of the table, and the
// others aren't.
TEST_CASE("An output channel with no light frames is reported", "[Channel]")
{
	ChannelCombinationSettings settings;
	settings.enabled = true;

	CAllStackingTasks tasks;
	tasks.setChannelSettings(settings);
	tasks.AddFileToTask(makeFrame(PICTURETYPE_LIGHTFRAME, "R"), 0);
	tasks.AddFileToTask(makeFrame(PICTURETYPE_LIGHTFRAME, "G"), 0);
	tasks.ResolveTasks();

	const auto problems = validateChannelCombination(tasks);
	CHECK(problems.contains("No light frames are assigned to the B channel."));
	CHECK_FALSE(problems.contains("No light frames are assigned to the R channel."));
	CHECK_FALSE(problems.contains("No light frames are assigned to the G channel."));
}

// Dark flats are made without a filter in mind, so serve every filter's flats, but must be the same
// size as the flat.
TEST_CASE("A dark flat is used for the flats of every filter", "[Channel]")
{
	ChannelCombinationSettings settings;
	settings.enabled = true;

	CAllStackingTasks tasks;
	tasks.setChannelSettings(settings);
	tasks.AddFileToTask(makeFrame(PICTURETYPE_LIGHTFRAME, "R"), 0);
	tasks.AddFileToTask(makeFrame(PICTURETYPE_LIGHTFRAME, "G"), 0);
	tasks.AddFileToTask(makeFrame(PICTURETYPE_FLATFRAME, "R"), 0);
	tasks.AddFileToTask(makeFrame(PICTURETYPE_FLATFRAME, "G"), 0);
	tasks.AddFileToTask(makeFrame(PICTURETYPE_DARKFLATFRAME, "R"), 0);
	tasks.ResolveTasks();

	REQUIRE(tasks.m_vStacks.size() == 2u);
	for (const auto& stack : tasks.m_vStacks)
	{
		REQUIRE(stack.m_pFlatTask != nullptr);
		CHECK(stack.m_pDarkFlatTask != nullptr);
	}

	// But a dark flat of another size is not
	CAllStackingTasks other;
	other.setChannelSettings(settings);
	other.AddFileToTask(makeFrame(PICTURETYPE_LIGHTFRAME, "R"), 0);
	other.AddFileToTask(makeFrame(PICTURETYPE_FLATFRAME, "R"), 0);
	other.AddFileToTask(makeFrame(PICTURETYPE_DARKFLATFRAME, "R", 50, 50), 0);
	other.ResolveTasks();
	REQUIRE(other.m_vStacks.size() == 1u);
	CHECK(other.m_vStacks[0].m_pDarkFlatTask == nullptr);
}

// The copy for a filter has only its lights, still finds its flats, and (the m_vStacks pointers) refers
// to its own tasks, not the original's.
TEST_CASE("Only the lights of one filter are kept in a subset", "[Channel]")
{
	ChannelCombinationSettings settings;
	settings.enabled = true;

	CAllStackingTasks tasks;
	tasks.setChannelSettings(settings);
	tasks.AddFileToTask(makeFrame(PICTURETYPE_LIGHTFRAME, "R"), 0);
	tasks.AddFileToTask(makeFrame(PICTURETYPE_LIGHTFRAME, "R"), 0);
	tasks.AddFileToTask(makeFrame(PICTURETYPE_LIGHTFRAME, "B"), 0);
	tasks.AddFileToTask(makeFrame(PICTURETYPE_FLATFRAME, "R"), 0);
	tasks.ResolveTasks();

	const auto red = tasks.subsetForFilter("r");
	CHECK(red.GetNrLightFrames() == 2);
	REQUIRE(red.m_vStacks.size() == 1u);
	CHECK(red.m_vStacks[0].m_pFlatTask != nullptr);
	// The pointers are into the copy, not the original
	CHECK(red.m_vStacks[0].m_pLightTask >= red.m_vTasks.data());
	CHECK(red.m_vStacks[0].m_pLightTask < red.m_vTasks.data() + red.m_vTasks.size());

	const auto blue = tasks.subsetForFilter("B");
	CHECK(blue.GetNrLightFrames() == 1);
	CHECK(blue.m_vStacks[0].m_pFlatTask == nullptr);
}

// File names must be safe, keep other alphabets, and not hide a difference the user made.
TEST_CASE("A filter name is made safe to use in a file name", "[Channel]")
{
	CHECK(ChannelCombinationSettings::fileNamePart("Ha 7nm") == "Ha_7nm");
	CHECK(ChannelCombinationSettings::fileNamePart("  O/III  ") == "O_III");
	CHECK(ChannelCombinationSettings::fileNamePart("H-alpha") == "H-alpha");
	// Letters of any alphabet are kept
	CHECK(ChannelCombinationSettings::fileNamePart(QString::fromUtf8("H\xce\xb1")) == QString::fromUtf8("H\xce\xb1"));
}

// Two filters whose names are the same once made safe for a file name must not share a master
// flat file, or the lights of one would be calibrated with the flat of the other.
TEST_CASE("Master flats of different filters have different names", "[Channel]")
{
	ChannelCombinationSettings settings;
	settings.enabled = true;

	CAllStackingTasks tasks;
	tasks.setChannelSettings(settings);
	for (const char* filter : { "Ha 7nm", "ha_7nm", "Ha/7nm", "R" })
		tasks.AddFileToTask(makeFrame(PICTURETYPE_FLATFRAME, filter), 0);
	// Another task for a filter that is there already keeps the name of that filter
	tasks.AddFileToTask(makeFrame(PICTURETYPE_FLATFRAME, "HA_7NM"), 1);

	REQUIRE(tasks.m_vTasks.size() == 5u);
	CHECK(tasks.m_vTasks[0].m_masterSuffix == "_Ha_7nm_100x100");
	CHECK(tasks.m_vTasks[1].m_masterSuffix == "_ha_7nm_2_100x100");
	CHECK(tasks.m_vTasks[2].m_masterSuffix == "_Ha_7nm_3_100x100");
	CHECK(tasks.m_vTasks[3].m_masterSuffix == "_R_100x100");
	CHECK(tasks.m_vTasks[4].m_masterSuffix == "_HA_7NM_2_100x100");
}

// The frames of filters that aren't used must not be in what is stacked, as they would have
// an effect on the size of the result and on the checks.
TEST_CASE("A subset can have the lights of several filters", "[Channel]")
{
	ChannelCombinationSettings settings;
	settings.enabled = true;

	CAllStackingTasks tasks;
	tasks.setChannelSettings(settings);
	tasks.AddFileToTask(makeFrame(PICTURETYPE_LIGHTFRAME, "R"), 0);
	tasks.AddFileToTask(makeFrame(PICTURETYPE_LIGHTFRAME, "G"), 0);
	tasks.AddFileToTask(makeFrame(PICTURETYPE_LIGHTFRAME, "Ha"), 0);
	tasks.AddFileToTask(makeFrame(PICTURETYPE_LIGHTFRAME, "Ha"), 0);
	tasks.ResolveTasks();

	const auto subset = tasks.subsetForFilters({ "r", "G" });
	CHECK(subset.GetNrLightFrames() == 2);
	CHECK(subset.lightFilters().size() == 2u);
	CHECK(tasks.subsetForFilters({}).GetNrLightFrames() == 0);
}

// A TIFF has no FILTER keyword, so without this a master flat made by DSS could never be
// matched to the lights of its filter in a later session.
TEST_CASE("The filter of a master is kept in a TIFF", "[Channel]")
{
	const auto path = std::filesystem::temp_directory_path() / L"dss_channel_filter_test.tif";

	for (const QString& filter : { QStringLiteral("Ha 7nm"), QString{} })
	{
		auto master = makeGreyImage(filter, 16, 16, [](int x, int y) { return 0.5 + 0.001 * (x + y); });
		REQUIRE(WriteTIFF(path, master.get(), nullptr, TF_32BITGRAYFLOAT, TC_NONE));

		BitmapInfo info;
		REQUIRE(GetTIFFInfo(path, info));
		CHECK(info.m_filterName == filter);
	}
	std::filesystem::remove(path);
}

// The stacks of the filters are named after the result, whose name can be anything if the
// user chose it.
TEST_CASE("The file names of the stacks of the filters", "[Channel]")
{
	const auto name = [](const char16_t* result, const QString& filter, const bool asTIFF)
	{
		return QString::fromStdU16String(filterStackFile(fs::path{ result }, filter, asTIFF).generic_u16string());
	};

	CHECK(name(u"/out/M31.tif", "Ha", true) == "/out/M31_Ha.tif");
	CHECK(name(u"/out/M31.fits", "Ha", false) == "/out/M31_Ha.fits");
	// The extension is kept if it is right for the format
	CHECK(name(u"/out/M31.TIFF", "Ha", true) == "/out/M31_Ha.TIFF");
	CHECK(name(u"/out/M31.fit", "Ha", false) == "/out/M31_Ha.fit");
	// and changed if it is wrong
	CHECK(name(u"/out/M31.tif", "Ha", false) == "/out/M31_Ha.fits");
	CHECK(name(u"/out/M31.fits", "Ha", true) == "/out/M31_Ha.tif");
	// Not an extension, so nothing is lost
	CHECK(name(u"/out/M31", "Ha", true) == "/out/M31_Ha.tif");
	CHECK(name(u"/out/M31.2026", "Ha", true) == "/out/M31.2026_Ha.tif");
	// No folder, and names that aren't plain ASCII
	CHECK(name(u"M31.tif", "Ha", true) == "M31_Ha.tif");
	CHECK(name(u"/\u00fc/\u00e9.tif", QString::fromUtf16(u"\u03b1"), true) == QString::fromUtf16(u"/\u00fc/\u00e9_\u03b1.tif"));
}

// This is checked before registering, as without plate solving all the frames would have to be
// registered again.
TEST_CASE("Channel combination needs plate solving to be on", "[Channel]")
{
	ChannelCombinationSettings settings;
	settings.enabled = true;
	CAllStackingTasks tasks;
	tasks.setChannelSettings(settings);
	for (const char* const filter : { "R", "G", "B" })
		tasks.AddFileToTask(makeFrame(PICTURETYPE_LIGHTFRAME, filter), 0);
	tasks.ResolveTasks();

	Workspace workspace;
	workspace.Push();
	workspace.setValue("Register/PlateSolve", false);
	const auto off = validateChannelCombination(tasks);
	workspace.setValue("Register/PlateSolve", true);
	const auto on = validateChannelCombination(tasks);
	workspace.Pop();

	REQUIRE(off.size() == 1);
	CHECK(off.front().contains("needs plate solving"));
	CHECK(on.isEmpty());
}

// The user is told which frames were left out of the stack, but not about those of filters that
// channel combination doesn't use.
TEST_CASE("Light frames that were not stacked are described", "[Channel]")
{
	ChannelCombinationSettings settings;
	settings.enabled = true;
	CAllStackingTasks tasks;
	tasks.setChannelSettings(settings);
	const auto add = [&tasks](const PICTURETYPE type, const QString& filter, const char* const name)
	{
		CFrameInfo frame = makeFrame(type, filter);
		frame.filePath = name;
		tasks.AddFileToTask(frame, 0);
	};
	add(PICTURETYPE_LIGHTFRAME, "R", "r1.fits");
	add(PICTURETYPE_LIGHTFRAME, "R", "r2.fits");
	add(PICTURETYPE_LIGHTFRAME, "R", "r3.fits");
	add(PICTURETYPE_LIGHTFRAME, "Unused", "u.fits");
	add(PICTURETYPE_FLATFRAME, "R", "flat.fits");
	const auto wanted = tasks.lightFramesToStack();
	CHECK(wanted.size() == 3u);

	// r1 is stacked, r2 couldn't be aligned, and r3 wasn't registered so isn't in the engine's list
	CStackingEngine engine;
	CLightFrameInfo frame;
	frame.filePath = "r1.fits";
	frame.m_bDisabled = false;
	engine.LightFrames().push_back(frame);
	frame.filePath = "r2.fits";
	frame.m_bDisabled = true;
	engine.LightFrames().push_back(frame);

	const QString message = engine.describeUnstacked(wanted);
	CHECK(message.startsWith("2 of 3 "));
	CHECK(message.endsWith("\nr2.fits\nr3.fits"));

	for (auto& lightFrame : engine.LightFrames())
		lightFrame.m_bDisabled = false;
	CHECK(engine.describeUnstacked({ "r1.fits", "r2.fits" }).isEmpty());
}

// The user is told when the luminance will be made from the other filters, as the name of the
// luminance filter may just be wrong, but not when there are luminance frames or none are wanted.
TEST_CASE("The recap says when a synthetic luminance will be built", "[Channel]")
{
	const auto saysSynthetic = [](const bool useLuminance, const QStringList& filters)
	{
		ChannelCombinationSettings settings;
		settings.enabled = true;
		settings.useLuminance = useLuminance;
		settings.luminanceFilter = { "L", "" };

		CAllStackingTasks tasks;
		tasks.setChannelSettings(settings);
		for (const QString& filter : filters)
			tasks.AddFileToTask(makeFrame(PICTURETYPE_LIGHTFRAME, filter), 0);
		tasks.ResolveTasks();
		const QStringList lines = describeChannelCombination(tasks);
		return std::ranges::any_of(lines, [](const QString& line) { return line.contains("synthetic luminance"); });
	};
	CHECK(saysSynthetic(true, { "R", "G", "B" }));
	// This name isn't that of the luminance filter, so the frames aren't used
	CHECK(saysSynthetic(true, { "R", "G", "B", "Lum" }));
	CHECK_FALSE(saysSynthetic(true, { "R", "G", "B", "L" }));
	// Frames with no filter name are luminance
	CHECK_FALSE(saysSynthetic(true, { "R", "G", "B", "" }));
	CHECK_FALSE(saysSynthetic(false, { "R", "G", "B" }));
}
