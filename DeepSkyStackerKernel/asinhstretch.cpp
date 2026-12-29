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
#include "RobustStatistics.h"
#include "StackedBitmap.h"
#include <algorithm>
#include <cmath>
#include <utility>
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
	// The whitePoint parameter is the level that the plain asinh function would take to full brightness.
	// Lowering it gives the fainter pixels more contrast.  To keep the detail in the brighter ones, such as the
	// core of a galaxy, the top of the range is compressed so that full scale fits in, rather than clipped.
	// At 1.0 nothing is compressed.
	//
	// The neutralSky option shifts the red, green and blue values so that the sky background is the same in all
	// three, which makes it grey.  There is only one black point, so without this a strong colour cast would
	// put the sky of one channel below it, and leave another far too bright.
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
	void StackedBitmap::asinhStretch(float beta, float offset, float whitePoint, bool human_luminance, bool neutralSky)
	{
		//
		// Nothing to do if beta and offset are zero and the white point is full scale, so just return without
		// doing anything
		//
		if (0.0f == beta && 0.0f == offset && whitePoint >= 1.0f)
			return;

		linear_ = false;

		// The white point has to be above the black point
		const float range = std::max(whitePoint - offset, MinAsinhWhitePoint);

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

		//
		// The function that is applied to the luminance.  Up to the shoulder it is the plain asinh function.  Above
		// that, the rest of its range, up to its value at full scale, is mapped smoothly to what is left below 1:
		//
		//		y = shoulder + (1 - shoulder) x slope x t / (1 + (slope - 1) x t)
		//
		// where t goes from 0 at the shoulder to 1 at full scale.  The slope is chosen so that the two parts join
		// without a kink.  With the white point at full scale it is 1, so there is no compression.
		//
		constexpr float shoulder{ 0.7f };
		const auto plain = [=](const float x) { return beta == 0.0f ? x : std::asinh(beta * x) / asinh_beta; };
		const float highest = std::max(1.0f, plain((1.0f - offset) / range));
		const float slope = (highest - shoulder) / (1.0f - shoulder);
		const auto stretch = [=](const float x)
		{
			const float y = plain(x);
			if (y <= shoulder)
				return y;
			const float t = std::min(1.0f, (y - shoulder) / (highest - shoulder));
			return shoulder + (1.0f - shoulder) * slope * t / (1.0f + (slope - 1.0f) * t);
		};

		std::int64_t i, n = m_lWidth * m_lHeight;
		if (!m_bMonochrome)		// colour image
		{
			//
			// What to add to each channel to make the sky neutral.  The sky level of all three becomes that of
			// the luminance, so the luminance doesn't change, and the same black point can be used with or
			// without this.  It has to be an addition, as a cast in the sky is light that has been added.
			//
			float shift[3] = { 0.0f, 0.0f, 0.0f };
			if (neutralSky)
			{
				float sky[3];
				for (int chan = 0; chan < 3; chan++)
				{
					std::vector<float> samples = samplePixels({ buf[chan], static_cast<size_t>(n) });
					// Leave out the parts of the image that no frame covers
					std::erase_if(samples, [](const float value) { return value <= 0.0f; });
					sky[chan] = static_cast<float>(median(samples));
				}
				const float luminanceSky = factor_red * sky[RLAYER] + factor_green * sky[GLAYER] + factor_blue * sky[BLAYER];
				for (int chan = 0; chan < 3; chan++)
					shift[chan] = luminanceSky - sky[chan];
			}

			//
			// For colour images, the transform function that is applied is:
			// 
			// pixel = (original - offset) x asinh(rgb_original x beta)
			//         ------------------------------------------------
			//                (rgb_original x asinh(beta))
			//
			// where original and rgb_original have been scaled so that the white point is 1.  The bright pixels are
			// then compressed: see above.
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
				// Black is where no frame covers the image, and must stay black
				if (val[RLAYER] <= 0.0f && val[GLAYER] <= 0.0f && val[BLAYER] <= 0.0f)
				{
					buf[RLAYER][i] = buf[GLAYER][i] = buf[BLAYER][i] = 0.0f;
					continue;
				}

				float prime[3];
				for (int chan = 0; chan < 3; chan++)
					prime[chan] = std::max(0.0f, (val[chan] + shift[chan] - offset) / range);

				float x = factor_red * prime[RLAYER] + factor_green * prime[GLAYER] + factor_blue * prime[BLAYER];
				float k = (x == 0.0f) ? 0.0f : stretch(x) / x;

				//
				// Perform rgbblend processing.  The values stretched by luminance must not be limited to 1, as
				// rgbblend needs to know by how much they are over.  It then mixes in just enough of the values
				// that were stretched independently, which are limited to 1, for the result to fit.
				//
				for (int chan = 0; chan < 3; chan++)
				{
					data.sf[chan] = prime[chan] * k;
					data.tf[chan] = stretch(prime[chan]);
				}
				rgbblend(&data, &buf[RLAYER][i], &buf[GLAYER][i], &buf[BLAYER][i], m_CB);
				// Rounding errors can take the result just over 1
				for (int chan = 0; chan < 3; chan++)
					buf[chan][i] = std::min(1.0f, buf[chan][i]);
			}
		}
		else    // Monochrome image
		{
#pragma omp parallel for schedule(static) if (nrProcessors > 1)
			for (i = 0; i < n; i++)
			{
				const float x = buf[RLAYER][i];
				float xprime = max(0.0f, (x - offset) / range);
				buf[RLAYER][i] = min(1.0f, stretch(xprime));
			}
		}
	}

	//
	// Autostretch parameters for the asinh stretch.
	//
	// The stretch maps a (black point corrected) luminance x in [0, 1] to
	//
	//		f(x) = asinh(beta * x) / asinh(beta)
	//
	// which always maps 1 to 1, where 1 is the white point.
	// For a fixed x < 1, f rises monotonically from x (beta -> 0) towards 1 (beta -> infinity),
	// so the beta that sends the sky background to the target is found by bisection.
	//
	// The sky background is used, as with the MTF autostretch, because it is the one level
	// that means the same in every image.  A high centile (such as the 90th) is just the
	// noise of the sky if there are only small objects, but part of the nebula if there is
	// a large one, so the first would be stretched too much and the second too little.
	//
	// The white point is set to a level that only the brightest stars, and perhaps the core of
	// a galaxy, are above.  If it were left at full scale, much of the range of brightness would be
	// kept for levels that hardly any pixels have, and the rest of the image would look flat.
	//
	void StackedBitmap::asinhComputeAutoStretchParameters(bool human_luminance, float& beta, float& blackPoint, float& whitePoint) const
	{
		// These two are the same as the defaults of the MTF autostretch
		constexpr float backgroundOffsetSigmas{ 2.8f };	// How far below the background to put the black point
		constexpr float targetBackground{ 0.125f };		// Brightness of the background after the stretch
		constexpr float whiteCentile{ 0.9996f };		// This fraction of the pixels is below the white point
		// The greatest distance from the black to the white point, as a fraction of what is possible.  In a star
		// field the stars alone would put the white point near full scale, and most of them would then look dim.
		constexpr float maximumRange{ 0.2f };
		// The least distance from the black to the white point, as a multiple of that from the black point to
		// the background.  Without it, the noise would fill the whole range if there is only sky in the image.
		constexpr float minimumRange{ 25.0f };

		beta = 0.0f;
		blackPoint = 0.0f;
		whitePoint = 1.0f;

		const std::int64_t n = static_cast<std::int64_t>(m_lWidth) * m_lHeight;
		if (n <= 0)
			return;

		const float factor[3] = {
			human_luminance ? 0.2126f : 1.0f / 3.0f,
			human_luminance ? 0.7152f : 1.0f / 3.0f,
			human_luminance ? 0.0722f : 1.0f / 3.0f };

		//
		// Subsample large images; a million samples gives ample precision for the median
		//
		std::vector<float> lum = samplePixels(static_cast<size_t>(n), [&](const size_t i)
		{
			const float value = m_bMonochrome
				? m_vRedPlane[i]
				: factor[0] * m_vRedPlane[i] + factor[1] * m_vGreenPlane[i] + factor[2] * m_vBluePlane[i];
			return std::max(0.0f, value);
		});

		//
		// Leave out the black pixels: they are where no frame covers the image (as in a
		// mosaic) or have been clipped, so they say nothing about the sky.
		//
		std::erase(lum, 0.0f);
		if (lum.empty())
			return;

		//
		// The black point goes just below the sky background.  In a typical astro image the
		// sky fills most of the frame, so its level is the median and its noise is estimated
		// from the median absolute deviation, which unlike the standard deviation is barely
		// affected by stars.  Only the pixels below the median are used for the noise, as
		// nebulosity is brighter than the sky.
		//
		const float background = static_cast<float>(median(lum));

		const auto white = lum.begin() + static_cast<std::ptrdiff_t>(whiteCentile * static_cast<double>(lum.size() - 1));
		std::nth_element(lum.begin(), white, lum.end());
		const float brightest = *white;

		const float sigma = static_cast<float>(MadToSigma * lowerMedianAbsoluteDeviation(std::move(lum)));

		//
		// If no noise can be measured (such as in an 8 bit image) the black point would be
		// at the background, which would then be black, so leave it at zero.
		//
		if (sigma > 0.0f)
			blackPoint = std::clamp(background - backgroundOffsetSigmas * sigma, 0.0f, MaxAsinhBlackPoint);

		// If these two limits conflict (when there is a lot of noise), the lower one is the more important
		const float highest = blackPoint + maximumRange * (1.0f - blackPoint);
		const float lowest = blackPoint + minimumRange * (background - blackPoint);
		whitePoint = std::clamp(std::max(std::min(brightest, highest), lowest), MinAsinhWhitePoint, 1.0f);

		// Position of the background between the black and the white point.  It is above zero,
		// as the background is, and the black point is below it.
		const float x = (background - blackPoint) / std::max(whitePoint - blackPoint, MinAsinhWhitePoint);

		// No stretching is needed (or possible) if the background is already at or above the target
		if (x >= targetBackground)
			return;

		const auto output = [x](float b) { return std::asinh(b * x) / std::asinh(b); };
		if (output(MaxAsinhBeta) < targetBackground)
		{
			beta = MaxAsinhBeta;		// Even the strongest stretch can't reach the target
			return;
		}

		// Bisect in the log domain, as beta spans several orders of magnitude
		float lo = std::log(1.0e-3f);
		float hi = std::log(MaxAsinhBeta);
		for (int iteration = 0; iteration < 50; ++iteration)
		{
			const float mid = 0.5f * (lo + hi);
			if (output(std::exp(mid)) < targetBackground)
				lo = mid;
			else
				hi = mid;
		}
		beta = std::exp(0.5f * (lo + hi));
	}
} // namespace DSS
