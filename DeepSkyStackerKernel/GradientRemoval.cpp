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
#include <array>
#include <cmath>
#include <numeric>
#include <vector>
#include "LeastSquares.h"
#include "Multitask.h"
#include "RobustStatistics.h"
#include "StackedBitmap.h"
#include "ztrace.h"

//
// Removal of a gradient of the sky background, and detection of the nebulae that must not be
// mistaken for one.
//
// Both work on a grid of cells rather than on the pixels.  The sky level of a cell is a median
// from which the stars have been clipped.  A smooth surface is then fitted to the cells, of
// which those that differ too much from it are rejected.  This is repeated until it no longer
// changes.  Nebulae are the groups of neighbouring cells that are well above the surface.
//
namespace
{
	using DSS::StackedBitmap;

	struct Cell
	{
		std::array<double, 3> level{};	// Only the first one is used for monochrome images
		bool valid{ false };			// False where there is no image, e.g. at the edges of a mosaic
	};

	struct Grid
	{
		int columns{ 0 };
		int rows{ 0 };
		int width{ 0 };		// Of the image
		int height{ 0 };
		size_t nrChannels{ 1 };
		std::vector<Cell> cells;

		size_t index(const int row, const int column) const
		{
			return static_cast<size_t>(row) * static_cast<size_t>(columns) + static_cast<size_t>(column);
		}
		// The first pixel of a column or row.  With columns or rows as the argument, one after the last.
		int left(const int column) const
		{
			return static_cast<int>(static_cast<std::int64_t>(width) * column / columns);
		}
		int top(const int row) const
		{
			return static_cast<int>(static_cast<std::int64_t>(height) * row / rows);
		}
		DSSRect rectangle(const int row, const int column) const
		{
			return DSSRect{ left(column), top(row), left(column + 1), top(row + 1) };
		}
	};

	// The median of the values after removing the stars, which are the values far above it.
	// Values far below it are removed too, so that they can't move it the other way.
	double skyLevel(std::vector<float>& values)
	{
		constexpr double Kappa = 2.5;
		constexpr int MaxRounds = 5;

		double centre = DSS::median(values);
		for (int round = 0; round < MaxRounds; ++round)
		{
			const double limit = Kappa * DSS::MadToSigma * DSS::medianAbsoluteDeviation(values, centre);
			if (limit <= 0.0)
				break;
			if (0 == std::erase_if(values, [=](const float value) { return std::abs(value - centre) > limit; }))
				break;
			centre = DSS::median(values);
		}
		return centre;
	}

	Grid measure(const StackedBitmap& bitmap)
	{
		// Small enough to follow the outline of a nebula, large enough for the noise to average out
		constexpr int CellsAcross = 64;
		constexpr int MinimumCellSize = 8;
		// There is no point in using more pixels of a cell than this
		constexpr int SamplesAcross = 32;
		constexpr double MinimumCoverage = 0.75;

		Grid grid;
		grid.width = bitmap.GetWidth();
		grid.height = bitmap.GetHeight();
		grid.nrChannels = bitmap.isMonochrome() ? 1 : 3;
		if (grid.width <= 0 || grid.height <= 0)
			return grid;

		const int cellSize = std::max(MinimumCellSize, std::min(grid.width, grid.height) / CellsAcross);
		grid.columns = std::max(1, grid.width / cellSize);
		grid.rows = std::max(1, grid.height / cellSize);
		grid.cells.resize(static_cast<size_t>(grid.columns) * static_cast<size_t>(grid.rows));

		const int step = std::max(1, cellSize / SamplesAcross);
		const std::array<const float*, 3> planes{ bitmap.getRedPixels().data(), bitmap.getGreenPixels().data(), bitmap.getBluePixels().data() };

		[[maybe_unused]] const int nrProcessors = Multitask::GetNrProcessors();
#pragma omp parallel for schedule(dynamic) if (nrProcessors > 1)
		for (int row = 0; row < grid.rows; ++row)
		{
			std::array<std::vector<float>, 3> values;
			for (int column = 0; column < grid.columns; ++column)
			{
				const DSSRect rect = grid.rectangle(row, column);
				size_t nrPixels = 0;
				for (std::vector<float>& channelValues : values)
					channelValues.clear();

				for (int y = rect.top; y < rect.bottom; y += step)
				{
					for (int x = rect.left; x < rect.right; x += step)
					{
						const size_t pixel = static_cast<size_t>(y) * static_cast<size_t>(grid.width) + static_cast<size_t>(x);
						++nrPixels;
						bool empty = true;
						for (size_t channel = 0; channel < grid.nrChannels; ++channel)
							empty = empty && planes[channel][pixel] <= 0.0f;
						if (empty)
							continue;
						for (size_t channel = 0; channel < grid.nrChannels; ++channel)
							values[channel].push_back(planes[channel][pixel]);
					}
				}

				if (static_cast<double>(values[0].size()) < MinimumCoverage * static_cast<double>(nrPixels))
					continue;
				Cell& cell = grid.cells[grid.index(row, column)];
				for (size_t channel = 0; channel < grid.nrChannels; ++channel)
					cell.level[channel] = skyLevel(values[channel]);
				cell.valid = true;
			}
		}
		return grid;
	}

	//
	// A polynomial in x and y.  The terms are products of Chebyshev polynomials: unlike the plain
	// powers these are nearly independent of each other, which keeps the fit accurate.
	//
	class Surface
	{
	public:
		static constexpr int MaxOrder = StackedBitmap::MaxGradientOrder;
		using Powers = std::array<double, MaxOrder + 1>;

		Surface(const int order, const int width, const int height) :
			order_{ order },
			width_{ width },
			height_{ height },
			coefficients(static_cast<size_t>((order + 1) * (order + 2) / 2))
		{}

		size_t nrTerms() const { return coefficients.size(); }

		// The Chebyshev polynomials for a pixel position along an axis that is size pixels long
		static Powers chebyshev(const double position, const int size)
		{
			const double x = 2.0 * (position + 0.5) / size - 1.0;
			Powers t{ 1.0, x };
			for (size_t i = 2; i < t.size(); ++i)
				t[i] = 2.0 * x * t[i - 1] - t[i - 2];
			return t;
		}

		// Calls function(term, factor) for each term of the polynomial
		template <class Function>
		void forEachTerm(const Powers& x, const Powers& y, Function&& function) const
		{
			size_t term = 0;
			for (size_t i = 0; i <= static_cast<size_t>(order_); ++i)
			{
				for (size_t j = 0; i + j <= static_cast<size_t>(order_); ++j)
					function(term++, x[i] * y[j]);
			}
		}

		std::array<double, 3> at(const double x, const double y) const
		{
			std::array<double, 3> result{};
			forEachTerm(chebyshev(x, width_), chebyshev(y, height_), [&](const size_t term, const double factor)
				{
					for (size_t channel = 0; channel < 3; ++channel)
						result[channel] += factor * coefficients[term][channel];
				});
			return result;
		}

		// The coefficients of the polynomial in x that is left for one row of pixels
		std::array<Powers, 3> forRow(const int row) const
		{
			std::array<Powers, 3> result{};
			const Powers y = chebyshev(row, height_);
			size_t term = 0;
			for (size_t i = 0; i <= static_cast<size_t>(order_); ++i)
			{
				for (size_t j = 0; i + j <= static_cast<size_t>(order_); ++j, ++term)
				{
					for (size_t channel = 0; channel < 3; ++channel)
						result[channel][i] += y[j] * coefficients[term][channel];
				}
			}
			return result;
		}

		// Least squares fit to the cells for which use is set
		void fit(const Grid& grid, const std::vector<bool>& use)
		{
			const size_t n = nrTerms();
			std::vector<double> matrix(n * n, 0.0);
			std::ranges::fill(coefficients, std::array<double, 3>{});
			std::vector<double> factors(n);

			for (int row = 0; row < grid.rows; ++row)
			{
				for (int column = 0; column < grid.columns; ++column)
				{
					const size_t index = grid.index(row, column);
					if (!use[index])
						continue;
					const auto [x, y] = centre(grid, row, column);
					forEachTerm(chebyshev(x, width_), chebyshev(y, height_),
						[&](const size_t term, const double factor) { factors[term] = factor; });
					for (size_t i = 0; i < n; ++i)
					{
						for (size_t j = 0; j < n; ++j)
							matrix[i * n + j] += factors[i] * factors[j];
						for (size_t channel = 0; channel < 3; ++channel)
							coefficients[i][channel] += factors[i] * grid.cells[index].level[channel];
					}
				}
			}

			// If the cells are badly distributed, some terms can hardly be told apart.  A tiny addition
			// to the diagonal keeps those small, and has no noticeable effect otherwise.
			for (size_t i = 0; i < n; ++i)
				matrix[i * n + i] += 1.0e-6 * matrix[0] + 1.0e-12;
			DSS::solveSymmetric(matrix, coefficients);
		}

		// The position of the middle of a cell
		static std::pair<double, double> centre(const Grid& grid, const int row, const int column)
		{
			const DSSRect rect = grid.rectangle(row, column);
			return { 0.5 * (rect.left + rect.right - 1), 0.5 * (rect.top + rect.bottom - 1) };
		}

	private:
		int order_;
		int width_;
		int height_;
		std::vector<std::array<double, 3>> coefficients;
	};

	struct SkyFit
	{
		Surface surface;
		std::vector<std::array<double, 3>> residuals;	// Cell minus surface, for all valid cells
		std::array<double, 3> sigma{};					// Of the residuals of the sky
		std::vector<bool> isSky;
		bool ok{ false };
	};

	//
	// Fit a surface to the candidate cells, rejecting those that aren't sky.  What isn't sky is
	// nearly always brighter, so the limit for that is lower than for cells that are darker.
	//
	SkyFit fitSky(const Grid& grid, const std::vector<bool>& candidates, const int order, const double brightLimit)
	{
		constexpr double DarkLimit = 4.0;
		constexpr int MaxRounds = 30;
		// So that cells aren't rejected because of rounding errors if there is no noise at all
		constexpr double MinimumSigma = 1.0e-7;

		SkyFit result{ Surface{ order, grid.width, grid.height }, {}, {}, candidates };
		result.residuals.resize(grid.cells.size());

		const size_t minimumCells = std::max<size_t>(3 * result.surface.nrTerms(),
			static_cast<size_t>(std::ranges::count_if(grid.cells, &Cell::valid)) / 20);

		for (int round = 0; round < MaxRounds; ++round)
		{
			if (static_cast<size_t>(std::ranges::count(result.isSky, true)) < minimumCells)
				return result;
			result.surface.fit(grid, result.isSky);

			for (int row = 0; row < grid.rows; ++row)
			{
				for (int column = 0; column < grid.columns; ++column)
				{
					const size_t index = grid.index(row, column);
					if (!grid.cells[index].valid)
						continue;
					const auto [x, y] = Surface::centre(grid, row, column);
					const auto fitted = result.surface.at(x, y);
					for (size_t channel = 0; channel < grid.nrChannels; ++channel)
						result.residuals[index][channel] = grid.cells[index].level[channel] - fitted[channel];
				}
			}

			// The noise is taken from the cells below the surface, as nebulosity is above it
			for (size_t channel = 0; channel < grid.nrChannels; ++channel)
			{
				std::vector<float> below;
				for (size_t index = 0; index < grid.cells.size(); ++index)
				{
					if (result.isSky[index] && result.residuals[index][channel] < 0.0)
						below.push_back(static_cast<float>(-result.residuals[index][channel]));
				}
				result.sigma[channel] = std::max(MinimumSigma, DSS::MadToSigma * DSS::median(below));
			}

			// Always start from all the candidates, so that a cell can be accepted again
			std::vector<bool> isSky(candidates.size(), false);
			for (size_t index = 0; index < candidates.size(); ++index)
			{
				bool accept = candidates[index];
				for (size_t channel = 0; accept && channel < grid.nrChannels; ++channel)
				{
					const double deviation = result.residuals[index][channel] / result.sigma[channel];
					accept = deviation < brightLimit && deviation > -DarkLimit;
				}
				isSky[index] = accept;
			}
			result.ok = true;
			if (isSky == result.isSky)
				break;
			// Too many rejected: use the last fit rather than none
			if (static_cast<size_t>(std::ranges::count(isSky, true)) < minimumCells)
				break;
			result.isSky = std::move(isSky);
		}
		return result;
	}

	bool overlap(const DSSRect& a, const DSSRect& b)
	{
		return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
	}

	std::vector<bool> validCells(const Grid& grid)
	{
		std::vector<bool> result(grid.cells.size());
		std::ranges::transform(grid.cells, result.begin(), &Cell::valid);
		return result;
	}

	// A group of cells, as a rectangle in units of cells
	struct Group
	{
		DSSRect cells;
		double strength{ 0.0 };
	};

	// The groups of neighbouring cells above the lower limit, with at least one above the upper limit
	std::vector<Group> findGroups(const Grid& grid, const std::vector<double>& significance)
	{
		constexpr double UpperLimit = 6.0;
		constexpr double LowerLimit = 3.0;
		constexpr size_t MinimumCells = 6;	// Smaller ones are likely to be the halos of bright stars

		std::vector<Group> groups;
		std::vector<bool> visited(significance.size(), false);
		std::vector<std::pair<int, int>> pending;
		for (int startRow = 0; startRow < grid.rows; ++startRow)
		{
			for (int startColumn = 0; startColumn < grid.columns; ++startColumn)
			{
				const size_t start = grid.index(startRow, startColumn);
				if (visited[start] || significance[start] < UpperLimit)
					continue;

				Group group{ DSSRect{ startColumn, startRow, startColumn + 1, startRow + 1 } };
				size_t nrCells = 0;
				visited[start] = true;
				pending.assign(1, { startRow, startColumn });
				while (!pending.empty())
				{
					const auto [row, column] = pending.back();
					pending.pop_back();
					++nrCells;
					group.strength += significance[grid.index(row, column)];
					group.cells.setCoords(std::min(group.cells.left, column), std::min(group.cells.top, row),
						std::max(group.cells.right, column + 1), std::max(group.cells.bottom, row + 1));

					for (int r = std::max(0, row - 1); r <= std::min(grid.rows - 1, row + 1); ++r)
					{
						for (int c = std::max(0, column - 1); c <= std::min(grid.columns - 1, column + 1); ++c)
						{
							const size_t neighbour = grid.index(r, c);
							if (!visited[neighbour] && significance[neighbour] >= LowerLimit)
							{
								visited[neighbour] = true;
								pending.emplace_back(r, c);
							}
						}
					}
				}
				if (nrCells >= MinimumCells)
					groups.push_back(group);
			}
		}
		return groups;
	}

	// Replace groups that overlap by one that contains both, until none do
	void mergeGroups(std::vector<Group>& groups)
	{
		for (bool merged = true; merged;)
		{
			merged = false;
			for (size_t i = 0; i < groups.size() && !merged; ++i)
			{
				for (size_t j = i + 1; j < groups.size() && !merged; ++j)
				{
					DSSRect& a = groups[i].cells;
					const DSSRect& b = groups[j].cells;
					if (!overlap(a, b))
						continue;
					a.setCoords(std::min(a.left, b.left), std::min(a.top, b.top), std::max(a.right, b.right), std::max(a.bottom, b.bottom));
					groups[i].strength += groups[j].strength;
					groups.erase(groups.begin() + static_cast<std::ptrdiff_t>(j));
					merged = true;
				}
			}
		}
	}
}

namespace DSS
{
	std::vector<DSSRect> StackedBitmap::detectNebulae(bool& limited) const
	{
		ZFUNCTRACE_RUNTIME();
		// Simple enough not to follow the shape of a nebula
		constexpr int Order = 2;
		constexpr double BrightLimit = 2.0;
		// The rectangles may not cover more of the image than this
		constexpr double MaximumCoverage = 0.6;

		limited = false;
		const Grid grid = measure(*this);
		const SkyFit sky = fitSky(grid, validCells(grid), Order, BrightLimit);
		if (!sky.ok)
			return {};

		// How far each cell is above the sky, in the channel that shows it best.  The mean with the
		// neighbours is used, as nebulae are larger than a cell but the noise isn't.
		std::vector<double> significance(grid.cells.size(), 0.0);
		for (int row = 0; row < grid.rows; ++row)
		{
			for (int column = 0; column < grid.columns; ++column)
			{
				if (!grid.cells[grid.index(row, column)].valid)
					continue;
				std::array<double, 3> sum{};
				int count = 0;
				for (int r = std::max(0, row - 1); r <= std::min(grid.rows - 1, row + 1); ++r)
				{
					for (int c = std::max(0, column - 1); c <= std::min(grid.columns - 1, column + 1); ++c)
					{
						const size_t neighbour = grid.index(r, c);
						if (!grid.cells[neighbour].valid)
							continue;
						++count;
						// Limited, so that one very bright cell can't raise all its neighbours
						for (size_t channel = 0; channel < grid.nrChannels; ++channel)
							sum[channel] += std::min(10.0, sky.residuals[neighbour][channel] / sky.sigma[channel]);
					}
				}
				significance[grid.index(row, column)] = std::ranges::max(sum) / count;
			}
		}

		std::vector<Group> groups = findGroups(grid, significance);
		for (Group& group : groups)
		{
			// A margin of one cell for the faint outer parts
			DSSRect& cells = group.cells;
			cells.setCoords(std::max(0, cells.left - 1), std::max(0, cells.top - 1),
				std::min(grid.columns, cells.right + 1), std::min(grid.rows, cells.bottom + 1));
		}
		mergeGroups(groups);
		std::ranges::sort(groups, std::ranges::greater{}, &Group::strength);

		std::vector<DSSRect> result;
		double covered = 0.0;
		const double available = MaximumCoverage * static_cast<double>(std::ranges::count_if(grid.cells, &Cell::valid));
		for (const Group& group : groups)
		{
			const double area = static_cast<double>(group.cells.width()) * group.cells.height();
			if (covered + area > available)
			{
				limited = true;
				continue;
			}
			covered += area;
			result.emplace_back(grid.left(group.cells.left), grid.top(group.cells.top),
				grid.left(group.cells.right), grid.top(group.cells.bottom));
		}
		ZTRACE_RUNTIME("Nebula detection: %zu areas found, %zu used", groups.size(), result.size());
		return result;
	}

	bool StackedBitmap::removeGradient(const std::vector<DSSRect>& excluded, const int order)
	{
		ZFUNCTRACE_RUNTIME();
		constexpr double BrightLimit = 2.5;

		const Grid grid = measure(*this);
		std::vector<bool> candidates = validCells(grid);
		for (int row = 0; row < grid.rows; ++row)
		{
			for (int column = 0; column < grid.columns; ++column)
			{
				const DSSRect cell = grid.rectangle(row, column);
				if (std::ranges::any_of(excluded, [&cell](const DSSRect& rect) { return overlap(rect, cell); }))
					candidates[grid.index(row, column)] = false;
			}
		}

		const SkyFit sky = fitSky(grid, candidates, std::clamp(order, 1, MaxGradientOrder), BrightLimit);
		if (!sky.ok)
			return false;

		// What to add back, so that the median level of the sky stays the same
		std::array<std::vector<float>, 3> levels;
		for (int row = 0; row < grid.rows; ++row)
		{
			for (int column = 0; column < grid.columns; ++column)
			{
				if (!sky.isSky[grid.index(row, column)])
					continue;
				const auto [x, y] = Surface::centre(grid, row, column);
				const auto fitted = sky.surface.at(x, y);
				for (size_t channel = 0; channel < grid.nrChannels; ++channel)
					levels[channel].push_back(static_cast<float>(fitted[channel]));
			}
		}
		std::array<double, 3> average{};
		for (size_t channel = 0; channel < grid.nrChannels; ++channel)
			average[channel] = median(levels[channel]);

		// The polynomials in x are the same for all rows
		std::vector<Surface::Powers> powers(static_cast<size_t>(m_lWidth));
		for (int x = 0; x < m_lWidth; ++x)
			powers[static_cast<size_t>(x)] = Surface::chebyshev(x, m_lWidth);

		const std::array<float*, 3> planes{ m_vRedPlane.data(), m_vGreenPlane.data(), m_vBluePlane.data() };
		[[maybe_unused]] const int nrProcessors = Multitask::GetNrProcessors();
#pragma omp parallel for schedule(static) if (nrProcessors > 1)
		for (int y = 0; y < m_lHeight; ++y)
		{
			const auto coefficients = sky.surface.forRow(y);
			const size_t firstPixel = static_cast<size_t>(y) * static_cast<size_t>(m_lWidth);
			for (size_t x = 0; x < powers.size(); ++x)
			{
				// Leave alone the parts without any image
				bool empty = true;
				for (size_t channel = 0; channel < grid.nrChannels; ++channel)
					empty = empty && planes[channel][firstPixel + x] <= 0.0f;
				if (empty)
					continue;

				for (size_t channel = 0; channel < grid.nrChannels; ++channel)
				{
					const double gradient = std::inner_product(powers[x].begin(), powers[x].end(), coefficients[channel].begin(), 0.0);
					float& value = planes[channel][firstPixel + x];
					value = std::clamp(static_cast<float>(value - gradient + average[channel]), 0.0f, 1.0f);
				}
			}
		}
		return true;
	}
}
