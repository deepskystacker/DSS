#include "pch.h"
#include "catch_amalgamated.hpp"
#include <numbers>
#include <random>
#include <ranges>
#include <QRectF>
#include "MosaicAlign.h"
#include "MatchingStars.h"
#include "Stars.h"
#include "wcsinfo.h"

namespace
{
	constexpr int Width = 4000;
	constexpr int Height = 3000;
	constexpr double FocalLength = 100000.0;	// In pixels: the frames are 2.3 x 1.7 degrees

	// A direction in space.  Used for the stars, and for the axes of a camera.
	using Vector = std::array<double, 3>;

	double dot(const Vector& a, const Vector& b)
	{
		return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
	}

	// As in MatchingStarsTest: std::uniform_real_distribution gives different
	// numbers on different platforms, but std::mt19937 itself does not.
	class PortableRandom
	{
		std::mt19937 generator_;
	public:
		explicit PortableRandom(const std::uint32_t seed) : generator_{ seed } {}
		double uniform(const double low, const double high)
		{
			return low + (high - low) * (static_cast<double>(generator_()) + 0.5) / 4294967296.0;
		}
	};

	//
	// Projects the sky onto the sensor as a real telescope does.  So the frames of
	// the mosaic are not just shifted copies of parts of one flat image: there
	// is also the distortion that comes from pointing in different directions.
	//
	struct Camera
	{
		Vector right;
		Vector down;
		Vector forward;
		double longitude;		// Of the direction it points in, in radians
		double latitude;
		double angle;			// Of rotation

		// x and y are where the camera points, in pixels from the centre of the sky.
		Camera(const double x, const double y, const double rotationDeg) :
			longitude{ x / FocalLength },
			latitude{ y / FocalLength },
			angle{ rotationDeg * std::numbers::pi / 180.0 }
		{
			const Vector east{ std::cos(longitude), 0.0, -std::sin(longitude) };
			const Vector south{ -std::sin(latitude) * std::sin(longitude), std::cos(latitude), -std::sin(latitude) * std::cos(longitude) };
			forward = { std::cos(latitude) * std::sin(longitude), std::sin(latitude), std::cos(latitude) * std::cos(longitude) };
			for (size_t i = 0; i < 3; ++i)
			{
				right[i] = std::cos(angle) * east[i] + std::sin(angle) * south[i];
				down[i] = -std::sin(angle) * east[i] + std::cos(angle) * south[i];
			}
		}

		QPointF project(const Vector& star) const
		{
			const double scale = FocalLength / dot(star, forward);
			return { Width / 2.0 + scale * dot(star, right), Height / 2.0 + scale * dot(star, down) };
		}

		// The exact plate solution of a frame taken with this camera.
		DSS::WCSInfo plateSolution() const
		{
			constexpr double Degrees = 180.0 / std::numbers::pi;
			DSS::WCSInfo wcs;
			// Longitude and latitude are used as right ascension and declination.  The 180
			// degrees only keep the right ascension from becoming negative.
			wcs.crval1 = 180.0 + longitude * Degrees;
			wcs.crval2 = latitude * Degrees;
			wcs.crpix1 = Width / 2.0;
			wcs.crpix2 = Height / 2.0;
			// How far one pixel to the right, and one down, move towards larger longitudes
			// and latitudes: see how right and down are made of east and south above.
			wcs.cd11 = std::cos(angle) / FocalLength * Degrees;
			wcs.cd12 = -std::sin(angle) / FocalLength * Degrees;
			wcs.cd21 = std::sin(angle) / FocalLength * Degrees;
			wcs.cd22 = std::cos(angle) / FocalLength * Degrees;
			wcs.ok = true;
			return wcs;
		}
	};

	// Stars in a random order, which is taken as that of their brightness.
	std::vector<Vector> makeSky(PortableRandom& random)
	{
		constexpr double HalfSize = 8000.0;
		constexpr int NrStars = 8000;		// About 375 per frame
		std::vector<Vector> sky;
		for (int i = 0; i < NrStars; ++i)
			sky.push_back(Camera{ random.uniform(-HalfSize, HalfSize), random.uniform(-HalfSize, HalfSize), 0.0 }.forward);
		return sky;
	}

	DSS::MosaicFrame photograph(const std::vector<Vector>& sky, const Camera& camera, PortableRandom& random)
	{
		DSS::MosaicFrame frame;
		for (const Vector& star : sky)
		{
			// The measured positions of the stars are not exact, and some stars are missed
			const QPointF position = camera.project(star) + QPointF{ random.uniform(-0.3, 0.3), random.uniform(-0.3, 0.3) };
			const bool detected = random.uniform(0.0, 1.0) > 0.05;
			if (detected && QRectF{ 0.0, 0.0, Width, Height }.contains(position))
				frame.stars.push_back(position);
		}
		return frame;
	}

	// What the stacking engine does first: match the frames with the reference frame.
	void alignDirectly(std::vector<DSS::MosaicFrame>& frames)
	{
		frames[0].toReference = CBilinearParameters{};
		const int nrFrames = static_cast<int>(frames.size());
#pragma omp parallel for schedule(dynamic) default(shared)
		for (int n = 1; n < nrFrames; ++n)
		{
			const size_t i = static_cast<size_t>(n);
			if (!frames[i].wanted)
				continue;
			CMatchingStars matchingStars{ Width, Height };
			for (const QPointF& star : frames[0].stars | std::views::take(MaxNumberOfConsideredStars))
				matchingStars.AddReferenceStar(star.x(), star.y());
			for (const QPointF& star : frames[i].stars | std::views::take(MaxNumberOfConsideredStars))
				matchingStars.AddTargetedStar(star.x(), star.y());
			CBilinearParameters transformation;
			if (matchingStars.ComputeCoordinateTransformation(transformation))
				frames[i].toReference = transformation;
		}
	}

	struct Mosaic
	{
		std::vector<Vector> sky;
		std::vector<Camera> cameras;
		std::vector<DSS::MosaicFrame> frames;
	};

	// Rows and columns of frames that overlap by 30 %, and are slightly rotated.
	// The first one, which is the reference frame, is in a corner.
	Mosaic makeMosaic(const int columns, const int rows, const std::uint32_t seed)
	{
		PortableRandom random{ seed };
		Mosaic mosaic;
		mosaic.sky = makeSky(random);
		for (int row = 0; row < rows; ++row)
		{
			for (int column = 0; column < columns; ++column)
			{
				const double x = 0.7 * Width * (column - (columns - 1) / 2.0);
				const double y = 0.7 * Height * (row - (rows - 1) / 2.0);
				const double rotation = random.uniform(-1.0, 1.0);
				mosaic.cameras.emplace_back(x, y, rotation);
				mosaic.frames.push_back(photograph(mosaic.sky, mosaic.cameras.back(), random));
			}
		}
		return mosaic;
	}
}

namespace
{
	// How far a star is off after the transformation, compared to where it would
	// really be in the reference frame if that were large enough.
	double errorOfStar(const Mosaic& mosaic, const size_t frame, const Vector& star)
	{
		const QPointF error = mosaic.frames[frame].toReference->transform(mosaic.cameras[frame].project(star))
			- mosaic.cameras[0].project(star);
		return std::hypot(error.x(), error.y());
	}

	// How far apart two frames put the same star.
	double mismatchOfStar(const Mosaic& mosaic, const size_t frame1, const size_t frame2, const Vector& star)
	{
		const QPointF mismatch = mosaic.frames[frame1].toReference->transform(mosaic.cameras[frame1].project(star))
			- mosaic.frames[frame2].toReference->transform(mosaic.cameras[frame2].project(star));
		return std::hypot(mismatch.x(), mismatch.y());
	}

	// Aligns a frame in the way the stacking engine does if it is plate solved.
	void plateSolve(Mosaic& mosaic, const size_t frame)
	{
		const auto transformation = mosaic.cameras[frame].plateSolution()
			.transformationTo(mosaic.cameras[0].plateSolution(), Width, Height);
		REQUIRE(transformation.has_value());
		mosaic.frames[frame].toReference = transformation;
		mosaic.frames[frame].plateSolved = true;
	}

	bool isInFrame(const Mosaic& mosaic, const size_t frame, const Vector& star)
	{
		return QRectF{ 0.0, 0.0, Width, Height }.contains(mosaic.cameras[frame].project(star));
	}
}

namespace
{
	struct LargestErrors
	{
		double mismatch{ 0.0 };		// Between two frames, where they overlap
		double error{ 0.0 };		// Compared to the real positions
	};

	LargestErrors findLargestErrors(const Mosaic& mosaic)
	{
		LargestErrors largest;
		for (const Vector& star : mosaic.sky)
		{
			for (size_t i = 0; i < mosaic.frames.size(); ++i)
			{
				if (!isInFrame(mosaic, i, star))
					continue;
				largest.error = std::max(largest.error, errorOfStar(mosaic, i, star));
				for (size_t j = i + 1; j < mosaic.frames.size(); ++j)
					if (isInFrame(mosaic, j, star))
						largest.mismatch = std::max(largest.mismatch, mismatchOfStar(mosaic, i, j, star));
			}
		}
		return largest;
	}
}

TEST_CASE("Mosaic alignment", "[MosaicAlign]")
{
	SECTION("Aligns all the frames if the reference frame is in the corner")
	{
		for (const std::uint32_t seed : { 1u, 2u, 3u })
		{
			CAPTURE(seed);
			Mosaic mosaic = makeMosaic(3, 3, seed);
			alignDirectly(mosaic.frames);

			// The frames of the last row and column don't overlap the reference frame, so
			// without the indirect alignment they would be left out.
			for (const size_t index : { 2u, 5u, 6u, 7u, 8u })
				REQUIRE_FALSE(mosaic.frames[index].toReference.has_value());

			REQUIRE(DSS::alignMosaicFrames(mosaic.frames, Width, Height, true));
			for (const DSS::MosaicFrame& frame : mosaic.frames)
				REQUIRE(frame.toReference.has_value());

			//
			// What matters most is that the frames agree with each other where they overlap,
			// as otherwise the stars there are doubled or blurred.
			//
			// The error compared to the real positions is allowed to be larger.  A flat image
			// of a large part of the sky is stretched towards its edges, and the linear and
			// bilinear transformations can't follow that exactly.  The stretching differs a bit
			// from the ideal one, which nobody will notice, as it does so gradually.
			//
			const LargestErrors largest = findLargestErrors(mosaic);
			CHECK(largest.mismatch < 1.0);
			CHECK(largest.error < 30.0);
		}
	}

	SECTION("Leaves out a frame of another part of the sky")
	{
		Mosaic mosaic = makeMosaic(3, 1, 4);
		PortableRandom random{ 99 };
		mosaic.frames.push_back(photograph(makeSky(random), Camera{ 0.0, 0.0, 0.0 }, random));
		alignDirectly(mosaic.frames);
		REQUIRE(DSS::alignMosaicFrames(mosaic.frames, Width, Height, true));
		CHECK(mosaic.frames[2].toReference.has_value());
		CHECK_FALSE(mosaic.frames[3].toReference.has_value());
	}

	SECTION("Uses a frame that is not stacked to reach one that is")
	{
		// The middle one of three frames is not among the best x %
		Mosaic mosaic = makeMosaic(3, 1, 5);
		mosaic.frames[1].wanted = false;
		alignDirectly(mosaic.frames);
		REQUIRE_FALSE(mosaic.frames[2].toReference.has_value());
		REQUIRE(DSS::alignMosaicFrames(mosaic.frames, Width, Height, true));
		CHECK(mosaic.frames[2].alignedIndirectly);
	}

	SECTION("Changes nothing if all the frames show the same part of the sky")
	{
		// Only shifted a little, as is usual between the exposures of one field
		PortableRandom random{ 6 };
		Mosaic mosaic;
		mosaic.sky = makeSky(random);
		for (const double shift : { 0.0, 40.0, -60.0 })
		{
			mosaic.cameras.emplace_back(shift, shift, 0.0);
			mosaic.frames.push_back(photograph(mosaic.sky, mosaic.cameras.back(), random));
		}
		alignDirectly(mosaic.frames);
		const std::vector<DSS::MosaicFrame> before = mosaic.frames;
		REQUIRE(DSS::alignMosaicFrames(mosaic.frames, Width, Height, true));
		for (const size_t index : { 1u, 2u })
		{
			REQUIRE(before[index].toReference.has_value());
			CHECK_FALSE(mosaic.frames[index].alignedIndirectly);
			CHECK_FALSE(mosaic.frames[index].refined);
			CHECK(mosaic.frames[index].toReference->a0 == before[index].toReference->a0);
			CHECK(mosaic.frames[index].toReference->b0 == before[index].toReference->b0);
		}
	}

	SECTION("Improves narrow overlaps even if all the frames match the reference frame")
	{
		//
		// The reference frame is in the centre, and overlaps each of the four panels around
		// it by about a third.  There are two frames of each panel.  They all match the
		// reference frame, but away from it the two frames of a panel would not agree.
		//
		PortableRandom random{ 10 };
		Mosaic mosaic;
		mosaic.sky = makeSky(random);
		mosaic.cameras.emplace_back(0.0, 0.0, 0.0);
		for (const double x : { -0.35 * Width, 0.35 * Width })
			for (const double y : { -0.35 * Height, 0.35 * Height })
				for (const double shift : { 0.0, 15.0 })
					mosaic.cameras.emplace_back(x + shift, y + shift, 0.3);
		for (const Camera& camera : mosaic.cameras)
			mosaic.frames.push_back(photograph(mosaic.sky, camera, random));
		alignDirectly(mosaic.frames);
		for (const DSS::MosaicFrame& frame : mosaic.frames)
			REQUIRE(frame.toReference.has_value());
		const double before = findLargestErrors(mosaic).mismatch;

		REQUIRE(DSS::alignMosaicFrames(mosaic.frames, Width, Height, true));
		CHECK(std::ranges::any_of(mosaic.frames, &DSS::MosaicFrame::refined));
		CHECK(std::ranges::none_of(mosaic.frames, &DSS::MosaicFrame::alignedIndirectly));
		const double after = findLargestErrors(mosaic).mismatch;
		CAPTURE(before, after);
		CHECK(after < 1.0);
		CHECK(after < before);
	}

	SECTION("Aligns a mosaic of which only some frames are plate solved")
	{
		//		0 1 2		0 is the reference frame, and 1, 4, 6 and 8 are plate solved.
		//		3 4 5		3 can be matched with the reference frame, and 2, 5 and 7
		//		6 7 8		can only be aligned using the frames next to them.
		Mosaic mosaic = makeMosaic(3, 3, 8);
		alignDirectly(mosaic.frames);
		const std::vector<size_t> solved{ 1, 4, 6, 8 };
		for (const size_t index : solved)
			plateSolve(mosaic, index);
		const std::vector<DSS::MosaicFrame> before = mosaic.frames;
		for (const size_t index : { 2u, 5u, 7u })
			REQUIRE_FALSE(before[index].toReference.has_value());

		REQUIRE(DSS::alignMosaicFrames(mosaic.frames, Width, Height, true));
		for (const DSS::MosaicFrame& frame : mosaic.frames)
			REQUIRE(frame.toReference.has_value());

		// The plate solutions must not be touched.  Frame 1 in particular only has a narrow
		// overlap with the reference frame, so it would be refined if it were not solved.
		for (const size_t index : solved)
		{
			CAPTURE(index);
			CHECK_FALSE(mosaic.frames[index].refined);
			CHECK_FALSE(mosaic.frames[index].alignedIndirectly);
			CHECK(mosaic.frames[index].toReference->a0 == before[index].toReference->a0);
			CHECK(mosaic.frames[index].toReference->a1 == before[index].toReference->a1);
			CHECK(mosaic.frames[index].toReference->a3 == before[index].toReference->a3);
			CHECK(mosaic.frames[index].toReference->b0 == before[index].toReference->b0);
		}

		// There must be no seams between frames that were aligned in different ways.  As the
		// solved frames are placed very accurately, the mosaic as a whole is also closer to
		// the real positions than with star matching alone.
		const LargestErrors largest = findLargestErrors(mosaic);
		CAPTURE(largest.mismatch, largest.error);
		CHECK(largest.mismatch < 0.5);
		CHECK(largest.error < 2.0);
	}

	SECTION("Aligns a frame that can only be reached from a plate solved one")
	{
		//
		// Frame 1, which would connect the two ends of this row, is missing.  So there is
		// no chain of matching frames from the reference frame to the other end, where
		// there are two frames of the same panel, one of them plate solved.
		//
		Mosaic mosaic = makeMosaic(3, 1, 9);
		PortableRandom random{ 77 };
		mosaic.cameras[1] = mosaic.cameras[2];
		mosaic.frames[1] = photograph(mosaic.sky, mosaic.cameras[1], random);
		alignDirectly(mosaic.frames);
		REQUIRE_FALSE(mosaic.frames[1].toReference.has_value());
		REQUIRE_FALSE(mosaic.frames[2].toReference.has_value());

		// Without the plate solution neither of the two can be aligned...
		REQUIRE(DSS::alignMosaicFrames(mosaic.frames, Width, Height, true));
		REQUIRE_FALSE(mosaic.frames[1].toReference.has_value());
		REQUIRE_FALSE(mosaic.frames[2].toReference.has_value());

		// ... and with that of one of them, both are.
		plateSolve(mosaic, 2);
		REQUIRE(DSS::alignMosaicFrames(mosaic.frames, Width, Height, true));
		CHECK(mosaic.frames[1].alignedIndirectly);
		CHECK_FALSE(mosaic.frames[2].refined);
		CHECK(findLargestErrors(mosaic).mismatch < 0.5);
	}

	SECTION("Can be cancelled")
	{
		Mosaic mosaic = makeMosaic(3, 1, 7);
		alignDirectly(mosaic.frames);
		CHECK_FALSE(DSS::alignMosaicFrames(mosaic.frames, Width, Height, true, [](int, int) { return false; }));
	}
}
