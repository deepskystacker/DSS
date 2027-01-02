#include "pch.h"
#include "catch_amalgamated.hpp"

#include <numbers>
#include <random>
#include "ColorBitmap.h"
#include "GrayBitmap.h"
#include "SkyResampler.h"
#include "StarFlux.h"
#include "dssrect.h"

namespace
{
	using Bitmap = C32BitFloatGrayBitmap;

	// A solution with the reference pixel in the centre of the image
	DSS::WCSInfo makeSolution(const int width, const int height, const double scale, const double rotation, const bool mirrored = false,
		const double ra = 210.0, const double dec = 54.0)
	{
		const double s = scale / 3600.0;
		const double angle = rotation * std::numbers::pi / 180.0;
		DSS::WCSInfo wcs;
		wcs.crval1 = ra;
		wcs.crval2 = dec;
		wcs.crpix1 = 0.5 * (width - 1);
		wcs.crpix2 = 0.5 * (height - 1);
		wcs.cd11 = (mirrored ? s : -s) * std::cos(angle);
		wcs.cd12 = s * std::sin(angle);
		wcs.cd21 = (mirrored ? s : -s) * std::sin(angle);
		wcs.cd22 = -s * std::cos(angle);
		wcs.ok = true;
		return wcs;
	}

	// The same with the distortion of a lens, k being that of r^3
	DSS::WCSInfo distort(const DSS::WCSInfo& wcs, const int width, const int height, const double k)
	{
		const auto solution = DSS::fitTanSip(width, height, [&wcs, k](const double x, const double y)
			{
				const double u = x - wcs.crpix1;
				const double v = y - wcs.crpix2;
				const double factor = k * (u * u + v * v);
				return wcs.pixelToWorld(x + u * factor, y + v * factor);
			}, { .plainTan = 0.01, .good = 0.01, .maximum = 1.0 });
		REQUIRE(solution.ok);
		REQUIRE(solution.hasDistortion());
		return solution;
	}

	template <typename Value>
	void fill(Bitmap& bitmap, const int width, const int height, const Value& value)
	{
		REQUIRE(bitmap.Init(width, height));
		for (int j = 0; j < height; ++j)
			for (int i = 0; i < width; ++i)
				bitmap.SetPixel(i, j, value(i, j));
	}

	double pixel(const CMemoryBitmap& bitmap, const int x, const int y)
	{
		double value = 0.0;
		bitmap.GetPixel(static_cast<size_t>(x), static_cast<size_t>(y), value);
		return value;
	}

	double gaussian(const double flux, const double fwhm, const double dx, const double dy)
	{
		const double k = 4.0 * std::numbers::ln2 / (fwhm * fwhm);
		return flux * k / std::numbers::pi * std::exp(-k * (dx * dx + dy * dy));
	}

	// The centre of gravity of a star above a sky of 10
	std::pair<double, double> centroid(const Bitmap& bitmap, const double x, const double y, const int radius)
	{
		double sum = 0.0, sumX = 0.0, sumY = 0.0;
		for (int j = static_cast<int>(y) - radius; j <= static_cast<int>(y) + radius + 1; ++j)
		{
			for (int i = static_cast<int>(x) - radius; i <= static_cast<int>(x) + radius + 1; ++i)
			{
				const double value = pixel(bitmap, i, j) - 10.0;
				sum += value;
				sumX += value * i;
				sumY += value * j;
			}
		}
		return { sumX / sum, sumY / sum };
	}
}

TEST_CASE("The result grid has square pixels and the position of the reference frame", "[SkyResampler]")
{
	constexpr int Width = 3000, Height = 2000;
	const bool mirrored = GENERATE(false, true);
	const int drizzle = GENERATE(1, 2, 3);
	CAPTURE(mirrored, drizzle);
	auto reference = makeSolution(Width, Height, 2.0, 33.0, mirrored);
	// Skewed, with pixels that aren't square, and with the reference pixel in a corner
	reference.cd11 *= 1.002;
	reference.cd12 *= 0.999;
	reference.crpix1 = 100.0;
	reference.crpix2 = 50.0;

	const auto grid = DSS::makeResultGrid(reference, Width, Height, drizzle, DSSRect{ -100, 20, 3000, 2000 });
	REQUIRE(grid.ok);
	CHECK_FALSE(grid.hasDistortion());
	const double scale = std::hypot(grid.cd11, grid.cd21);
	CHECK(std::hypot(grid.cd12, grid.cd22) == Catch::Approx(scale).epsilon(1e-12));
	CHECK(std::abs(grid.cd11 * grid.cd12 + grid.cd21 * grid.cd22) < 1e-12 * scale * scale);
	// The scale of a TAN image changes by 0.02 % over the 0.94 degrees from the corner to the centre
	CHECK(grid.pixelScale() * drizzle == Catch::Approx(reference.pixelScale()).epsilon(3e-4));
	const double determinant = grid.cd11 * grid.cd22 - grid.cd12 * grid.cd21;
	CHECK((determinant > 0.0) == (reference.cd11 * reference.cd22 - reference.cd12 * reference.cd21 > 0.0));

	// The edge of the image is at -0.5 in both
	const auto toGrid = [&](const double x, const double y)
	{
		return std::pair{ (x + 0.5) * drizzle - 0.5 + 100.0, (y + 0.5) * drizzle - 0.5 - 20.0 };
	};
	const auto distance = [&](const double x, const double y)
	{
		const auto [ra, dec] = reference.pixelToWorld(x, y);
		const auto position = grid.worldToPixel(ra, dec);
		REQUIRE(position);
		const auto [expectedX, expectedY] = toGrid(x, y);
		return std::hypot(std::get<0>(*position) - expectedX, std::get<1>(*position) - expectedY) / drizzle;
	};
	CHECK(distance(0.5 * (Width - 1), 0.5 * (Height - 1)) < 1e-6);
	// This is the skew that was removed, and not a rotation, which would be much more
	CHECK(distance(0.5 * (Width - 1) + 500.0, 0.5 * (Height - 1)) < 1.0);
	CHECK(distance(0.5 * (Width - 1), 0.5 * (Height - 1) + 500.0) < 1.0);

	CHECK_FALSE(DSS::makeResultGrid({}, Width, Height, drizzle, DSSRect{ 0, 0, Width, Height }).ok);
}

TEST_CASE("A light on its own grid isn't changed by resampling", "[SkyResampler]")
{
	constexpr int Width = 200, Height = 150;
	const auto solution = makeSolution(Width, Height, 1.5, 20.0);
	const auto grid = DSS::makeResultGrid(solution, Width, Height, 1, DSSRect{ 0, 0, Width, Height });
	std::mt19937 random{ 1 };
	std::uniform_real_distribution<double> value{ 1.0, 200.0 };
	Bitmap light, result;
	fill(light, Width, Height, [&](int, int) { return value(random); });
	REQUIRE(result.Init(Width, Height));
	REQUIRE(DSS::SkyResampler(grid, solution).resample(light, result));

	double worst = 0.0;
	for (int j = 0; j < Height; ++j)
		for (int i = 0; i < Width; ++i)
			worst = std::max(worst, std::abs(pixel(result, i, j) - pixel(light, i, j)));
	CHECK(worst < 0.01);
}

TEST_CASE("The mesh of the resampler is as accurate as the exact mapping", "[SkyResampler]")
{
	// The value of each pixel is its position, so that the result shows from where it was taken
	constexpr int Width = 1000, Height = 800;
	constexpr double Factor = 0.2;
	constexpr int GridWidth = 700, GridHeight = 600;
	const auto solution = distort(makeSolution(Width, Height, 20.0, 77.0, true, 210.05, 54.1), Width, Height, 4e-8);
	const auto grid = makeSolution(GridWidth, GridHeight, 19.0, -12.0);
	const DSS::SkyResampler resampler{ grid, solution };
	Bitmap lightX, lightY, resultX, resultY;
	fill(lightX, Width, Height, [](const int i, int) { return 1.0 + Factor * i; });
	fill(lightY, Width, Height, [](int, const int j) { return 1.0 + Factor * j; });
	REQUIRE(resultX.Init(GridWidth, GridHeight));
	REQUIRE(resultY.Init(GridWidth, GridHeight));
	REQUIRE(resampler.resample(lightX, resultX));
	REQUIRE(resampler.resample(lightY, resultY));

	double worst = 0.0;
	int nrCompared = 0, nrWrongCoverage = 0;
	for (int j = 0; j < GridHeight; ++j)
	{
		for (int i = 0; i < GridWidth; ++i)
		{
			const auto [ra, dec] = grid.pixelToWorld(i, j);
			const auto position = solution.worldToPixel(ra, dec);
			const auto [x, y] = position.value_or(std::tuple{ -1000.0, -1000.0 });
			const double inside = std::min({ x, y, Width - 1 - x, Height - 1 - y });
			const bool hasData = pixel(resultX, i, j) != 0.0;
			if ((inside > 0.1 && !hasData) || (inside < -0.1 && hasData))
				++nrWrongCoverage;
			// Next to the edge the interpolation has no pixels on one side, so the value isn't
			// exactly the position
			if (inside <= 1.1)
				continue;
			++nrCompared;
			worst = std::max(worst, std::hypot((pixel(resultX, i, j) - 1.0) / Factor - x, (pixel(resultY, i, j) - 1.0) / Factor - y));
		}
	}
	CHECK(nrWrongCoverage == 0);
	CHECK(nrCompared > 300000);
	CHECK(worst < 0.025);	// The mesh is allowed 0.02 at the points that it checks
}

TEST_CASE("Stars of different telescopes land on the same place of the grid", "[SkyResampler]")
{
	struct Setup
	{
		double scale;
		double rotation;
		bool mirrored;
		double distortion;
	};
	const auto setup = GENERATE(Setup{ 2.0, 0.0, false, 0.0 }, Setup{ 2.0, 125.0, true, 1e-8 }, Setup{ 0.9, 40.0, false, 1e-8 }, Setup{ 4.5, -70.0, true, 1e-7 });
	CAPTURE(setup.scale, setup.rotation, setup.mirrored, setup.distortion);
	constexpr int GridSize = 600;
	constexpr double GridScale = 2.0;
	constexpr double Seeing = 9.0;		// FWHM in arcseconds
	constexpr double Flux = 4000.0;		// On a light with the scale of the grid
	const auto grid = makeSolution(GridSize, GridSize, GridScale, 10.0);

	const int size = static_cast<int>(1.5 * GridSize * GridScale / setup.scale);
	auto solution = makeSolution(size, size, setup.scale, setup.rotation, setup.mirrored, 210.01, 54.01);
	if (setup.distortion > 0.0)
		solution = distort(solution, size, size, setup.distortion);

	struct Star
	{
		double gridX, gridY, x, y;
	};
	std::vector<Star> stars;
	for (const double gridX : { 60.3, 210.0, 299.5, 420.8, 540.6 })
	{
		for (const double gridY : { 55.5, 190.2, 300.0, 435.7, 544.1 })
		{
			const auto [ra, dec] = grid.pixelToWorld(gridX, gridY);
			const auto position = solution.worldToPixel(ra, dec);
			REQUIRE(position);
			stars.emplace_back(gridX, gridY, std::get<0>(*position), std::get<1>(*position));
		}
	}

	// The surface brightness of the sky is the same at every scale.  So find the value of each
	// pixel from its place on the grid, as distortion also changes the size of the stars.
	const double fwhm = Seeing / setup.scale;
	Bitmap light, result;
	fill(light, size, size, [](int, int) { return 10.0; });
	for (const Star& star : stars)
	{
		const int reach = static_cast<int>(std::ceil(3.0 * fwhm));
		for (int j = static_cast<int>(star.y) - reach; j <= static_cast<int>(star.y) + reach; ++j)
			for (int i = static_cast<int>(star.x) - reach; i <= static_cast<int>(star.x) + reach; ++i)
			{
				const auto [ra, dec] = solution.pixelToWorld(i, j);
				const auto position = grid.worldToPixel(ra, dec);
				REQUIRE(position);
				light.SetPixel(i, j, pixel(light, i, j)
					+ gaussian(Flux, Seeing / GridScale, std::get<0>(*position) - star.gridX, std::get<1>(*position) - star.gridY));
			}
	}
	REQUIRE(result.Init(GridSize, GridSize));
	REQUIRE(DSS::SkyResampler(grid, solution).resample(light, result));

	double worstPosition = 0.0, worstFlux = 0.0;
	for (const Star& star : stars)
	{
		const auto [x, y] = centroid(result, star.gridX, star.gridY, 14);
		worstPosition = std::max(worstPosition, std::hypot(x - star.gridX, y - star.gridY));
		const auto measured = DSS::measureStarFlux(result, star.gridX, star.gridY, 1.3 * Seeing / GridScale);
		REQUIRE(measured);
		worstFlux = std::max(worstFlux, std::abs(measured->flux[0] / Flux - 1.0));
	}
	CHECK(worstPosition < 0.05);
	CHECK(worstFlux < 0.02);
}

TEST_CASE("Resampling keeps stars sharp without dark rings around them", "[SkyResampler]")
{
	// Stars whose centres are at different places within a pixel, and a grid that is shifted
	// by a part of a pixel
	constexpr int Size = 400;
	constexpr double Sky = 10.0, Peak = 100.0, Fwhm = 3.0;
	const auto solution = makeSolution(Size, Size, 2.0, 0.0);
	auto grid = solution;
	grid.crpix1 += 0.37;
	grid.crpix2 -= 0.21;
	std::vector<std::pair<double, double>> centres;
	for (int j = 0; j < 9; ++j)
		for (int i = 0; i < 9; ++i)
			centres.emplace_back(40 * (i + 1) + i / 9.0, 40 * (j + 1) + j / 9.0);
	const double k = 4.0 * std::numbers::ln2 / (Fwhm * Fwhm);
	Bitmap light, result;
	fill(light, Size, Size, [&](const int x, const int y)
		{
			double value = Sky;
			for (const auto& [cx, cy] : centres)
				value += Peak * std::exp(-k * ((x - cx) * (x - cx) + (y - cy) * (y - cy)));
			return value;
		});
	REQUIRE(result.Init(Size, Size));
	REQUIRE(DSS::SkyResampler(grid, solution).resample(light, result));

	// Compared with the values that the star really has at those places
	double sum = 0.0, expected = 0.0;
	for (const auto& [cx, cy] : centres)
	{
		const double gridX = cx + 0.37, gridY = cy - 0.21;
		const int x = static_cast<int>(std::lround(gridX));
		const int y = static_cast<int>(std::lround(gridY));
		sum += pixel(result, x, y) - Sky;
		expected += Peak * std::exp(-k * ((x - gridX) * (x - gridX) + (y - gridY) * (y - gridY)));
	}
	CAPTURE(sum / expected);
	CHECK(sum / expected > 0.94);	// Bilinear interpolation gives about 0.91
	CHECK(sum / expected < 1.01);

	double darkest = Sky;
	for (int y = 2; y < Size - 2; ++y)
		for (int x = 2; x < Size - 2; ++x)
			darkest = std::min(darkest, pixel(result, x, y));
	CHECK(darkest > Sky - 0.001);
}

TEST_CASE("A flat light stays flat, and is 0 only outside of it", "[SkyResampler]")
{
	constexpr int Width = 300, Height = 200, GridSize = 500;
	const double scale = GENERATE(0.7, 2.0, 5.0);
	CAPTURE(scale);
	const auto solution = makeSolution(Width, Height, scale, 30.0);
	const auto grid = makeSolution(GridSize, GridSize, 2.0, 0.0);
	Bitmap light, result;
	fill(light, Width, Height, [](int, int) { return 37.5; });
	fill(result, GridSize, GridSize, [](int, int) { return 99.0; });	// Must all be overwritten
	REQUIRE(DSS::SkyResampler(grid, solution).resample(light, result));

	int nrWrong = 0, nrWithData = 0;
	for (int j = 0; j < GridSize; ++j)
	{
		for (int i = 0; i < GridSize; ++i)
		{
			const double value = pixel(result, i, j);
			if (value != 0.0)
			{
				++nrWithData;
				if (std::abs(value - 37.5) > 1e-4)
					++nrWrong;
			}
		}
	}
	CHECK(nrWrong == 0);
	if (scale < 5.0)	// Otherwise it covers all of the grid
		CHECK(nrWithData == Catch::Approx(Width * Height * scale * scale / 4.0).epsilon(0.03));
}

TEST_CASE("A finer light is averaged, and not just sampled", "[SkyResampler]")
{
	constexpr int Size = 900, GridSize = 280;
	const auto solution = makeSolution(Size, Size, 1.0, 0.0);
	const auto grid = makeSolution(GridSize, GridSize, 3.0, 0.0);
	std::mt19937 random{ 7 };
	std::normal_distribution<double> noise{ 100.0, 9.0 };
	Bitmap light, result;
	fill(light, Size, Size, [&](int, int) { return noise(random); });
	REQUIRE(result.Init(GridSize, GridSize));
	REQUIRE(DSS::SkyResampler(grid, solution).resample(light, result));

	double sum = 0.0, squares = 0.0;
	for (int j = 0; j < GridSize; ++j)
	{
		for (int i = 0; i < GridSize; ++i)
		{
			const double value = pixel(result, i, j) - 100.0;
			sum += value;
			squares += value * value;
		}
	}
	constexpr double Count = GridSize * GridSize;
	CHECK(std::abs(sum / Count) < 0.1);
	// The average of nine pixels has a third of their noise
	CHECK(std::sqrt(squares / Count) < 3.2);
}

TEST_CASE("Super-pixel lights are half the size, and their margin isn't used", "[SkyResampler]")
{
	constexpr int Width = 400, Height = 300;	// Of the image file
	const auto solution = makeSolution(Width, Height, 1.0, 0.0);
	const auto grid = DSS::makeResultGrid(solution, Width, Height, 1, DSSRect{ 0, 0, Width, Height });
	Bitmap light, result;
	fill(light, Width / 2, Height / 2, [](const int i, int) { return 1.0 + i; });
	REQUIRE(result.Init(Width, Height));
	REQUIRE(DSS::SkyResampler(grid, solution, 2, 1).resample(light, result));

	// File pixels 2i and 2i + 1 are in pixel i of the bitmap, whose centre is at 2i + 0.5
	CHECK(pixel(result, 200, 150) == Catch::Approx(1.0 + 99.75).margin(0.03));
	CHECK(pixel(result, 201, 150) == Catch::Approx(1.0 + 100.25).margin(0.03));
	// The first usable pixel is 1, with its centre at 2.5
	CHECK(pixel(result, 2, 150) == 0.0);
	CHECK(pixel(result, 3, 150) > 0.0);
	CHECK(pixel(result, 396, 150) > 0.0);
	CHECK(pixel(result, 397, 150) == 0.0);
	CHECK(pixel(result, 200, 2) == 0.0);
	CHECK(pixel(result, 200, 3) > 0.0);
}

TEST_CASE("Black pixels of a light aren't taken for missing ones", "[SkyResampler]")
{
	constexpr int Size = 64;
	const auto solution = makeSolution(Size, Size, 2.0, 0.0);
	const DSS::SkyResampler resampler{ solution, solution };
	C96BitFloatColorBitmap light, result;
	REQUIRE(light.Init(Size, Size));
	REQUIRE(result.Init(Size, Size));
	for (int j = 0; j < Size; ++j)
		for (int i = 0; i < Size; ++i)
			light.SetPixel(i, j, 50.0, 0.0, 120.0);
	REQUIRE(resampler.resample(light, result));

	double red, green, blue;
	const size_t middle = 30;
	result.GetPixel(middle, middle, red, green, blue);
	CHECK(red == Catch::Approx(50.0));
	CHECK(green > 0.0);
	CHECK(green < 0.001);
	CHECK(blue == Catch::Approx(120.0));

	// A grey light is the same in all three colours of a colour result
	Bitmap grey;
	fill(grey, Size, Size, [](int, int) { return 42.0; });
	REQUIRE(resampler.resample(grey, result));
	result.GetPixel(middle, middle, red, green, blue);
	CHECK(red == Catch::Approx(42.0));
	CHECK(green == Catch::Approx(42.0));
	CHECK(blue == Catch::Approx(42.0));

	CHECK_FALSE(resampler.resample(light, grey));
	CHECK_FALSE(DSS::SkyResampler(solution, {}).resample(light, result));
}

TEST_CASE("Lights of every type of bitmap are resampled in the same way", "[SkyResampler]")
{
	constexpr int Size = 100;
	const auto solution = makeSolution(Size, Size, 2.0, 10.0);
	const DSS::SkyResampler resampler{ makeSolution(Size, Size, 1.7, 0.0), solution };
	const auto compare = [&]<typename... Light>(Light... lights)
	{
		std::vector<C96BitFloatColorBitmap> results(sizeof...(lights));
		size_t index = 0;
		const auto run = [&](auto& light)
		{
			REQUIRE(light.Init(Size, Size));
			for (int j = 0; j < Size; ++j)
				for (int i = 0; i < Size; ++i)
					light.SetPixel(static_cast<size_t>(i), static_cast<size_t>(j), 10.0 + i, 20.0 + j, 200.0 - i);
			REQUIRE(results[index].Init(Size, Size));
			REQUIRE(resampler.resample(light, results[index]));
			++index;
		};
		(run(lights), ...);
		for (size_t n = 1; n < results.size(); ++n)
		{
			double worst = 0.0;
			for (size_t j = 0; j < Size; ++j)
			{
				for (size_t i = 0; i < Size; ++i)
				{
					std::array<double, 3> a, b;
					results[0].GetPixel(i, j, a[0], a[1], a[2]);
					results[n].GetPixel(i, j, b[0], b[1], b[2]);
					for (size_t c = 0; c < 3; ++c)
						worst = std::max(worst, std::abs(a[c] - b[c]));
				}
			}
			CAPTURE(n);
			CHECK(worst < 0.001);
		}
		double red, green, blue;
		const size_t middle = Size / 2;
		results[0].GetPixel(middle, middle, red, green, blue);
		CHECK(blue > green);
		CHECK(green > red);
	};
	// 32-bit integers are read with GetPixel(), and the others directly
	compare(CColorBitmapT<std::uint32_t>{}, CColorBitmapT<std::uint16_t>{}, C96BitFloatColorBitmap{});
}

TEST_CASE("Distortion terms don't bring a light back far outside of it", "[SkyResampler]")
{
	// A small light with strong barrel distortion in a wide field
	constexpr int Size = 300, GridSize = 600;
	const auto solution = distort(makeSolution(Size, Size, 2.0, 15.0), Size, Size, -1.5e-6);
	const auto grid = makeSolution(GridSize, GridSize, 20.0, 0.0);
	Bitmap light, result;
	fill(light, Size, Size, [](int, int) { return 80.0; });
	REQUIRE(result.Init(GridSize, GridSize));
	REQUIRE(DSS::SkyResampler(grid, solution).resample(light, result));

	int nrWithData = 0, nrFarAway = 0;
	for (int j = 0; j < GridSize; ++j)
	{
		for (int i = 0; i < GridSize; ++i)
		{
			if (pixel(result, i, j) == 0.0)
				continue;
			++nrWithData;
			if (std::hypot(i - 299.5, j - 299.5) > 24.0)
				++nrFarAway;
		}
	}
	CHECK(nrWithData > 650);
	CHECK(nrWithData < 950);
	CHECK(nrFarAway == 0);
}
