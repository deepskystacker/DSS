#include "pch.h"
#include "catch_amalgamated.hpp"

#include <QAbstractTableModel>	// FrameList.h needs it
#include "FrameList.h"
#include "GrayBitmap.h"
#include "ImageListModel.h"
#include "RegisterEngine.h"
#include "StackingTasks.h"
#include "TIFFUtil.h"
#include "Workspace.h"
#include <QTemporaryDir>

// Tests of which images can be stacked together: the check of the file list, the matching of
// calibration frames to lights, and the image scale.  Two sizes of image stand for two cameras.

using DSS::FrameList;
using enum DSS::FrameList::Compatibility;

namespace
{
	constexpr int A = 16;	// The image size of camera A
	constexpr int B = 20;	// and of camera B

	constexpr PICTURETYPE Light = PICTURETYPE_LIGHTFRAME;
	constexpr PICTURETYPE Dark = PICTURETYPE_DARKFRAME;
	constexpr PICTURETYPE Flat = PICTURETYPE_FLATFRAME;
	constexpr PICTURETYPE Offset = PICTURETYPE_OFFSETFRAME;

	// A file list whose images are small TIFF files.  The settings are put back at the end.
	class TestList
	{
		QTemporaryDir directory;
		int count{ 0 };
		Workspace workspace;

	public:
		FrameList frames;

		TestList()
		{
			REQUIRE(directory.isValid());
			workspace.Push();
			setChannels(false);
		}
		~TestList()
		{
			frames.clear();		// Which files are loaded is remembered outside the list
			workspace.Pop();
		}
		TestList(const TestList&) = delete;
		TestList& operator=(const TestList&) = delete;

		void setChannels(const bool enabled)
		{
			auto settings = DSS::ChannelCombinationSettings::load();
			settings.enabled = enabled;
			settings.save();
		}

		// scale: arc seconds per pixel, if the frame is to be plate solved
		fs::path add(const int group, const PICTURETYPE type, const int size, const bool check = true, const QString& filter = {}, const double scale = 0.0)
		{
			const std::string name = "image" + std::to_string(++count);
			const fs::path folder{ directory.path().toStdU16String() };
			const fs::path file = folder / (name + ".tif");
			C32BitFloatGrayBitmap bitmap;
			REQUIRE(bitmap.Init(size, size));
			bitmap.setFilterName(filter);
			REQUIRE(WriteTIFF(file, &bitmap, nullptr, TF_32BITGRAYFLOAT, TC_NONE));
			if (scale > 0.0)
			{
				CRegisteredFrame registered;
				registered.plateSolveTried = true;
				registered.solvedWcs_.cd11 = registered.solvedWcs_.cd22 = scale / 3600.0;
				registered.solvedWcs_.ok = true;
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

		FrameList::Compatibility verdict() const
		{
			const auto result = frames.checkCompatibility();
			INFO(result.reason.toStdString());
			CHECK(result.reason.isEmpty() == (result.verdict == Compatible));
			return result.verdict;
		}
		QString reason() const { return frames.checkCompatibility().reason; }
		// As the messages describe a file.  The number in the name of a group depends on
		// how many groups other tests have made.
		QString described(const QString& file, const int group) const { return QString("%1 (%2)").arg(file, frames.groupName(group)); }
	};
}

TEST_CASE("Images of one camera are compatible", "[Compatibility]")
{
	TestList list;
	CHECK(list.verdict() == Compatible);	// Nothing at all

	SECTION("All in the Main Group")
	{
		list.add(0, Dark, A);
		list.add(0, Light, A);
		list.add(0, Light, A);
	}
	SECTION("Lights in two groups, and darks for both in the Main Group")
	{
		list.add(0, Dark, A);
		list.add(1, Light, A);
		list.add(1, Flat, A);
		list.add(2, Light, A);
	}
	SECTION("Images that don't match, but aren't checked")
	{
		list.add(1, Light, A);
		list.add(1, Light, B, false);
		list.add(0, Dark, B, false);
	}
	SECTION("Calibration frames that aren't used, as there are no lights in their group")
	{
		list.add(1, Light, A);
		list.add(2, Flat, B);
	}
	CHECK(list.verdict() == Compatible);
}

TEST_CASE("Images that don't match are found in any group", "[Compatibility]")
{
	TestList list;

	SECTION("Lights in one group")
	{
		list.add(1, Light, A);
		list.add(1, Light, B);
		CHECK_THAT(list.reason().toStdString(), Catch::Matchers::ContainsSubstring(list.described("image2.tif", 1).toStdString()));
	}
	SECTION("Lights in one group, with a good group after it")
	{
		// This used to be accepted, as the result for the last group replaced the others
		list.add(1, Light, A);
		list.add(1, Light, B);
		list.add(2, Light, A);
	}
	SECTION("A flat of another camera")
	{
		list.add(1, Light, A);
		list.add(1, Flat, B);
		list.add(2, Light, B);
		CHECK_THAT(list.reason().toStdString(), Catch::Matchers::ContainsSubstring(list.described("image2.tif", 1).toStdString()));
		CHECK_THAT(list.reason().toStdString(), Catch::Matchers::ContainsSubstring(list.described("image1.tif", 1).toStdString()));
	}
	SECTION("A dark in the Main Group")
	{
		list.add(0, Dark, B);
		list.add(1, Light, A);
	}
	CHECK(list.verdict() == Incompatible);
}

TEST_CASE("Images of two cameras in groups of their own are a mixed stack", "[Compatibility]")
{
	TestList list;
	list.add(1, Light, A);
	list.add(1, Dark, A);
	list.add(2, Light, B);
	list.add(2, Dark, B);
	list.add(3, Light, A);		// More of the first camera
	CHECK(list.verdict() == Mixed);

	// Whatever is in the Main Group would be used for both
	list.add(0, Dark, A, false);
	CHECK(list.verdict() == Mixed);
	list.add(0, Dark, A);
	CHECK(list.verdict() == Incompatible);
	CHECK(list.reason().contains("image7.tif"));
}

TEST_CASE("With channel combination only lights of the same filter must match", "[Compatibility]")
{
	TestList list;
	list.add(0, Light, A, true, "L");
	list.add(0, Light, B, true, "R");
	list.add(0, Flat, A, true, "L");
	list.add(0, Flat, B, true, "R");
	CHECK(list.verdict() == Incompatible);
	list.setChannels(true);
	CHECK(list.verdict() == Compatible);

	SECTION("A calibration frame that matches no light")
	{
		list.add(0, Dark, A + B);
		CHECK(list.verdict() == Incompatible);
	}
	SECTION("Another size for a filter, in the same group")
	{
		list.add(0, Light, B, true, "L");
		CHECK(list.verdict() == Incompatible);
	}
	SECTION("Another filter in another group")
	{
		list.add(1, Light, A, true, "G");
		CHECK(list.verdict() == Compatible);
	}
}

TEST_CASE("Filters with lights of two cameras are a mixed stack", "[Compatibility]")
{
	TestList list;
	list.setChannels(true);
	list.add(1, Light, A, true, "L");
	list.add(2, Light, B, true, "l");
	CHECK(list.verdict() == Mixed);
}

TEST_CASE("Calibration frames of another size are never used", "[Compatibility]")
{
	TestList list;
	list.add(1, Light, A);
	list.add(0, Dark, B);
	CAllStackingTasks tasks;
	list.frames.fillTasks(tasks);
	REQUIRE(tasks.m_vStacks.size() == 1);
	CHECK(tasks.m_vStacks[0].m_pDarkTask == nullptr);

	list.add(0, Dark, A);
	tasks.Clear();
	list.frames.fillTasks(tasks);
	REQUIRE(tasks.m_vStacks.size() == 1);
	REQUIRE(tasks.m_vStacks[0].m_pDarkTask != nullptr);
	CHECK(tasks.m_vStacks[0].m_pDarkTask->m_width == A);
}

TEST_CASE("Masters of two groups in one folder have different files", "[Compatibility][Masters]")
{
	TestList list;
	for (const int group : { 1, 2 })
	{
		list.add(group, Light, A);
		list.add(group, Offset, A);
		list.add(group, Offset, A);
	}
	CAllStackingTasks tasks;
	list.frames.fillTasks(tasks);
	tasks.ResolveTasks();	// It makes no difference how often this is called
	REQUIRE(tasks.m_vStacks.size() == 2);
	CTaskInfo* const first = tasks.m_vStacks[0].m_pOffsetTask;
	CTaskInfo* const second = tasks.m_vStacks[1].m_pOffsetTask;
	REQUIRE(first != nullptr);
	REQUIRE(second != nullptr);
	CHECK(first->m_masterSuffix.isEmpty());		// The name it has always had
	CHECK(second->m_masterSuffix == "_Group2");

	REQUIRE(tasks.DoOffsetTasks(nullptr));
	CHECK(first->m_strOutputFile != second->m_strOutputFile);
	CHECK(fs::exists(first->m_strOutputFile));
	CHECK(fs::exists(second->m_strOutputFile));
}

TEST_CASE("The black point is set for each stack, and then put back", "[Compatibility]")
{
	TestList list;
	list.add(1, Light, A);
	list.add(1, Offset, A);
	list.add(2, Light, A);
	CAllStackingTasks tasks;
	list.frames.fillTasks(tasks);
	REQUIRE(tasks.m_vStacks.size() == 2);

	const auto isZero = [] { return Workspace{}.value("RawDDP/BlackPointTo0").toBool(); };
	for (const bool original : { false, true })
	{
		Workspace{}.setValue("RawDDP/BlackPointTo0", original);
		{
			const BlackPointSetting blackPoint;
			blackPoint.set(tasks.m_vStacks[0]);
			CHECK(isZero());
			blackPoint.set(tasks.m_vStacks[1]);
			CHECK_FALSE(isZero());
		}
		CHECK(isZero() == original);
	}
}

TEST_CASE("The image scale is only shown for plate solved lights", "[Compatibility]")
{
	TestList list;
	list.add(1, Light, A, true, {}, 1.234);
	list.add(1, Light, A);
	list.add(1, Dark, A);
	const auto* const model = list.frames.currentTableModel();
	const auto text = [model](const int row) { return model->data(row, Column::Scale).toString(); };
	CHECK(text(0) == "1.23");
	CHECK(text(1) == "-");
	CHECK(text(2) == "-");
	CHECK(model->data(0, Column::Scale, Qt::EditRole).toDouble() == Catch::Approx(1.234));

	// It is updated after registering
	list.frames.updateCheckedItemScores();
	CHECK(text(0) == "1.23");
}

TEST_CASE("Different image scales are reported", "[Compatibility]")
{
	TestList list;
	const auto message = [&list]
	{
		CAllStackingTasks tasks;
		list.frames.fillTasks(tasks);
		return DSS::describeScaleDifferences(tasks);
	};
	list.add(1, Light, A, true, "R", 1.0);
	list.add(1, Light, A, true, "R", 1.009);
	list.add(1, Light, A, true, "R");			// Not plate solved
	list.add(1, Light, A, false, "R", 3.0);		// Not checked
	CHECK(message().isEmpty());

	list.add(2, Light, A, true, "G", 2.0);
	CHECK(message().contains("image1.tif: 1.00"));
	CHECK(message().contains("image5.tif: 2.00"));

	// Each filter is stacked on its own
	list.setChannels(true);
	CHECK(message().isEmpty());
	list.add(1, Light, A, true, "G", 1.0);
	CHECK_FALSE(message().isEmpty());
}
