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
#include <cmath>
#include "FrameCoverage.h"
#include "ColorBitmap.h"
#include "GrayBitmap.h"
#include "PixelTransform.h"

//
// Each pixel of a frame is spread over the output pixels that it overlaps.  Those along
// the edge of the frame get only a part of the light, as there are no more pixels beyond
// the edge that would add the rest.
//
// To find these pixels, imagine that the frame had one more row or column on each side:
// the output pixels that would get light from there are the ones that are incomplete.
//
void DSS::forEachIncompletePixel(const CPixelTransform& transform, const int width, const int height, const int margin,
	const int outputWidth, const int outputHeight, const std::function<void(int, int)>& action)
{
	// Rounding errors must not affect pixels that are complete
	constexpr double MinimumFraction = 1e-3;

	PIXELDISPATCHVECTOR dispatches;
	dispatches.reserve(16);

	const auto pixelsUnder = [&](const int x, const int y)
	{
		dispatches.clear();
		ComputePixelDispatch(transform.transform(QPointF(x, y)), transform.m_lPixelSizeMultiplier, dispatches);
		for (const CPixelDispatch& pixel : dispatches)
		{
			if (pixel.m_fPercentage >= MinimumFraction && pixel.m_lX >= 0 && pixel.m_lX < outputWidth
				&& pixel.m_lY >= 0 && pixel.m_lY < outputHeight)
				action(pixel.m_lX, pixel.m_lY);
		}
	};

	// Ring -1 is just outside of the frame, 0 is its outermost row or column
	for (int ring = -1; ring < margin; ++ring)
	{
		const int right = width - 1 - ring;
		const int bottom = height - 1 - ring;
		for (int x = ring; x <= right; ++x)
		{
			pixelsUnder(x, ring);
			pixelsUnder(x, bottom);
		}
		for (int y = ring; y <= bottom; ++y)
		{
			pixelsUnder(ring, y);
			pixelsUnder(right, y);
		}
	}
}

/* ------------------------------------------------------------------- */

namespace DSS
{
	FrameCoverage FrameCoverage::everything(const int outputWidth, const int outputHeight)
	{
		FrameCoverage result;
		result.spans.reserve(static_cast<size_t>(outputHeight));
		for (int y = 0; y < outputHeight; ++y)
		{
			result.spans.push_back({ 0, outputWidth });
			result.rowStarts.push_back(result.spans.size());
		}
		return result;
	}

	//
	// The covered pixels are those inside of the outline of the frame, without the incomplete
	// ones.  The outline is taken from the innermost ring of pixels that is left out, so that
	// the pixels close to it are all incomplete, and its exact position doesn't matter.
	// It needs all the pixels of the ring, as the transformation may bend the sides.
	//
	FrameCoverage FrameCoverage::ofFrame(const CPixelTransform& transform, const int width, const int height, const int margin,
		const int outputWidth, const int outputHeight)
	{
		const int ring = margin - 1;
		const int right = width - 1 - ring;
		const int bottom = height - 1 - ring;
		FrameCoverage result;
		if (right <= ring || bottom <= ring)	// The frame is all margin
		{
			result.rowStarts.assign(static_cast<size_t>(outputHeight) + 1, 0);
			return result;
		}

		// Where the outline crosses the centres of the pixels of each row
		std::vector<std::vector<double>> crossings(static_cast<size_t>(outputHeight));
		QPointF previous = transform.transform(QPointF(ring, ring));
		const auto lineTo = [&](const int x, const int y)
		{
			const QPointF next = transform.transform(QPointF(x, y));
			const double lower = std::min(previous.y(), next.y());
			const double upper = std::max(previous.y(), next.y());
			// A row is crossed if lower <= row < upper, so that a corner on the row isn't counted twice
			const double first = std::max(std::ceil(lower), 0.0);
			for (double row = first; row < upper && row < outputHeight; ++row)
			{
				const double fraction = (row - previous.y()) / (next.y() - previous.y());
				crossings[static_cast<size_t>(row)].push_back(previous.x() + fraction * (next.x() - previous.x()));
			}
			previous = next;
		};
		for (int x = ring + 1; x <= right; ++x)
			lineTo(x, ring);
		for (int y = ring + 1; y <= bottom; ++y)
			lineTo(right, y);
		for (int x = right - 1; x >= ring; --x)
			lineTo(x, bottom);
		for (int y = bottom - 1; y >= ring; --y)
			lineTo(ring, y);

		std::vector<std::vector<int>> incomplete(static_cast<size_t>(outputHeight));
		forEachIncompletePixel(transform, width, height, margin, outputWidth, outputHeight, [&incomplete](const int x, const int y)
			{
				incomplete[static_cast<size_t>(y)].push_back(x);
			});

		for (size_t y = 0; y < crossings.size(); ++y)
		{
			std::ranges::sort(crossings[y]);
			std::ranges::sort(incomplete[y]);
			// The inside is between the first and the second crossing, the third and the fourth, and so on
			for (size_t i = 0; i + 1 < crossings[y].size(); i += 2)
			{
				int begin = static_cast<int>(std::ceil(std::clamp(crossings[y][i], 0.0, static_cast<double>(outputWidth))));
				const int end = static_cast<int>(std::floor(std::clamp(crossings[y][i + 1], -1.0, outputWidth - 1.0))) + 1;
				// Leave out the incomplete pixels
				for (auto x = std::ranges::lower_bound(incomplete[y], begin); x != incomplete[y].end() && *x < end; ++x)
				{
					if (*x > begin)
						result.spans.push_back({ begin, *x });
					begin = std::max(begin, *x + 1);
				}
				if (begin < end)
					result.spans.push_back({ begin, end });
			}
			result.rowStarts.push_back(result.spans.size());
		}
		return result;
	}

	FrameCoverage FrameCoverage::ofPixels(const CMemoryBitmap& bitmap)
	{
		const auto* const colour = dynamic_cast<const C96BitFloatColorBitmap*>(&bitmap);
		const auto* const grey = dynamic_cast<const C32BitFloatGrayBitmap*>(&bitmap);
		ZASSERTSTATE(colour != nullptr || grey != nullptr);
		const float* const red = colour != nullptr ? colour->m_Red.m_vPixels.data() : grey->m_vPixels.data();
		const float* const green = colour != nullptr ? colour->m_Green.m_vPixels.data() : red;
		const float* const blue = colour != nullptr ? colour->m_Blue.m_vPixels.data() : red;

		const int width = bitmap.Width();
		const int height = bitmap.Height();
		FrameCoverage result;
		size_t i = 0;
		for (int y = 0; y < height; ++y)
		{
			int begin = -1;		// Of the current span, or -1 if there is none
			for (int x = 0; x < width; ++x, ++i)
			{
				const bool isCovered = red[i] != 0.0f || green[i] != 0.0f || blue[i] != 0.0f;
				if (isCovered && begin < 0)
					begin = x;
				else if (!isCovered && begin >= 0)
				{
					result.spans.push_back({ begin, x });
					begin = -1;
				}
			}
			if (begin >= 0)
				result.spans.push_back({ begin, width });
			result.rowStarts.push_back(result.spans.size());
		}
		return result;
	}
}
