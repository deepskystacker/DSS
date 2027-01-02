#pragma once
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
#include <functional>
#include <span>
#include <vector>

class CMemoryBitmap;
class CPixelTransform;

namespace DSS
{
	// Calls action(x, y) for the pixels of the output that a registered frame only covers partly,
	// because they are at its edge.  It can be called more than once for the same pixel.
	// width, height: size of the frame before it was registered.
	// margin: how many rows and columns of the frame are to be left out on each side.
	void forEachIncompletePixel(const CPixelTransform& transform, int width, int height, int margin,
		int outputWidth, int outputHeight, const std::function<void(int, int)>& action);

	//
	// The pixels of the output that a frame covers completely.
	//
	// A pixel that a frame doesn't cover has the value 0, but a pixel that it does cover can be 0
	// as well, for instance after subtracting the dark frame.  So the averages need this to know
	// which frames to use for a pixel.
	//
	class FrameCoverage
	{
	public:
		struct Span
		{
			int begin;	// Column
			int end;	// The one after the last
		};

		// A frame that covers everything
		static FrameCoverage everything(int outputWidth, int outputHeight);

		// A frame that is aligned by a transformation.  For the other parameters see above.
		static FrameCoverage ofFrame(const CPixelTransform& transform, int width, int height, int margin, int outputWidth, int outputHeight);

		// The pixels of a bitmap with floating point values that aren't 0, for lights that were aligned
		// by a SkyResampler.  That never gives 0 to a pixel that it has data for.
		static FrameCoverage ofPixels(const CMemoryBitmap& bitmap);

		// The covered parts of a row, from left to right.  Nearly always there is one at most.
		std::span<const Span> row(const int y) const
		{
			const size_t first = rowStarts[static_cast<size_t>(y)];
			return { spans.data() + first, rowStarts[static_cast<size_t>(y) + 1] - first };
		}

		bool contains(const int x, const int y) const
		{
			for (const Span& span : row(y))
				if (x >= span.begin && x < span.end)
					return true;
			return false;
		}

	private:
		FrameCoverage() = default;

		std::vector<Span> spans;
		std::vector<size_t> rowStarts{ 0 };	// Indexes into spans, and at the end its size
	};
}
