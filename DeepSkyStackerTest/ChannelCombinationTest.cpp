#include "pch.h"
#include "catch_amalgamated.hpp"
#include "ChannelCombinationSettings.h"
#include "ChannelCombine.h"
#include "ChannelStackingEngine.h"
#include "StackingTasks.h"
#include "GrayBitmap.h"
#include "ColorBitmap.h"

using namespace DSS;

namespace
{
	std::shared_ptr<CMemoryBitmap> makeMaster(const QString& filter, const int width, const int height, const std::function<double(int, int)>& value)
	{
		auto bitmap = std::make_shared<C32BitFloatGrayBitmap>();
		bitmap->Init(width, height);
		for (int y = 0; y < height; ++y)
			for (int x = 0; x < width; ++x)
				bitmap->SetPixel(x, y, value(x, y));
		bitmap->setFilterName(filter);
		return bitmap;
	}

	// Deterministic noise, so the tests don't vary
	double noise(const int x, const int y, const double amplitude)
	{
		const unsigned int h = static_cast<unsigned int>(x) * 73856093u ^ static_cast<unsigned int>(y) * 19349663u;
		return amplitude * (static_cast<double>((h * 2654435761u) >> 8 & 0xffff) / 65535.0 - 0.5);
	}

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

	std::array<float, 3> pixel(const CMemoryBitmap& bitmap, const int x, const int y)
	{
		double r = 0, g = 0, b = 0;
		bitmap.GetPixel(x, y, r, g, b);
		return { static_cast<float>(r), static_cast<float>(g), static_cast<float>(b) };
	}
}

TEST_CASE("Filter names are matched ignoring case and spaces", "[Channel]")
{
	ChannelCombinationSettings settings;
	settings.useLuminance = true;
	CHECK(ChannelCombinationSettings::sameFilter(" red ", "RED"));
	CHECK_FALSE(ChannelCombinationSettings::sameFilter("R", "G"));
	CHECK(settings.mappingFor("sii") != nullptr);
	CHECK(settings.mappingFor("H-beta") == nullptr);
}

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

TEST_CASE("The filter matrix survives being turned into a string", "[Channel]")
{
	auto matrix = ChannelCombinationSettings::defaultMatrix();
	matrix.push_back({ "Ha, \"narrow\"", 0.25, 1.5, 0.0 });
	const auto text = ChannelCombinationSettings::matrixToString(matrix);
	CHECK_FALSE(text.contains('\n'));
	CHECK(ChannelCombinationSettings::matrixFromString(text) == matrix);
	CHECK(ChannelCombinationSettings::matrixFromString("not json").empty());
}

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

TEST_CASE("Synthetic luminance favours the cleaner master", "[Channel]")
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

TEST_CASE("RGB combination is a weighted sum with the sky removed", "[Channel]")
{
	ChannelCombinationSettings settings;
	settings.enabled = true;
	settings.useLuminance = false;
	settings.matrix = { { "R", 1.0, 0.0, 0.0 }, { "G", 0.0, 1.0, 0.0 }, { "B", 0.0, 0.0, 1.0 }, { "B2", 0.0, 0.0, 2.0 } };

	// A star of 100 on a sky of 50 in the red, 200 on 80 in the green, and the blue from two filters
	const auto star = [](const int x, const int y) { return x == 10 && y == 10; };
	std::vector<ChannelMaster> masters{
		{ "R", makeMaster("R", 21, 21, [&](int x, int y) { return star(x, y) ? 150.0 : 50.0; }) },
		{ "G", makeMaster("G", 21, 21, [&](int x, int y) { return star(x, y) ? 280.0 : 80.0; }) },
		{ "B", makeMaster("B", 21, 21, [&](int x, int y) { return star(x, y) ? 130.0 : 30.0; }) },
		{ "B2", makeMaster("B2", 21, 21, [&](int x, int y) { return star(x, y) ? 40.0 : 20.0; }) },
	};
	bool synthetic = true;
	const auto result = combineChannels(settings, masters, synthetic);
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

TEST_CASE("Luminance with a blend of zero leaves the colour as it was", "[Channel]")
{
	ChannelCombinationSettings settings;
	settings.enabled = true;
	settings.useLuminance = true;
	settings.luminanceBlend = 0.0;
	settings.matrix = { { "R", 1.0, 0.0, 0.0 }, { "G", 0.0, 1.0, 0.0 }, { "B", 0.0, 0.0, 1.0 } };

	const auto blob = [](int x, int y) { return 500.0 * std::exp(-((x - 20) * (x - 20) + (y - 20) * (y - 20)) / 40.0); };
	std::vector<ChannelMaster> masters{
		{ "R", makeMaster("R", 41, 41, [&](int x, int y) { return 100.0 + blob(x, y) + noise(x, y, 1.0); }) },
		{ "G", makeMaster("G", 41, 41, [&](int x, int y) { return 100.0 + blob(x, y) / 2.0 + noise(y, x, 1.0); }) },
		{ "B", makeMaster("B", 41, 41, [&](int x, int y) { return 100.0 + blob(x, y) / 4.0 + noise(x + 1, y, 1.0); }) },
		{ "L", makeMaster("L", 41, 41, [&](int x, int y) { return 1000.0 + 2.0 * blob(x, y); }) },
	};
	bool synthetic = true;
	const auto withL = combineChannels(settings, masters, synthetic);
	CHECK_FALSE(synthetic);

	settings.useLuminance = false;
	const auto without = combineChannels(settings, masters, synthetic);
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

TEST_CASE("Luminance that is missing is made from the colours", "[Channel]")
{
	ChannelCombinationSettings settings;
	settings.enabled = true;
	settings.useLuminance = true;
	settings.matrix = { { "R", 1.0, 0.0, 0.0 }, { "G", 0.0, 1.0, 0.0 }, { "B", 0.0, 0.0, 1.0 } };
	const auto blob = [](int x, int y) { return 500.0 * std::exp(-((x - 20) * (x - 20) + (y - 20) * (y - 20)) / 40.0); };
	std::vector<ChannelMaster> masters{
		{ "R", makeMaster("R", 41, 41, [&](int x, int y) { return 100.0 + blob(x, y) + noise(x, y, 4.0); }) },
		{ "G", makeMaster("G", 41, 41, [&](int x, int y) { return 100.0 + blob(x, y) + noise(y, x, 4.0); }) },
		{ "B", makeMaster("B", 41, 41, [&](int x, int y) { return 100.0 + blob(x, y) + noise(x + 1, y, 4.0); }) },
	};
	bool synthetic = false;
	const auto result = combineChannels(settings, masters, synthetic);
	REQUIRE(result);
	CHECK(synthetic);
	// Equal colours stay equal
	const auto peak = pixel(*result, 20, 20);
	CHECK(peak[0] == Catch::Approx(peak[1]).epsilon(0.05));
	CHECK(peak[1] == Catch::Approx(peak[2]).epsilon(0.05));
}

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

TEST_CASE("A binned frame is resampled to the size of the reference", "[Channel]")
{
	auto frame = makeMaster("R", 10, 10, [](int, int) { return 1.0; });
	const auto grey = makeStackingGrey(frame, 20, 20, nullptr);
	REQUIRE(grey);
	CHECK(grey->Width() == 20);
	CHECK(grey->Height() == 20);
	CHECK(grey->filterName() == "R");
}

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
