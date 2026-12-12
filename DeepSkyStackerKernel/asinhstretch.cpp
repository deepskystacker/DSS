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
#include "DSSTools.h"
#include "Multitask.h"
#include "StackedBitmap.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace DSS 
{
	
	// The asinh, or inverse hyperbolic sine, stretch is a non-linear stretch that can be used to bring out
	// faint details in an image while preserving the overall structure and color balance.
	// 
	// The beta parameter controls the strength of the stretch, with higher values resulting in a more
	// pronounced stretch.
	// 
	// The offset parameter can be used to adjust the point at which the stretch begins (i.e the black point),
	// allowing for further fine-tuning of the final image.
	//
	//	The human_luminance option allows the stretch to be applied in a way that preserves the perceived
	//	luminance of the image, which can help to maintain a more natural appearance.
	//
	// When the Use Human-weighted Luminance option is not ticked, rgb_original is the mean of the three
	// pixel values; when it is set, the weighting changes to:
	// 
	//		0.2126 for the red value,
	//		0.7152 for the green value,	and
	//		0.0722 for the blue value
	// 
	// which gets results closer to human perceptual color balance.
	//
	//
	// Autostretch parameters for the asinh stretch.
	//
	// The stretch maps a (black point corrected) luminance x in [0, 1] to
	//
	//		f(x) = asinh(beta * x) / asinh(beta)
	//
	// which always maps 1 to 1, so the white point is automatically the full input value.
	// For a fixed x < 1, f rises monotonically from x (beta -> 0) towards 1 (beta -> infinity),
	// so the beta that sends the 90th centile to the target is found by bisection.
	//
	// The limits below match the range of the Stretch and Black Point controls.
	//
	void StackedBitmap::asinhComputeAutoStretchParameters(bool human_luminance, float& beta, float& blackPoint) const
	{
		constexpr float backgroundCentile{ 0.5f };		// Median = sky background level
		constexpr float backgroundOffsetSigmas{ 2.5f };	// How far below the background to put the black point
		constexpr float targetCentile{ 0.90f };
		constexpr float targetOutput{ 0.25f };
		constexpr float maxBeta{ 2000.0f };
		constexpr float maxBlackPoint{ 0.2f };
		constexpr std::int64_t maxSamples{ 1000000 };

		beta = 0.0f;
		blackPoint = 0.0f;

		const std::int64_t n = static_cast<std::int64_t>(m_lWidth) * m_lHeight;
		if (n <= 0)
			return;

		const float factor[3] = {
			human_luminance ? 0.2126f : 1.0f / 3.0f,
			human_luminance ? 0.7152f : 1.0f / 3.0f,
			human_luminance ? 0.0722f : 1.0f / 3.0f };

		//
		// Subsample large images; a million samples gives ample precision for the centiles
		//
		const std::int64_t stride = std::max<std::int64_t>(1, n / maxSamples);
		std::vector<float> lum;
		lum.reserve(static_cast<size_t>(n / stride) + 1);
		for (std::int64_t i = 0; i < n; i += stride)
		{
			const float value = m_bMonochrome
				? m_vRedPlane[i]
				: factor[0] * m_vRedPlane[i] + factor[1] * m_vGreenPlane[i] + factor[2] * m_vBluePlane[i];
			lum.push_back(std::max(0.0f, value));
		}

		const auto centile = [&lum](float fraction)
		{
			const size_t index = std::min(lum.size() - 1, static_cast<size_t>(fraction * static_cast<float>(lum.size())));
			std::nth_element(lum.begin(), lum.begin() + index, lum.end());
			return lum[index];
		};

		//
		// The black point goes just below the sky background.  In a typical astro image the
		// sky fills most of the frame, so its level is the median and its noise is estimated
		// from the median absolute deviation (MAD * 1.4826 ~ sigma for Gaussian noise, and
		// unlike the standard deviation it is barely affected by stars and nebulosity).
		//
		const float background = centile(backgroundCentile);
		std::vector<float> deviations(lum.size());
		std::ranges::transform(lum, deviations.begin(), [background](float v) { return std::abs(v - background); });
		const size_t madIndex = deviations.size() / 2;
		std::nth_element(deviations.begin(), deviations.begin() + madIndex, deviations.end());
		const float sigma = 1.4826f * deviations[madIndex];

		blackPoint = std::clamp(background - backgroundOffsetSigmas * sigma, 0.0f, maxBlackPoint);
		const float p90 = centile(targetCentile);

		// Position of the 90th centile once the black point has been removed
		const float x = (p90 - blackPoint) / (1.0f - blackPoint);

		// No stretching is needed (or possible) if the 90th centile is already at or above the target
		if (x >= targetOutput)
			return;
		// The 90th centile is at the black point (mostly empty image): use the strongest stretch
		if (x <= 0.0f)
		{
			beta = maxBeta;
			return;
		}

		const auto output = [x](float b) { return std::asinh(b * x) / std::asinh(b); };
		if (output(maxBeta) < targetOutput)
		{
			beta = maxBeta;		// Even the strongest stretch can't reach the target
			return;
		}

		// Bisect in the log domain, as beta spans several orders of magnitude
		float lo = std::log(1.0e-3f);
		float hi = std::log(maxBeta);
		for (int iteration = 0; iteration < 50; ++iteration)
		{
			const float mid = 0.5f * (lo + hi);
			if (output(std::exp(mid)) < targetOutput)
				lo = mid;
			else
				hi = mid;
		}
		beta = std::exp(0.5f * (lo + hi));
	}

	void StackedBitmap::asinhStretch(float beta, float offset, bool human_luminance)
	{
		//
		// Nothing to do if beta and offset are zero, so just return without doing anything
		//
		if (0.0f == beta && 0.0f == offset)
			return;

		float* buf[3] = {	
			m_vRedPlane.data(), 
			m_bMonochrome ? nullptr : m_vGreenPlane.data(),
			m_bMonochrome ? nullptr : m_vBluePlane.data() };

		const int nrProcessors{ Multitask::GetNrProcessors() };
		const bool do_channel[3] = { true, true, true };

		float m_CB = 1.0f;
		float asinh_beta = std::asinh(beta);
		float factor_red = human_luminance ? 0.2126f : 0.3333f;
		float factor_green = human_luminance ? 0.7152f : 0.3333f;
		float factor_blue = human_luminance ? 0.0722f : 0.3333f;
		const int RLAYER = 0, GLAYER = 1, BLAYER = 2;

		std::int64_t i, n = m_lWidth * m_lHeight;
		if (!m_bMonochrome)		// colour image
		{
			//
			// For colour images, the transform function that is applied is:
			// 
			// pixel = (original - offset) x asinh(rgb_original x beta)
			//         ------------------------------------------------
			//                (rgb_original x asinh(beta))
			//
			// rgb_original is computed from the pixel values of the three channels using the rgbblend algorithm
			// rather than using the average of the three  channels.
			//
			// If the average of the three channels were used for rgb_original, one or two channel values will be
			// greater than the average, and can therefore clip.   This can cause colour artefacts when bright,
			// strongly coloured regions of the image are stretched.   To mitigate this problem the RGB blend
			// algorithm was developed by the authors of the GHS Astro tool.
			// 
			// See the source of rgbblend in DSSTools.h for the full details.
			//
#pragma omp parallel for schedule(static) if (nrProcessors > 1)
			for (i = 0; i < n; i++)
			{
				blend_data data = { .sf = { 0.0f }, .tf = { 0.0f }, .do_channel = do_channel };
				float val[3] = { buf[RLAYER][i], buf[GLAYER][i], buf[BLAYER][i] };

				float prime[3];
				for (int chan = 0; chan < 3; chan++)
					prime[chan] = std::max(0.0f, (val[chan] - offset) / (1.0f - offset));

				float x = factor_red * prime[RLAYER] + factor_green * prime[GLAYER] + factor_blue * prime[BLAYER];
				float k = (x == 0.0f) ? 0.0f : (beta == 0.0f) ? 1.0f : asinhf(beta * x) / (x * asinh_beta);
				
				//
				// Perform rgbblend processing
				//
				for (int chan = 0; chan < 3; chan++)
				{
					data.sf[chan] = std::min(1.0f, std::max(0.0f, (prime[chan] * k)));
					data.tf[chan] = (prime[chan] == 0.0f) ? 0.0f : (beta == 0.0f) ? 1.0f : std::asinh(beta * prime[chan]) / (prime[chan] * asinh_beta);
				}
				rgbblend(&data, &buf[RLAYER][i], &buf[GLAYER][i], &buf[BLAYER][i], m_CB);
			}
		}
		else    // Monochrome image
		{
#pragma omp parallel for schedule(static) if (nrProcessors > 1)
			for (i = 0; i < n; i++)
			{
				float x, k;
				x = buf[RLAYER][i];
				float xprime = max(0.0f, (x - offset) / (1.0f - offset));
				k = (xprime == 0.0f) ? 0.0f : (beta == 0.0f) ? 1.0f : std::asinh(beta * xprime) / (xprime * asinh_beta);
				buf[RLAYER][i] = min(1.0f, max(0.0f, (xprime * k)));
			}
		}
	}
} // namespace DSS
