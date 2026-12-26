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
#include <algorithm>
#include <concepts>
#include <span>
#include <vector>

//
// Robust statistics of the pixels of an image: the median, and the median absolute
// deviation (MAD).  Stars and nebulae cover too few pixels to have much influence on
// either, unlike the mean and the standard deviation.
//
namespace DSS
{
	// Statistics are estimated from about this many pixels by default: 2^20 is plenty
	// for a robust median, and a full size stack can have 100 million.
	inline constexpr size_t DefaultMaxSamples = 1'048'576;

	// For Gaussian noise the standard deviation (sigma) is this many times the MAD
	inline constexpr double MadToSigma = 1.4826;

	// The spacing of the samples to take from count pixels.  It is rounded down, so
	// there can be nearly twice maxSamples of them.
	constexpr size_t sampleStep(const size_t count, const size_t maxSamples = DefaultMaxSamples)
	{
		return std::max<size_t>(1, count / maxSamples);
	}

	// An evenly spaced sample of count pixels.  valueAt(i) returns the value of pixel i,
	// so the sample can be of something calculated, such as the luminance.
	template <std::invocable<size_t> ValueAt>
	std::vector<float> samplePixels(const size_t count, ValueAt&& valueAt, const size_t maxSamples = DefaultMaxSamples)
	{
		const size_t step = sampleStep(count, maxSamples);
		std::vector<float> samples;
		samples.reserve(count / step + 1);
		for (size_t i = 0; i < count; i += step)
			samples.push_back(valueAt(i));
		return samples;
	}

	// An evenly spaced sample of one plane of pixels
	std::vector<float> samplePixels(std::span<const float> plane, size_t maxSamples = DefaultMaxSamples);

	// The median, which is the mean of the middle two for an even number of values, and
	// zero if there are none.  This REORDERS the values, to avoid making a copy.
	double median(std::span<float> values);

	// The median of |value - centre|, where centre is normally the median of the values.
	// Multiply by MadToSigma to get an estimate of the noise.  The values are taken by
	// value as they are overwritten: use std::move if they aren't needed afterwards.
	double medianAbsoluteDeviation(std::vector<float> values, double centre);

	// As medianAbsoluteDeviation, around the median, but using only the lower half of the
	// values.  It is the same for noise, which is symmetrical, but nebulae and stars are
	// brighter than the sky, so have less influence on it.
	double lowerMedianAbsoluteDeviation(std::vector<float> values);
}
