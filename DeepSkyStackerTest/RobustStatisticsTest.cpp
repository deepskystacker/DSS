#include "pch.h"
#include "catch_amalgamated.hpp"
#include <random>
#include "RobustStatistics.h"

TEST_CASE("Median", "[RobustStatistics]")
{
	std::vector<float> none;
	CHECK(DSS::median(none) == 0.0);
	std::vector<float> one{ 7.0f };
	CHECK(DSS::median(one) == 7.0);
	std::vector<float> odd{ 9.0f, 1.0f, 5.0f };
	CHECK(DSS::median(odd) == 5.0);
	std::vector<float> even{ 100.0f, 1.0f, 4.0f, 2.0f };
	CHECK(DSS::median(even) == 3.0);
}

TEST_CASE("Median absolute deviation", "[RobustStatistics]")
{
	CHECK(DSS::medianAbsoluteDeviation({}, 0.0) == 0.0);

	// The deviations from 2 are 1, 1, 0, 0, 2, 4, 7
	const std::vector<float> values{ 1.0f, 1.0f, 2.0f, 2.0f, 4.0f, 6.0f, 9.0f };
	CHECK(DSS::medianAbsoluteDeviation(values, 2.0) == 1.0);
	CHECK(values.back() == 9.0f);

	// The sign of the deviation must not matter
	CHECK(DSS::medianAbsoluteDeviation({ -3.0f, 3.0f, -3.0f }, 0.0) == 3.0);
}

TEST_CASE("Median absolute deviation gives the sigma of noise", "[RobustStatistics]")
{
	std::mt19937 generator{ 42 };
	std::normal_distribution<float> noise{ 500.0f, 10.0f };
	std::vector<float> values(100001);
	std::ranges::generate(values, [&] { return noise(generator); });
	for (size_t i = 0; i < values.size(); i += 200)
		values[i] = 60000.0f;	// Stars

	const double centre = DSS::median(values);
	CHECK(centre == Catch::Approx(500.0).margin(0.5));
	CHECK(DSS::MadToSigma * DSS::medianAbsoluteDeviation(values, centre) == Catch::Approx(10.0).margin(0.3));
}

TEST_CASE("Median absolute deviation of the lower half", "[RobustStatistics]")
{
	CHECK(DSS::lowerMedianAbsoluteDeviation({}) == 0.0);

	// The median is 5, and the deviations of the lower half are 0, 1, 3
	CHECK(DSS::lowerMedianAbsoluteDeviation({ 900.0f, 5.0f, 2.0f, 700.0f, 4.0f }) == 1.0);
}

TEST_CASE("Sampling of pixels", "[RobustStatistics]")
{
	const std::vector<float> plane{ 0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f };
	CHECK(DSS::samplePixels(plane) == plane);
	CHECK(DSS::samplePixels(plane, 3) == std::vector<float>{ 0.0f, 2.0f, 4.0f, 6.0f });
	CHECK(DSS::samplePixels(5, [](const size_t i) { return static_cast<float>(i * i); }, 2)
		== std::vector<float>{ 0.0f, 4.0f, 16.0f });
	CHECK(DSS::samplePixels(std::span<const float>{}).empty());
}
