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
#include "avx_avg.h"
#include "dssrect.h"
#include "avx_support.h"
#include "avx_bitmap_util.h"
#include "TaskInfo.h"
#include "ztrace.h"

// *********************************************************************************************
// Sept. 2020: Only works for output bitmaps of type float (which is currently always the case).
// There is a static type check below.
// *********************************************************************************************

int AvxAccumulation::avxAccumulate(const int nrStackedBitmaps)
{
	int rval = 1;
	if (   doAccumulate<std::uint16_t, float>(nrStackedBitmaps) == 0
		|| doAccumulate<std::uint32_t, float>(nrStackedBitmaps) == 0
		|| doAccumulate<float, float>(nrStackedBitmaps) == 0)
	{
		rval = 0;
	}
	return AvxSupport::zeroUpper(rval);
}

template <class T_IN, class T_OUT>
int AvxAccumulation::doAccumulate(const int nrStackedBitmaps)
{
	// Output bitmap is always float
	if constexpr (!std::is_same<T_OUT, float>::value)
		return 1;

	if (!pOutputBitmap)
		return 1;

	const AvxBitmapUtil avxTempBitmap{ tempBitmap };

	if (!avxTempBitmap.bitmapHasCorrectType<T_IN>() || !AvxBitmapUtil{ *pOutputBitmap }.bitmapHasCorrectType<T_OUT>())
		return 1;

	auto* const pColorOutput = dynamic_cast<CColorBitmapT<T_OUT>*>(pOutputBitmap.get());
	auto* const pGrayOutput = dynamic_cast<CGrayBitmapT<T_OUT>*>(pOutputBitmap.get());

	if (pColorOutput == nullptr && pGrayOutput == nullptr)
		return 1;

	ZFUNCTRACE_RUNTIME();

	constexpr size_t vectorLen = 16;
	const int nrVectors = resultWidth / vectorLen;

	if (taskInfo.m_Method == MBP_FASTAVERAGE)
	{
		const __m256 nrStacked = _mm256_set1_ps(static_cast<float>(nrStackedBitmaps));
		const __m256 nrStacked1 = _mm256_set1_ps(static_cast<float>(nrStackedBitmaps + 1));

		const auto accumulate = [&nrStacked, &nrStacked1](const T_IN* pIn, T_OUT* pOut) -> void
		{
			const auto [newColorLo8, newColorHi8] = AvxSupport::read16PackedSingle(pIn);
			const auto [oldColorLo8, oldColorHi8] = AvxSupport::read16PackedSingle(pOut);
			// If T_OUT != float, then we need to change these lines (below too).
			_mm256_storeu_ps(pOut,     _mm256_div_ps(_mm256_fmadd_ps(oldColorLo8, nrStacked, newColorLo8), nrStacked1)); // (oldColor * nrStacked + newColor) / (nrStacked + 1)
			_mm256_storeu_ps(pOut + 8, _mm256_div_ps(_mm256_fmadd_ps(oldColorHi8, nrStacked, newColorHi8), nrStacked1));
		};

		if (avxTempBitmap.isColorBitmap())
		{
			const T_IN* pRed = avxTempBitmap.redPixels<T_IN>().data();
			const T_IN* pGreen = avxTempBitmap.greenPixels<T_IN>().data();
			const T_IN* pBlue = avxTempBitmap.bluePixels<T_IN>().data();
			T_OUT* pOutRed = pColorOutput->m_Red.m_vPixels.data();
			T_OUT* pOutGreen = pColorOutput->m_Green.m_vPixels.data();
			T_OUT* pOutBlue = pColorOutput->m_Blue.m_vPixels.data();

			for (int row = 0; row < resultHeight; ++row)
			{
				for (int counter = 0; counter < nrVectors; ++counter, pRed += vectorLen, pGreen += vectorLen, pBlue += vectorLen, pOutRed += vectorLen, pOutGreen += vectorLen, pOutBlue += vectorLen)
				{
					accumulate(pRed, pOutRed);
					accumulate(pGreen, pOutGreen);
					accumulate(pBlue, pOutBlue);
				}
				// Rest of line
				for (int n = nrVectors * vectorLen; n < resultWidth; ++n, ++pRed, ++pGreen, ++pBlue, ++pOutRed, ++pOutGreen, ++pOutBlue)
				{
					if constexpr (std::is_same_v<T_IN, std::uint32_t>)
					{
						*pOutRed = (*pOutRed * static_cast<float>(nrStackedBitmaps) + static_cast<float>(*pRed >> 16)) / static_cast<float>(nrStackedBitmaps + 1);
						*pOutGreen = (*pOutGreen * static_cast<float>(nrStackedBitmaps) + static_cast<float>(*pGreen >> 16)) / static_cast<float>(nrStackedBitmaps + 1);
						*pOutBlue = (*pOutBlue * static_cast<float>(nrStackedBitmaps) + static_cast<float>(*pBlue >> 16)) / static_cast<float>(nrStackedBitmaps + 1);
					}
					else
					{
						*pOutRed = (*pOutRed * static_cast<float>(nrStackedBitmaps) + static_cast<float>(*pRed)) / static_cast<float>(nrStackedBitmaps + 1);
						*pOutGreen = (*pOutGreen * static_cast<float>(nrStackedBitmaps) + static_cast<float>(*pGreen)) / static_cast<float>(nrStackedBitmaps + 1);
						*pOutBlue = (*pOutBlue * static_cast<float>(nrStackedBitmaps) + static_cast<float>(*pBlue)) / static_cast<float>(nrStackedBitmaps + 1);
					}
				}
			}
			return 0;
		}
		if (avxTempBitmap.isMonochromeBitmap())
		{
			const T_IN* pGray = avxTempBitmap.grayPixels<T_IN>().data();
			T_OUT* pOut = pGrayOutput->m_vPixels.data();

			for (int row = 0; row < resultHeight; ++row)
			{
				for (int counter = 0; counter < nrVectors; ++counter, pGray += vectorLen, pOut += vectorLen)
					accumulate(pGray, pOut);
				// Rest of line
				for (int n = nrVectors * vectorLen; n < resultWidth; ++n, ++pGray, ++pOut)
					if constexpr (std::is_same_v<T_IN, std::uint32_t>)
						*pOut = (*pOut * static_cast<float>(nrStackedBitmaps) + static_cast<float>(*pGray >> 16)) / static_cast<float>(nrStackedBitmaps + 1);
					else
						*pOut = (*pOut * static_cast<float>(nrStackedBitmaps) + static_cast<float>(*pGray)) / static_cast<float>(nrStackedBitmaps + 1);
			}
			return 0;
		}
		return 1;
	}
	else if (taskInfo.m_Method == MBP_MAXIMUM)
	{
		const auto maximum = [](const T_IN* pIn, T_OUT* pOut) -> void
		{
			const auto [newColorLo8, newColorHi8] = AvxSupport::read16PackedSingle(pIn);
			const auto [oldColorLo8, oldColorHi8] = AvxSupport::read16PackedSingle(pOut);
			_mm256_storeu_ps(pOut,     _mm256_max_ps(oldColorLo8, newColorLo8));
			_mm256_storeu_ps(pOut + 8, _mm256_max_ps(oldColorHi8, newColorHi8));
		};

		if (avxTempBitmap.isColorBitmap())
		{
			const T_IN* pRed = avxTempBitmap.redPixels<T_IN>().data();
			const T_IN* pGreen = avxTempBitmap.greenPixels<T_IN>().data();
			const T_IN* pBlue = avxTempBitmap.bluePixels<T_IN>().data();
			T_OUT* pOutRed = pColorOutput->m_Red.m_vPixels.data();
			T_OUT* pOutGreen = pColorOutput->m_Green.m_vPixels.data();
			T_OUT* pOutBlue = pColorOutput->m_Blue.m_vPixels.data();

			for (int row = 0; row < resultHeight; ++row)
			{
				for (int counter = 0; counter < nrVectors; ++counter, pRed += vectorLen, pGreen += vectorLen, pBlue += vectorLen, pOutRed += vectorLen, pOutGreen += vectorLen, pOutBlue += vectorLen)
				{
					maximum(pRed, pOutRed);
					maximum(pGreen, pOutGreen);
					maximum(pBlue, pOutBlue);
				}
				// Rest of line
				for (int n = nrVectors * vectorLen; n < resultWidth; ++n, ++pRed, ++pGreen, ++pBlue, ++pOutRed, ++pOutGreen, ++pOutBlue)
				{
					if constexpr (std::is_same_v<T_IN, std::uint32_t>)
					{
						*pOutRed = std::max(*pOutRed, static_cast<float>(*pRed >> 16));
						*pOutGreen = std::max(*pOutGreen, static_cast<float>(*pGreen >> 16));
						*pOutBlue = std::max(*pOutBlue, static_cast<float>(*pBlue >> 16));
					}
					else
					{
						*pOutRed = std::max(*pOutRed, static_cast<float>(*pRed));
						*pOutGreen = std::max(*pOutGreen, static_cast<float>(*pGreen));
						*pOutBlue = std::max(*pOutBlue, static_cast<float>(*pBlue));
					}
				}
			}
			return 0;
		}
		if (avxTempBitmap.isMonochromeBitmap())
		{
			const T_IN* pGray = avxTempBitmap.grayPixels<T_IN>().data();
			T_OUT* pOut = pGrayOutput->m_vPixels.data();

			for (int row = 0; row < resultHeight; ++row)
			{
				for (int counter = 0; counter < nrVectors; ++counter, pGray += vectorLen, pOut += vectorLen)
					maximum(pGray, pOut);
				// Rest of line
				for (int n = nrVectors * vectorLen; n < resultWidth; ++n, ++pGray, ++pOut)
					if constexpr (std::is_same_v<T_IN, std::uint32_t>)
						*pOut = std::max(*pOut, static_cast<float>(*pGray >> 16));
					else
						*pOut = std::max(*pOut, static_cast<float>(*pGray));
			}
			return 0;
		}
		return 1;
	}
	else if (taskInfo.m_Method == MBP_ENTROPYAVERAGE)
	{
		if (avxEntropy.pEntropyCoverage == nullptr)
			return 1;
		AvxBitmapUtil avxEntropyCoverageBitmap{ *avxEntropy.pEntropyCoverage };
		if (!avxEntropyCoverageBitmap.bitmapHasCorrectType<float>())
			return 1;

		if (avxEntropy.weightLayer.empty())
			return 1;

		// Both the color and the entropy of a pixel are sums over the parts of the input pixels that it got, so both contain its weight,
		// i.e. the sum of these fractions. Their product would contain the weight twice, but the coverage has it only once: pixels that the
		// frame covers only partly (along its edges) would become too dark. So the color needs to be divided by the weight.
		//
		// If a pixel got next to nothing, its color is mostly rounding error (the temp bitmap has integer values) -> ignore it.
		constexpr float MinimumWeight = 0.1f;
		// Integer colors are limited to this value. If the sum was cut off there, it must not be reduced any further.
		constexpr float Saturated = std::is_same_v<T_IN, float> ? std::numeric_limits<float>::max() : 65535.0f;

		const auto accumulate8 = [](const __m256 newColor, const __m256 newEntropy, const __m256 weight, T_OUT* pOut, float* pEntropyCoverage) -> void
		{
			const __m256 one = _mm256_set1_ps(1.0f);
			const __m256 isValid = _mm256_cmp_ps(weight, _mm256_set1_ps(MinimumWeight), _CMP_GE_OQ);
			const __m256 isSaturated = _mm256_cmp_ps(newColor, _mm256_set1_ps(Saturated), _CMP_GE_OQ);
			// Invalid pixels: the divisor 1 just prevents a division by zero, as their entropy is set to zero.
			const __m256 divisor = _mm256_blendv_ps(one, _mm256_blendv_ps(weight, _mm256_min_ps(weight, one), isSaturated), isValid);
			const __m256 color = _mm256_div_ps(newColor, divisor);
			const __m256 entropy = _mm256_and_ps(newEntropy, isValid);

			_mm256_storeu_ps(pEntropyCoverage, _mm256_add_ps(_mm256_loadu_ps(pEntropyCoverage), entropy)); // EntropyCoverage += Entropy
			_mm256_storeu_ps(pOut, _mm256_fmadd_ps(color, entropy, _mm256_loadu_ps(pOut))); // OutputBitmap += Color * Entropy
		};

		const auto average = [&accumulate8](const T_IN* pIn, T_OUT* pOut, const float* pEntropyLayer, float* pEntropyCoverage, const float* pWeight) -> void
		{
			const auto [newColorLo8, newColorHi8] = AvxSupport::read16PackedSingle(pIn);
			accumulate8(newColorLo8, _mm256_loadu_ps(pEntropyLayer), _mm256_loadu_ps(pWeight), pOut, pEntropyCoverage);
			accumulate8(newColorHi8, _mm256_loadu_ps(pEntropyLayer + 8), _mm256_loadu_ps(pWeight + 8), pOut + 8, pEntropyCoverage + 8);
		};

		// The same for a single pixel
		const auto averageSingle = [](const T_IN colorValue, T_OUT& out, const float entropy, float& entropyCoverage, const float weight) -> void
		{
			if (weight < MinimumWeight)
				return;
			float color;
			if constexpr (std::is_same_v<T_IN, std::uint32_t>)
				color = static_cast<float>(colorValue >> 16);
			else
				color = static_cast<float>(colorValue);
			entropyCoverage += entropy;
			out += color / (color >= Saturated ? std::min(weight, 1.0f) : weight) * entropy;
		};

		if (avxTempBitmap.isColorBitmap())
		{
			const T_IN* pRed = avxTempBitmap.redPixels<T_IN>().data();
			const T_IN* pGreen = avxTempBitmap.greenPixels<T_IN>().data();
			const T_IN* pBlue = avxTempBitmap.bluePixels<T_IN>().data();
			T_OUT* pOutRed = pColorOutput->m_Red.m_vPixels.data();
			T_OUT* pOutGreen = pColorOutput->m_Green.m_vPixels.data();
			T_OUT* pOutBlue = pColorOutput->m_Blue.m_vPixels.data();

			// Entropy
			const float* pEntropyRed = reinterpret_cast<const float*>(avxEntropy.redEntropyLayer.data());
			const float* pEntropyGreen = reinterpret_cast<const float*>(avxEntropy.greenEntropyLayer.data());
			const float* pEntropyBlue = reinterpret_cast<const float*>(avxEntropy.blueEntropyLayer.data());
			const float* pWeight = reinterpret_cast<const float*>(avxEntropy.weightLayer.data());
			float *pEntropyCovRed{ avxEntropyCoverageBitmap.redPixels<float>().data() }, *pEntropyCovGreen{ avxEntropyCoverageBitmap.greenPixels<float>().data() }, *pEntropyCovBlue{ &*avxEntropyCoverageBitmap.bluePixels<float>().data() };

			for (int row = 0; row < resultHeight; ++row)
			{
				for (int counter = 0; counter < nrVectors; ++counter,
					pRed += vectorLen, pGreen += vectorLen, pBlue += vectorLen,
					pOutRed += vectorLen, pOutGreen += vectorLen, pOutBlue += vectorLen,
					pEntropyRed += vectorLen, pEntropyGreen += vectorLen, pEntropyBlue += vectorLen,
					pEntropyCovRed += vectorLen, pEntropyCovGreen += vectorLen, pEntropyCovBlue += vectorLen, pWeight += vectorLen)
				{
					average(pRed, pOutRed, pEntropyRed, pEntropyCovRed, pWeight);
					average(pGreen, pOutGreen, pEntropyGreen, pEntropyCovGreen, pWeight);
					average(pBlue, pOutBlue, pEntropyBlue, pEntropyCovBlue, pWeight);
				}
				// Rest of line
				for (int n = nrVectors * vectorLen; n < resultWidth; ++n, ++pRed, ++pGreen, ++pBlue, ++pOutRed, ++pOutGreen, ++pOutBlue,
					++pEntropyRed, ++pEntropyGreen, ++pEntropyBlue, ++pEntropyCovRed, ++pEntropyCovGreen, ++pEntropyCovBlue, ++pWeight)
				{
					averageSingle(*pRed, *pOutRed, *pEntropyRed, *pEntropyCovRed, *pWeight);
					averageSingle(*pGreen, *pOutGreen, *pEntropyGreen, *pEntropyCovGreen, *pWeight);
					averageSingle(*pBlue, *pOutBlue, *pEntropyBlue, *pEntropyCovBlue, *pWeight);
				}
			}
			return 0;
		}
		if (avxTempBitmap.isMonochromeBitmap())
		{
			const T_IN* pGray = avxTempBitmap.grayPixels<T_IN>().data();
			T_OUT* pOut = pGrayOutput->m_vPixels.data();

			// Entropy
			const float* pEntropy = reinterpret_cast<const float*>(avxEntropy.redEntropyLayer.data());
			const float* pWeight = reinterpret_cast<const float*>(avxEntropy.weightLayer.data());
			float* pEntropyCov{ avxEntropyCoverageBitmap.grayPixels<float>().data() };

			for (int row = 0; row < resultHeight; ++row)
			{
				for (int counter = 0; counter < nrVectors; ++counter, pGray += vectorLen, pOut += vectorLen, pEntropy += vectorLen, pEntropyCov += vectorLen, pWeight += vectorLen)
					average(pGray, pOut, pEntropy, pEntropyCov, pWeight);
				// Rest of line
				for (int n = nrVectors * vectorLen; n < resultWidth; ++n, ++pGray, ++pOut, ++pEntropy, ++pEntropyCov, ++pWeight)
					averageSingle(*pGray, *pOut, *pEntropy, *pEntropyCov, *pWeight);
			}
			return 0;
		}
		return 1;
	}
	return 1;
}
