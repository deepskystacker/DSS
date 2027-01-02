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
#include "pch.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <optional>
#include "FineAlignment.h"
#include "ztrace.h"

namespace DSS
{
	namespace
	{
		using Position = std::complex<double>;

		// All of these are in pixels of the grid, or of the light if those are larger
		constexpr double MatchRadius = 3.0;
		constexpr double LargestCorrection = 2.0;
		constexpr double LargestCornerError = 0.05;

		constexpr size_t FewestStars = 20;		// In common with other lights
		constexpr size_t FewestLights = 3;		// That a star must be in, if there are that many

		// A star of a light
		struct Observation
		{
			size_t star;			// Which star of the sky it is
			Position position;		// By the plate solution, relative to the reference point of the grid
			size_t index;			// Of the star in the list of the light
			double distance;		// From the star of the sky when they were matched
		};

		struct PlacedStar
		{
			Position position;
			size_t index;
		};

		struct Light
		{
			std::vector<Observation> observations;
			std::vector<Position> corners;
			double pixelSize{ 1.0 };			// In pixels of the grid, but at least 1
			Position factor{ 1.0, 0.0 };
			Position shift{ 0.0, 0.0 };
			bool used{ false };

			Position correct(const Position& position) const { return factor * position + shift; }
			// The plate solution of a light with large pixels is less accurate
			double weight() const { return 1.0 / (pixelSize * pixelSize); }
		};

		double median(std::vector<double>& values)
		{
			const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
			std::ranges::nth_element(values, middle);
			if (values.size() % 2 != 0)
				return *middle;
			return 0.5 * (*middle + *std::max_element(values.begin(), middle));
		}

		Position median(const std::vector<Position>& positions)
		{
			std::vector<double> x, y;
			for (const Position& position : positions)
			{
				x.push_back(position.real());
				y.push_back(position.imag());
			}
			return { median(x), median(y) };
		}

		// Distances above this are those of outliers.  For normally distributed errors in x and y the
		// median distance is 1.18 sigma.  The minimum is for stars without any errors, as in tests.
		double outlierLimit(std::vector<double> distances)
		{
			constexpr double Smallest = 0.01;
			return std::max(3.5 * median(distances) / 1.18, Smallest);
		}

		//
		// Finds out which stars of the lights are the same.  The plate solutions are good enough to
		// do that by their positions alone, and fluxStars has no stars that are close together.
		// Returns the number of different stars.
		//
		size_t matchStars(std::vector<Light>& lights, const std::vector<std::vector<PlacedStar>>& positions)
		{
			struct SkyStar
			{
				Position sum;
				double count;
				Position position() const { return sum / count; }
			};
			std::vector<SkyStar> stars;

			// The stars are looked up by the square that they are in
			double size = 1.0;
			for (const Light& light : lights)
				size = std::max(size, MatchRadius * light.pixelSize);
			const auto squareOf = [size](const Position& position)
			{
				return std::pair{ static_cast<int>(std::floor(position.real() / size)), static_cast<int>(std::floor(position.imag() / size)) };
			};
			std::multimap<std::pair<int, int>, size_t> squares;

			// The most accurate lights first
			std::vector<size_t> order(lights.size());
			std::iota(order.begin(), order.end(), size_t{ 0 });
			std::ranges::stable_sort(order, {}, [&lights](const size_t n) { return lights[n].pixelSize; });

			for (const size_t n : order)
			{
				Light& light = lights[n];
				std::map<size_t, Observation> found;	// By star, as it can only be there once
				std::vector<PlacedStar> unknown;
				for (const auto& [position, index] : positions[n])
				{
					const auto [column, row] = squareOf(position);
					double nearest = MatchRadius * light.pixelSize;
					size_t star = stars.size();
					for (int j = row - 1; j <= row + 1; ++j)
					{
						for (int i = column - 1; i <= column + 1; ++i)
						{
							const auto [first, last] = squares.equal_range({ i, j });
							for (auto it = first; it != last; ++it)
							{
								const double distance = std::abs(stars[it->second].position() - position);
								if (distance < nearest)
								{
									nearest = distance;
									star = it->second;
								}
							}
						}
					}
					if (star == stars.size())
						unknown.push_back({ position, index });
					else if (const auto it = found.find(star); it == found.end() || nearest < it->second.distance)
						found[star] = { star, position, index, nearest };
				}

				for (const auto& [star, observation] : found)
				{
					light.observations.push_back(observation);
					// This may move it a little out of its square, which does no harm
					stars[star].sum += observation.position;
					++stars[star].count;
				}
				for (const auto& [position, index] : unknown)
				{
					light.observations.push_back({ stars.size(), position, index, 0.0 });
					squares.emplace(squareOf(position), stars.size());
					stars.push_back({ position, 1.0 });
				}
			}
			return stars.size();
		}

		// Where a pixel of a light is by its plate solution, relative to the reference point of the grid
		std::optional<Position> placeOnGrid(const WCSInfo& grid, const WCSInfo& solution, const double x, const double y)
		{
			const auto [ra, dec] = solution.pixelToWorld(x, y);
			const auto pixel = grid.worldToPixel(ra, dec);
			if (!pixel)
				return std::nullopt;
			return Position{ std::get<0>(*pixel) - grid.crpix1, std::get<1>(*pixel) - grid.crpix2 };
		}

		// Fills lights with what is known from the plate solutions.  Returns the number of different stars.
		size_t placeLights(const WCSInfo& grid, const std::span<const LightStars> input, std::vector<Light>& lights)
		{
			lights.assign(input.size(), Light{});
			std::vector<std::vector<PlacedStar>> positions(input.size());
			for (size_t n = 0; n < input.size(); ++n)
			{
				const auto& [area, stars] = input[n];
				if (!area.solution.ok)
					continue;
				const auto toGrid = [&grid, &solution = area.solution](const double x, const double y) { return placeOnGrid(grid, solution, x, y); };
				Light& light = lights[n];
				light.pixelSize = std::max(1.0, area.solution.pixelScale() / grid.pixelScale());
				for (const double x : { 0.0, area.width - 1.0 })
					for (const double y : { 0.0, area.height - 1.0 })
						if (const auto corner = toGrid(x, y))
							light.corners.push_back(*corner);
				// If a corner is on the other side of the sky, something is wrong
				light.used = light.corners.size() == 4;
				if (!light.used)
					continue;
				for (size_t i = 0; i < stars.size(); ++i)
					if (const auto position = toGrid(stars[i].x, stars[i].y))
						positions[n].push_back({ *position, i });
			}
			return matchStars(lights, positions);
		}

		struct StarAverage
		{
			Position position;
			bool valid{ false };
		};

		// The average corrected position of each star that is in enough lights, without outliers
		std::vector<StarAverage> averagePositions(const std::vector<Light>& lights, const size_t nrStars)
		{
			struct Sample
			{
				Position position;
				double weight;
			};
			std::vector<std::vector<Sample>> samples(nrStars);
			for (const Light& light : lights)
				if (light.used)
					for (const Observation& observation : light.observations)
						samples[observation.star].push_back({ light.correct(observation.position), light.weight() });

			const auto nrUsed = static_cast<size_t>(std::ranges::count_if(lights, &Light::used));
			const size_t nrNeeded = std::max<size_t>(2, std::min(FewestLights, nrUsed));
			std::vector<StarAverage> averages(nrStars);
			std::vector<Position> positions;
			std::vector<double> distances;
			for (size_t star = 0; star < nrStars; ++star)
			{
				if (samples[star].size() < nrNeeded)
					continue;
				positions.clear();
				for (const Sample& sample : samples[star])
					positions.push_back(sample.position);
				const Position centre = median(positions);
				distances.clear();
				for (const Position& position : positions)
					distances.push_back(std::abs(position - centre));
				const double limit = outlierLimit(distances);

				Position sum{};
				double sumWeights = 0.0;
				for (size_t i = 0; i < positions.size(); ++i)
				{
					if (distances[i] > limit)
						continue;
					sum += samples[star][i].weight * positions[i];
					sumWeights += samples[star][i].weight;
				}
				// At least half of them are within the limit
				averages[star] = { sum / sumWeights, true };
			}
			return averages;
		}

		//
		// Fits the correction of a light to the averages by least squares, without outliers.
		// Returns false if there are too few stars.
		//
		bool fitCorrection(Light& light, const std::vector<StarAverage>& averages)
		{
			struct Pair
			{
				Position measured;
				Position average;
			};
			std::vector<Pair> pairs;
			for (const Observation& observation : light.observations)
				if (averages[observation.star].valid)
					pairs.emplace_back(observation.position, averages[observation.star].position);

			//
			// Start with the shift alone, as a wrong pair would spoil a fit by least squares.  Then
			// leave out the outliers and fit again, a few times.
			//
			Position factor = light.factor;
			std::vector<Position> differences;
			for (const Pair& pair : pairs)
				differences.push_back(pair.average - factor * pair.measured);
			if (differences.size() < FewestStars)
				return false;
			Position shift = median(differences);

			constexpr int Passes = 4;
			for (int pass = 0; pass < Passes; ++pass)
			{
				std::vector<double> distances;
				for (const Pair& pair : pairs)
					distances.push_back(std::abs(factor * pair.measured + shift - pair.average));
				const double limit = outlierLimit(distances);

				Position centre{}, averageCentre{};
				size_t count = 0;
				for (size_t i = 0; i < pairs.size(); ++i)
				{
					if (distances[i] > limit)
						continue;
					centre += pairs[i].measured;
					averageCentre += pairs[i].average;
					++count;
				}
				if (count < FewestStars)
					return false;
				centre /= static_cast<double>(count);
				averageCentre /= static_cast<double>(count);

				// As complex numbers, rotation and scale are one factor
				Position product{};
				double spread = 0.0;
				double squares = 0.0;
				for (size_t i = 0; i < pairs.size(); ++i)
				{
					if (distances[i] > limit)
						continue;
					product += std::conj(pairs[i].measured - centre) * (pairs[i].average - averageCentre);
					spread += std::norm(pairs[i].measured - centre);
					squares += distances[i] * distances[i];
				}

				//
				// If all the stars are in a small part of the light, e.g. where it overlaps the others,
				// rotation and scale aren't accurate enough for the rest of it.  So estimate the
				// error that they cause at the corners, and only use the shift if that is too large.
				//
				double radius = 0.0;
				for (const Position& corner : light.corners)
					radius = std::max(radius, std::abs(corner - centre));
				const double sigma = std::sqrt(0.5 * squares / static_cast<double>(count));
				factor = spread > 0.0 && sigma * radius / std::sqrt(spread) < LargestCornerError * light.pixelSize
					? product / spread
					: Position{ 1.0, 0.0 };
				shift = averageCentre - factor * centre;
			}
			light.factor = factor;
			light.shift = shift;
			return true;
		}

		// How far the correction moves the corners at most, in units of pixelSize
		double sizeOfCorrection(const Light& light)
		{
			double largest = 0.0;
			for (const Position& corner : light.corners)
				largest = std::max(largest, std::abs(light.correct(corner) - corner));
			return largest / light.pixelSize;
		}
	}

	WCSInfo GridCorrection::applyTo(const WCSInfo& grid) const
	{
		if (!measured || !grid.ok)
			return grid;

		//
		// The position by the plate solution is (right position - shift) / factor, so the
		// reference point moves by the shift, and the matrix is multiplied by that of 1 / factor.
		//
		WCSInfo result = grid;
		const Position inverse = 1.0 / factor;
		const double a = inverse.real();
		const double b = inverse.imag();
		result.cd11 = grid.cd11 * a + grid.cd12 * b;
		result.cd12 = grid.cd12 * a - grid.cd11 * b;
		result.cd21 = grid.cd21 * a + grid.cd22 * b;
		result.cd22 = grid.cd22 * a - grid.cd21 * b;
		const Position pixels = shift / grid.pixelScale();
		result.crpix1 += pixels.real();
		result.crpix2 += pixels.imag();
		return result;
	}

	IdentifiedStars identifyStars(const WCSInfo& grid, const std::span<const LightStars> input)
	{
		IdentifiedStars result;
		result.ofLight.resize(input.size());
		if (!grid.ok)
			return result;
		std::vector<Light> lights;
		result.nrStars = placeLights(grid, input, lights);
		for (size_t n = 0; n < lights.size(); ++n)
		{
			const auto& [area, stars] = input[n];
			for (const Observation& observation : lights[n].observations)
			{
				// The area isn't the same everywhere, because of the distortion and the projection
				constexpr double Step = 10.0;
				const auto& star = stars[observation.index];
				const auto right = placeOnGrid(grid, area.solution, star.x + Step, star.y);
				const auto below = placeOnGrid(grid, area.solution, star.x, star.y + Step);
				if (!right || !below)
					continue;
				const Position u = (*right - observation.position) / Step;
				const Position v = (*below - observation.position) / Step;
				result.ofLight[n].push_back({ observation.star, observation.index, std::abs(u.real() * v.imag() - u.imag() * v.real()) });
			}
		}
		return result;
	}

	std::vector<GridCorrection> measureGridCorrections(const WCSInfo& grid, const std::span<const LightStars> input)
	{
		ZFUNCTRACE_RUNTIME();
		std::vector<GridCorrection> result(input.size());
		if (!grid.ok)
			return result;

		std::vector<Light> lights;
		const size_t nrStars = placeLights(grid, input, lights);

		//
		// The averages depend on the corrections and the other way round, so they are calculated in
		// turn until they no longer change.  A light that can't be corrected is left out of the
		// averages, and then everything is done again without it.
		//
		constexpr int Iterations = 12;
		while (std::ranges::count_if(lights, &Light::used) >= 2)
		{
			for (Light& light : lights)
			{
				light.factor = { 1.0, 0.0 };
				light.shift = {};
			}
			bool tooFew = false;
			for (int iteration = 0; iteration < Iterations && !tooFew; ++iteration)
			{
				const std::vector<StarAverage> averages = averagePositions(lights, nrStars);
				for (Light& light : lights)
				{
					if (light.used && !fitCorrection(light, averages))
					{
						light.used = false;
						tooFew = true;
					}
				}
			}
			if (tooFew)
				continue;

			// Only the worst one, as it may be the reason why others seem to be wrong too
			const auto size = [](const Light& light) { return light.used ? sizeOfCorrection(light) : 0.0; };
			const auto worst = std::ranges::max_element(lights, {}, size);
			if (size(*worst) <= LargestCorrection)
				break;
			ZTRACE_RUNTIME("Light %zu would have to be moved by %.2f pixels, so its position isn't corrected",
				static_cast<size_t>(std::distance(lights.begin(), worst)), size(*worst) * worst->pixelSize);
			worst->used = false;
		}

		// A single light has nothing to be compared with
		if (std::ranges::count_if(lights, &Light::used) < 2)
			return result;
		for (size_t n = 0; n < lights.size(); ++n)
			if (lights[n].used)
				result[n] = { lights[n].factor, lights[n].shift * grid.pixelScale(), true };
		return result;
	}
}
