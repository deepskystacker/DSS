#include "pch.h"
#include "catch_amalgamated.hpp"
#include <numbers>
#include <random>
#include "MatchingStars.h"

namespace
{
	constexpr int Width = 4656;
	constexpr int Height = 3520;
	constexpr size_t NrStars = 100;

	//
	// The star fields must be the same on every platform, so the random numbers are derived directly from
	// std::mt19937 (whose output is fully specified by the standard), not from std::uniform_real_distribution
	// or std::normal_distribution, whose algorithms are implementation-defined.
	//
	class PortableRandom
	{
		std::mt19937 generator_;
	public:
		explicit PortableRandom(const std::uint32_t seed) : generator_{ seed } {}

		// Uniform in the open interval (0, 1).
		double uniform()
		{
			return (static_cast<double>(generator_()) + 0.5) / 4294967296.0;
		}

		double uniform(const double low, const double high)
		{
			return low + (high - low) * uniform();
		}

		// Normally distributed, using the Box-Muller transform.
		double normal(const double sigma)
		{
			const double u1 = uniform();
			const double u2 = uniform();
			return sigma * std::sqrt(-2.0 * std::log(u1)) * std::cos(2.0 * std::numbers::pi * u2);
		}
	};

	std::vector<QPointF> randomStars(PortableRandom& random, const size_t count)
	{
		std::vector<QPointF> stars;
		stars.reserve(count);
		for (size_t i = 0; i < count; ++i)
		{
			const double x = random.uniform(50.0, Width - 50.0);
			const double y = random.uniform(50.0, Height - 50.0);
			stars.emplace_back(x, y);
		}
		return stars;
	}

	// Rotate by angleDeg about the centre of the frame, then translate by (dx, dy).
	QPointF moveStar(const QPointF& star, const double angleDeg, const double dx, const double dy)
	{
		const double angle = angleDeg * std::numbers::pi / 180.0;
		const double cx = Width / 2.0;
		const double cy = Height / 2.0;
		const double x = star.x() - cx;
		const double y = star.y() - cy;
		return QPointF{ cx + x * std::cos(angle) - y * std::sin(angle) + dx, cy + x * std::sin(angle) + y * std::cos(angle) + dy };
	}

	double distance(const QPointF& a, const QPointF& b)
	{
		return std::hypot(a.x() - b.x(), a.y() - b.y());
	}

	CMatchingStars makeMatchingStars(const std::vector<QPointF>& referenceStars, const std::vector<QPointF>& targetStars)
	{
		CMatchingStars matchingStars;
		for (const QPointF& star : referenceStars)
			matchingStars.AddReferenceStar(star.x(), star.y());
		for (const QPointF& star : targetStars)
			matchingStars.AddTargetedStar(star.x(), star.y());
		matchingStars.SetSizes(Width, Height);
		return matchingStars;
	}
}

TEST_CASE("CMatchingStars", "[MatchingStars]")
{
	SECTION("Finds the transformation despite outlier stars")
	{
		// The target frame is the reference moved by a small rotation and shift, with some of its stars
		// replaced by unrelated ones.
		PortableRandom random{ 12345 };
		const std::vector<QPointF> referenceStars = randomStars(random, NrStars);
		std::vector<QPointF> targetStars;
		for (const QPointF& star : referenceStars)
			targetStars.push_back(moveStar(star, 0.5, 23.0, -17.0));

		constexpr size_t OutlierSpacing = 6;
		constexpr size_t NrOutliers = 15;
		const std::vector<QPointF> outliers = randomStars(random, NrOutliers);
		for (size_t i = 0; i < NrOutliers; ++i)
			targetStars[i * OutlierSpacing] = outliers[i];

		CMatchingStars matchingStars = makeMatchingStars(referenceStars, targetStars);
		CBilinearParameters parameters;
		REQUIRE(matchingStars.ComputeCoordinateTransformation(parameters));

		// The transformation maps target coordinates to reference coordinates; check it on every genuine star.
		size_t nrChecked = 0;
		for (size_t i = 0; i < NrStars; ++i)
		{
			if (i % OutlierSpacing == 0 && i / OutlierSpacing < NrOutliers)
				continue; // An outlier.
			CHECK(distance(parameters.transform(targetStars[i]), referenceStars[i]) < 1.0);
			++nrChecked;
		}
		CHECK(nrChecked == NrStars - NrOutliers);
	}

	SECTION("Finds the transformation for noisy star positions with locked corners")
	{
		//
		// Star positions with 3 pixels of jitter make some of the tested pairs miss by more than 3 pixels, so
		// ComputeCoordinatesTransformation has to reject pairs while the four locked corners (the default) are
		// among the tested pairs. Its distance list excludes the corners, and the rejection code used to index
		// the tested pairs with the distance index, so it rejected the wrong pairs: with these seeds 4 of the 12
		// alignments failed completely and 5 more fell back to a lower order transformation.
		//
		for (const std::uint32_t seed : { 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u, 12u })
		{
			CAPTURE(seed);
			PortableRandom random{ seed };
			const std::vector<QPointF> referenceStars = randomStars(random, NrStars);
			std::vector<QPointF> targetStars;
			std::vector<QPointF> trueStars;
			for (const QPointF& star : referenceStars)
			{
				const QPointF moved = moveStar(star, 0.5, 23.0, -17.0);
				trueStars.push_back(moved);
				const double dx = random.normal(3.0);
				const double dy = random.normal(3.0);
				targetStars.emplace_back(moved.x() + dx, moved.y() + dy);
			}
			CMatchingStars matchingStars = makeMatchingStars(referenceStars, targetStars);
			CBilinearParameters parameters;
			REQUIRE(matchingStars.ComputeCoordinateTransformation(parameters));

			// Compare with the true (jitter free) positions. A transformation fitted to so few noisy pairs is not
			// precise everywhere, so check the mean error, which would be very large for a wrong alignment.
			double sumOfErrors = 0.0;
			for (size_t i = 0; i < NrStars; ++i)
				sumOfErrors += distance(parameters.transform(trueStars[i]), referenceStars[i]);
			CHECK(sumOfErrors / static_cast<double>(NrStars) < 4.0);
		}
	}

	SECTION("Rejects unrelated star fields")
	{
		// Two independent random star fields (e.g. a reference frame containing only noise "stars") must not
		// produce an alignment.
		PortableRandom random{ 54321 };
		const std::vector<QPointF> referenceStars = randomStars(random, NrStars);
		const std::vector<QPointF> targetStars = randomStars(random, NrStars);

		CMatchingStars matchingStars = makeMatchingStars(referenceStars, targetStars);
		CBilinearParameters parameters;
		CHECK_FALSE(matchingStars.ComputeCoordinateTransformation(parameters));
	}

	SECTION("Matches frames with a small overlap and few stars")
	{
		//
		// Taken from a real mosaic: frames with about 60 stars, whose overlap is a third of the frame. The number of
		// stars in the overlap that both frames have is about 13, which is less than what is required of frames
		// that show the same field (8 + 60 / 10), so all of these used to be rejected.
		//
		int nrMatched = 0;
		constexpr int NrFields = 20;
		for (std::uint32_t seed = 1; seed <= NrFields; ++seed)
		{
			PortableRandom random{ seed };
			constexpr size_t NrCommon = 13;
			constexpr size_t NrOwn = 47;		// Only in one of the frames
			const double dx = 0.36 * Width;
			const double dy = 0.48 * Height;
			std::vector<QPointF> referenceStars;
			std::vector<QPointF> targetStars;
			for (size_t i = 0; i < NrCommon; ++i)
			{
				const QPointF star{ random.uniform(dx + 60.0, Width - 60.0), random.uniform(dy + 60.0, Height - 60.0) };
				referenceStars.push_back(star);
				targetStars.push_back(moveStar(star, 0.3, -dx, -dy));
			}
			// The other stars are outside of the overlap, apart from a few that the other frame doesn't show
			const auto addOwnStars = [&random, dx, dy](std::vector<QPointF>& stars, const bool overlapAtBottomRight)
			{
				for (size_t nrInOverlap = 0, nr = 0; nr < NrOwn;)
				{
					const QPointF star = randomStars(random, 1).front();
					const bool inOverlap = overlapAtBottomRight
						? star.x() > dx && star.y() > dy
						: star.x() < Width - dx && star.y() < Height - dy;
					if (inOverlap && ++nrInOverlap > 5)
						continue;
					stars.push_back(star);
					++nr;
				}
			};
			addOwnStars(referenceStars, true);
			addOwnStars(targetStars, false);

			CMatchingStars matchingStars = makeMatchingStars(referenceStars, targetStars);
			CBilinearParameters parameters;
			if (!matchingStars.ComputeCoordinateTransformation(parameters))
				continue;
			++nrMatched;
			for (size_t i = 0; i < NrCommon; ++i)
				CHECK(distance(parameters.transform(targetStars[i]), referenceStars[i]) < 2.0);
		}
		CAPTURE(nrMatched);
		CHECK(nrMatched >= NrFields * 9 / 10);
	}

	SECTION("Rejects unrelated star fields with few stars")
	{
		// Accepting small overlaps must not lead to false alignments. These are the most likely with few stars, as
		// the number of stars that have to agree is the smallest then.
		for (const size_t nrStars : { 10u, 20u, 40u, 60u })
		{
			for (std::uint32_t seed = 1; seed <= 25; ++seed)
			{
				CAPTURE(nrStars, seed);
				PortableRandom random{ 1000 * static_cast<std::uint32_t>(nrStars) + seed };
				const std::vector<QPointF> referenceStars = randomStars(random, nrStars);
				const std::vector<QPointF> targetStars = randomStars(random, nrStars);
				CMatchingStars matchingStars = makeMatchingStars(referenceStars, targetStars);
				CBilinearParameters parameters;
				CHECK_FALSE(matchingStars.ComputeCoordinateTransformation(parameters));
			}
		}
	}
}
