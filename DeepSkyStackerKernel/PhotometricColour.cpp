#include "pch.h"
/****************************************************************************
**
** Copyright (C) 2026 David C. Partridge
**
** BSD License Usage
** You may use this file under the terms of the BSD license as follows:
**
** "Redistribution and use in source and binary forms, with or without
** modification, are permitted provided that the following conditions are
** met:
**   * Redistributions of source code must retain the above copyright
**     notice, this list of conditions and the following disclaimer.
**   * Redistributions in binary form must reproduce the above copyright
**     notice, this list of conditions and the following disclaimer in
**     the documentation and/or other materials provided with the
**     distribution.
**   * Neither the name of DeepSkyStacker nor the names of its
**     contributors may be used to endorse or promote products derived
**     from this software without specific prior written permission.
**
**
** THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
** "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
** LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
** A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
** OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
** SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
** LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
** DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
** THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
** (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
** OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE."
**
**
****************************************************************************/
#include <algorithm>
#include <bit>
#include <cmath>
#include <fstream>
#include <numbers>
#include <numeric>
#include <optional>
#include <stdexcept>
#include "Multitask.h"
#include "PhotometricColour.h"
#include "RobustStatistics.h"
#include "StackedBitmap.h"
#include "ztrace.h"

namespace
{
	using DSS::CatalogueStar;
	using DSS::StackedBitmap;

	constexpr double Degree = std::numbers::pi / 180.0;

	//
	// The catalogue file
	//
	static_assert(std::endian::native == std::endian::little, "The star colour file is little endian");

	constexpr std::array<char, 8> Magic{ 'D', 'S', 'S', 'G', 'A', 'I', 'A', '4' };
	constexpr int CellsRa = 360;
	constexpr int CellsDec = 180;
	constexpr size_t NrCells = static_cast<size_t>(CellsRa) * CellsDec;
	constexpr double PositionScale = 65536.0;	// Units per degree: about 0.05 arc seconds
	constexpr double Thousandth = 0.001;		// The unit of the magnitude and the colour

	struct Record
	{
		std::uint16_t ra;
		std::uint16_t dec;
		std::uint16_t magnitude;
		std::int16_t colour;
	};
	static_assert(sizeof(Record) == 8);

	// Open the file, and read the numbers of the first stars of the cells.  The stars themselves follow.
	std::vector<std::uint32_t> openCatalogue(std::ifstream& stream, const std::filesystem::path& file)
	{
		stream.open(file, std::ios::binary);
		std::array<char, Magic.size()> magic{};
		std::vector<std::uint32_t> first(NrCells + 1);
		stream.read(magic.data(), magic.size());
		stream.read(reinterpret_cast<char*>(first.data()), static_cast<std::streamsize>(first.size() * sizeof(first[0])));
		if (!stream || magic != Magic || !std::ranges::is_sorted(first)
			|| std::filesystem::file_size(file) != Magic.size() + first.size() * sizeof(first[0]) + first.back() * sizeof(Record))
			throw std::runtime_error{ "The file of star colours is missing or damaged" };
		return first;
	}

	size_t cellIndex(const int ra, const int dec)
	{
		return static_cast<size_t>(dec) * CellsRa + static_cast<size_t>(ra);
	}

	double separation(const double ra1, const double dec1, const double ra2, const double dec2)
	{
		// The haversine formula, which is accurate for small angles
		const double sinDec = std::sin(0.5 * (dec2 - dec1) * Degree);
		const double sinRa = std::sin(0.5 * (ra2 - ra1) * Degree);
		const double h = sinDec * sinDec + std::cos(dec1 * Degree) * std::cos(dec2 * Degree) * sinRa * sinRa;
		return 2.0 * std::asin(std::sqrt(std::clamp(h, 0.0, 1.0))) / Degree;
	}

	// The position of a star in the image, including the distortion of the optics if that is known
	std::optional<std::pair<double, double>> toPixel(const DSS::TanSipSolution& solution, const double ra, const double dec)
	{
		const auto linear = solution.linear.worldToPixel(ra, dec);
		if (!linear)
			return std::nullopt;
		const auto [x, y] = *linear;
		const double u = x - solution.linear.crpix1;
		const double v = y - solution.linear.crpix2;
		double dx = 0.0;
		double dy = 0.0;
		for (const DSS::SipTerm& term : solution.inverse)
		{
			const double factor = std::pow(u, term.p) * std::pow(v, term.q);
			dx += term.a * factor;
			dy += term.b * factor;
		}
		return std::pair{ x + dx, y + dy };
	}

	struct Position
	{
		double x;
		double y;
		const CatalogueStar* star;
	};

	struct MeasuredStar
	{
		double colour;
		double red;		// Logarithms of the ratio to green
		double blue;
	};

	class Photometer
	{
	public:
		explicit Photometer(const StackedBitmap& bitmap) :
			width{ bitmap.GetWidth() },
			height{ bitmap.GetHeight() },
			planes{ bitmap.getRedPixels().data(), bitmap.getGreenPixels().data(), bitmap.getBluePixels().data() }
		{
			//
			// The brightest pixels are those of saturated stars, but after stacking they aren't always at full
			// scale.  Well below them the camera is certain to have been linear.
			//
			constexpr float Safe = 0.7f;
			const size_t count = static_cast<size_t>(width) * static_cast<size_t>(height);
			for (size_t channel = 0; channel < 3; ++channel)
				limit[channel] = Safe * std::min(1.0f, *std::max_element(planes[channel], planes[channel] + count));
		}

		// The radius that contains half the light of a star, or nothing if it can't be measured
		std::optional<double> halfLightRadius(const Position& position) const
		{
			constexpr int Radius = 15;
			const auto star = find(position, Radius);
			if (!star)
				return std::nullopt;
			std::vector<std::pair<double, double>> light;	// Distance, and brightness above the sky
			forEachPixel(star->first, star->second, Radius, [&](const double distance, const size_t pixel)
				{ light.emplace_back(distance, planes[1][pixel]); });
			const auto sky = skyAround(star->first, star->second, Radius, Radius + 6.0);
			std::ranges::sort(light);
			double total = 0.0;
			for (auto& [distance, value] : light)
				total += value -= sky[1];
			double sum = 0.0;
			for (const auto& [distance, value] : light)
			{
				sum += value;
				if (sum >= 0.5 * total)
					return total > 0.0 ? std::optional{ distance } : std::nullopt;
			}
			return std::nullopt;
		}

		std::optional<MeasuredStar> measure(const Position& position, const double radius) const
		{
			const auto star = find(position, radius);
			if (!star)
				return std::nullopt;
			const auto sky = skyAround(star->first, star->second, 1.5 * radius, 2.2 * radius);
			std::array<double, 3> light{};
			forEachPixel(star->first, star->second, radius, [&](double, const size_t pixel)
				{
					for (size_t channel = 0; channel < 3; ++channel)
						light[channel] += planes[channel][pixel] - sky[channel];
				});
			if (std::ranges::min(light) <= 0.0)
				return std::nullopt;
			return MeasuredStar{ position.star->colour, std::log(light[0] / light[1]), std::log(light[2] / light[1]) };
		}

		// The distance to the edges that is needed to measure a star
		static double margin(const double radius) { return 2.2 * radius + 6.0; }

	private:
		// Calls function(distance, pixel) for each pixel whose centre is within the radius
		template <class Function>
		void forEachPixel(const double x, const double y, const double radius, Function&& function) const
		{
			const int left = std::max(0, static_cast<int>(std::ceil(x - radius)));
			const int right = std::min(width - 1, static_cast<int>(std::floor(x + radius)));
			const int top = std::max(0, static_cast<int>(std::ceil(y - radius)));
			const int bottom = std::min(height - 1, static_cast<int>(std::floor(y + radius)));
			for (int row = top; row <= bottom; ++row)
			{
				for (int column = left; column <= right; ++column)
				{
					const double distance = std::hypot(column - x, row - y);
					if (distance <= radius)
						function(distance, static_cast<size_t>(row) * static_cast<size_t>(width) + static_cast<size_t>(column));
				}
			}
		}

		std::array<double, 3> skyAround(const double x, const double y, const double inner, const double outer) const
		{
			std::array<std::vector<float>, 3> values;
			forEachPixel(x, y, outer, [&](const double distance, const size_t pixel)
				{
					if (distance < inner)
						return;
					for (size_t channel = 0; channel < 3; ++channel)
						values[channel].push_back(planes[channel][pixel]);
				});
			return { DSS::median(values[0]), DSS::median(values[1]), DSS::median(values[2]) };
		}

		// The exact position of the star, or nothing if it isn't there, is too faint, or is too bright
		std::optional<std::pair<double, double>> find(const Position& position, const double radius) const
		{
			constexpr double MinimumPeak = 8.0;		// In units of the noise
			const double maximumOffset = std::max(3.0, 0.5 * radius);

			std::vector<float> values;
			forEachPixel(position.x, position.y, margin(radius), [&](double, const size_t pixel)
				{ values.push_back(planes[1][pixel]); });
			const double sky = DSS::median(values);
			const double noise = DSS::MadToSigma * DSS::medianAbsoluteDeviation(std::move(values), sky);

			double x = 0.0;
			double y = 0.0;
			double sum = 0.0;
			double peak = 0.0;
			bool bright = false;
			forEachPixel(position.x, position.y, radius, [&](double, const size_t pixel)
				{
					for (size_t channel = 0; channel < 3; ++channel)
						bright = bright || planes[channel][pixel] > limit[channel];
					const double value = planes[1][pixel] - sky;
					peak = std::max(peak, value);
					if (value < 3.0 * noise || value <= 0.0)
						return;
					x += value * static_cast<double>(pixel % static_cast<size_t>(width));
					y += value * static_cast<double>(pixel / static_cast<size_t>(width));
					sum += value;
				});
			if (bright || sum <= 0.0 || peak < MinimumPeak * noise)
				return std::nullopt;
			x /= sum;
			y /= sum;
			if (std::hypot(x - position.x, y - position.y) > maximumOffset)
				return std::nullopt;
			return std::pair{ x, y };
		}

		int width;
		int height;
		std::array<const float*, 3> planes;
		std::array<float, 3> limit{};
	};

	double medianOf(const std::vector<double>& values)
	{
		std::vector<float> copy(values.size());
		std::ranges::transform(values, copy.begin(), [](const double value) { return static_cast<float>(value); });
		return DSS::median(copy);
	}

	struct Line
	{
		double slope{ 0.0 };
		double value{ 0.0 };	// At the colour of the reference
		double at(const double x) const { return value + slope * x; }
	};

	// A first estimate that a few wrong stars can't spoil: the median of the slopes between pairs of stars
	template <class Value>
	Line robustLine(const std::vector<MeasuredStar>& stars, const double reference, Value&& value)
	{
		constexpr double MinimumDifference = 0.1;
		constexpr size_t MaxStars = 300;	// The brightest are first
		const size_t count = std::min(stars.size(), MaxStars);
		std::vector<double> slopes;
		for (size_t i = 0; i < count; ++i)
		{
			for (size_t j = i + 1; j < count; ++j)
			{
				const double difference = stars[j].colour - stars[i].colour;
				if (std::abs(difference) >= MinimumDifference)
					slopes.push_back((value(stars[j]) - value(stars[i])) / difference);
			}
		}
		Line line{ medianOf(slopes), 0.0 };
		std::vector<double> values;
		for (const MeasuredStar& star : stars)
			values.push_back(value(star) - line.slope * (star.colour - reference));
		line.value = medianOf(values);
		return line;
	}

	template <class Value>
	Line leastSquaresLine(const std::vector<MeasuredStar>& stars, const double reference, Value&& value)
	{
		const double n = static_cast<double>(stars.size());
		double sumX = 0, sumY = 0, sumXX = 0, sumXY = 0;
		for (const MeasuredStar& star : stars)
		{
			const double x = star.colour - reference;
			const double y = value(star);
			sumX += x;
			sumY += y;
			sumXX += x * x;
			sumXY += x * y;
		}
		const double determinant = n * sumXX - sumX * sumX;
		if (determinant <= 1.0e-9 * n * n)
			return { 0.0, sumY / n };
		const double slope = (n * sumXY - sumX * sumY) / determinant;
		return { slope, (sumY - slope * sumX) / n };
	}
}

namespace DSS
{
	std::filesystem::path StarColours::defaultFile()
	{
#if defined(Q_OS_WIN)
		const QDir shared{ QDir::fromNativeSeparators(qEnvironmentVariable("ProgramData", "C:/ProgramData")) };
#elif defined(Q_OS_MACOS)
		const QDir shared{ QStringLiteral("/Library/Application Support") };
#else
		const QDir shared{ QStringLiteral("/usr/local/share") };
#endif
		return std::filesystem::path{ shared.filePath(QStringLiteral("DeepSkyStacker/GaiaStarColours.dat")).toStdU16String() };
	}

	bool StarColours::isUsable(const std::filesystem::path& file)
	{
		try
		{
			std::ifstream stream;
			openCatalogue(stream, file);
			return true;
		}
		catch (const std::runtime_error&)
		{
			return false;
		}
	}

	std::vector<CatalogueStar> StarColours::read(const std::filesystem::path& file, const double ra, const double dec, const double radius)
	{
		std::ifstream stream;
		const std::vector<std::uint32_t> first = openCatalogue(stream, file);
		const std::streamoff start = stream.tellg();

		// The range of RA gets larger towards the poles, and is everything if one is in the area
		double halfWidth = 180.0;
		if (std::abs(dec) + radius < 89.9)
			halfWidth = std::min(180.0, std::asin(std::min(1.0, std::sin(std::min(radius, 90.0) * Degree) / std::cos(dec * Degree))) / Degree);
		const int firstRa = static_cast<int>(std::floor(ra - halfWidth));
		const int lastRa = std::min(firstRa + CellsRa - 1, static_cast<int>(std::floor(ra + halfWidth)));
		const int firstDec = std::clamp(static_cast<int>(std::floor(dec - radius + 90.0)), 0, CellsDec - 1);
		const int lastDec = std::clamp(static_cast<int>(std::floor(dec + radius + 90.0)), 0, CellsDec - 1);

		std::vector<CatalogueStar> result;
		std::vector<Record> records;
		for (int cellDec = firstDec; cellDec <= lastDec; ++cellDec)
		{
			for (int column = firstRa; column <= lastRa; ++column)
			{
				const int cellRa = ((column % CellsRa) + CellsRa) % CellsRa;
				const size_t cell = cellIndex(cellRa, cellDec);
				records.resize(first[cell + 1] - first[cell]);
				if (records.empty())
					continue;
				stream.seekg(start + static_cast<std::streamoff>(first[cell]) * static_cast<std::streamoff>(sizeof(Record)));
				stream.read(reinterpret_cast<char*>(records.data()), static_cast<std::streamsize>(records.size() * sizeof(Record)));
				if (!stream)
					throw std::runtime_error{ "The file of star colours is damaged" };
				for (const Record& record : records)
				{
					const CatalogueStar star{ cellRa + record.ra / PositionScale, cellDec - 90.0 + record.dec / PositionScale,
						record.magnitude * Thousandth, record.colour * Thousandth };
					if (separation(ra, dec, star.ra, star.dec) <= radius)
						result.push_back(star);
				}
			}
		}
		std::ranges::sort(result, {}, &CatalogueStar::magnitude);
		return result;
	}

	void StarColours::write(const std::filesystem::path& file, const std::vector<CatalogueStar>& stars)
	{
		const auto units = [](const double value, const double scale, const double low, const double high)
			{ return std::clamp(std::round(value * scale), low, high); };

		std::vector<std::vector<Record>> cells(NrCells);
		for (const CatalogueStar& star : stars)
		{
			const double ra = star.ra - 360.0 * std::floor(star.ra / 360.0);
			const double dec = star.dec + 90.0;
			const int cellRa = std::clamp(static_cast<int>(ra), 0, CellsRa - 1);
			const int cellDec = std::clamp(static_cast<int>(dec), 0, CellsDec - 1);
			cells[cellIndex(cellRa, cellDec)].push_back(Record{
				static_cast<std::uint16_t>(units(ra - cellRa, PositionScale, 0.0, 65535.0)),
				static_cast<std::uint16_t>(units(dec - cellDec, PositionScale, 0.0, 65535.0)),
				static_cast<std::uint16_t>(units(star.magnitude, 1.0 / Thousandth, 0.0, 65535.0)),
				static_cast<std::int16_t>(units(star.colour, 1.0 / Thousandth, -32768.0, 32767.0)) });
		}

		std::vector<std::uint32_t> first(1, 0);
		for (const auto& cell : cells)
			first.push_back(first.back() + static_cast<std::uint32_t>(cell.size()));

		std::ofstream stream{ file, std::ios::binary };
		stream.write(Magic.data(), Magic.size());
		stream.write(reinterpret_cast<const char*>(first.data()), static_cast<std::streamsize>(first.size() * sizeof(first[0])));
		for (const auto& cell : cells)
			stream.write(reinterpret_cast<const char*>(cell.data()), static_cast<std::streamsize>(cell.size() * sizeof(Record)));
		stream.close();
		if (!stream)
			throw std::runtime_error{ "The file of star colours can't be written" };
	}

	SkyArea skyArea(const TanSipSolution& solution, const int width, const int height)
	{
		SkyArea area;
		std::tie(area.ra, area.dec) = solution.linear.pixelToWorld(0.5 * width, 0.5 * height);
		for (const double x : { 0.0, static_cast<double>(width) })
		{
			for (const double y : { 0.0, static_cast<double>(height) })
			{
				const auto [ra, dec] = solution.linear.pixelToWorld(x, y);
				area.radius = std::max(area.radius, separation(area.ra, area.dec, ra, dec));
			}
		}
		return area;
	}

	ColourCalibration calibrateColour(const StackedBitmap& bitmap, const TanSipSolution& solution, const std::vector<CatalogueStar>& catalogue)
	{
		ZFUNCTRACE_RUNTIME();
		// The colour of the Sun in the Gaia system, which is the reference for white.  It is 0.818 in
		// DR3, and stars of that colour are 0.007 redder in DR4.
		constexpr double Sun = 0.825;
		// Between these the logarithms of the ratios are nearly proportional to the colour
		constexpr double Bluest = 0.4;
		constexpr double Reddest = 1.6;
		constexpr size_t MaxStars = 1000;
		constexpr size_t StarsForSize = 40;
		constexpr size_t MinimumStars = 10;
		constexpr double Kappa = 2.5;
		constexpr int MaxRounds = 20;
		constexpr double MaximumError = 0.03;	// Of the gains

		ColourCalibration result;
		const int width = bitmap.GetWidth();
		const int height = bitmap.GetHeight();
		if (bitmap.isMonochrome() || width <= 0 || height <= 0 || !solution.linear.ok)
			return result;

		std::vector<Position> positions;
		for (const CatalogueStar& star : catalogue)
		{
			const auto pixel = toPixel(solution, star.ra, star.dec);
			if (pixel && pixel->first >= 0.0 && pixel->second >= 0.0 && pixel->first < width && pixel->second < height)
				positions.push_back({ pixel->first, pixel->second, &star });
		}
		std::ranges::sort(positions, {}, [](const Position& position) { return position.star->magnitude; });

		// Stars with a neighbour that isn't much fainter can't be measured separately
		const auto isolated = [&positions](const Position& position, const double distance)
		{
			constexpr double MagnitudeDifference = 3.0;
			return std::ranges::none_of(positions, [&](const Position& other)
				{
					return other.star != position.star && other.star->magnitude < position.star->magnitude + MagnitudeDifference
						&& std::abs(other.x - position.x) < distance && std::abs(other.y - position.y) < distance;
				});
		};
		const auto farFromEdge = [&](const Position& position, const double margin)
		{
			return position.x > margin && position.y > margin && position.x < width - margin && position.y < height - margin;
		};

		const Photometer photometer{ bitmap };

		// The size of the stars decides how large an area to measure
		std::vector<double> radii;
		for (const Position& position : positions)
		{
			constexpr double Distance = 30.0;
			if (radii.size() >= StarsForSize)
				break;
			if (!farFromEdge(position, Distance) || !isolated(position, Distance))
				continue;
			if (const auto radius = photometer.halfLightRadius(position))
				radii.push_back(*radius);
		}
		if (radii.empty())
			return result;
		// For a Gaussian profile 2.5 half light radii contain 99% of the light
		const double radius = std::clamp(2.5 * medianOf(radii), 3.0, 25.0);

		std::vector<std::optional<MeasuredStar>> measured(std::min(positions.size(), 5 * MaxStars));
		[[maybe_unused]] const int nrProcessors = Multitask::GetNrProcessors();
#pragma omp parallel for schedule(dynamic, 16) if (nrProcessors > 1)
		for (std::int64_t i = 0; i < static_cast<std::int64_t>(measured.size()); ++i)
		{
			const Position& position = positions[static_cast<size_t>(i)];
			if (position.star->colour >= Bluest && position.star->colour <= Reddest
				&& farFromEdge(position, Photometer::margin(radius)) && isolated(position, 2.0 * radius))
				measured[static_cast<size_t>(i)] = photometer.measure(position, radius);
		}
		std::vector<MeasuredStar> stars;
		for (const auto& star : measured)
		{
			if (star && stars.size() < MaxStars)
				stars.push_back(*star);
		}
		result.starsMeasured = static_cast<int>(stars.size());
		ZTRACE_RUNTIME("Photometric colour: %zu catalogue stars in the image, %zu measured, radius %.1f pixels",
			positions.size(), stars.size(), radius);
		if (stars.size() < MinimumStars)
			return result;

		const auto redOf = [](const MeasuredStar& star) { return star.red; };
		const auto blueOf = [](const MeasuredStar& star) { return star.blue; };
		Line red = robustLine(stars, Sun, redOf);
		Line blue = robustLine(stars, Sun, blueOf);

		// Leave out the stars that don't fit, such as variable and double stars, until nothing changes
		std::vector<MeasuredStar> used;
		double redScatter = 0.0;
		double blueScatter = 0.0;
		for (int round = 0; round < MaxRounds; ++round)
		{
			const std::vector<MeasuredStar>& basis = used.empty() ? stars : used;
			std::vector<double> redErrors;
			std::vector<double> blueErrors;
			for (const MeasuredStar& star : basis)
			{
				redErrors.push_back(std::abs(star.red - red.at(star.colour - Sun)));
				blueErrors.push_back(std::abs(star.blue - blue.at(star.colour - Sun)));
			}
			// Not zero, so that a perfect fit doesn't reject stars because of rounding errors
			redScatter = std::max(1.0e-4, MadToSigma * medianOf(redErrors));
			blueScatter = std::max(1.0e-4, MadToSigma * medianOf(blueErrors));

			std::vector<MeasuredStar> accepted;
			std::ranges::copy_if(stars, std::back_inserter(accepted), [&](const MeasuredStar& star)
				{
					return std::abs(star.red - red.at(star.colour - Sun)) <= Kappa * redScatter
						&& std::abs(star.blue - blue.at(star.colour - Sun)) <= Kappa * blueScatter;
				});
			if (accepted.size() < MinimumStars)
				return result;
			const bool unchanged = accepted.size() == used.size();
			used = std::move(accepted);
			red = leastSquaresLine(used, Sun, redOf);
			blue = leastSquaresLine(used, Sun, blueOf);
			if (unchanged)
				break;
		}
		result.starsUsed = static_cast<int>(used.size());
		result.scatter = std::max(redScatter, blueScatter);

		// The error of the line at the reference: larger if the stars all have quite different colours
		const double n = static_cast<double>(used.size());
		const double mean = std::accumulate(used.begin(), used.end(), 0.0, [](const double sum, const MeasuredStar& star) { return sum + star.colour; }) / n;
		const double spread = std::accumulate(used.begin(), used.end(), 0.0, [mean](const double sum, const MeasuredStar& star)
			{ return sum + (star.colour - mean) * (star.colour - mean); });
		const double error = result.scatter * std::sqrt(1.0 / n + (Sun - mean) * (Sun - mean) / std::max(spread, 1.0e-9));
		ZTRACE_RUNTIME("Photometric colour: %zu stars used, R/G %.4f B/G %.4f, slopes %.3f %.3f, scatter %.4f %.4f, error %.4f",
			used.size(), std::exp(red.value), std::exp(blue.value), red.slope, blue.slope, redScatter, blueScatter, error);
		if (error > MaximumError)
			return result;

		result.gains = { std::exp(-red.value), 1.0, std::exp(-blue.value) };
		// If a gain was below 1, saturated stars would become coloured
		const double lowest = std::ranges::min(result.gains);
		for (double& gain : result.gains)
			gain /= lowest;
		result.ok = true;
		return result;
	}

	void StackedBitmap::applyColourGains(const std::array<double, 3>& gains)
	{
		ZFUNCTRACE_RUNTIME();
		constexpr int CellsAcross = 32;
		constexpr int SamplesAcross = 24;
		constexpr double DarkestPart = 0.25;

		if (m_bMonochrome || m_lWidth <= 0 || m_lHeight <= 0)
			return;
		const std::array<float*, 3> planes{ m_vRedPlane.data(), m_vGreenPlane.data(), m_vBluePlane.data() };
		const auto isEmpty = [&planes](const size_t pixel)
			{ return planes[0][pixel] <= 0.0f && planes[1][pixel] <= 0.0f && planes[2][pixel] <= 0.0f; };

		//
		// The gains are for the light received.  An MTF stretch multiplies value / (1 - value) by a constant, apart
		// from the black point.  So for a stretched image the gains are applied to that, which is nearly
		// right for other stretches as well, and never makes anything brighter than white.
		//
		const bool stretched = !linear_;
		const auto toLight = [stretched](const double value)
		{
			constexpr double Brightest = 1.0 - 1.0e-6;
			return stretched ? std::min(value, Brightest) / (1.0 - std::min(value, Brightest)) : value;
		};
		const auto fromLight = [stretched](const double light)
			{ return stretched ? std::max(light, 0.0) / (1.0 + std::max(light, 0.0)) : light; };

		//
		// The gains are for light from stars, so must be applied to what is above the sky.  The colour of the sky is
		// measured in the darkest parts of the image: the median of all of it could be that of a nebula.
		//
		std::vector<std::array<double, 3>> levels;
		const int columns = std::min(CellsAcross, m_lWidth);
		const int rows = std::min(CellsAcross, m_lHeight);
		for (int row = 0; row < rows; ++row)
		{
			for (int column = 0; column < columns; ++column)
			{
				const int left = m_lWidth * column / columns;
				const int right = m_lWidth * (column + 1) / columns;
				const int top = m_lHeight * row / rows;
				const int bottom = m_lHeight * (row + 1) / rows;
				std::array<std::vector<float>, 3> values;
				size_t nrPixels = 0;
				for (int y = top; y < bottom; y += std::max(1, (bottom - top) / SamplesAcross))
				{
					for (int x = left; x < right; x += std::max(1, (right - left) / SamplesAcross))
					{
						const size_t pixel = static_cast<size_t>(y) * static_cast<size_t>(m_lWidth) + static_cast<size_t>(x);
						++nrPixels;
						if (isEmpty(pixel))
							continue;
						for (size_t channel = 0; channel < 3; ++channel)
							values[channel].push_back(planes[channel][pixel]);
					}
				}
				if (10 * values[0].size() >= 9 * nrPixels)
					levels.push_back({ median(values[0]), median(values[1]), median(values[2]) });
			}
		}
		if (levels.empty())
			return;
		std::ranges::sort(levels, {}, [](const std::array<double, 3>& level) { return level[0] + level[1] + level[2]; });
		levels.resize(std::max<size_t>(1, static_cast<size_t>(DarkestPart * static_cast<double>(levels.size()))));
		std::array<double, 3> sky{};
		for (size_t channel = 0; channel < 3; ++channel)
		{
			std::vector<double> values(levels.size());
			std::ranges::transform(levels, values.begin(), [channel](const std::array<double, 3>& level) { return level[channel]; });
			sky[channel] = toLight(medianOf(values));
		}

		// The same level for all channels, which makes the sky neutral.  This is the lowest one with which nothing
		// can become negative.
		const double newSky = std::max({ gains[0] * sky[0], gains[1] * sky[1], gains[2] * sky[2] });

		[[maybe_unused]] const int nrProcessors = Multitask::GetNrProcessors();
#pragma omp parallel for schedule(static) if (nrProcessors > 1)
		for (int y = 0; y < m_lHeight; ++y)
		{
			const size_t firstPixel = static_cast<size_t>(y) * static_cast<size_t>(m_lWidth);
			for (size_t pixel = firstPixel; pixel < firstPixel + static_cast<size_t>(m_lWidth); ++pixel)
			{
				// Leave alone the parts without any image
				if (isEmpty(pixel))
					continue;
				for (size_t channel = 0; channel < 3; ++channel)
				{
					float& value = planes[channel][pixel];
					value = static_cast<float>(std::clamp(fromLight(newSky + gains[channel] * (toLight(value) - sky[channel])), 0.0, 1.0));
				}
			}
		}
		if (stretched)
			stretchedColourCorrected_ = true;
	}
}
