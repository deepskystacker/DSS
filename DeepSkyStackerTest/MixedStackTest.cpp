#include "pch.h"
#include "catch_amalgamated.hpp"

#include <array>
#include <numbers>
#include <random>
#include <set>
#include <QAbstractTableModel>	// FrameList.h needs it
#include <QTemporaryDir>
#include "DSSProgress.h"
#include "FITSUtil.h"
#include "FrameList.h"
#include "ColorBitmap.h"
#include "GrayBitmap.h"
#include "MixedStack.h"
#include "RegisterEngine.h"
#include "SkyResampler.h"
#include "StackingEngine.h"
#include "StackingTasks.h"
#include "TIFFUtil.h"
#include "Workspace.h"

// Tests of stacks of lights from different cameras and telescopes: when a stack is such a mixed
// stack, what is wrong with it, and that its lights are aligned.

namespace
{
	constexpr double Ra = 150.0;
	constexpr double Dec = 40.0;
	constexpr double SkyLevel = 20.0;

	struct Setup
	{
		int width;
		int height;
		double scale;			// Arc seconds per pixel
		double rotation{ 0.0 };	// Degrees
		double shift{ 0.0 };	// Of the centre towards north, in arc seconds
	};
	constexpr Setup Fine{ 160, 120, 2.0 };
	constexpr Setup Coarse{ 200, 180, 3.0, 30.0 };

	DSS::WCSInfo solutionOf(const Setup& setup)
	{
		const double s = setup.scale / 3600.0;
		const double angle = setup.rotation * std::numbers::pi / 180.0;
		DSS::WCSInfo wcs;
		wcs.crval1 = Ra;
		wcs.crval2 = Dec + setup.shift / 3600.0;
		wcs.crpix1 = 0.5 * (setup.width - 1);
		wcs.crpix2 = 0.5 * (setup.height - 1);
		wcs.cd11 = -s * std::cos(angle);
		wcs.cd12 = s * std::sin(angle);
		wcs.cd21 = -s * std::sin(angle);
		wcs.cd22 = -s * std::cos(angle);
		wcs.ok = true;
		return wcs;
	}

	// The brightness of the sky: a few wide stars, at positions in arc seconds from Ra, Dec
	double skyAt(const double ra, const double dec)
	{
		constexpr double Sigma = 6.0;
		const double x = (ra - Ra) * std::cos(Dec * std::numbers::pi / 180.0) * 3600.0;
		const double y = (dec - Dec) * 3600.0;
		double value = SkyLevel;
		for (const auto& [starX, starY] : { std::pair{ 0.0, 0.0 }, { 70.0, 50.0 }, { -90.0, 30.0 }, { 60.0, -70.0 } })
			value += 100.0 * std::exp(-((x - starX) * (x - starX) + (y - starY) * (y - starY)) / (2.0 * Sigma * Sigma));
		return value;
	}

	class MessageRecorder final : public DSSBase
	{
	public:
		QStringList messages;

		MessageRecorder() : previous{ DSSBase::instance() } { DSSBase::setInstance(this); }
		~MessageRecorder() override { DSSBase::setInstance(previous); }
		MessageRecorder(const MessageRecorder&) = delete;
		MessageRecorder& operator=(const MessageRecorder&) = delete;
		void reportError(const QString& message, const QString&, Severity, Method, bool) override { messages << message; }

	private:
		DSSBase* previous;
	};

	// The brightness of the stars in red, green and blue, compared with a mono light.  Their sum is 3.
	constexpr std::array<double, 3> Colours{ 1.5, 1.0, 0.5 };

	struct Options
	{
		bool solved{ true };
		bool measured{ true };	// Registered by a version that looks for the distortion
		double quality{ 100.0 };
		double brightness{ 1.0 };
		bool colour{ false };			// See Colours
		double noise{ 0.0 };
		double solutionError{ 0.0 };	// Pixels, in x and y
		bool stars{ true };				// Whether it has stars to correct that with
		double fluxError{ 1.0 };
		double sky{ 0.0 };		// Added to the background
		QString filter{};
		QString imageAdjustment{};
	};

	// A file list of images of the sky.  The settings are put back at the end.
	class MixedList
	{
		QTemporaryDir directory;
		int count{ 0 };
		std::mt19937 random{ 4711 };

	public:
		Workspace workspace;
		DSS::FrameList frames;
		std::set<int> fitsGroups;	// The images of these groups are FITS files, the others are TIFF

		MixedList()
		{
			REQUIRE(directory.isValid());
			workspace.Push();
			auto channels = DSS::ChannelCombinationSettings::load();
			channels.enabled = false;
			channels.save();
			workspace.setValue(DSS::MixedImagesKey, true);
			workspace.setValue("Register/PlateSolve", true);
			workspace.setValue("Stacking/Mosaic", static_cast<uint>(SM_NORMAL));
			workspace.setValue("Stacking/Light_Method", static_cast<uint>(MBP_MEDIAN));
			workspace.setValue("Stacking/Light_Kappa", 2.0);
			workspace.setValue("Stacking/Light_Iteration", 5U);
			workspace.setValue("Stacking/BackgroundCalibration", false);
			workspace.setValue("Stacking/PerChannelBackgroundCalibration", false);
			workspace.setValue("FitsDDP/FITSisRAW", false);
			workspace.setValue("FitsDDP/DataMin", 0.0);
			workspace.setValue("FitsDDP/DataMax", 1.0);
			workspace.setValue("RawDDP/Brightness", 1.0);
			workspace.setValue("RawDDP/RedScale", 1.0);
			workspace.setValue("RawDDP/BlueScale", 1.0);
			workspace.setValue("Stacking/PixelSizeMultiplier", 1);
		}
		~MixedList()
		{
			frames.clear();		// Which files are loaded is remembered outside the list
			workspace.Pop();
		}
		MixedList(const MixedList&) = delete;
		MixedList& operator=(const MixedList&) = delete;

		fs::path add(const int group, const Setup& setup, const Options& options = {}, const PICTURETYPE type = PICTURETYPE_LIGHTFRAME, const bool check = true)
		{
			const DSS::WCSInfo solution = solutionOf(setup);
			const std::string name = "image" + std::to_string(++count);
			const fs::path folder{ directory.path().toStdU16String() };
			const bool isFits = fitsGroups.contains(group);
			const fs::path file = folder / (name + (isFits ? ".fits" : ".tif"));
			C32BitFloatGrayBitmap grey;
			C96BitFloatColorBitmap rgb;
			CMemoryBitmap& bitmap = options.colour ? static_cast<CMemoryBitmap&>(rgb) : grey;
			REQUIRE(bitmap.Init(setup.width, setup.height));
			std::normal_distribution<double> noise{ 0.0, 1.0 };
			for (int j = 0; j < setup.height; ++j)
			{
				for (int i = 0; i < setup.width; ++i)
				{
					const auto [ra, dec] = solution.pixelToWorld(i, j);
					const double value = skyAt(ra, dec);
					const auto x = static_cast<size_t>(i);
					const auto y = static_cast<size_t>(j);
					const auto make = [&](const double factor)
					{
						return options.brightness * (SkyLevel + options.sky + factor * (value - SkyLevel)) + options.noise * noise(random);
					};
					if (options.colour)
						bitmap.SetPixel(x, y, make(Colours[0]), make(Colours[1]), make(Colours[2]));
					else
						bitmap.SetPixel(x, y, make(1.0));
				}
			}
			bitmap.setFilterName(options.filter);
			if (isFits)
				REQUIRE(WriteFITS(file, &bitmap, nullptr, options.colour ? FF_32BITRGBFLOAT : FF_32BITGRAYFLOAT));
			else
				REQUIRE(WriteTIFF(file, &bitmap, nullptr, options.colour ? TF_32BITRGBFLOAT : TF_32BITGRAYFLOAT, TC_NONE));
			if (type == PICTURETYPE_LIGHTFRAME)
			{
				RegisteredFrame registered;
				registered.quality = options.quality;
				registered.plateSolveTried = true;
				registered.imageAdjustment = options.imageAdjustment;
				if (options.solved)
				{
					registered.solvedWCS = solution;
					registered.solvedWCS.crpix1 += options.solutionError;
					registered.solvedWCS.crpix2 += options.solutionError;
				}
				// These needn't be visible in the image
				for (int star = 0; options.stars && star < 60; ++star)
				{
					const double ra = Ra + (star * 37 % 60 - 30) * 9.0 / 3600.0;
					const double dec = Dec + (star % 8 - 4) * 24.0 / 3600.0;
					const auto position = solution.worldToPixel(ra, dec);
					REQUIRE(position.has_value());
					const auto [x, y] = *position;
					if (x > 0.0 && y > 0.0 && x < setup.width && y < setup.height)
					{
						// The fluxes of the image file, so they depend on the size of its pixels
						const double flux = options.brightness * options.fluxError * (100.0 + star) / (setup.scale * setup.scale);
						if (options.colour)
							registered.fluxStars.push_back({ x, y, { Colours[0] * flux, Colours[1] * flux, Colours[2] * flux } });
						else
							registered.fluxStars.push_back({ x, y, { flux, flux, flux } });
					}
				}
				registered.distortionMeasured = options.solved && options.measured;
				REQUIRE(registered.SaveRegisteringInfo(folder / (name + ".info.txt")));
			}

			while (static_cast<int>(frames.groupCount()) <= group)
				frames.addGroup();
			frames.setGroup(group);
			frames.beginInsertRows(1);
			frames.addFile(file, type, check);
			frames.endInsertRows();
			return file;
		}

		// The stack of one filter, after a channel combination
		std::shared_ptr<CMemoryBitmap> filterStack(const QString& filter) const
		{
			std::shared_ptr<CMemoryBitmap> bitmap;
			const fs::path file = fs::path{ directory.path().toStdU16String() } / ("result_" + filter + ".tif").toStdU16String();
			REQUIRE(ReadTIFF(file, bitmap, nullptr));
			// A file with float values returns them multiplied by 255 / 256.  For the lights that is
			// allowed for in the limits of the tests, but here it happens for the second time.
			for (int y = 0; y < bitmap->Height(); ++y)
				for (int x = 0; x < bitmap->Width(); ++x)
				{
					double value = 0.0;
					bitmap->GetPixel(static_cast<size_t>(x), static_cast<size_t>(y), value);
					bitmap->SetPixel(static_cast<size_t>(x), static_cast<size_t>(y), value * 256.0 / 255.0);
				}
			return bitmap;
		}

		// Red, green and blue, without luminance
		void combineChannels()
		{
			DSS::ChannelCombinationSettings channels;
			channels.enabled = true;
			channels.useLuminance = false;
			channels.save();
		}

		DSS::MixedStackCheck check()
		{
			CAllStackingTasks tasks;
			frames.fillTasks(tasks);
			return DSS::checkMixedStack(tasks);
		}

		DSS::MixedStackDescription describe(const fs::path& reference = {})
		{
			CAllStackingTasks tasks;
			frames.fillTasks(tasks);
			return DSS::describeMixedStack(tasks, QString::fromStdU16String(reference.generic_u16string()),
				[](const std::uint32_t group) { return "<" + QString::number(group) + " %L1>"; });
		}

		std::shared_ptr<CMemoryBitmap> stack(CStackingEngine& engine)
		{
			CAllStackingTasks tasks;
			frames.fillTasks(tasks);
			tasks.ResolveTasks();
			// Channel combination saves the stacks of the filters there, see filterStack()
			engine.OverrideIntermediateFileFormat(IFF_TIFF);
			engine.SetOutputFile(fs::path{ directory.path().toStdU16String() } / "result.tif");
			std::shared_ptr<CMemoryBitmap> result;
			if (!engine.StackLightFrames(tasks, nullptr, result))
				return nullptr;
			return result;
		}
	};

	double pixel(const CMemoryBitmap& bitmap, const int x, const int y)
	{
		double value = 0.0;
		bitmap.GetPixel(static_cast<size_t>(x), static_cast<size_t>(y), value);
		return value;
	}

	// The largest difference between the result and the sky, for a result whose pixel 0, 0 is at
	// left, top of the image of the setup
	double largestError(const CMemoryBitmap& result, const Setup& setup, const int left = 0, const int top = 0)
	{
		const DSS::WCSInfo solution = solutionOf(setup);
		double largest = 0.0;
		// The outermost pixels may only be covered by some of the lights
		for (int j = 2; j < result.Height() - 2; ++j)
		{
			for (int i = 2; i < result.Width() - 2; ++i)
			{
				const auto [ra, dec] = solution.pixelToWorld(i + left, j + top);
				largest = std::max(largest, std::abs(pixel(result, i, j) - skyAt(ra, dec)));
			}
		}
		return largest;
	}
}

TEST_CASE("Which stacks are mixed stacks", "[MixedStack]")
{
	MixedList list;
	constexpr Setup SameSizeCoarse{ Fine.width, Fine.height, 3.0 };

	SECTION("One setup, also if it is in several groups")
	{
		list.add(1, Fine);
		list.add(2, { Fine.width, Fine.height, Fine.scale * 1.005 });
		CHECK_FALSE(list.check().mixed);
		CHECK(list.check().warning.isEmpty());
	}
	SECTION("Two cameras")
	{
		list.add(1, Fine);
		list.add(2, Coarse);
		CHECK(list.check().mixed);
		CHECK(list.check().problem.isEmpty());
		CHECK(list.check().warning.isEmpty());

		list.workspace.setValue(DSS::MixedImagesKey, false);
		CHECK_FALSE(list.check().mixed);
	}
	SECTION("One camera on two telescopes, each with its own group")
	{
		list.add(1, Fine);
		list.add(2, SameSizeCoarse);
		CHECK(list.check().mixed);
		CHECK(list.check().warning.isEmpty());

		// Without the setting it is stacked as before, with a warning
		list.workspace.setValue(DSS::MixedImagesKey, false);
		CHECK_FALSE(list.check().mixed);
		CHECK_FALSE(list.check().warning.isEmpty());
	}
	SECTION("One camera on two telescopes, with images in the Main Group")
	{
		list.add(0, Fine);
		list.add(1, SameSizeCoarse);
		CHECK_FALSE(list.check().mixed);
		CHECK_FALSE(list.check().warning.isEmpty());
	}
	SECTION("Two scales in one group")
	{
		list.add(1, Fine);
		list.add(1, SameSizeCoarse);
		CHECK_FALSE(list.check().mixed);
		CHECK_FALSE(list.check().warning.isEmpty());
	}
}

TEST_CASE("What prevents a mixed stack is reported", "[MixedStack]")
{
	MixedList list;
	list.add(1, Fine);

	SECTION("Lights that aren't solved")
	{
		list.add(2, Coarse, { .solved = false });
		CHECK(list.check().problem.contains("image2.tif"));
		CHECK_FALSE(list.check().problem.contains("image1.tif"));

		// The engine refuses it too
		MessageRecorder recorder;
		CStackingEngine engine;
		CHECK(list.stack(engine) == nullptr);
		REQUIRE(recorder.messages.size() == 1);
		CHECK(recorder.messages[0].contains("image2.tif"));
	}
	SECTION("Lights registered by an older version")
	{
		list.add(2, Coarse, { .measured = false });
		CHECK(list.check().problem.contains("image2.tif"));
		CHECK_FALSE(list.check().problem.contains("image1.tif"));
	}
	SECTION("Settings, before registering and after it")
	{
		list.add(2, Coarse);
		CHECK(list.frames.whyIncompatible(false).isEmpty());

		const auto [key, value] = GENERATE(
			std::pair{ "Register/PlateSolve", QVariant{ false } },
			std::pair{ "Stacking/Light_Method", QVariant{ static_cast<uint>(MBP_ENTROPYAVERAGE) } });
		CAPTURE(key);
		list.workspace.setValue(key, value);
		CHECK_FALSE(list.frames.whyIncompatible(false).isEmpty());
		CHECK_FALSE(list.check().problem.isEmpty());
		// They don't matter if the lights are only to be registered
		CHECK(list.frames.whyIncompatible(true).isEmpty());
	}
	SECTION("The setting itself")
	{
		list.add(2, Coarse);
		list.workspace.setValue(DSS::MixedImagesKey, false);
		CHECK(list.frames.whyIncompatible(false).contains("Light tab"));
		CHECK(list.frames.whyIncompatible(true).isEmpty());
	}
	SECTION("Calibration frames that don't match are wrong whatever the setting")
	{
		list.add(1, Coarse, {}, PICTURETYPE_DARKFRAME);
		CHECK_FALSE(list.frames.whyIncompatible(false).isEmpty());
		CHECK_FALSE(list.frames.whyIncompatible(true).isEmpty());
	}
}

TEST_CASE("Which filters of mono lights can be stacked with colour lights", "[MixedStack]")
{
	CHECK(DSS::mixedFilterProblem(true, {}).isEmpty());
	CHECK(DSS::mixedFilterProblem(true, { "", "L", "luminance", " Lum " }).isEmpty());
	// Without colour lights the mono lights aren't used as luminance
	CHECK(DSS::mixedFilterProblem(false, { "Ha" }).isEmpty());
	const QString problem = DSS::mixedFilterProblem(true, { "Ha", "", "OIII", "ha" });
	CHECK(problem.contains("Ha, OIII"));
	// Each is named once
	CHECK_FALSE(problem.contains("OIII, "));
}

TEST_CASE("Mono lights are the luminance of colour lights in a mixed stack", "[MixedStack]")
{
	const auto method = GENERATE(MBP_AVERAGE, MBP_SIGMACLIP);
	const bool referenceIsMono = GENERATE(true, false);
	CAPTURE(method, referenceIsMono);
	MixedList list;
	list.workspace.setValue("Stacking/Light_Method", static_cast<uint>(method));
	// The mono lights are much brighter.  Kappa-sigma clipping would reject one of the two kinds if
	// they were stacked together.
	constexpr Setup Mono{ 160, 120, 2.0, 90.0 };
	// One of the stars is south of these
	constexpr Setup Colour{ 160, 120, 2.0, 0.0, 90.0 };
	for (int i = 0; i < 4; ++i)
	{
		list.add(1, Colour, { .quality = referenceIsMono ? 100.0 : 200.0, .colour = true, .noise = 2.0 });
		list.add(2, Mono, { .quality = referenceIsMono ? 200.0 : 100.0, .brightness = 1.8, .noise = 0.5 });
	}
	REQUIRE(list.check().mixed);
	REQUIRE(list.check().problem.isEmpty());

	MessageRecorder recorder;
	CStackingEngine engine;
	const auto result = list.stack(engine);
	REQUIRE(result != nullptr);
	CHECK(recorder.messages.isEmpty());
	CHECK_FALSE(result->IsMonochrome());
	CHECK(result->GetNrFrames() == 8);

	const DSS::WCSInfo solution = solutionOf(referenceIsMono ? Mono : Colour);
	double errorSum = 0.0;
	int nrBright = 0, nrMono = 0;
	for (int j = 3; j < result->Height() - 3; ++j)
	{
		for (int i = 3; i < result->Width() - 3; ++i)
		{
			const auto [ra, dec] = solution.pixelToWorld(i, j);
			const double signal = skyAt(ra, dec) - SkyLevel;
			double red = 0.0, green = 0.0, blue = 0.0;
			result->GetPixel(static_cast<size_t>(i), static_cast<size_t>(j), red, green, blue);
			REQUIRE(red + green + blue > 0.0);
			const auto position = solutionOf(Colour).worldToPixel(ra, dec);
			const auto [x, y] = *position;
			const bool hasColour = x > 1.5 && y > 1.5 && x < Colour.width - 2.5 && y < Colour.height - 2.5;
			if (signal < 30.0)
				continue;
			if (hasColour)
			{
				// The colours are kept
				++nrBright;
				errorSum += std::abs((red + green + blue) / 3.0 - SkyLevel - signal) / signal;
				CHECK((red - SkyLevel) / (green - SkyLevel) == Catch::Approx(1.5).margin(0.25));
				CHECK((blue - SkyLevel) / (green - SkyLevel) == Catch::Approx(0.5).margin(0.2));
			}
			else if (x < -1.5 || y < -1.5 || x > Colour.width + 0.5 || y > Colour.height + 0.5)
			{
				++nrMono;
				CHECK(red - green == Catch::Approx(0.0).margin(0.6));
				CHECK(red - SkyLevel == Catch::Approx(signal).epsilon(0.1));
			}
		}
	}
	CHECK(nrBright > 100);
	if (referenceIsMono)
		CHECK(nrMono > 10);
	CHECK(errorSum / nrBright < 0.03);
}

TEST_CASE("Lights of two setups are stacked at the same place in the sky", "[MixedStack]")
{
	MixedList list;
	// The coarse lights are the better ones, which must not make one of them the reference frame
	list.add(1, Coarse, { .quality = 900.0 });
	list.add(2, Fine);
	list.add(1, Coarse, { .quality = 800.0 });
	list.add(2, Fine);

	const auto method = GENERATE(MBP_AVERAGE, MBP_MEDIAN, MBP_SIGMACLIP, MBP_MAXIMUM, MBP_FASTAVERAGE);
	CAPTURE(method);
	list.workspace.setValue("Stacking/Light_Method", static_cast<uint>(method));
	CStackingEngine engine;
	const auto result = list.stack(engine);
	REQUIRE(result != nullptr);
	REQUIRE(result->Width() == Fine.width);
	REQUIRE(result->Height() == Fine.height);
	// Not exact, as the limits of the resampler take up to 4 % off the peak of a star of the
	// coarse lights that is exactly between its pixels
	CHECK(largestError(*result, Fine) < 3.0);
}

TEST_CASE("Errors of the plate solutions are corrected in a mixed stack", "[MixedStack]")
{
	const bool stars = GENERATE(true, false);
	CAPTURE(stars);
	MixedList list;
	// The errors add up to 0, so that the average positions are the right ones
	list.add(1, Coarse, { .solutionError = 0.5, .stars = stars });
	list.add(1, Coarse, { .solutionError = -0.5, .stars = stars });
	list.add(2, Fine, { .quality = 200.0, .solutionError = 1.0, .stars = stars });
	list.add(2, Fine, { .solutionError = -1.0, .stars = stars });
	list.workspace.setValue("Stacking/PixelSizeMultiplier", 2);
	list.workspace.setValue("Stacking/Light_Method", static_cast<uint>(MBP_MAXIMUM));
	MessageRecorder recorder;		// Without stars the brightness can't be matched either
	CStackingEngine engine;
	const auto result = list.stack(engine);
	REQUIRE(result != nullptr);
	CHECK(recorder.messages.size() == (stars ? 0 : 1));
	REQUIRE(result->Width() == 2 * Fine.width);

	// The grid comes from the solution of the reference frame, including its error.  So that is where
	// the stars belong.  There are two pixels of the result per pixel of the light.
	DSS::WCSInfo solution = solutionOf(Fine);
	solution.crpix1 += 1.0;
	solution.crpix2 += 1.0;
	double largest = 0.0;
	for (int j = 10; j < result->Height() - 10; ++j)
	{
		for (int i = 10; i < result->Width() - 10; ++i)
		{
			const auto [ra, dec] = solution.pixelToWorld((i + 0.5) / 2.0 - 0.5, (j + 0.5) / 2.0 - 0.5);
			largest = std::max(largest, std::abs(pixel(*result, i, j) - skyAt(ra, dec)));
		}
	}
	if (stars)
		CHECK(largest < 4.0);
	else
		CHECK(largest > 15.0);
}

TEST_CASE("The reference frame chosen by the user decides the grid of a mixed stack", "[MixedStack]")
{
	MixedList list;
	const bool isStacked = GENERATE(true, false);
	CAPTURE(isStacked);
	list.add(1, Fine);
	list.add(2, { 220, 200, 2.5, 10.0 });
	const fs::path reference = list.add(3, Coarse, {}, PICTURETYPE_LIGHTFRAME, isStacked);

	CStackingEngine engine;
	engine.SetReferenceFrame(reference);
	const auto result = list.stack(engine);
	REQUIRE(result != nullptr);
	CHECK(result->Width() == Coarse.width);
	CHECK(result->Height() == Coarse.height);
	// The fine lights cover the centre only
	const auto [ra, dec] = solutionOf(Coarse).pixelToWorld(100, 90);
	CHECK(pixel(*result, 100, 90) == Catch::Approx(skyAt(ra, dec)).margin(3.0));
}

TEST_CASE("The size of the result of a mixed stack", "[MixedStack]")
{
	MixedList list;
	list.add(1, Fine);
	// Covers all of the width, but the bottom 40 pixels of the fine light are outside
	list.add(2, { 240, 120, 2.5, 0.0, 110.0 });

	SECTION("Drizzle")
	{
		list.workspace.setValue("Stacking/PixelSizeMultiplier", 2);
		CStackingEngine engine;		// Reads the setting
		const auto result = list.stack(engine);
		REQUIRE(result != nullptr);
		CHECK(result->Width() == 2 * Fine.width);
		CHECK(result->Height() == 2 * Fine.height);
		// Pixel 160 of the drizzled image is pixel 79.75 of the light
		const auto [ra, dec] = solutionOf(Fine).pixelToWorld(79.75, 29.75);
		CHECK(pixel(*result, 160, 60) == Catch::Approx(skyAt(ra, dec)).margin(3.0));
	}
	SECTION("Intersection")
	{
		list.workspace.setValue("Stacking/Mosaic", static_cast<uint>(SM_INTERSECTION));
		CStackingEngine engine;
		const auto result = list.stack(engine);
		REQUIRE(result != nullptr);
		// 150" is half of the height of the other light, and 110" its shift
		CHECK(result->Width() == Catch::Approx(Fine.width).margin(6));
		CHECK(result->Height() == Catch::Approx(60 + (150.0 - 110.0) / 2.0).margin(6));
		CHECK(largestError(*result, Fine, 2, 2) < 3.0);
	}
}

TEST_CASE("Lights that are of no use are left out of a mixed stack", "[MixedStack]")
{
	MixedList list;
	const auto stacked = [](CStackingEngine& engine)
	{
		std::set<std::string> names;
		for (const LightFrameInfo& light : engine.LightFrames())
			if (!light.m_bDisabled)
				names.insert(light.filePath.stem().string());
		return names;
	};

	SECTION("Those of another part of the sky")
	{
		list.add(1, Fine);
		list.add(2, Coarse);
		list.add(2, { Coarse.width, Coarse.height, Coarse.scale, 0.0, 7200.0 });
		CStackingEngine engine;
		REQUIRE(list.stack(engine) != nullptr);
		CHECK(stacked(engine) == std::set<std::string>{ "image1", "image2" });
	}
	SECTION("The percentage kept applies to each setup")
	{
		for (const double quality : { 10.0, 40.0, 30.0, 20.0 })
			list.add(1, Fine, { .quality = quality });
		list.add(2, Coarse, { .quality = 500.0 });
		list.add(2, Coarse, { .quality = 600.0 });
		CStackingEngine engine;
		engine.SetKeptPercentage(50.0);
		REQUIRE(list.stack(engine) != nullptr);
		CHECK(stacked(engine) == std::set<std::string>{ "image2", "image3", "image6" });
	}
}

TEST_CASE("The largest rectangle that all lights cover", "[MixedStack]")
{
	constexpr int Size = 1000;
	const Setup base{ Size, Size, 2.0 };
	const DSS::WCSInfo grid = solutionOf(base);
	const auto area = [](const Setup& setup) { return DSS::LightArea{ solutionOf(setup), setup.width, setup.height }; };

	SECTION("Shifted lights")
	{
		const std::array lights{ area(base), area({ Size, Size, 2.0, 0.0, 200.0 }) };
		const auto result = DSS::commonRectangle(grid, Size, Size, lights);
		REQUIRE(result.has_value());
		// North is up, so the second light is 100 pixels higher
		CHECK(result->left == 2);
		CHECK(result->top == 2);
		CHECK(result->right == Size - 2);
		CHECK(result->bottom == Catch::Approx(Size - 102).margin(1));
	}
	SECTION("A light at 45 degrees")
	{
		// The largest rectangle in a square at 45 degrees is half of it, if only that matters
		const std::array lights{ area({ Size, Size, 2.0, 45.0 }) };
		const auto result = DSS::commonRectangle(grid, Size, Size, lights);
		REQUIRE(result.has_value());
		CHECK(static_cast<double>(result->width()) * result->height() == Catch::Approx(0.5 * Size * Size).epsilon(0.02));
	}
	SECTION("Lights that don't overlap, or hardly")
	{
		const double shift = GENERATE(1950.0, 2500.0);
		const std::array lights{ area(base), area({ Size, Size, 2.0, 0.0, shift }) };
		CHECK_FALSE(DSS::commonRectangle(grid, Size, Size, lights).has_value());
		CHECK(DSS::overlapsGrid(grid, Size, Size, lights[1]) == (shift < 2000.0));
	}
}

TEST_CASE("Lights of different brightness are matched in a mixed stack", "[MixedStack]")
{
	const auto method = GENERATE(MBP_AVERAGE, MBP_MAXIMUM, MBP_SIGMACLIP);
	const bool calibrated = GENERATE(true, false);
	CAPTURE(method, calibrated);
	MixedList list;
	list.fitsGroups = GENERATE(std::set<int>{}, std::set<int>{ 2 }, std::set<int>{ 1, 2 });
	CAPTURE(list.fitsGroups);
	list.workspace.setValue("Stacking/Light_Method", static_cast<uint>(method));
	list.workspace.setValue("Stacking/PerChannelBackgroundCalibration", calibrated);
	// Linear and rational would change the scale again, so mixed stacks always use an offset
	const auto interpolation = GENERATE(BCI_OFFSET, BCI_LINEAR, BCI_RATIONAL);
	CAPTURE(interpolation);
	list.workspace.setValue("Stacking/BackgroundCalibrationInterpolation", static_cast<uint>(interpolation));
	for (int i = 0; i < 3; ++i)
	{
		list.add(1, Coarse, { .brightness = 0.4 });
		list.add(2, Fine);
	}
	MessageRecorder recorder;
	CStackingEngine engine;
	const auto result = list.stack(engine);
	REQUIRE(result != nullptr);
	CHECK(recorder.messages.isEmpty());
	CHECK(largestError(*result, Fine) < 3.0);
}

TEST_CASE("Lights whose brightness can't be matched are reported", "[MixedStack]")
{
	MixedList list;
	list.add(1, Coarse, { .stars = false });
	list.add(2, Fine);
	MessageRecorder recorder;
	CStackingEngine engine;
	CHECK(list.stack(engine) != nullptr);
	REQUIRE(recorder.messages.size() == 1);
	CHECK(recorder.messages[0].contains("image1.tif"));
	CHECK_FALSE(recorder.messages[0].contains("image2.tif"));
}

TEST_CASE("Lights registered with other image settings must be registered again for a mixed stack", "[MixedStack]")
{
	MixedList list;
	list.add(1, Coarse, { .imageAdjustment = "1.5, 1, 1" });
	list.add(2, Fine);
	CHECK(list.check().problem.contains("image1.tif"));
	CHECK_FALSE(list.check().problem.contains("image2.tif"));
	list.workspace.setValue("RawDDP/Brightness", 1.5);
	CHECK_FALSE(list.check().problem.contains("image1.tif"));
	CHECK(list.check().problem.contains("image2.tif"));
}

namespace
{
	// Each overlaps the next by a third or more of its height
	constexpr Setup MosaicReference{ 200, 160, 2.0, 0.0, -150.0 };
	constexpr Setup MosaicMiddle{ 180, 160, 3.0, 180.0, 60.0 };
	constexpr Setup MosaicTop{ 200, 160, 2.0, 0.0, 330.0 };

	// Like largestError(), but only where there is data, and separately for stars and sky
	struct MosaicErrors
	{
		double stars{ 0.0 };
		double sky{ 0.0 };
		int nrMissing{ 0 };		// Pixels without data
	};
	MosaicErrors mosaicErrors(const CMemoryBitmap& result, const Setup& setup, const DSSRect& area)
	{
		const DSS::WCSInfo solution = solutionOf(setup);
		MosaicErrors errors;
		for (int j = 0; j < result.Height(); ++j)
		{
			for (int i = 0; i < result.Width(); ++i)
			{
				const double value = pixel(result, i, j);
				if (!(value > 0.0))
				{
					++errors.nrMissing;
					continue;
				}
				const auto [ra, dec] = solution.pixelToWorld(i + area.left, j + area.top);
				const double expected = skyAt(ra, dec);
				double& largest = expected > SkyLevel + 0.01 ? errors.stars : errors.sky;
				largest = std::max(largest, std::abs(value - expected));
			}
		}
		return errors;
	}

	DSSRect mosaicArea(const Setup& reference, const std::vector<Setup>& setups)
	{
		std::vector<DSS::LightArea> areas;
		for (const Setup& setup : setups)
			areas.push_back({ solutionOf(setup), setup.width, setup.height });
		const DSS::WCSInfo grid = DSS::makeResultGrid(solutionOf(reference), reference.width, reference.height, 1.0, DSSRect{});
		const auto area = DSS::boundingRectangle(grid, areas);
		REQUIRE(area.has_value());
		return *area;
	}
}

TEST_CASE("A mosaic of lights from different setups", "[MixedStack][MixedMosaic]")
{
	const auto method = GENERATE(MBP_AVERAGE, MBP_MEDIAN);
	const auto mode = GENERATE(BCM_PERCHANNEL, BCM_RGB);
	CAPTURE(method, mode);
	MixedList list;
	list.fitsGroups = GENERATE(std::set<int>{}, std::set<int>{ 2 }, std::set<int>{ 1, 2 });
	CAPTURE(list.fitsGroups);
	list.workspace.setValue("Stacking/Mosaic", static_cast<uint>(SM_MOSAIC));
	list.workspace.setValue("Stacking/Light_Method", static_cast<uint>(method));
	list.workspace.setValue(mode == BCM_RGB ? "Stacking/BackgroundCalibration" : "Stacking/PerChannelBackgroundCalibration", true);
	// The last one doesn't overlap the reference frame, only the one between them
	const fs::path reference = list.add(1, MosaicReference, { .quality = 300.0 });
	list.add(2, MosaicMiddle, { .brightness = 0.5, .sky = 9.0 });
	list.add(1, MosaicTop, { .sky = -6.0 });
	MessageRecorder recorder;
	CStackingEngine engine;
	const auto result = list.stack(engine);
	CAPTURE(recorder.messages.join("|").toStdString());
	REQUIRE(result != nullptr);

	// The middle one is the widest, and the others determine the height: 480 arc seconds plus 160 pixels
	const DSSRect area = mosaicArea(MosaicReference, { MosaicReference, MosaicMiddle, MosaicTop });
	CHECK(result->Width() == area.width());
	CHECK(result->Height() == area.height());
	CHECK(std::abs(area.width() - 269) <= 1);
	CHECK(std::abs(area.height() - 400) <= 1);
	const MosaicErrors errors = mosaicErrors(*result, MosaicReference, area);
	// Neither seams nor differences in the sky
	CHECK(errors.sky < 0.1);
	// Some stars are only in the light with the coarse scale, whose interpolated peaks are a bit too low
	CHECK(errors.stars < 5.0);
	CHECK(errors.nrMissing > 0);
	CHECK(errors.nrMissing < result->Width() * result->Height() / 4);
}

TEST_CASE("Lights on the other side of the sky aren't part of a mosaic", "[MixedStack][MixedMosaic]")
{
	MixedList list;
	list.workspace.setValue("Stacking/Mosaic", static_cast<uint>(SM_MOSAIC));
	list.add(1, MosaicReference, { .quality = 300.0 });
	list.add(2, MosaicMiddle);
	list.add(3, { 200, 160, 2.0, 0.0, -100.0 * 3600.0 }, { .stars = false });
	MessageRecorder recorder;
	CStackingEngine engine;
	const auto result = list.stack(engine);
	REQUIRE(result != nullptr);
	REQUIRE_FALSE(recorder.messages.isEmpty());
	CHECK(recorder.messages[0].contains("image3.tif"));
	const DSSRect area = mosaicArea(MosaicReference, { MosaicReference, MosaicMiddle });
	CHECK(result->Width() == area.width());
	CHECK(result->Height() == area.height());
}

TEST_CASE("A mosaic of colour and mono lights", "[MixedStack][MixedMosaic]")
{
	MixedList list;
	list.fitsGroups = GENERATE(std::set<int>{}, std::set<int>{ 2 }, std::set<int>{ 1, 2 });
	CAPTURE(list.fitsGroups);
	list.workspace.setValue("Stacking/Mosaic", static_cast<uint>(SM_MOSAIC));
	list.workspace.setValue("Stacking/PerChannelBackgroundCalibration", true);
	list.add(1, MosaicReference, { .quality = 300.0, .colour = true });
	list.add(1, MosaicMiddle, { .colour = true, .sky = 8.0 });
	list.add(2, MosaicMiddle, { .brightness = 1.5 });
	list.add(2, MosaicTop, { .brightness = 1.5, .sky = -5.0 });
	MessageRecorder recorder;
	CStackingEngine engine;
	const auto result = list.stack(engine);
	REQUIRE(result != nullptr);
	const DSSRect area = mosaicArea(MosaicReference, { MosaicReference, MosaicMiddle, MosaicTop });
	REQUIRE(result->Width() == area.width());
	REQUIRE(result->Height() == area.height());
	REQUIRE_FALSE(result->IsMonochrome());
	// The sky is the same everywhere, in the colour, the mono and the common part
	for (const int y : { 15, 200, 385 })
	{
		double red = 0.0, green = 0.0, blue = 0.0;
		result->GetPixel(static_cast<size_t>(50 - area.left), static_cast<size_t>(y), red, green, blue);
		CAPTURE(y, red, green, blue);
		CHECK(std::abs(red - SkyLevel) < 1.0);
		CHECK(std::abs(green - SkyLevel) < 1.0);
		CHECK(std::abs(blue - SkyLevel) < 1.0);
	}
}

namespace
{
	std::array<double, 3> colourAt(const CMemoryBitmap& bitmap, const int x, const int y)
	{
		std::array<double, 3> value{};
		bitmap.GetPixel(static_cast<size_t>(x), static_cast<size_t>(y), value[0], value[1], value[2]);
		return value;
	}
}

TEST_CASE("Which channel combinations are mixed stacks", "[MixedStack][MixedChannel]")
{
	MixedList list;
	list.combineChannels();
	list.add(1, Fine, { .filter = "G" });
	list.add(1, Fine, { .filter = "B" });
	list.add(2, Coarse, { .filter = "R" });
	// Each filter has only one setup
	CHECK_FALSE(list.check().mixed);

	SECTION("A filter that isn't used doesn't matter")
	{
		list.add(1, Fine, { .filter = "Other" });
		list.add(2, Coarse, { .solved = false, .filter = "Other" });
		CHECK_FALSE(list.check().mixed);
		CHECK(list.check().problem.isEmpty());
	}
	SECTION("A filter with two setups")
	{
		list.add(1, Fine, { .filter = "r" });
		CHECK(list.check().mixed);
		CHECK(list.check().problem.isEmpty());
		CHECK(list.frames.whyIncompatible(false).isEmpty());
		list.workspace.setValue(DSS::MixedImagesKey, false);
		CHECK_FALSE(list.check().mixed);
		CHECK_FALSE(list.frames.whyIncompatible(false).isEmpty());
	}
	SECTION("A light that can't be used")
	{
		list.add(1, Fine, { .measured = false, .filter = "R" });
		CHECK(list.check().problem.contains("image4.tif"));
	}
}

TEST_CASE("A filter with two setups is combined with the others", "[MixedStack][MixedChannel]")
{
	const auto method = GENERATE(MBP_AVERAGE, MBP_MAXIMUM);
	// A Bayer camera isn't tested here, but its lights are made grey first as well
	CAPTURE(method);
	MixedList list;
	list.fitsGroups = GENERATE(std::set<int>{}, std::set<int>{ 2 }, std::set<int>{ 1, 2 });
	CAPTURE(list.fitsGroups);
	list.combineChannels();
	list.workspace.setValue("Stacking/Light_Method", static_cast<uint>(method));
	// The reference frame is the green one with the finest scale, which isn't the best one
	list.add(2, Coarse, { .quality = 300.0, .filter = "G" });
	list.add(1, Fine, { .quality = 100.0, .filter = "G" });
	list.add(1, Fine, { .filter = "R" });
	list.add(2, Coarse, { .brightness = 0.4, .filter = "R" });
	// The position errors of a filter must be corrected to match the others
	list.add(1, Fine, { .solutionError = 0.6, .filter = "B" });
	MessageRecorder recorder;
	CStackingEngine engine;
	const auto result = list.stack(engine);
	CAPTURE(recorder.messages.join("|").toStdString());
	REQUIRE(result != nullptr);
	REQUIRE(result->Width() == Fine.width);
	REQUIRE(result->Height() == Fine.height);
	REQUIRE_FALSE(result->IsMonochrome());

	double brightest = 0.0, redError = 0.0, blueError = 0.0;
	for (int y = 3; y < result->Height() - 3; ++y)
		for (int x = 3; x < result->Width() - 3; ++x)
		{
			const auto [red, green, blue] = colourAt(*result, x, y);
			brightest = std::max(brightest, green);
			redError = std::max(redError, std::abs(red - green));
			blueError = std::max(blueError, std::abs(blue - green));
		}
	CAPTURE(brightest, redError, blueError);
	CHECK(brightest > 50.0);
	CHECK(redError < 0.04 * brightest);
	// That of an uncorrected position would be several times as large
	CHECK(blueError < 0.04 * brightest);
	for (const char* const filter : { "R", "G", "B" })
	{
		CAPTURE(filter);
		const auto stack = list.filterStack(filter);
		REQUIRE(stack->Width() == Fine.width);
		CHECK(largestError(*stack, Fine) < 4.0);
	}
}

TEST_CASE("Channel combination without a mixed filter isn't changed by the setting", "[MixedStack][MixedChannel]")
{
	std::array<std::shared_ptr<CMemoryBitmap>, 2> results;
	for (const bool enabled : { false, true })
	{
		MixedList list;
		list.combineChannels();
		list.workspace.setValue(DSS::MixedImagesKey, enabled);
		list.add(1, Fine, { .filter = "G" });
		list.add(1, Fine, { .filter = "R" });
		list.add(2, { 80, 60, 4.0 }, { .filter = "B" });
		MessageRecorder recorder;
		CStackingEngine engine;
		results[enabled ? 1 : 0] = list.stack(engine);
		CAPTURE(recorder.messages.join("|").toStdString());
		REQUIRE(results[enabled ? 1 : 0] != nullptr);
	}
	REQUIRE(results[0]->Width() == results[1]->Width());
	REQUIRE(results[0]->Height() == results[1]->Height());
	int nrDifferent = 0;
	for (int y = 0; y < results[0]->Height(); ++y)
		for (int x = 0; x < results[0]->Width(); ++x)
			if (colourAt(*results[0], x, y) != colourAt(*results[1], x, y))
				++nrDifferent;
	CHECK(nrDifferent == 0);
}

TEST_CASE("A mosaic with a mixed filter", "[MixedStack][MixedChannel][MixedMosaic]")
{
	MixedList list;
	list.combineChannels();
	list.workspace.setValue("Stacking/Mosaic", static_cast<uint>(SM_MOSAIC));
	list.workspace.setValue("Stacking/PerChannelBackgroundCalibration", true);
	for (const char* const filter : { "R", "G", "B" })
	{
		list.add(1, MosaicReference, { .filter = filter });
		list.add(2, MosaicMiddle, { .brightness = 0.5, .sky = 7.0, .filter = filter });
	}
	MessageRecorder recorder;
	CStackingEngine engine;
	const auto result = list.stack(engine);
	CAPTURE(recorder.messages.join("|").toStdString());
	REQUIRE(result != nullptr);
	const DSSRect area = mosaicArea(MosaicReference, { MosaicReference, MosaicMiddle });
	CHECK(result->Width() == area.width());
	CHECK(result->Height() == area.height());
	// The combined image has no sky, so look for seams in the stacks of the filters
	for (const char* const filter : { "R", "G", "B" })
	{
		CAPTURE(filter);
		const auto stack = list.filterStack(filter);
		REQUIRE(stack->Width() == area.width());
		const MosaicErrors errors = mosaicErrors(*stack, MosaicReference, area);
		CHECK(errors.sky < 0.1);
		CHECK(errors.stars < 5.0);
	}
}

TEST_CASE("The description of a mixed stack", "[MixedStack][MixedRecap]")
{
	MixedList list;
	const QString OffsetNote = "Offset method", ColourNote = "Photometric Colour", Coarser = "coarser image scale";
	const auto contains = [](const QStringList& texts, const QString& text) { return texts.join("|").contains(text); };

	SECTION("Each setup has one line")
	{
		list.add(1, Fine);
		const fs::path reference = list.add(2, Coarse);
		list.add(3, Fine);
		list.add(3, Fine);
		const auto description = list.describe();
		CAPTURE(description.lines.join("|").toStdString());
		REQUIRE(description.lines.size() == 3);
		// The groups with the same setup are in one line, and their names may contain anything
		CHECK(description.lines[1].startsWith("<1 %L1>, <3 %L1>: 160 x 120, monochrome, "));
		CHECK(description.lines[1].contains("light frames: 3"));
		CHECK(description.lines[2].startsWith("<2 %L1>: 200 x 180, monochrome, "));
		CHECK(description.lines[2].contains(QLocale{}.toString(3.0, 'f', 2)));
		CHECK(description.notes.isEmpty());
		CHECK(description.warnings.isEmpty());
		CHECK(contains(list.describe(reference).warnings, Coarser));
	}
	SECTION("The reference frame with the finest scale is not a problem")
	{
		const fs::path reference = list.add(1, Fine);
		list.add(2, Coarse);
		CHECK(list.describe(reference).warnings.isEmpty());
	}
	SECTION("The settings that are replaced")
	{
		list.add(1, Fine);
		list.add(2, Coarse);
		list.workspace.setValue("Stacking/PerChannelBackgroundCalibration", true);
		list.workspace.setValue("Stacking/BackgroundCalibrationInterpolation", static_cast<uint>(BCI_RATIONAL));
		CHECK(contains(list.describe().notes, OffsetNote));
		list.workspace.setValue("Stacking/BackgroundCalibrationInterpolation", static_cast<uint>(BCI_OFFSET));
		CHECK_FALSE(contains(list.describe().notes, OffsetNote));
		list.workspace.setValue("Stacking/Light_Method", static_cast<uint>(MBP_ENTROPYAVERAGE));
		CHECK(list.describe().warnings.size() == 1);
	}
	SECTION("The colours of two cameras, but not of one")
	{
		list.add(1, Fine, { .colour = true });
		list.add(2, Coarse);
		CHECK_FALSE(contains(list.describe().notes, ColourNote));
		list.add(2, Coarse, { .colour = true });
		CHECK(contains(list.describe().notes, ColourNote));
	}
	SECTION("Lights that haven't been registered")
	{
		list.add(1, Fine, { .solved = false });
		list.add(2, Fine, { .solved = false });
		// They have the same size, so nothing is known yet
		CHECK(list.describe().lines.isEmpty());
		CHECK(list.describe().notes.size() == 1);
		list.add(3, Coarse, { .solved = false });
		CHECK(list.describe().lines.size() == 3);
		CHECK(list.describe().notes.isEmpty());
	}
	SECTION("An ordinary stack")
	{
		list.add(1, Fine);
		list.add(2, Fine);
		CHECK(list.describe().lines.isEmpty());
		CHECK(list.describe().notes.isEmpty());
		list.add(3, Coarse);
		list.workspace.setValue(DSS::MixedImagesKey, false);
		CHECK(list.describe().lines.isEmpty());
	}
	SECTION("Channel combination ignores the filters that aren't used")
	{
		list.combineChannels();
		for (const char* const filter : { "R", "G", "B" })
			list.add(1, Fine, { .filter = filter });
		list.add(2, Coarse, { .filter = "Unknown" });
		CHECK(list.describe().lines.isEmpty());
		list.add(2, Coarse, { .filter = "G" });
		const auto description = list.describe();
		REQUIRE(description.lines.size() == 3);
		CHECK(description.lines[2].contains("light frames: 1"));
	}
}
