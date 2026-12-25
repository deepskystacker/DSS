/****************************************************************************
**
** Copyright (C) 2024, 2025 Martin Toeltsch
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
#include "avx_includes.h"
#include "avx_cfa.h"
#include "avx_support.h"
#include "avx_bitmap_util.h"


// ***********************************************
// ************ AVX-256 interpolation ************
// ***********************************************

int Avx256CfaProcessing::interpolate(const size_t lineStart, const size_t lineEnd, const int pixelSizeMultiplier)
{
	if (!this->cfaData.avxEnabled) // AVX not enabled by user or not supported by CPU.
		return 1;
	if (pixelSizeMultiplier != 1) // No SIMD implementation for other pixel sizes.
		return 1;
	const auto cfaBitmapProperties = AvxBitmapUtil{ cfaData.inputBitmap };
	if (!cfaBitmapProperties.isMonochromeCfaBitmapOfType<std::uint16_t>())
		return 1; // EITHER: Input bitmap cannot be converted to a CGrayBitmap with type uint_16, OR: it is a gray bitmap but not CFA.
	const auto cfaType = cfaBitmapProperties.getCfaType();
	const auto* const pGray = dynamic_cast<CGrayBitmapT<std::uint16_t> const*>(std::addressof(cfaData.inputBitmap)); // Cannot be nullptr.
	const bool cfaAvxImplemented =
		(cfaType == CFATYPE_BGGR || cfaType == CFATYPE_GRBG || cfaType == CFATYPE_GBRG || cfaType == CFATYPE_RGGB) // SIMD implementation available for BGGR, GRBG, GBRG, RGGB.
		&& pGray->GetCFATransformation() == CFAT_BILINEAR // Only bi-linear interpolation implemented.
		&& pGray->xOffset() == 0 // Only x-offset and y-offset of 0 implemented.
		&& pGray->yOffset() == 0;
	if (!cfaAvxImplemented)
		return 1;

	switch (cfaType)
	{
		case CFATYPE_BGGR: return interpolateGrayCFA2Color<0, 1>(lineStart, lineEnd); break;
		case CFATYPE_GRBG: return interpolateGrayCFA2Color<1, 1>(lineStart, lineEnd); break;
		case CFATYPE_GBRG: return interpolateGrayCFA2Color<1, 0>(lineStart, lineEnd); break;
		case CFATYPE_RGGB: return interpolateGrayCFA2Color<0, 0>(lineStart, lineEnd); break;
		default: return 1;
	}
	return 1;
}


template <int RG_ROW, int REVERSE>
int Avx256CfaProcessing::interpolateGrayCFA2Color(const size_t lineStart, const size_t lineEnd)
{
	if ((lineStart % 2) != 0) // Must start with an even index (RG-line).
		return 2;

	const size_t width = cfaData.inputBitmap.Width();
	const size_t height = cfaData.inputBitmap.Height();
	if (width < 64 || height < 8) // AVX makes no sense for super-small arrays.
		return 2;

	constexpr size_t VecSize = sizeof(__m256i) / sizeof(std::uint16_t);
	static_assert(VecSize == 16);
	const size_t nrVectors = width / VecSize;
	const unsigned int remainingPixels = width % VecSize;

	__m256i thisRowCurrent, thisRowNext; // Current and next vector of current row.
	__m256i prevRowCurrent, prevRowNext; // ... of previous row.
	__m256i nextRowCurrent, nextRowNext; // ... of following row.
	int thisRowLast, prevRowLast, nextRowLast; // Last value of the previous line.

	const AvxBitmapUtil avxSupport{ cfaData.inputBitmap };
	const std::uint16_t* pGray = avxSupport.grayPixels<std::uint16_t>().data() + lineStart * width;
	std::uint16_t* pRed = REVERSE == 0 ? cfaData.redCfaLine(0) : cfaData.blueCfaLine(0); // REVERSE==0: RGGB/GBRG, REVERSE==1: BGGR/GRBG
	std::uint16_t* pGreen = cfaData.greenCfaLine(0);
	std::uint16_t* pBlue = REVERSE == 0 ? cfaData.blueCfaLine(0) : cfaData.redCfaLine(0);

	const auto extract0 = [](const __m256i x) -> int { return _mm256_cvtsi256_si32(x); };
	const auto extract15 = [](const __m256i x) -> int { return _mm256_extract_epi16(x, 15); };
	const auto storePixel = [&pRed, &pGreen, &pBlue](const auto rgbVec) -> void
	{
		const auto [r, g, b] = rgbVec;
		_mm256_storeu_si256(reinterpret_cast<__m256i*>(pRed), r);
		_mm256_storeu_si256(reinterpret_cast<__m256i*>(pGreen), g);
		_mm256_storeu_si256(reinterpret_cast<__m256i*>(pBlue), b);
	};
	const auto loadRemainingPixels = [remainingPixels](const std::uint16_t* pgray) -> __m256i
	{
		std::array<std::uint16_t, VecSize> pixels{};
		memcpy(pixels.data(), pgray, remainingPixels * sizeof(pgray[0]));
		// Right neighbour of the last pixel of the line: mirrored, see below.
		pixels[remainingPixels] = *(pgray + remainingPixels - 2);
		return _mm256_loadu_si256(reinterpret_cast<const __m256i*>(pixels.data()));
	};
	const auto loadVector = [](const std::uint16_t* const pgray) -> __m256i
	{
		return _mm256_loadu_si256(reinterpret_cast<const __m256i*>(pgray));
	};
	const auto storeRemainingPixel = [remainingPixels, &pRed, &pGreen, &pBlue](const auto rgbVec) -> void
	{
		const auto [r, g, b] = rgbVec;
		memcpy(pRed, &r, remainingPixels * sizeof(pRed[0]));
		memcpy(pGreen, &g, remainingPixels * sizeof(pGreen[0]));
		memcpy(pBlue, &b, remainingPixels * sizeof(pBlue[0]));
	};

	for (size_t row = 0, lineNdx = lineStart; lineNdx < lineEnd; ++row, ++lineNdx)
	{
		//                  curr. row prev. pix/curr. row curr. vector/curr. row next pix./prev. row prev. pix./prev. row current vec./prev. row next pix.  ...
		const auto debayer = [row](const int thisP, const __m256i thisCurr, const int thisN,
			const int prevP, const __m256i prevCurr, const int prevN, const int nextP, const __m256i nextCurr, const int nextN) -> std::tuple<__m256i, __m256i, __m256i>
		{
			const __m256i currRight = AvxSupport::shl1Epi16(thisCurr, thisP); // One pixel right is shifting to higher address. This is a shiftLeft(...).
			const __m256i currLeft = AvxSupport::shr1Epi16(thisCurr, thisN);
			const __m256i prevRight = AvxSupport::shl1Epi16(prevCurr, prevP);
			const __m256i prevLeft = AvxSupport::shr1Epi16(prevCurr, prevN);
			const __m256i nextRight = AvxSupport::shl1Epi16(nextCurr, nextP);
			const __m256i nextLeft = AvxSupport::shr1Epi16(nextCurr, nextN);
			const __m256i LRinterpol = _mm256_avg_epu16(currRight, currLeft);
			const __m256i UDinterpol = _mm256_avg_epu16(prevCurr, nextCurr);
			const __m256i crossInterpol = _mm256_avg_epu16(_mm256_avg_epu16(prevRight, prevLeft), _mm256_avg_epu16(nextRight, nextLeft));
			const __m256i greenInterpol = _mm256_avg_epu16(UDinterpol, LRinterpol);

			// RGGB pattern: RG_ROW==0 -> even row -> RG-line (or BGGR)
			// GBRG pattern: RG_ROW==1 ->  odd row -> RG-line (or GRBG)
			if ((row % 2) == RG_ROW)
			{
				const __m256i red = _mm256_blend_epi16(thisCurr, LRinterpol, 0xaa); // 0b10101010 = 0xaa
				const __m256i green = _mm256_blend_epi16(greenInterpol, thisCurr, 0xaa);
				const __m256i blue = _mm256_blend_epi16(crossInterpol, UDinterpol, 0xaa);
				return { red, green, blue };
			}
			else // GB-line
			{
				const __m256i red = _mm256_blend_epi16(UDinterpol, crossInterpol, 0xaa);
				const __m256i green = _mm256_blend_epi16(thisCurr, greenInterpol, 0xaa);
				const __m256i blue = _mm256_blend_epi16(LRinterpol, thisCurr, 0xaa);
				return { red, green, blue };
			}
		};

		// The pixels at the borders of the frame have no neighbours on one side. The frame is mirrored there, e.g. column 1 is
		// used in place of column -1. As both have the same Bayer colors, the missing colors are interpolated from the neighbours
		// that do exist. (With zeros instead, the border pixels would get only about half of the missing colors.)
		const std::ptrdiff_t lineLength = static_cast<std::ptrdiff_t>(width);
		const std::ptrdiff_t prevRow = lineNdx == 0 ? lineLength : -lineLength; // Offsets to the previous and to the following row.
		const std::ptrdiff_t nextRow = lineNdx == height - 1 ? -lineLength : lineLength;

		// The last element of the "current" vectors becomes the left neighbour of the first pixel -> pixel 1 of the line.
		thisRowCurrent = _mm256_set1_epi16(static_cast<std::int16_t>(pGray[1]));
		thisRowNext = loadVector(pGray);
		prevRowCurrent = _mm256_set1_epi16(static_cast<std::int16_t>(pGray[prevRow + 1]));
		prevRowNext = loadVector(pGray + prevRow);
		nextRowCurrent = _mm256_set1_epi16(static_cast<std::int16_t>(pGray[nextRow + 1]));
		nextRowNext = loadVector(pGray + nextRow);

		pRed = REVERSE == 0 ? cfaData.redCfaLine(row) : cfaData.blueCfaLine(row); // REVERSE==0: RGGB/GBRG, REVERSE==1: BGGR/GRBG
		pGreen = cfaData.greenCfaLine(row);
		pBlue = REVERSE == 0 ? cfaData.blueCfaLine(row) : cfaData.redCfaLine(row);

		for (size_t n = 1; n < nrVectors; ++n, pGray += VecSize, pRed += VecSize, pGreen += VecSize, pBlue += VecSize) // nrVectors - 1 iterations
		{
			thisRowLast = extract15(thisRowCurrent);
			thisRowCurrent = thisRowNext;
			thisRowNext = loadVector(pGray + VecSize);
			prevRowLast = extract15(prevRowCurrent);
			prevRowCurrent = prevRowNext;
			prevRowNext = loadVector(pGray + VecSize + prevRow);
			nextRowLast = extract15(nextRowCurrent);
			nextRowCurrent = nextRowNext;
			nextRowNext = loadVector(pGray + VecSize + nextRow);

			storePixel(debayer(thisRowLast, thisRowCurrent, extract0(thisRowNext), prevRowLast, prevRowCurrent, extract0(prevRowNext), nextRowLast, nextRowCurrent, extract0(nextRowNext)));
		}

		thisRowLast = extract15(thisRowCurrent);
		thisRowCurrent = thisRowNext;
		prevRowLast = extract15(prevRowCurrent);
		prevRowCurrent = prevRowNext;
		nextRowLast = extract15(nextRowCurrent);
		nextRowCurrent = nextRowNext;

		if (remainingPixels == 0)
		{
			// Last full vector, the right neighbour of its last pixel is mirrored.
			constexpr size_t Mirrored = VecSize - 2;
			storePixel(debayer(thisRowLast, thisRowCurrent, pGray[Mirrored], prevRowLast, prevRowCurrent, *(pGray + prevRow + Mirrored),
				nextRowLast, nextRowCurrent, *(pGray + nextRow + Mirrored)));
			pGray += VecSize;
		}
		else
		{
			thisRowNext = loadRemainingPixels(pGray + VecSize);
			prevRowNext = loadRemainingPixels(pGray + VecSize + prevRow);
			nextRowNext = loadRemainingPixels(pGray + VecSize + nextRow);

			// Last full vector
			storePixel(debayer(thisRowLast, thisRowCurrent, extract0(thisRowNext), prevRowLast, prevRowCurrent, extract0(prevRowNext), nextRowLast, nextRowCurrent, extract0(nextRowNext)));

			pGray += VecSize + remainingPixels;
			pRed += VecSize;
			pGreen += VecSize;
			pBlue += VecSize;

			// Process last few pixels that are less than a full vector.
			storeRemainingPixel(debayer(extract15(thisRowCurrent), thisRowNext, 0, extract15(prevRowCurrent), prevRowNext, 0, extract15(nextRowCurrent), nextRowNext, 0));
		}
	}
	return 0;
}
