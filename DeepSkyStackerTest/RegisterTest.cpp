#include "pch.h"
#include "catch_amalgamated.hpp"

#include <QAbstractTableModel>	// FrameList.h needs it
#include "RegisterEngine.h"
#include "FrameList.h"
#include "GrayBitmap.h"
#include "StackingEngine.h"
#include "StackingTasks.h"
#include "TIFFUtil.h"
#include "Workspace.h"
#include <QFile>
#include <QScopeGuard>
#include <QTemporaryDir>


TEST_CASE("Register engine", "[Register][RegisterSubrect]")
{
	SECTION("Single pixel no star")
	{
		constexpr int W = 200;
		constexpr int H = 180;

		std::shared_ptr<CMemoryBitmap> pBitmap = std::make_shared<CGrayBitmap>();
		REQUIRE(pBitmap->Init(W, H) == true);
		auto* pGray = dynamic_cast<CGrayBitmap*>(pBitmap.get());
		for (int i = 0; i < W * H; ++i)
			pGray->m_vPixels[i] = 10.0;

		pGray->m_vPixels[91 * W + 105] = 200.0;

		constexpr qreal iv = std::numeric_limits<qreal>::quiet_NaN();
		STARSET stars;
		DSS::registerSubRect(*pGray, 0.2, DSSRect{ 70, 70, 130, 130 }, stars, nullptr, QPointF{ iv, iv });

		REQUIRE(stars.size() == 0);
	}

	SECTION("Cross of 3 pixels is a star")
	{
		constexpr int W = 200;
		constexpr int H = 180;

		std::shared_ptr<CMemoryBitmap> pBitmap = std::make_shared<CGrayBitmap>();
		REQUIRE(pBitmap->Init(W, H) == true);
		auto* pGray = dynamic_cast<CGrayBitmap*>(pBitmap.get());
		for (int i = 0; i < W * H; ++i)
			pGray->m_vPixels[i] = 10.0;

		pGray->m_vPixels[91 * W + 105] = 200.0;
		pGray->m_vPixels[91 * W + 106] = 200.0;
		pGray->m_vPixels[91 * W + 107] = 200.0;
		pGray->m_vPixels[90 * W + 106] = 200.0;
		pGray->m_vPixels[92 * W + 106] = 200.0;

		constexpr qreal iv = std::numeric_limits<qreal>::quiet_NaN();
		STARSET stars;
		DSS::registerSubRect(*pGray, 0.2, DSSRect{ 70, 70, 130, 130 }, stars, nullptr, QPointF{ iv, iv });

		REQUIRE(stars.size() == 1);
		REQUIRE(stars.cbegin()->m_fX == 106.0);
		REQUIRE(stars.cbegin()->m_fY == 91.0);
		REQUIRE(stars.cbegin()->m_fMeanRadius < 1.25);
	}

	SECTION("Cross of 3 pixels but below threshold is no star")
	{
		constexpr int W = 200;
		constexpr int H = 180;

		std::shared_ptr<CMemoryBitmap> pBitmap = std::make_shared<CGrayBitmap>();
		REQUIRE(pBitmap->Init(W, H) == true);
		auto* pGray = dynamic_cast<CGrayBitmap*>(pBitmap.get());
		for (int i = 0; i < W * H; ++i)
			pGray->m_vPixels[i] = 50.0;

		pGray->m_vPixels[91 * W + 105] = 70.0;
		pGray->m_vPixels[91 * W + 106] = 70.0;
		pGray->m_vPixels[91 * W + 107] = 70.0;
		pGray->m_vPixels[90 * W + 106] = 70.0;
		pGray->m_vPixels[92 * W + 106] = 70.0;

		constexpr qreal iv = std::numeric_limits<qreal>::quiet_NaN();
		STARSET stars;
		DSS::registerSubRect(*pGray, 0.2, DSSRect{ 70, 70, 130, 130 }, stars, nullptr, QPointF{ iv, iv });

		REQUIRE(stars.size() == 0);
	}

	SECTION("Block of 9 pixels")
	{
		constexpr int W = 200;
		constexpr int H = 180;

		std::shared_ptr<CMemoryBitmap> pBitmap = std::make_shared<CGrayBitmap>();
		REQUIRE(pBitmap->Init(W, H) == true);
		auto* pGray = dynamic_cast<CGrayBitmap*>(pBitmap.get());
		for (int i = 0; i < W * H; ++i)
			pGray->m_vPixels[i] = 50.0;

		pGray->m_vPixels[96 * W + 115] = 180.0;
		pGray->m_vPixels[96 * W + 116] = 190.0;
		pGray->m_vPixels[96 * W + 117] = 180.0;
		pGray->m_vPixels[97 * W + 115] = 190.0;
		pGray->m_vPixels[97 * W + 116] = 200.0;
		pGray->m_vPixels[97 * W + 117] = 190.0;
		pGray->m_vPixels[98 * W + 115] = 180.0;
		pGray->m_vPixels[98 * W + 116] = 190.0;
		pGray->m_vPixels[98 * W + 117] = 180.0;

		constexpr qreal iv = std::numeric_limits<qreal>::quiet_NaN();
		STARSET stars;
		DSS::registerSubRect(*pGray, 0.2, DSSRect{ 70, 70, 130, 130 }, stars, nullptr, QPointF{ iv, iv });

		REQUIRE(stars.size() == 1);
		REQUIRE(stars.cbegin()->m_fX == 116.0);
		REQUIRE(stars.cbegin()->m_fY == 97.0);
		REQUIRE(stars.cbegin()->m_fMeanRadius < 1.25);
	}

	SECTION("Block of 4 pixels, result is independent of background level")
	{
		constexpr int W = 200;
		constexpr int H = 180;

		std::shared_ptr<CMemoryBitmap> pBitmap = std::make_shared<CGrayBitmap>();
		REQUIRE(pBitmap->Init(W, H) == true);
		auto* pGray = dynamic_cast<CGrayBitmap*>(pBitmap.get());
		for (int i = 0; i < W * H; ++i)
			pGray->m_vPixels[i] = 60.0;

		pGray->m_vPixels[100 * W + 93] = 150.0;
		pGray->m_vPixels[100 * W + 94] = 150.0;
		pGray->m_vPixels[101 * W + 93] = 150.0;
		pGray->m_vPixels[101 * W + 94] = 150.0;

		constexpr qreal iv = std::numeric_limits<qreal>::quiet_NaN();
		STARSET stars;
		DSS::registerSubRect(*pGray, 0.2, DSSRect{ 70, 70, 130, 130 }, stars, nullptr, QPointF{ iv, iv });

		REQUIRE(stars.size() == 1);
		REQUIRE(stars.cbegin()->m_fX == 93.5);
		REQUIRE(stars.cbegin()->m_fY == 100.5);
		REQUIRE(stars.cbegin()->m_fMeanRadius == 0.75);
		REQUIRE(stars.cbegin()->m_fCircularity == Catch::Approx((150.0 - 60.0) / 1.1).epsilon(1e-2));
// ----------------------------------------------------------------------
		for (auto& v : pGray->m_vPixels)
			v = 0.0;

		pGray->m_vPixels[100 * W + 93] = 150.0;
		pGray->m_vPixels[100 * W + 94] = 150.0;
		pGray->m_vPixels[101 * W + 93] = 150.0;
		pGray->m_vPixels[101 * W + 94] = 150.0;

		stars.clear();
		DSS::registerSubRect(*pGray, 0.2, DSSRect{ 70, 70, 130, 130 }, stars, nullptr, QPointF{ iv, iv });

		REQUIRE(stars.size() == 1);
		REQUIRE(stars.cbegin()->m_fX == 93.5);
		REQUIRE(stars.cbegin()->m_fY == 100.5);
		REQUIRE(stars.cbegin()->m_fMeanRadius == 0.75);
		REQUIRE(stars.cbegin()->m_fCircularity == Catch::Approx(150.0 / 1.1).epsilon(1e-2));
	}

	SECTION("Block of 13 pixels")
	{
		constexpr int W = 200;
		constexpr int H = 180;

		std::shared_ptr<CMemoryBitmap> pBitmap = std::make_shared<CGrayBitmap>();
		REQUIRE(pBitmap->Init(W, H) == true);
		auto* pGray = dynamic_cast<CGrayBitmap*>(pBitmap.get());
		for (int i = 0; i < W * H; ++i)
			pGray->m_vPixels[i] = 30.0;

		pGray->m_vPixels[96 * W + 115] = 120.0;
		pGray->m_vPixels[96 * W + 116] = 120.0;
		pGray->m_vPixels[96 * W + 117] = 120.0;
		pGray->m_vPixels[97 * W + 115] = 120.0;
		pGray->m_vPixels[97 * W + 116] = 120.0;
		pGray->m_vPixels[97 * W + 117] = 120.0;
		pGray->m_vPixels[98 * W + 115] = 120.0;
		pGray->m_vPixels[98 * W + 116] = 120.0;
		pGray->m_vPixels[98 * W + 117] = 120.0;

		pGray->m_vPixels[95 * W + 116] = 120.0;
		pGray->m_vPixels[97 * W + 114] = 120.0;
		pGray->m_vPixels[97 * W + 118] = 120.0;
		pGray->m_vPixels[99 * W + 116] = 120.0;

		constexpr qreal iv = std::numeric_limits<qreal>::quiet_NaN();
		STARSET stars;
		DSS::registerSubRect(*pGray, 0.2, DSSRect{ 70, 70, 130, 130 }, stars, nullptr, QPointF{ iv, iv });

		REQUIRE(stars.size() == 1);
		REQUIRE(stars.cbegin()->m_fX == 116.0);
		REQUIRE(stars.cbegin()->m_fY == 97.0);
		REQUIRE(stars.cbegin()->m_fMeanRadius < 2.2);
	}

	SECTION("Rectangle of 7x3 pixels no star")
	{
		constexpr int W = 200;
		constexpr int H = 180;

		std::shared_ptr<CMemoryBitmap> pBitmap = std::make_shared<CGrayBitmap>();
		REQUIRE(pBitmap->Init(W, H) == true);
		auto* pGray = dynamic_cast<CGrayBitmap*>(pBitmap.get());
		for (int i = 0; i < W * H; ++i)
			pGray->m_vPixels[i] = 50.0;

		pGray->m_vPixels[96 * W + 114] = 180.0;
		pGray->m_vPixels[96 * W + 115] = 180.0;
		pGray->m_vPixels[96 * W + 116] = 180.0;
		pGray->m_vPixels[96 * W + 117] = 180.0;
		pGray->m_vPixels[96 * W + 118] = 180.0;
		pGray->m_vPixels[96 * W + 119] = 180.0;
		pGray->m_vPixels[96 * W + 120] = 180.0;

		pGray->m_vPixels[97 * W + 114] = 180.0;
		pGray->m_vPixels[97 * W + 115] = 180.0;
		pGray->m_vPixels[97 * W + 116] = 180.0;
		pGray->m_vPixels[97 * W + 117] = 180.0;
		pGray->m_vPixels[97 * W + 118] = 180.0;
		pGray->m_vPixels[97 * W + 119] = 180.0;
		pGray->m_vPixels[97 * W + 120] = 180.0;
		
		pGray->m_vPixels[98 * W + 114] = 180.0;
		pGray->m_vPixels[98 * W + 115] = 180.0;
		pGray->m_vPixels[98 * W + 116] = 180.0;
		pGray->m_vPixels[98 * W + 117] = 180.0;
		pGray->m_vPixels[98 * W + 118] = 180.0;
		pGray->m_vPixels[98 * W + 119] = 180.0;
		pGray->m_vPixels[98 * W + 120] = 180.0;

		constexpr qreal iv = std::numeric_limits<qreal>::quiet_NaN();
		STARSET stars;
		DSS::registerSubRect(*pGray, 0.2, DSSRect{ 70, 70, 130, 130 }, stars, nullptr, QPointF{ iv, iv });

		REQUIRE(stars.size() == 0);
	}

	SECTION("2 x 3 pixels are two stars")
	{
		constexpr int W = 200;
		constexpr int H = 180;

		std::shared_ptr<CMemoryBitmap> pBitmap = std::make_shared<CGrayBitmap>();
		REQUIRE(pBitmap->Init(W, H) == true);
		auto* pGray = dynamic_cast<CGrayBitmap*>(pBitmap.get());
		for (int i = 0; i < W * H; ++i)
			pGray->m_vPixels[i] = 20.0;

		pGray->m_vPixels[85 * W + 93] = 200.0;
		pGray->m_vPixels[85 * W + 94] = 200.0;
		pGray->m_vPixels[85 * W + 95] = 200.0;
		pGray->m_vPixels[84 * W + 94] = 200.0;
		pGray->m_vPixels[86 * W + 94] = 200.0;

		pGray->m_vPixels[111 * W + 116] = 100.0;
		pGray->m_vPixels[111 * W + 117] = 100.0;
		pGray->m_vPixels[111 * W + 118] = 100.0;
		pGray->m_vPixels[110 * W + 117] = 100.0;
		pGray->m_vPixels[112 * W + 117] = 100.0;

		constexpr qreal iv = std::numeric_limits<qreal>::quiet_NaN();
		STARSET stars;
		DSS::registerSubRect(*pGray, 0.2, DSSRect{ 70, 70, 130, 130 }, stars, nullptr, QPointF{ iv, iv });

		REQUIRE(stars.size() == 2);
	}

	SECTION("Block of 9 and block of 4 pixels are 2 stars")
	{
		constexpr int W = 200;
		constexpr int H = 180;

		std::shared_ptr<CMemoryBitmap> pBitmap = std::make_shared<CGrayBitmap>();
		REQUIRE(pBitmap->Init(W, H) == true);
		auto* pGray = dynamic_cast<CGrayBitmap*>(pBitmap.get());
		for (int i = 0; i < W * H; ++i)
			pGray->m_vPixels[i] = 50.0;

		pGray->m_vPixels[96 * W + 115] = 180.0;
		pGray->m_vPixels[96 * W + 116] = 180.0;
		pGray->m_vPixels[96 * W + 117] = 180.0;
		pGray->m_vPixels[97 * W + 115] = 180.0;
		pGray->m_vPixels[97 * W + 116] = 180.0;
		pGray->m_vPixels[97 * W + 117] = 180.0;
		pGray->m_vPixels[98 * W + 115] = 180.0;
		pGray->m_vPixels[98 * W + 116] = 180.0;
		pGray->m_vPixels[98 * W + 117] = 180.0;

		pGray->m_vPixels[115 * W + 82] = 180.0;
		pGray->m_vPixels[115 * W + 83] = 180.0;
		pGray->m_vPixels[116 * W + 82] = 180.0;
		pGray->m_vPixels[116 * W + 83] = 180.0;

		constexpr qreal iv = std::numeric_limits<qreal>::quiet_NaN();
		STARSET stars;
		DSS::registerSubRect(*pGray, 0.2, DSSRect{ 70, 70, 130, 130 }, stars, nullptr, QPointF{ iv, iv });

		REQUIRE(stars.size() == 2);
	}

	SECTION("Block of 9 and block of 4 pixels close together is one star")
	{
		constexpr int W = 200;
		constexpr int H = 180;

		std::shared_ptr<CMemoryBitmap> pBitmap = std::make_shared<CGrayBitmap>();
		REQUIRE(pBitmap->Init(W, H) == true);
		auto* pGray = dynamic_cast<CGrayBitmap*>(pBitmap.get());
		for (int i = 0; i < W * H; ++i)
			pGray->m_vPixels[i] = 50.0;

		pGray->m_vPixels[96 * W + 115] = 180.0;
		pGray->m_vPixels[96 * W + 116] = 180.0;
		pGray->m_vPixels[96 * W + 117] = 180.0;
		pGray->m_vPixels[97 * W + 115] = 180.0;
		pGray->m_vPixels[97 * W + 116] = 180.0;
		pGray->m_vPixels[97 * W + 117] = 180.0;
		pGray->m_vPixels[98 * W + 115] = 180.0;
		pGray->m_vPixels[98 * W + 116] = 180.0;
		pGray->m_vPixels[98 * W + 117] = 180.0;

		pGray->m_vPixels[94 * W + 118] = 180.0;
		pGray->m_vPixels[94 * W + 119] = 180.0;
		pGray->m_vPixels[95 * W + 118] = 180.0;
		pGray->m_vPixels[95 * W + 119] = 180.0;

		constexpr qreal iv = std::numeric_limits<qreal>::quiet_NaN();
		STARSET stars;
		DSS::registerSubRect(*pGray, 0.2, DSSRect{ 70, 70, 130, 130 }, stars, nullptr, QPointF{ iv, iv });

		REQUIRE(stars.size() == 1);
		REQUIRE(stars.cbegin()->m_fX == Catch::Approx(117.7).epsilon(1e-2));
		REQUIRE(stars.cbegin()->m_fY == Catch::Approx(94.5).epsilon(1e-2));
	}

	SECTION("Calling registerSubrect twice with cache returns identical results")
	{
		constexpr int W = 200;
		constexpr int H = 180;

		std::shared_ptr<CMemoryBitmap> pBitmap = std::make_shared<CGrayBitmap>();
		REQUIRE(pBitmap->Init(W, H) == true);
		auto* pGray = dynamic_cast<CGrayBitmap*>(pBitmap.get());
		for (auto& v : pGray->m_vPixels)
			v = 30.0;

		pGray->m_vPixels[96 * W + 115] = 120.0;
		pGray->m_vPixels[96 * W + 116] = 120.0;
		pGray->m_vPixels[96 * W + 117] = 120.0;
		pGray->m_vPixels[97 * W + 115] = 120.0;
		pGray->m_vPixels[97 * W + 116] = 125.0;
		pGray->m_vPixels[97 * W + 117] = 120.0;
		pGray->m_vPixels[98 * W + 115] = 120.0;
		pGray->m_vPixels[98 * W + 116] = 120.0;
		pGray->m_vPixels[98 * W + 117] = 120.0;

		pGray->m_vPixels[95 * W + 116] = 120.0;
		pGray->m_vPixels[97 * W + 114] = 120.0;
		pGray->m_vPixels[97 * W + 118] = 120.0;
		pGray->m_vPixels[99 * W + 116] = 120.0;

		constexpr double iv = std::numeric_limits<qreal>::quiet_NaN();
		auto cache = std::make_pair(iv, iv);
		STARSET stars;
		DSS::registerSubRect(*pGray, 0.2, DSSRect{ 70, 70, 130, 130 }, stars, std::addressof(cache), QPointF{iv, iv});
		const auto star1 = *stars.cbegin();

		REQUIRE(std::isfinite(cache.first));
		REQUIRE(std::isfinite(cache.second));
		REQUIRE(cache.first == 125); // Max intensity
		REQUIRE(cache.second == 30.0 / 256.0); // Background level

		stars.clear();
		DSS::registerSubRect(*pGray, 0.2, DSSRect{ 70, 70, 130, 130 }, stars, std::addressof(cache), QPointF{ iv, iv });
		const auto star2 = *stars.cbegin();

		REQUIRE(star1.m_fCircularity == star2.m_fCircularity);
		REQUIRE(star1.m_fIntensity == star2.m_fIntensity);
		REQUIRE(star1.m_fMeanRadius == star2.m_fMeanRadius);
		// REQUIRE(star1.m_fQuality == star2.m_fQuality);
		REQUIRE(star1 == star2);
		REQUIRE(star1.m_rcStar.left == star2.m_rcStar.left);
		REQUIRE(star1.m_rcStar.right == star2.m_rcStar.right);
		REQUIRE(star1.m_rcStar.top == star2.m_rcStar.top);
		REQUIRE(star1.m_rcStar.bottom == star2.m_rcStar.bottom);
	}
}

// Star detection used to leave the quality at 0, which was then reported as 0.01, the
// value that means no stars were found.
TEST_CASE("Registering by star detection computes the quality", "[Register][Quality]")
{
	constexpr int W = 400;
	constexpr int H = 300;
	constexpr std::uint16_t Background = 10 * 256;

	C16BitGrayBitmap bitmap;
	REQUIRE(bitmap.Init(W, H));
	std::ranges::fill(bitmap.m_vPixels, Background);

	const auto registerBitmap = [&bitmap](const double threshold)
	{
		// Push and Pop so that the settings of the other tests aren't changed
		Workspace workspace;
		workspace.Push();
		const auto restore = qScopeGuard([&workspace] { workspace.Pop(); });
		workspace.setValue("Register/PlateSolve", false);
		workspace.setValue("Register/ApplyMedianFilter", false);
		workspace.setValue("Register/DetectHotPixels", false);

		LightFrameInfo frame;
		frame.SetDetectionThreshold(threshold);
		frame.RegisterPicture(&bitmap, -1);
		return frame;
	};

	// A threshold of 0 means that it is found automatically
	const double threshold = GENERATE(0.1, 0.0);

	SECTION("With stars")
	{
		for (const auto& [starX, starY] : { std::pair{ 120, 100 }, std::pair{ 200, 180 }, std::pair{ 290, 130 } })
		{
			for (int y = starY - 12; y <= starY + 12; ++y)
			{
				for (int x = starX - 12; x <= starX + 12; ++x)
				{
					const double r2 = (x - starX) * (x - starX) + (y - starY) * (y - starY);
					bitmap.m_vPixels[static_cast<size_t>(y) * W + x] += static_cast<std::uint16_t>(150.0 * 256.0 * std::exp(-r2 / 8.0));
				}
			}
		}

		const auto frame = registerBitmap(threshold);
		REQUIRE(frame.m_vStars.size() == 3);
		CHECK(frame.quality > 1.0);
		CHECK(frame.quality == RegisteredFrame::ComputeScore(frame.m_vStars));
	}

	SECTION("Without stars")
	{
		const auto frame = registerBitmap(threshold);
		CHECK(frame.m_vStars.empty());
		CHECK(frame.quality == Catch::Approx(0.01));
	}
}

// The WCS in an image file may be left over from the plate solve of another image, so
// with plate solving enabled it must never stand in for a solution that is missing.
TEST_CASE("WCS from the image file isn't used instead of plate solving", "[Register][WCS]")
{
	Workspace workspace;
	workspace.Push();
	const auto restore = qScopeGuard([&workspace] { workspace.Pop(); });
	const bool plateSolve = GENERATE(false, true);
	workspace.setValue("Register/PlateSolve", plateSolve);

	const auto makeWcs = [](const double ra)
	{
		DSS::WCSInfo wcs;
		wcs.crval1 = ra;
		wcs.crval2 = 20.0;
		wcs.cd11 = wcs.cd22 = 0.001;
		wcs.ok = true;
		return wcs;
	};

	QTemporaryDir directory;
	REQUIRE(directory.isValid());
	const fs::path folder{ directory.path().toStdU16String() };
	CFrameInfo fromFile;
	fromFile.filePath = folder / "frame.fits";
	fromFile.wcsInfo = makeWcs(10.0);

	// As when stacking: load the .info.txt file, then copy what was read from the image
	const auto load = [&](const DSS::WCSInfo& solved)
	{
		RegisteredFrame registered;
		registered.solvedWCS = solved;
		REQUIRE(registered.SaveRegisteringInfo(folder / "frame.info.txt"));
		LightFrameInfo frame;
		frame.SetBitmap(fromFile.filePath);
		REQUIRE(frame.IsRegistered());
		frame = fromFile;
		return frame;
	};

	SECTION("Not plate solved")
	{
		CHECK(load({}).wcsInfo.ok == !plateSolve);
		CHECK(LightFrameInfo{ fromFile }.wcsInfo.ok == !plateSolve);
	}
	SECTION("Plate solved")
	{
		const auto frame = load(makeWcs(50.0));
		REQUIRE(frame.wcsInfo.ok);
		CHECK(frame.wcsInfo.crval1 == Catch::Approx(50.0));
	}
}

TEST_CASE("Frames registered without plate solving are registered again with it", "[Register][WCS]")
{
	Workspace workspace;
	workspace.Push();
	const auto restore = qScopeGuard([&workspace] { workspace.Pop(); });

	QTemporaryDir directory;
	REQUIRE(directory.isValid());
	const fs::path folder{ directory.path().toStdU16String() };
	C32BitFloatGrayBitmap bitmap;
	REQUIRE(bitmap.Init(16, 16));
	REQUIRE(WriteTIFF(folder / "frame.tif", &bitmap, nullptr, TF_32BITGRAYFLOAT, TC_NONE));

	// Both the decision for the frame and the count for the list, which decides
	// whether registering is started before stacking, have to agree
	const auto check = [&](const bool withoutPlateSolving, const bool withPlateSolving)
	{
		LightFrameInfo frame;
		frame.SetBitmap(folder / "frame.tif");
		DSS::FrameList frames;
		frames.beginInsertRows(1);
		frames.addFile(folder / "frame.tif", PICTURETYPE_LIGHTFRAME, true);
		frames.endInsertRows();

		// The setting is changed after the frame was loaded
		for (const bool plateSolve : { false, true })
		{
			CAPTURE(plateSolve);
			const bool expected = plateSolve ? withPlateSolving : withoutPlateSolving;
			workspace.setValue("Register/PlateSolve", plateSolve);
			CHECK(frame.needsRegistering() == expected);
			CHECK(frames.countUnregisteredCheckedLightFrames() == (expected ? 1 : 0));
			frames.updateCheckedItemScores();
			CHECK(frames.countUnregisteredCheckedLightFrames() == (expected ? 1 : 0));
		}
		frames.clear();		// Which files are loaded is remembered outside the list
	};

	RegisteredFrame registered;
	const auto save = [&] { REQUIRE(registered.SaveRegisteringInfo(folder / "frame.info.txt")); };

	SECTION("Not registered")
	{
		check(true, true);
	}
	SECTION("Registered by star detection")
	{
		save();
		check(false, true);
	}
	SECTION("Plate solving failed, so don't try every time")
	{
		registered.plateSolveTried = true;
		save();
		check(false, false);

		// Test versions of 6.3.2 used another name, and saved no stars
		QFile file{ folder / "frame.info.txt" };
		REQUIRE(file.open(QIODevice::ReadOnly));
		QByteArray text = file.readAll();
		file.close();
		REQUIRE(text.contains("PlateSolveAttempted"));
		text.replace("PlateSolveAttempted", "PlateSolveTried");
		REQUIRE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
		file.write(text);
		file.close();
		check(false, true);
	}
	SECTION("Plate solved, by a version that didn't save plateSolveTried")
	{
		registered.solvedWCS.cd11 = registered.solvedWCS.cd22 = 0.001;
		registered.solvedWCS.ok = true;
		save();
		check(false, false);
	}
}

// Such a frame used to have no stars, so it couldn't be aligned by star matching either
TEST_CASE("The stars are detected if plate solving fails", "[Register][WCS]")
{
	constexpr int W = 400;
	constexpr int H = 300;
	C16BitGrayBitmap bitmap;
	REQUIRE(bitmap.Init(W, H));
	std::ranges::fill(bitmap.m_vPixels, static_cast<std::uint16_t>(10 * 256));
	// Three stars are too few to solve
	for (const auto& [starX, starY] : { std::pair{ 120, 100 }, std::pair{ 200, 180 }, std::pair{ 290, 130 } })
	{
		for (int y = starY - 12; y <= starY + 12; ++y)
		{
			for (int x = starX - 12; x <= starX + 12; ++x)
			{
				const double r2 = (x - starX) * (x - starX) + (y - starY) * (y - starY);
				bitmap.m_vPixels[static_cast<size_t>(y) * W + x] += static_cast<std::uint16_t>(150.0 * 256.0 * std::exp(-r2 / 8.0));
			}
		}
	}

	Workspace workspace;
	workspace.Push();
	const auto restore = qScopeGuard([&workspace] { workspace.Pop(); });
	workspace.setValue("Register/DetectHotPixels", false);
	const bool medianFilter = GENERATE(false, true);
	workspace.setValue("Register/ApplyMedianFilter", medianFilter);
	const double threshold = GENERATE(0.1, 0.0);	// 0 means automatic
	CAPTURE(medianFilter, threshold);

	const auto registerBitmap = [&](const bool plateSolve)
	{
		workspace.setValue("Register/PlateSolve", plateSolve);
		LightFrameInfo frame;
		frame.SetDetectionThreshold(threshold);
		frame.RegisterPicture(&bitmap, -1);
		return frame;
	};

	const auto detected = registerBitmap(false);
	const auto unsolved = registerBitmap(true);
	CHECK_FALSE(unsolved.solvedWCS.ok);
	REQUIRE(detected.m_vStars.size() == 3);
	CHECK(unsolved.m_vStars == detected.m_vStars);
	CHECK(unsolved.quality == detected.quality);
}

// The three ways to align give different offsets here, which shows which one was used
TEST_CASE("Which information is used to align the frames", "[Register][WCS]")
{
	constexpr double StarOffset = 10.0;
	constexpr double SolvedOffset = 20.0;
	constexpr double FileOffset = 40.0;

	Workspace workspace;
	workspace.Push();
	const auto restore = qScopeGuard([&workspace] { workspace.Pop(); });

	QTemporaryDir directory;
	REQUIRE(directory.isValid());
	const fs::path folder{ directory.path().toStdU16String() };

	const auto makeWcs = [](const double offset)
	{
		DSS::WCSInfo wcs;
		wcs.crval1 = 50.0;
		wcs.crval2 = 20.0;
		wcs.crpix1 = 500.0 - offset;
		wcs.crpix2 = 400.0;
		wcs.cd11 = wcs.cd22 = 0.0003;
		wcs.ok = true;
		return wcs;
	};

	// Returns the offset of the last of three frames, of which the first is the reference
	const auto align = [&](const int unsolvedFrame)
	{
		CAllStackingTasks tasks;
		for (int i = 0; i < 3; ++i)
		{
			const double shift = i == 2 ? 1.0 : 0.0;
			const std::string name = "frame" + std::to_string(i);

			RegisteredFrame registered;
			registered.plateSolveTried = true;
			if (i != unsolvedFrame)
				registered.solvedWCS = makeWcs(shift * SolvedOffset);
			// Scattered, but the same every time
			for (int s = 0; s < 40; ++s)
			{
				CStar star{ 100.0 + (s * 379) % 797 - shift * StarOffset, 100.0 + (s * s * 53 + s * 211) % 601 };
				star.m_fIntensity = 0.9 - 0.01 * s;
				star.m_fMeanRadius = 2.0;
				star.m_fCircularity = 100.0;
				registered.m_vStars.push_back(star);
			}
			std::ranges::sort(registered.m_vStars);
			registered.quality = 100.0 - i;		// The best is the reference frame
			REQUIRE(registered.SaveRegisteringInfo(folder / (name + ".info.txt")));

			CFrameInfo frame;
			frame.filePath = folder / (name + ".fits");
			frame.m_PictureType = PICTURETYPE_LIGHTFRAME;
			frame.m_lWidth = 1000;
			frame.m_lHeight = 800;
			frame.m_lNrChannels = 1;
			frame.wcsInfo = makeWcs(shift * FileOffset);
			tasks.AddFileToTask(frame, 0);
		}
		tasks.ResolveTasks();

		CStackingEngine engine;
		engine.ComputeOffsets(tasks, nullptr);
		REQUIRE(engine.LightFrames().size() == 3);
		const LightFrameInfo& last = engine.LightFrames()[2];
		REQUIRE(last.filePath == folder / "frame2.fits");
		CHECK_FALSE(last.m_bDisabled);
		return last.m_fXOffset;
	};

	const bool useWcs = GENERATE(false, true);
	workspace.setValue("Stacking/UseWCS", useWcs);
	CAPTURE(useWcs);

	SECTION("Plate solving: its solutions, whatever the setting for WCS data")
	{
		workspace.setValue("Register/PlateSolve", true);
		CHECK(align(-1) == Catch::Approx(SolvedOffset).margin(0.1));
	}
	SECTION("Plate solving, but one frame wasn't solved: all by star matching")
	{
		workspace.setValue("Register/PlateSolve", true);
		const int unsolvedFrame = GENERATE(0, 1, 2);
		CAPTURE(unsolvedFrame);
		CHECK(align(unsolvedFrame) == Catch::Approx(StarOffset).margin(0.1));
	}
	SECTION("No plate solving: the WCS data of the file only if selected")
	{
		workspace.setValue("Register/PlateSolve", false);
		// The last frame has no solution of its own, so it has the WCS of the file
		CHECK(align(2) == Catch::Approx(useWcs ? FileOffset : StarOffset).margin(0.1));
	}
}

TEST_CASE("White balance is kept in the info file", "[Register][InfoFile]")
{
	QTemporaryDir directory;
	REQUIRE(directory.isValid());
	const fs::path file = fs::path{ directory.path().toStdU16String() } / "frame.info.txt";

	const auto saveAndReload = [&file](const QString& whiteBalance)
	{
		RegisteredFrame frame;
		frame.whiteBalance = whiteBalance;
		REQUIRE(frame.SaveRegisteringInfo(file));

		RegisteredFrame loaded;
		loaded.whiteBalance = "stale";
		REQUIRE(loaded.LoadRegisteringInfo(file));
		return loaded.whiteBalance;
	};

	REQUIRE(saveAndReload("Camera") == "Camera");
	REQUIRE(saveAndReload("Daylight") == "Daylight");
	// Not a RAW file: nothing is written, so nothing is read back
	REQUIRE(saveAndReload(QString{}).isEmpty());
}

TEST_CASE("The plate solution with distortion is kept in the info file", "[Register][InfoFile][sip]")
{
	QTemporaryDir directory;
	REQUIRE(directory.isValid());
	const fs::path path = fs::path{ directory.path().toStdU16String() } / "frame.info.txt";

	DSS::WCSInfo wcs;
	wcs.crval1 = 19.9;
	wcs.crval2 = 58.3;
	wcs.crpix1 = 2735.5;
	wcs.crpix2 = 1823.5;
	wcs.cd11 = wcs.cd22 = 5e-4;
	wcs.cd12 = 2e-4;
	wcs.cd21 = -2e-4;
	wcs.ok = true;
	const double k = GENERATE(0.0, 1e-9);
	const auto sky = [&wcs, k](const double x, const double y)
	{
		const double u = x - wcs.crpix1;
		const double v = y - wcs.crpix2;
		const double factor = 1.0 + k * (u * u + v * v);
		return wcs.pixelToWorld(wcs.crpix1 + factor * u, wcs.crpix2 + factor * v);
	};

	RegisteredFrame frame;
	frame.solvedWCS = wcs;
	frame.solvedSip = DSS::fitTanSip(5472, 3648, sky, { .plainTan = 0.1, .good = 0.1, .maximum = 1.0 });
	REQUIRE(frame.solvedSip.ok);
	REQUIRE((frame.solvedSip.sipOrder > 0) == (k > 0.0));
	frame.distortionMeasured = true;
	CStar star{ 100.0, 200.0 };
	star.m_fIntensity = 0.5;
	star.m_fMeanRadius = star.m_fCircularity = 2.0;
	frame.m_vStars.push_back(star);
	frame.fluxStars.push_back({ 1000.25, 2000.5, { 1234.5, 2345.6, 345.67 } });
	frame.fluxStars.push_back({ 3000.0, 100.0, { 12.0, 13.0, 14.0 } });
	REQUIRE(frame.SaveRegisteringInfo(path));

	SECTION("It is the same after loading")
	{
		RegisteredFrame loaded;
		REQUIRE(loaded.LoadRegisteringInfo(path));
		CHECK(loaded.distortionMeasured);
		CHECK(loaded.solvedWCS.ok);
		REQUIRE(loaded.solvedSip.ok);
		CHECK(loaded.solvedSip.sipOrder == frame.solvedSip.sipOrder);
		for (const double x : { 0.0, 2000.0, 5471.0 })
		{
			for (const double y : { 0.0, 1000.0, 3647.0 })
			{
				const auto [ra, dec] = sky(x, y);
				const auto before = frame.solvedSip.worldToPixel(ra, dec);
				const auto after = loaded.solvedSip.worldToPixel(ra, dec);
				REQUIRE(before);
				REQUIRE(after);
				CHECK(std::get<0>(*after) == Catch::Approx(std::get<0>(*before)).margin(0.01));
				CHECK(std::get<1>(*after) == Catch::Approx(std::get<1>(*before)).margin(0.01));
			}
		}
		CHECK(loaded.m_vStars.size() == 1);
		REQUIRE(loaded.fluxStars.size() == 2);
		CHECK(loaded.fluxStars[0].x == Catch::Approx(1000.25));
		CHECK(loaded.fluxStars[0].y == Catch::Approx(2000.5));
		CHECK(loaded.fluxStars[0].flux[0] == Catch::Approx(1234.5));
		CHECK(loaded.fluxStars[0].flux[1] == Catch::Approx(2345.6));
		CHECK(loaded.fluxStars[0].flux[2] == Catch::Approx(345.67));
		CHECK(loaded.fluxStars[1].flux[2] == Catch::Approx(14.0));
	}

	SECTION("A distortion that couldn't be described isn't looked for again")
	{
		frame.solvedSip = {};
		REQUIRE(frame.SaveRegisteringInfo(path));
		RegisteredFrame loaded;
		REQUIRE(loaded.LoadRegisteringInfo(path));
		CHECK(loaded.distortionMeasured);
		CHECK_FALSE(loaded.solvedSip.ok);
	}

	SECTION("Files that are incomplete, or from an older version")
	{
		// Leave out the lines that start with this
		const QByteArray without = GENERATE("Sip", "SipCD1_2", "SipInverseOrder");
		QFile file{ path };
		REQUIRE(file.open(QFile::ReadOnly | QFile::Text));
		QByteArray contents;
		while (!file.atEnd())
			if (const QByteArray line = file.readLine(); !line.startsWith(without))
				contents += line;
		file.close();
		REQUIRE(file.open(QFile::WriteOnly | QFile::Truncate | QFile::Text));
		file.write(contents);
		file.close();

		RegisteredFrame loaded;
		loaded.distortionMeasured = true;	// Must not be left as it was
		loaded.solvedSip = frame.solvedSip;
		REQUIRE(loaded.LoadRegisteringInfo(path));
		CHECK_FALSE(loaded.distortionMeasured);
		CHECK_FALSE(loaded.solvedSip.ok);
		CHECK(loaded.fluxStars.empty());
		CHECK(loaded.solvedWCS.ok);		// Ordinary stacks can still use it
	}
}

// The user can choose the reference frame before anything is registered.  It used to be
// forgotten when the list was loaded, so another frame was used without saying so.
TEST_CASE("An unregistered reference frame is kept when a file list is loaded", "[Register][FileList]")
{
	QTemporaryDir directory;
	REQUIRE(directory.isValid());
	const fs::path folder{ directory.path().toStdU16String() };

	C32BitFloatGrayBitmap bitmap;
	REQUIRE(bitmap.Init(16, 16));
	for (const char* name : { "frame1.tif", "frame2.tif", "frame3.tif" })
		REQUIRE(WriteTIFF(folder / name, &bitmap, nullptr, TF_32BITGRAYFLOAT, TC_NONE));

	const auto referenceIn = [&folder](const QByteArray& typeOfSecond)
	{
		const fs::path list = folder / "test.dssfilelist";
		QFile file{ QString::fromStdU16String(list.generic_u16string()) };
		REQUIRE(file.open(QIODevice::WriteOnly));
		file.write("DSS file list\nCHECKED\tTYPE\tFILE\n1\tlight\tframe1.tif\n1\t"
			+ typeOfSecond + "\tframe2.tif\n1\tlight\tframe3.tif\n");
		file.close();

		DSS::FrameList frames;
		frames.loadFilesFromList(list);
		REQUIRE(frames.countUnregisteredCheckedLightFrames() == 3);
		const QString reference = frames.getReferenceFrame();
		// It is marked in the list, and the others aren't
		auto* const model = frames.currentTableModel();
		REQUIRE(model->rowCount() == 3);
		for (int row = 0; row < 3; ++row)
		{
			const bool isReference = !reference.isEmpty() && model->data(row, Column::File).toString().startsWith("frame2");
			CHECK(model->data(row, Column::Quality).toString() == (isReference ? "(*) NC" : "NC"));
		}
		// Registered frames show their score, which is what the list is sorted by
		auto& frame = *std::next(model->begin());
		frame.m_bRegistered = true;
		frame.quality = 12.345;
		CHECK(model->data(1, Column::Quality).toString() == (frame.m_bUseAsStarting ? "(*) 12.35" : "12.35"));
		CHECK(model->data(1, Column::Quality, Qt::EditRole).toDouble() == 12.345);
		frames.clear();		// Which files are loaded is remembered outside the list
		return QFileInfo{ reference }.fileName();
	};

	CHECK(referenceIn("reflight") == "frame2.tif");
	CHECK(referenceIn("light").isEmpty());
}

namespace
{
	// Keeps the messages that would be shown to the user
	class MessageRecorder final : public DSSBase
	{
	public:
		struct Message
		{
			QString text;
			Method method;
		};
		std::vector<Message> messages;

		MessageRecorder() : previous{ DSSBase::instance() } { DSSBase::setInstance(this); }
		~MessageRecorder() override { DSSBase::setInstance(previous); }
		MessageRecorder(const MessageRecorder&) = delete;
		MessageRecorder& operator=(const MessageRecorder&) = delete;

		void reportError(const QString& message, const QString&, Severity, Method method, bool) override
		{
			messages.emplace_back(message, method);
		}

	private:
		DSSBase* previous;
	};
}

TEST_CASE("Files missing from a file list are reported", "[Register][FileList]")
{
	QTemporaryDir directory;
	REQUIRE(directory.isValid());
	const fs::path folder{ directory.path().toStdU16String() };
	C32BitFloatGrayBitmap bitmap;
	REQUIRE(bitmap.Init(16, 16));
	REQUIRE(WriteTIFF(folder / "here.tif", &bitmap, nullptr, TF_32BITGRAYFLOAT, TC_NONE));

	MessageRecorder recorder;
	const auto load = [&](const QByteArray& lines, const bool batch = false)
	{
		const fs::path list = folder / "test.dssfilelist";
		QFile file{ QString::fromStdU16String(list.generic_u16string()) };
		REQUIRE(file.open(QIODevice::WriteOnly));
		file.write("DSS file list\nCHECKED\tTYPE\tFILE\n1\tlight\there.tif\n" + lines);
		file.close();

		recorder.messages.clear();
		DSS::FrameList frames;
		frames.setBatchStacking(batch);
		frames.loadFilesFromList(list);
		CHECK(frames.checkedImageCount(PICTURETYPE_LIGHTFRAME) == 1);	// The rest is still loaded
		frames.clear();
	};

	SECTION("Nothing is missing")
	{
		load("");
		CHECK(recorder.messages.empty());
	}
	SECTION("All in one message, with their names")
	{
		load("1\tlight\tgone1.tif\n1\tdark\tgone2.tif\n");
		REQUIRE(recorder.messages.size() == 1);
		CHECK(recorder.messages[0].text.contains("/gone1.tif\n"));
		CHECK(recorder.messages[0].text.contains("/gone2.tif"));
		CHECK_FALSE(recorder.messages[0].text.contains("here.tif"));
		CHECK(recorder.messages[0].method == DSSBase::Method::QMessageBox);
	}
	SECTION("Unchecked files don't matter, unless it is the reference frame")
	{
		load("0\tlight\tgone1.tif\n");
		CHECK(recorder.messages.empty());
		load("0\treflight\tgone1.tif\n");
		CHECK(recorder.messages.size() == 1);
	}
	SECTION("Only the first ten names")
	{
		QByteArray lines;
		for (int i = 1; i <= 12; ++i)
			lines += "1\tlight\tgone" + QByteArray::number(i) + ".tif\n";
		load(lines);
		REQUIRE(recorder.messages.size() == 1);
		CHECK(recorder.messages[0].text.contains("gone10.tif\nand 2 more"));
		CHECK_FALSE(recorder.messages[0].text.contains("gone11.tif"));
	}
	SECTION("In batch stacking too")
	{
		load("1\tlight\ta&b.tif\n", true);
		REQUIRE(recorder.messages.size() == 1);
		CHECK(recorder.messages[0].text.contains("/a&b.tif"));
	}
}

// A list is saved without its empty groups, so their numbers are missing from it.  Such
// a list could not be loaded: the exception ended the program.
TEST_CASE("Group numbers can be missing from a file list", "[Register][FileList]")
{
	QTemporaryDir directory;
	REQUIRE(directory.isValid());
	const fs::path folder{ directory.path().toStdU16String() };
	C32BitFloatGrayBitmap bitmap;
	REQUIRE(bitmap.Init(16, 16));
	for (const char* name : { "a.tif", "b.tif", "c.tif" })
		REQUIRE(WriteTIFF(folder / name, &bitmap, nullptr, TF_32BITGRAYFLOAT, TC_NONE));

	const auto write = [&folder](const char* const name, const QByteArray& lines)
	{
		const fs::path list = folder / name;
		QFile file{ QString::fromStdU16String(list.generic_u16string()) };
		REQUIRE(file.open(QIODevice::WriteOnly));
		file.write("DSS file list\nCHECKED\tTYPE\tFILE\n" + lines);
		return list;
	};
	// The number of files in each group
	const auto sizes = [](const DSS::FrameList& frames)
	{
		std::vector<size_t> result;
		for (int group = 0; group <= frames.lastGroupId(); ++group)
			result.push_back(frames.groupSize(group));
		return result;
	};
	using Sizes = std::vector<size_t>;

	DSS::FrameList frames;
	frames.clear();		// Number the groups from 1, whatever other tests have done

	SECTION("The files stay in the groups with these numbers, also when saved again")
	{
		frames.loadFilesFromList(write("gap.dssfilelist",
			"#GROUPID#1\tFirst\n1\tlight\ta.tif\n#GROUPID#4\tLast\n1\tlight\tb.tif\n1\tlight\tc.tif\n"));
		CHECK(sizes(frames) == Sizes{ 0, 1, 0, 0, 2 });
		CHECK(frames.groupName(1) == "First");
		CHECK(frames.groupName(4) == "Last");

		const fs::path saved = folder / "saved.dssfilelist";
		frames.saveListToFile(saved);
		frames.clear();
		frames.loadFilesFromList(saved);
		CHECK(sizes(frames) == Sizes{ 0, 1, 0, 0, 2 });
		CHECK(frames.groupName(4) == "Last");
	}
	SECTION("The groups don't have to be in order")
	{
		frames.loadFilesFromList(write("order.dssfilelist",
			"#GROUPID#3\n1\tlight\ta.tif\n#GROUPID#2\n1\tlight\tb.tif\n"));
		CHECK(sizes(frames) == Sizes{ 0, 0, 1, 1 });
	}
	SECTION("The next list starts with the Main Group again, as in batch stacking")
	{
		frames.loadFilesFromList(write("one.dssfilelist", "#GROUPID#1\n1\tlight\ta.tif\n"));
		frames.clear();
		CHECK(frames.index == 0);
		frames.loadFilesFromList(write("two.dssfilelist", "1\tlight\tb.tif\n"));
		CHECK(sizes(frames) == Sizes{ 1, 0 });
	}

	frames.clear();		// Which files are loaded is remembered outside the list
}

// As on macOS, where the folder for temporary files is /var/..., and /var is a link to
// /private/var.  The files weren't found when a list saved there was loaded again.
TEST_CASE("A file list can be in a folder that is a symbolic link", "[Register][FileList]")
{
	QTemporaryDir directory;
	REQUIRE(directory.isValid());
	const fs::path folder{ directory.path().toStdU16String() };
	// At another depth than the link, so that ".." differs
	// (mklink needs backslashes)
	const fs::path real = (folder / "real" / "deep" / "lights").make_preferred();
	const fs::path link = (folder / "link").make_preferred();
	fs::create_directories(real);
	std::error_code ec;
	fs::create_directory_symlink(real, link, ec);
#if defined(Q_OS_WIN)
	// Symbolic links need Developer Mode or administrator rights, but junctions don't
	if (ec && 0 == _wsystem((L"mklink /J \"" + link.native() + L"\" \"" + real.native() + L"\" >nul").c_str()))
		ec.clear();
#endif
	if (ec)
		SKIP("Symbolic links can't be created");

	C32BitFloatGrayBitmap bitmap;
	REQUIRE(bitmap.Init(16, 16));
	REQUIRE(WriteTIFF(real / "a.tif", &bitmap, nullptr, TF_32BITGRAYFLOAT, TC_NONE));
	REQUIRE(WriteTIFF(folder / "b.tif", &bitmap, nullptr, TF_32BITGRAYFLOAT, TC_NONE));

	MessageRecorder recorder;
	DSS::FrameList frames;
	frames.clear();
	const auto add = [&frames](const fs::path& file)
	{
		frames.beginInsertRows(1);
		frames.addFile(file, PICTURETYPE_LIGHTFRAME, true);
		frames.endInsertRows();
	};
	const fs::path list = link / "test.dssfilelist";
	const fs::path oldDirectory = fs::current_path();

	// In the folder, by its real name or by the link, and in another folder
	const fs::path first = GENERATE(0, 1) ? link / "a.tif" : real / "a.tif";
	add(first);
	add(folder / "b.tif");
	for (int i = 0; i < 2; ++i)		// What was loaded can be saved and loaded again
	{
		frames.saveListToFile(list);
		frames.clear();
		frames.loadFilesFromList(list);
		CHECK(recorder.messages.empty());
		CHECK(frames.groupSize(0) == 2);
		CHECK(DSS::Group::whichGroupContains(first) == 0);
	}
	CHECK(fs::current_path() == oldDirectory);

	frames.clear();		// Which files are loaded is remembered outside the list
}

TEST_CASE("There is only one reference frame for all the groups", "[Register][FileList]")
{
	QTemporaryDir directory;
	REQUIRE(directory.isValid());
	const fs::path folder{ directory.path().toStdU16String() };
	C32BitFloatGrayBitmap bitmap;
	REQUIRE(bitmap.Init(16, 16));
	for (const char* name : { "a.tif", "b.tif", "c.tif", "d.tif", "dark.tif" })
		REQUIRE(WriteTIFF(folder / name, &bitmap, nullptr, TF_32BITGRAYFLOAT, TC_NONE));

	DSS::FrameList frames;
	// The names of all the frames that are marked, in any group
	const auto marked = [&frames]()
	{
		QStringList names;
		for (auto group = frames.groups_cbegin(); group != frames.groups_cend(); ++group)
			for (auto it = group->pictures->cbegin(); it != group->pictures->cend(); ++it)
				if (it->m_bUseAsStarting)
					names.append(it->m_strFile);
		return names;
	};
	const auto add = [&](const int group, const char* const name, const PICTURETYPE type)
	{
		frames.setGroup(group);
		frames.beginInsertRows(1);
		frames.addFile(folder / name, type, true);
		frames.endInsertRows();
	};

	// As in a list saved with a reference frame in two groups: the first is the one that was used
	add(0, "a.tif", PICTURETYPE_LIGHTFRAME);
	add(0, "b.tif", PICTURETYPE_REFLIGHTFRAME);
	add(1, "c.tif", PICTURETYPE_REFLIGHTFRAME);
	add(1, "d.tif", PICTURETYPE_LIGHTFRAME);
	add(1, "dark.tif", PICTURETYPE_DARKFRAME);
	CHECK(marked() == QStringList{ "b.tif" });

	// Choosing one in another group clears it
	frames.setGroup(1);
	frames.toggleReferenceFrame(1);
	CHECK(marked() == QStringList{ "d.tif" });
	CHECK(QFileInfo{ frames.getReferenceFrame() }.fileName() == "d.tif");
	// and in the same group
	frames.toggleReferenceFrame(0);
	CHECK(marked() == QStringList{ "c.tif" });
	frames.setGroup(0);
	frames.toggleReferenceFrame(0);
	CHECK(marked() == QStringList{ "a.tif" });
	// Choosing it again leaves none
	frames.toggleReferenceFrame(0);
	CHECK(marked().isEmpty());

	frames.clear();		// Which files are loaded is remembered outside the list
}
