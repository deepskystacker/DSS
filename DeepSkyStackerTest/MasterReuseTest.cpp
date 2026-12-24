#include "pch.h"
#include "catch_amalgamated.hpp"
#include "StackingTasks.h"
#include "GrayBitmap.h"
#include "TIFFUtil.h"
#include "Workspace.h"
#include <QFile>
#include <QTemporaryDir>

// Tests that a master calibration file made by an earlier run is used again, but only
// if nothing that affects it has changed since.  They make small TIFF files, and run
// the tasks that make the masters from them, as stacking does.

namespace
{
	// A small grey TIFF, all of one value
	void writeFrame(const fs::path& file, const double value)
	{
		C32BitFloatGrayBitmap bitmap;
		REQUIRE(bitmap.Init(16, 16));
		for (int y = 0; y < 16; ++y)
			for (int x = 0; x < 16; ++x)
				bitmap.SetPixel(x, y, value);
		REQUIRE(WriteTIFF(file, &bitmap, nullptr, TF_32BITGRAYFLOAT, TC_NONE));
	}

	// A new task, as each run of the program would have, for the files given
	CTaskInfo makeTask(const PICTURETYPE type, const std::vector<fs::path>& files)
	{
		CTaskInfo task;
		task.m_dwTaskID = 1;
		task.m_TaskType = type;
		task.m_lGain = 100;
		task.m_fExposure = 2.0;
		task.m_Method = MBP_AVERAGE;
		for (const auto& file : files)
		{
			CFrameInfo frame;
			REQUIRE(frame.InitFromFile(file, type));
			task.m_vBitmaps.push_back(frame);
		}
		return task;
	}

	// True if an existing master was used, false if one was made
	bool offsetReused(const std::vector<fs::path>& files)
	{
		CTaskInfo offset = makeTask(PICTURETYPE_OFFSETFRAME, files);
		CStackingInfo stack;
		REQUIRE(stack.DoOffsetTask(&offset, nullptr));
		REQUIRE(offset.m_bDone);
		REQUIRE(fs::exists(offset.m_strOutputFile));
		return offset.m_bUnmodified;
	}

	// The same for a flat, which has a dark flat subtracted from it
	bool flatReused(const std::vector<fs::path>& flats, const std::vector<fs::path>& darkFlats)
	{
		CTaskInfo flat = makeTask(PICTURETYPE_FLATFRAME, flats);
		CTaskInfo darkFlat = makeTask(PICTURETYPE_DARKFLATFRAME, darkFlats);
		CStackingInfo stack;
		stack.m_pFlatTask = &flat;
		stack.m_pDarkFlatTask = &darkFlat;
		REQUIRE(stack.DoDarkFlatTask(nullptr));
		REQUIRE(stack.DoFlatTask(nullptr));
		REQUIRE(flat.m_bDone);
		return flat.m_bUnmodified;
	}

	// The settings are put back at the end of each test, even if it fails
	class SavedWorkspace
	{
		Workspace workspace;
	public:
		SavedWorkspace() { workspace.Push(); }
		~SavedWorkspace() { workspace.Pop(); }
		SavedWorkspace(const SavedWorkspace&) = delete;
		SavedWorkspace& operator=(const SavedWorkspace&) = delete;
		void set(const QString& key, const QVariant& value) { workspace.setValue(key, value); }
	};
}

TEST_CASE("A master offset is used again until something changes", "[Masters]")
{
	QTemporaryDir directory;
	REQUIRE(directory.isValid());
	// The folder has a name that isn't plain ASCII, as its name is in the description
	const fs::path folder = fs::path{ directory.path().toStdU16String() } / fs::path{ u"Aufnahmen f\u00fcr M31" };
	REQUIRE(fs::create_directory(folder));
	const std::vector<fs::path> files{ folder / "offset1.tif", folder / "offset2.tif" };
	writeFrame(files[0], 10.0);
	writeFrame(files[1], 12.0);

	SavedWorkspace settings;
	settings.set("Stacking/Offset_Method", static_cast<uint>(MBP_AVERAGE));

	CHECK_FALSE(offsetReused(files));		// There isn't one yet
	CHECK(offsetReused(files));
	CHECK(offsetReused(files));				// Looking at it hasn't changed it

	SECTION("A setting")
	{
		settings.set("Stacking/Offset_Method", static_cast<uint>(MBP_MEDIAN));
		CHECK_FALSE(offsetReused(files));
		CHECK(offsetReused(files));
	}
	SECTION("The contents of a frame")
	{
		writeFrame(files[1], 20.0);
		// In case the clock of the file system is too coarse to see the change
		fs::last_write_time(files[1], fs::last_write_time(files[1]) + std::chrono::seconds{ 5 });
		CHECK_FALSE(offsetReused(files));
		CHECK(offsetReused(files));
	}
	SECTION("The number of frames")
	{
		const fs::path another = folder / "offset3.tif";
		writeFrame(another, 11.0);
		CHECK_FALSE(offsetReused({ files[0], files[1], another }));
	}
	SECTION("The version of the description")
	{
		// The description of a master made before there was a version
		fs::path description;
		for (const auto& entry : fs::directory_iterator{ folder })
			if (entry.path().extension() == ".txt")
				description = entry.path();
		REQUIRE_FALSE(description.empty());
		QFile file{ QString::fromStdU16String(description.generic_u16string()) };
		REQUIRE(file.open(QIODevice::ReadOnly));
		QByteArray text = file.readAll();
		file.close();
		const auto start = text.indexOf("Master.Version=");
		REQUIRE(start >= 0);
		text.remove(start, text.indexOf('\n', start) + 1 - start);
		REQUIRE(file.open(QIODevice::WriteOnly));
		file.write(text);
		file.close();
		CHECK_FALSE(offsetReused(files));
	}
}

// The master dark flat has the same name when it is made again, and may have the same date
TEST_CASE("A master flat is made again if its dark flat was", "[Masters]")
{
	QTemporaryDir directory;
	REQUIRE(directory.isValid());
	const fs::path folder{ directory.path().toStdU16String() };
	const std::vector<fs::path> flats{ folder / "flat1.tif", folder / "flat2.tif" };
	const std::vector<fs::path> darkFlats{ folder / "darkflat1.tif", folder / "darkflat2.tif" };
	writeFrame(flats[0], 100.0);
	writeFrame(flats[1], 102.0);
	writeFrame(darkFlats[0], 10.0);
	writeFrame(darkFlats[1], 12.0);

	CHECK_FALSE(flatReused(flats, darkFlats));
	CHECK(flatReused(flats, darkFlats));

	// The setting for darks is used for dark flats too, and doesn't affect the flat itself
	SavedWorkspace settings;
	settings.set("Stacking/Dark_Kappa", 3.5);
	CHECK_FALSE(flatReused(flats, darkFlats));
	CHECK(flatReused(flats, darkFlats));
}
