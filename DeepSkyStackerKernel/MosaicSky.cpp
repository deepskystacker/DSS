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
#include <map>
#include <numeric>
#include "MosaicSky.h"
#include "LeastSquares.h"
#include "cfa.h"
#include "CFABitmapInfo.h"
#include "MemoryBitmap.h"
#include "PixelTransform.h"
#include "RobustStatistics.h"
#include "wcsinfo.h"
#include "ztrace.h"

namespace
{
	// Overlaps with fewer cells are ignored: too few to be sure about the sky background
	constexpr size_t MinimumCells = 5;

	// The mean of the middle half of the values. Stars and other outliers have no influence, as
	// with the median, but it isn't limited to whole numbers if the values are.
	double middleMean(std::vector<double>& values)
	{
		const auto quarter = static_cast<std::ptrdiff_t>(values.size() / 4);
		const auto first = values.begin() + quarter;
		const auto last = values.end() - quarter;
		std::nth_element(values.begin(), first, values.end());
		if (quarter > 0)
			std::nth_element(first, last, values.end());
		return std::accumulate(first, last, 0.0) / static_cast<double>(std::distance(first, last));
	}

	// The difference in brightness of two frames that overlap
	struct Overlap
	{
		size_t frame1;
		size_t frame2;
		double nrCells;
		std::array<double, 3> difference;	// frame1 - frame2
	};

	std::optional<Overlap> compareFrames(const std::vector<DSS::SkyMap>& frames, const size_t frame1, const size_t frame2)
	{
		std::array<std::vector<double>, 3> differences;
		const auto position = [](const DSS::SkyCell& cell) { return std::pair{ cell.row, cell.column }; };

		// Find the common cells: both lists are sorted
		auto it1 = frames[frame1].cbegin();
		auto it2 = frames[frame2].cbegin();
		while (it1 != frames[frame1].cend() && it2 != frames[frame2].cend())
		{
			if (position(*it1) < position(*it2))
				++it1;
			else if (position(*it2) < position(*it1))
				++it2;
			else
			{
				for (size_t channel = 0; channel < 3; ++channel)
					differences[channel].push_back(it1->level[channel] - it2->level[channel]);
				++it1;
				++it2;
			}
		}

		const size_t nrCells = differences[0].size();
		if (nrCells < MinimumCells)
			return std::nullopt;

		Overlap overlap{ frame1, frame2, static_cast<double>(nrCells), {} };
		for (size_t channel = 0; channel < 3; ++channel)
			overlap.difference[channel] = middleMean(differences[channel]);
		return overlap;
	}

	struct Samples
	{
		size_t nrPixels{ 0 };
		std::array<std::vector<double>, 3> values;
	};
	using Cells = std::map<std::pair<int, int>, Samples>;	// The key is row, column

	// Sorts a sample of the pixels into the cells.  toMosaic returns the position of a pixel, or nullopt.
	template <typename ToMosaic>
	Cells collectCells(const CMemoryBitmap& bitmap, const int step, const int cellSize, const ToMosaic& toMosaic)
	{
		Cells cells;

		// With Bayer drizzle each pixel has only one of the colours, the others are zero
		const auto* const pCfaInfo = dynamic_cast<const CCFABitmapInfo*>(&bitmap);
		const bool skipZeros = pCfaInfo != nullptr && pCfaInfo->GetCFATransformation() == CFAT_RAWBAYER;

		const int width = bitmap.Width();
		const int height = bitmap.Height();
		for (int y = 0; y < height; y += step)
		{
			std::pair<int, int> position{};
			Samples* samples = nullptr;
			for (int x = 0; x < width; x += step)
			{
				const std::optional<QPointF> point = toMosaic(x, y);
				if (!point)
					continue;
				const std::pair newPosition{ static_cast<int>(std::floor(point->y() / cellSize)), static_cast<int>(std::floor(point->x() / cellSize)) };
				if (samples == nullptr || newPosition != position)
				{
					position = newPosition;
					samples = &cells[position];
				}

				std::array<double, 3> value{};
				bitmap.GetPixel(x, y, value[0], value[1], value[2]);
				++samples->nrPixels;
				for (size_t channel = 0; channel < 3; ++channel)
				{
					if (!skipZeros || value[channel] > 0.0)
						samples->values[channel].push_back(value[channel] * 256.0);
				}
			}
		}
		return cells;
	}

	template <typename IsComplete>
	DSS::SkyMap makeSkyMap(Cells& cells, const IsComplete& isComplete)
	{
		DSS::SkyMap result;
		result.reserve(cells.size());
		for (auto& [position, samples] : cells)
		{
			if (!isComplete(position, samples) || std::ranges::any_of(samples.values, [](const auto& values) { return values.empty(); }))
				continue;
			DSS::SkyCell cell{ position.first, position.second, {} };
			for (size_t channel = 0; channel < 3; ++channel)
				cell.level[channel] = middleMean(samples.values[channel]);
			result.push_back(cell);
		}
		return result;
	}
}

int DSS::skyCellSize(const int width, const int height)
{
	// Small enough to have several cells across a narrow overlap, but large enough for the noise and the
	// stars to average out.
	return std::clamp(std::min(width, height) / 40, 16, 128);
}

DSS::SkyMap DSS::measureSky(const CMemoryBitmap& bitmap, const CPixelTransform& transform, const int cellSize)
{
	// Some hundred pixels per cell are enough. The step is odd, so that it hits all the Bayer colours.
	const int step = std::max(3, (cellSize / 20) | 1);
	Cells cells = collectCells(bitmap, step, cellSize, [&transform](const int x, const int y) { return std::optional{ transform.transform(QPointF(x, y)) }; });
	if (cells.empty())
		return {};

	// Leave out the cells at the edges that the frame only covers partly: the other frame would
	// have a different part of the sky in them. Most cells are complete, so the median is too.
	std::vector<size_t> counts;
	counts.reserve(cells.size());
	for (const auto& [position, samples] : cells)
		counts.push_back(samples.nrPixels);
	const auto middle = counts.begin() + static_cast<std::ptrdiff_t>(counts.size() / 2);
	std::nth_element(counts.begin(), middle, counts.end());
	const double minimumPixels = 0.9 * static_cast<double>(*middle);

	return makeSkyMap(cells, [minimumPixels](const std::pair<int, int>&, const Samples& samples) { return static_cast<double>(samples.nrPixels) >= minimumPixels; });
}

DSS::SkyMap DSS::measureSky(const CMemoryBitmap& bitmap, const WCSInfo& grid, const WCSInfo& solution, const int binning,
	const std::array<double, 3>& factors, const int cellSize)
{
	if (!grid.ok || !solution.ok)
		return {};

	// The cells have another size in pixels of this light
	const double ownSize = cellSize * grid.pixelScale() / (solution.pixelScale() * binning);
	const int step = std::max(1, static_cast<int>(ownSize / 20.0) | 1);
	// Pixel centres have integer coordinates, so the edge of the image is at -0.5 before and after the binning
	Cells cells = collectCells(bitmap, step, cellSize, [&](const int x, const int y) -> std::optional<QPointF>
	{
		const auto [ra, dec] = solution.pixelToWorld((x + 0.5) * binning - 0.5, (y + 0.5) * binning - 0.5);
		const auto pixel = grid.worldToPixel(ra, dec);
		if (!pixel)
			return std::nullopt;
		return QPointF{ std::get<0>(*pixel), std::get<1>(*pixel) };
	});

	//
	// Leave out the cells that are only partly inside the light.  Here the number of pixels can't tell that:
	// in a wide field the scale of the projection changes, so complete cells differ in it.
	//
	const double right = static_cast<double>(bitmap.Width()) * binning;
	const double bottom = static_cast<double>(bitmap.Height()) * binning;
	const auto isInside = [&](const int column, const int row)
	{
		const auto [ra, dec] = grid.pixelToWorld(static_cast<double>(column) * cellSize, static_cast<double>(row) * cellSize);
		const auto pixel = solution.worldToPixel(ra, dec);
		return pixel && std::get<0>(*pixel) >= 0.0 && std::get<0>(*pixel) < right && std::get<1>(*pixel) >= 0.0 && std::get<1>(*pixel) < bottom;
	};
	SkyMap result = makeSkyMap(cells, [&isInside](const std::pair<int, int>& position, const Samples&)
	{
		const auto [row, column] = position;
		return isInside(column, row) && isInside(column + 1, row) && isInside(column, row + 1) && isInside(column + 1, row + 1);
	});
	for (SkyCell& cell : result)
		for (size_t channel = 0; channel < 3; ++channel)
			cell.level[channel] *= factors[channel];
	return result;
}

std::array<double, 3> DSS::skyLevel(const SkyMap& map)
{
	std::array<double, 3> result{};
	if (map.empty())
		return result;
	std::vector<float> levels(map.size());
	for (size_t channel = 0; channel < 3; ++channel)
	{
		std::ranges::transform(map, levels.begin(), [channel](const SkyCell& cell) { return static_cast<float>(cell.level[channel]); });
		result[channel] = median(levels);
	}
	return result;
}

std::vector<std::optional<DSS::SkyOffset>> DSS::matchSky(const std::vector<SkyMap>& frames)
{
	ZFUNCTRACE_RUNTIME();
	std::vector<std::optional<SkyOffset>> result(frames.size());
	if (frames.empty() || frames[0].empty())
		return result;

	std::vector<Overlap> overlaps;
	for (size_t i = 0; i < frames.size(); ++i)
	{
		for (size_t j = i + 1; j < frames.size(); ++j)
		{
			if (const auto overlap = compareFrames(frames, i, j))
				overlaps.push_back(*overlap);
		}
	}

	// Find the frames that are connected to the reference frame, directly or by other frames. The
	// offsets of the others are undefined.
	result[0] = SkyOffset{};
	for (bool found = true; found;)
	{
		found = false;
		for (const Overlap& overlap : overlaps)
		{
			if (result[overlap.frame1].has_value() != result[overlap.frame2].has_value())
			{
				result[overlap.frame1] = result[overlap.frame2] = SkyOffset{};
				found = true;
			}
		}
	}

	// The unknowns are the offsets of these frames, except for the reference frame: its offset is zero
	constexpr size_t None = std::numeric_limits<size_t>::max();
	std::vector<size_t> unknown(frames.size(), None);
	size_t nrUnknowns = 0;
	for (size_t i = 1; i < frames.size(); ++i)
	{
		if (result[i].has_value())
			unknown[i] = nrUnknowns++;
	}
	if (nrUnknowns == 0)
		return result;

	// Least squares: for each overlap, offset2 - offset1 should be the difference (frame1 - frame2),
	// weighted with the size of the overlap.
	std::vector<double> matrix(nrUnknowns * nrUnknowns, 0.0);
	std::vector<std::array<double, 3>> offsets(nrUnknowns, std::array<double, 3>{});
	for (const Overlap& overlap : overlaps)
	{
		if (!result[overlap.frame1].has_value())
			continue;
		const size_t i = unknown[overlap.frame1];
		const size_t j = unknown[overlap.frame2];
		if (i != None)
			matrix[i * nrUnknowns + i] += overlap.nrCells;
		if (j != None)
			matrix[j * nrUnknowns + j] += overlap.nrCells;
		if (i != None && j != None)
		{
			matrix[i * nrUnknowns + j] -= overlap.nrCells;
			matrix[j * nrUnknowns + i] -= overlap.nrCells;
		}
		for (size_t channel = 0; channel < 3; ++channel)
		{
			const double weighted = overlap.nrCells * overlap.difference[channel];
			if (i != None)
				offsets[i][channel] -= weighted;
			if (j != None)
				offsets[j][channel] += weighted;
		}
	}
	DSS::solveSymmetric(matrix, offsets);

	for (size_t i = 1; i < frames.size(); ++i)
	{
		if (unknown[i] != None)
			result[i] = offsets[unknown[i]];
	}

	double worst = 0.0;
	for (const Overlap& overlap : overlaps)
	{
		if (!result[overlap.frame1].has_value())
			continue;
		for (size_t channel = 0; channel < 3; ++channel)
			worst = std::max(worst, std::abs(overlap.difference[channel] + (*result[overlap.frame1])[channel] - (*result[overlap.frame2])[channel]));
	}
	ZTRACE_RUNTIME("Mosaic sky background: %zu overlaps, %zu of %zu frames matched, largest remaining difference %.2f",
		overlaps.size(), nrUnknowns + 1, frames.size(), worst);
	return result;
}
