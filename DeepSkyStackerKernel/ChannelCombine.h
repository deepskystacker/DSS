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
#include <array>
#include <span>
#include <vector>
#include "ChannelCombinationSettings.h"
#include "DSSProgressFwd.h"

class CMemoryBitmap;

namespace DSS
{
	// The brightest value a picture can have (65535 in 16 bits), in the units of GetPixel()
	// and SetPixel().  It is what is saved as 1.0 (DATAMAX) in a floating point FITS file.
	inline constexpr double FullScale = 65535.0 / 256.0;

	// The stacked, grey image of all the frames taken through one filter.
	// All the stacks that are combined must be the same size and already
	// aligned with each other, as they are stacked onto one reference frame.
	// (Not called a master, as that is what the calibration files are called.)
	struct FilterStack
	{
		QString filter;		// As in the frames, matched with ChannelCombinationSettings
		std::shared_ptr<CMemoryBitmap> bitmap;
	};

	//
	// Bicubic (Catmull-Rom) resampling of one plane of pixels, stored a row at
	// a time.  Every result is limited to the range of the four source pixels
	// nearest to it: Catmull-Rom overshoots beside sharp edges, which would
	// show as dark rings round stars (and could go negative).
	//
	// This is used to bring binned frames up to the pixel scale of the
	// reference frame.  Pixel centres are used, so a 2x enlargement doesn't
	// shift the picture by half a pixel.
	//
	std::vector<float> resamplePlane(std::span<const float> source, int width, int height, int newWidth, int newHeight);

	//
	// Turns a calibrated light frame into the grey float bitmap that is stacked
	// when combining colours.  Bayer (CFA) frames are demosaiced with the
	// method that was selected and every pixel becomes (R + G + B) / 3.
	// If newWidth is not the width of the frame, the result is resampled to
	// newWidth x newHeight (used to bring binned frames to the reference scale).
	//
	std::shared_ptr<CMemoryBitmap> makeStackingGrey(const std::shared_ptr<CMemoryBitmap>& light, int newWidth, int newHeight, QPromise<void>* progress);

	// The sky background of an image (its median), and its noise (1.4826 * MAD:
	// the median absolute deviation, scaled so it equals the standard deviation
	// for Gaussian noise).  Both are robust: stars and nebulae cover too few
	// pixels to move a median, which a mean or standard deviation would not be.
	// Only a sample of about a million pixels is used, to be quick.
	double skyLevel(std::span<const float> plane);
	double skyNoise(std::span<const float> plane, double level);

	//
	// What a plane has to be multiplied by to have the same signal as the reference.  The sky must have
	// been subtracted from both.  Returns 0 if they have no signal in common.
	//
	double signalRatio(std::span<const float> reference, double referenceNoise, std::span<const float> plane, double noise);

	//
	// Luminance made from the (sky subtracted) stacks when there are no luminance frames.
	// Each stack is scaled to the signal level of the first, then weighted by 1 / noise^2
	// so that the result has the best signal to noise ratio.  (An unweighted average
	// would let a noisy narrowband stack spoil the result.)  The planes must be
	// the same size, any that aren't are ignored.
	//
	std::vector<float> syntheticLuminance(const std::vector<std::vector<float>>& planes);

	//
	// Makes the brightness of a colour image, which is the sum of its planes multiplied by the coefficients,
	// follow the luminance and keeps the ratios between the colours.  The luminance can have any scale.  The
	// sky must have been subtracted from all the planes, and the faint background isn't changed.
	// blend is 1 to use only the luminance for the brightness, and 0 for only that of the colours.
	//
	void scaleToLuminance(std::array<std::vector<float>, 3>& colour, std::span<const float> luminance,
		const std::array<double, 3>& coefficients, double blend);

	//
	// Combines the stacks as the settings say.  The result is a colour bitmap.
	// If luminance was wanted, but there were no luminance stacks, builtLuminance is set to
	// the synthetic luminance that was used, so that it can be saved.  Otherwise it is empty.
	// Returns an empty pointer if there is nothing to combine.
	//
	// The steps are:
	//   1. subtract the sky level from every stack,
	//   2. add each stack into the output channels it maps to (a weighted sum),
	//   3. with luminance, scale the colour so that its brightness follows the
	//      luminance (see the .cpp file),
	//   4. add the same pedestal to all channels, so that noise in the background
	//      isn't cut off at zero,
	//   5. scale down any pixel that is over full scale, keeping its colour.
	// Stacks that aren't the size of the first are ignored.
	//
	std::shared_ptr<CMemoryBitmap> combineChannels(const ChannelCombinationSettings& settings, const std::vector<FilterStack>& filterStacks,
		std::shared_ptr<CMemoryBitmap>& builtLuminance, QPromise<void>* progress = nullptr);
}
