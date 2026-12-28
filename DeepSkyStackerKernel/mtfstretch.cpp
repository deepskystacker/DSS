/****************************************************************************
**
** Copyright (C) 2026 Amila Sanjaya Karunarathna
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
#include <array>
#include <cstdint>
#include <algorithm>
#include <cmath>
#include <vector>
#include "DSSTools.h"
#include "Multitask.h"
#include "RobustStatistics.h"
#include "StackedBitmap.h"

namespace
{
	//
	// The Midtone Transfer Function (MTF) is a pixel-value remapping function used to
	// non-linearly stretch an image such that a chosen midtone value is moved to a target
	// brightness level.  It is the same function used by PixInsight's Screen Transfer
	// Function (STF) and Autostretch routines.
	//
	// Given a midtone balance parameter 'b' in (0, 1) and an input value 'x' in [0, 1]:
	//
	//   MTF(b, x) = ((b - 1) * x) / ((2*b - 1) * x - b)
	//
	// Special cases:
	//   MTF(b, 0) = 0
	//   MTF(b, 1) = 1
	//   MTF(0.5, x) = x   (identity)
	//

	//
	// Helper: compute the midtone balance parameter 'b' such that MTF(b, medianNorm) = target.
	//
	// Derivation (solving MTF(b, m) = t for b):
	//
	//   b = m * (t - 1) / (2 * t * m - t - m)
	//
	// where m = normalised median (after shadow clipping), t = target brightness.
	//
	static float computeMidtoneBalance(float medianNorm, float target)
	{
		// Guard against degenerate cases
		if (medianNorm <= 0.0f)
			return 0.5f;	// Identity - image is already black
		if (medianNorm >= 1.0f)
			return 0.5f;	// Identity - image is already white
		if (std::abs(medianNorm - target) < 1.0e-6f)
			return 0.5f;	// Already at target

		const float denom = 2.0f * target * medianNorm - target - medianNorm;
		if (std::abs(denom) < 1.0e-10f)
			return 0.5f;	// Avoid division by zero

		float b = medianNorm * (target - 1.0f) / denom;

		// Clamp to valid range (0, 1) exclusive
		b = std::clamp(b, 0.0001f, 0.9999f);

		return b;
	}

	//
	// Helper: apply the MTF to a single pixel value.
	//
	//   MTF(b, x) = ((b - 1) * x) / ((2*b - 1) * x - b)
	//
	static inline float applyMTF(float b, float x)
	{
		if (x <= 0.0f)
			return 0.0f;
		if (x >= 1.0f)
			return 1.0f;

		const float numerator = (b - 1.0f) * x;
		const float denominator = (2.0f * b - 1.0f) * x - b;

		if (std::abs(denominator) < 1.0e-10f)
			return x;

		return std::clamp(numerator / denominator, 0.0f, 1.0f);
	}

	//
	// The weights of red, green and blue in the luminance: those of human vision, as for the asinh stretch
	//
	constexpr std::array<float, 3> LuminanceWeights{ 0.2126f, 0.7152f, 0.0722f };

	//
	// To preserve the colours, all three channels have to be stretched with the same curve, but each has its own
	// midtone balance.  Fortunately the MTF has a property that solves this.  Written in terms of the "odds" of
	// a value, x / (1 - x), all it does is to multiply these by a constant:
	//
	//		y / (1 - y) = r * x / (1 - x)		where r = (1 - b) / b
	//
	// So the curve of each channel can be split into two that are applied one after the other, without changing
	// the result: first one that is different for each channel, and then one that is the same for all.
	//
	// The first ones make the channels match each other, just as the separate curves did.  In particular they make
	// the sky neutral if Autostretch was used with the channels not linked.  If the three midtone balances are
	// equal they do nothing.  The common curve does the actual stretching.
	//
	struct SplitMidtones
	{
		std::array<float, 3> matching;
		float common;
	};

	SplitMidtones splitMidtones(const float (&midtoneBalance)[3])
	{
		// The constant is zero or infinite at the ends of the range
		constexpr float Limit = 1.0e-5f;
		std::array<float, 3> logarithm;
		float mean = 0.0f;
		for (size_t channel = 0; channel < 3; ++channel)
		{
			const float b = std::clamp(midtoneBalance[channel], Limit, 1.0f - Limit);
			logarithm[channel] = std::log((1.0f - b) / b);
			mean += LuminanceWeights[channel] * logarithm[channel];
		}
		SplitMidtones result;
		result.common = 1.0f / (1.0f + std::exp(mean));
		for (size_t channel = 0; channel < 3; ++channel)
			result.matching[channel] = 1.0f / (1.0f + std::exp(logarithm[channel] - mean));
		return result;
	}
}

namespace DSS
{

	//
	// The MTF (Midtone Transfer Function) autostretch is a non-linear stretch that automatically 
	// evaluates the image statistics (median and MAD) to determine the optimal black point and 
	// midtone balance.
	//
	// When 'linked' is true, statistics are computed as the average across all channels,
	// preserving the existing colour balance of the image.
	//
	// When 'linked' is false, each channel has its own black point, which makes the sky background
	// neutral, but all are stretched by the same amount.  The usual method also takes that amount
	// from the MAD of each channel, but the MAD depends on any gradient as well as on the noise, and
	// these are hardly ever the same in all channels.  So the colours of the stars and nebulae would
	// depend on the gradient, and would change if that was removed.
	//
	void StackedBitmap::mtfComputeAutoStretchParameters(bool linked, MTFStretchParameters& parameters, float targetMedian, float shadowClipFactor)
	{
		const std::int64_t n = static_cast<std::int64_t>(m_lWidth) * m_lHeight;

		if (n == 0)
			return;

		float* buf[3] = {
			m_vRedPlane.data(),
			m_bMonochrome ? nullptr : m_vGreenPlane.data(),
			m_bMonochrome ? nullptr : m_vBluePlane.data()
		};

		const int numChannels = m_bMonochrome ? 1 : 3;

		// Per-channel statistics
		float median[3] = { 0.0f, 0.0f, 0.0f };
		float mad[3] = { 0.0f, 0.0f, 0.0f };
		float clipPoint[3] = { 0.0f, 0.0f, 0.0f };
		float midtoneBalance[3] = { 0.5f, 0.5f, 0.5f };


		for (int ch = 0; ch < numChannels; ch++)
		{
			//
			// Subsample the data to improve performance on large images
			//
			constexpr size_t MaxSamples = 250000;
			std::vector<float> samples = samplePixels({ buf[ch], static_cast<size_t>(n) }, MaxSamples);
			// The array called median hides the function
			median[ch] = static_cast<float>(DSS::median(samples));
			mad[ch] = static_cast<float>(medianAbsoluteDeviation(std::move(samples), median[ch]));
		}


		if (linked || m_bMonochrome)
		{
			// Linked mode: use average statistics across all channels
			float avgMedian = median[0];
			float avgMAD = mad[0];

			if (!m_bMonochrome)
			{
				avgMedian = (median[0] + median[1] + median[2]) / 3.0f;
				avgMAD = (mad[0] + mad[1] + mad[2]) / 3.0f;
			}

			// Shadow clipping point
			float c = std::max(0.0f, avgMedian - shadowClipFactor * avgMAD);

			// Normalise the median relative to the clipping range
			float medNorm = (1.0f - c > 1.0e-6f) ? (avgMedian - c) / (1.0f - c) : avgMedian;

			// Compute midtone balance
			float b = computeMidtoneBalance(medNorm, targetMedian);

			// Apply same values to all channels
			for (int ch = 0; ch < numChannels; ch++)
			{
				clipPoint[ch] = c;
				midtoneBalance[ch] = b;
			}
		}
		else
		{
			//
			// Unlinked mode: the black point is the same distance below the sky in all channels.
			// That distance is what determines how much a channel is stretched, so if it was limited
			// for just one of them (as the black point can't be negative) that one would differ.
			//
			const float distance = std::min(shadowClipFactor * (mad[0] + mad[1] + mad[2]) / 3.0f,
				std::min({ median[0], median[1], median[2] }));
			for (int ch = 0; ch < numChannels; ch++)
			{
				clipPoint[ch] = std::max(0.0f, median[ch] - distance);

				float medNorm = (1.0f - clipPoint[ch] > 1.0e-6f)
					? (median[ch] - clipPoint[ch]) / (1.0f - clipPoint[ch])
					: median[ch];

				midtoneBalance[ch] = computeMidtoneBalance(medNorm, targetMedian);
			}
		}

		float whitePoint[3] = { 1.0f, 1.0f, 1.0f };

		for (int ch = 0; ch < numChannels; ch++)
		{
			parameters.clipPoint[ch] = clipPoint[ch];
			parameters.midtoneBalance[ch] = midtoneBalance[ch];
			parameters.whitePoint[ch] = whitePoint[ch];
		}

		return; 
#if (0)
		if (m_bMonochrome)
		{
			const float c = clipPoint[0];
			const float b = midtoneBalance[0];
			const float w = whitePoint[0];
			const float range = w - c;

#pragma omp parallel for schedule(static) if (nrProcessors > 1)
			for (std::int64_t i = 0; i < n; i++)
			{
				// Rescale: clip shadows and normalise to [0, 1]
				float x = (range > 1.0e-6f) ? std::clamp((buf[0][i] - c) / range, 0.0f, 1.0f) : 0.0f;
				buf[0][i] = applyMTF(b, x);
			}
		}
		else
		{
			const float cR = clipPoint[0], cG = clipPoint[1], cB = clipPoint[2];
			const float bR = midtoneBalance[0], bG = midtoneBalance[1], bB = midtoneBalance[2];
			const float wR = whitePoint[0], wG = whitePoint[1], wB = whitePoint[2];
			const float rangeR = wR - cR, rangeG = wG - cG, rangeB = wB - cB;

#pragma omp parallel for schedule(static) if (nrProcessors > 1)
			for (std::int64_t i = 0; i < n; i++)
			{
				float xR = (rangeR > 1.0e-6f) ? std::clamp((buf[0][i] - cR) / rangeR, 0.0f, 1.0f) : 0.0f;
				float xG = (rangeG > 1.0e-6f) ? std::clamp((buf[1][i] - cG) / rangeG, 0.0f, 1.0f) : 0.0f;
				float xB = (rangeB > 1.0e-6f) ? std::clamp((buf[2][i] - cB) / rangeB, 0.0f, 1.0f) : 0.0f;

				buf[0][i] = applyMTF(bR, xR);
				buf[1][i] = applyMTF(bG, xG);
				buf[2][i] = applyMTF(bB, xB);
			}
		}
#endif
	}

	//
	// Manual MTF Stretch
	//
	// The curve gets flatter towards the bright end, so if red, green and blue are stretched separately, the
	// differences between them get smaller and the colours of anything bright fade towards white.
	//
	// To prevent that the luminance is stretched instead, and all three channels are multiplied by the same
	// factor, which keeps their ratios.  preserveColour is how much of that result to use: with 0 the channels are
	// just stretched separately, and with 1 as much colour is kept as fits into the range of brightness.
	//
	void StackedBitmap::mtfStretch(const MTFStretchParameters& parameters, const float preserveColour)
	{
		const int nrProcessors{ ::Multitask::GetNrProcessors() };
		const std::int64_t n = static_cast<std::int64_t>(m_lWidth) * m_lHeight;

		if (n == 0)
			return;

		// With the default parameters nothing changes, so the image can still be linear
		if (std::ranges::any_of(parameters.clipPoint, [](const float value) { return value != 0.0f; })
			|| std::ranges::any_of(parameters.midtoneBalance, [](const float value) { return value != 0.5f; })
			|| std::ranges::any_of(parameters.whitePoint, [](const float value) { return value != 1.0f; }))
			linear_ = false;

		float* buf[3] = {
			m_vRedPlane.data(),
			m_bMonochrome ? nullptr : m_vGreenPlane.data(),
			m_bMonochrome ? nullptr : m_vBluePlane.data()
		};

		const float rangeR = parameters.whitePoint[0] - parameters.clipPoint[0];
		const float rangeG = parameters.whitePoint[1] - parameters.clipPoint[1];
		const float rangeB = parameters.whitePoint[2] - parameters.clipPoint[2];

		if (m_bMonochrome)
		{
			#pragma omp parallel for schedule(static) if (nrProcessors > 1)
			for (std::int64_t i = 0; i < n; i++)
			{
				float x = (rangeR > 1.0e-6f) ? std::clamp((buf[0][i] - parameters.clipPoint[0]) / rangeR, 0.0f, 1.0f) : 0.0f;
				buf[0][i] = applyMTF(parameters.midtoneBalance[0], x);
			}
		}
		else if (preserveColour > 0.0f)
		{
			const SplitMidtones midtones = splitMidtones(parameters.midtoneBalance);
			const float amount = std::min(preserveColour, 1.0f);
			const float range[3] = { rangeR, rangeG, rangeB };
			const bool doChannel[3] = { true, true, true };

			#pragma omp parallel for schedule(static) if (nrProcessors > 1)
			for (std::int64_t i = 0; i < n; i++)
			{
				float value[3];
				float luminance = 0.0f;
				for (size_t channel = 0; channel < 3; ++channel)
				{
					const float x = range[channel] > 1.0e-6f ? (buf[channel][i] - parameters.clipPoint[channel]) / range[channel] : 0.0f;
					value[channel] = applyMTF(midtones.matching[channel], x);	// Limits it to 0 ... 1
					luminance += LuminanceWeights[channel] * value[channel];
				}
				const float factor = luminance > 0.0f ? applyMTF(midtones.common, luminance) / luminance : 0.0f;

				//
				// A strongly coloured pixel may need more than full brightness in one channel to keep its colour.
				// So the values that keep it must not be limited here: rgbblend then mixes in just enough of the
				// separately stretched ones, which never exceed 1, for the result to fit.
				//
				blend_data data{ .sf = { 0.0f }, .tf = { 0.0f }, .do_channel = doChannel };
				for (size_t channel = 0; channel < 3; ++channel)
				{
					data.sf[channel] = value[channel] * factor;
					data.tf[channel] = applyMTF(midtones.common, value[channel]);
				}
				rgbblend(&data, &buf[0][i], &buf[1][i], &buf[2][i], amount);
				// Rounding errors can take the result just over 1
				for (size_t channel = 0; channel < 3; ++channel)
					buf[channel][i] = std::min(1.0f, buf[channel][i]);
			}
		}
		else
		{
			#pragma omp parallel for schedule(static) if (nrProcessors > 1)
			for (std::int64_t i = 0; i < n; i++)
			{
				float xR = (rangeR > 1.0e-6f) ? std::clamp((buf[0][i] - parameters.clipPoint[0]) / rangeR, 0.0f, 1.0f) : 0.0f;
				float xG = (rangeG > 1.0e-6f) ? std::clamp((buf[1][i] - parameters.clipPoint[1]) / rangeG, 0.0f, 1.0f) : 0.0f;
				float xB = (rangeB > 1.0e-6f) ? std::clamp((buf[2][i] - parameters.clipPoint[2]) / rangeB, 0.0f, 1.0f) : 0.0f;

				buf[0][i] = applyMTF(parameters.midtoneBalance[0], xR);
				buf[1][i] = applyMTF(parameters.midtoneBalance[1], xG);
				buf[2][i] = applyMTF(parameters.midtoneBalance[2], xB);
			}
		}
	}

} // namespace DSS
