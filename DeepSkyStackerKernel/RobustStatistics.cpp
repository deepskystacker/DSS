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
#include "RobustStatistics.h"
#include <cmath>

namespace DSS
{
	std::vector<float> samplePixels(const std::span<const float> plane, const size_t maxSamples)
	{
		return samplePixels(plane.size(), [plane](const size_t i) { return plane[i]; }, maxSamples);
	}

	double median(const std::span<float> values)
	{
		if (values.empty())
			return 0.0;

		// nth_element is linear, where a sort is not
		const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
		std::nth_element(values.begin(), middle, values.end());
		const double upper = *middle;
		if (values.size() % 2 != 0)
			return upper;

		// Everything before middle is now no larger than it, so the other one of the
		// middle two is the largest of those.
		const double lower = *std::max_element(values.begin(), middle);
		return 0.5 * (lower + upper);
	}

	double medianAbsoluteDeviation(std::vector<float> values, const double centre)
	{
		for (float& value : values)
			value = static_cast<float>(std::abs(value - centre));
		return median(values);
	}

	double lowerMedianAbsoluteDeviation(std::vector<float> values)
	{
		// median() has moved the lower half of the values to the front.  For an odd
		// number of values, that includes the median itself.
		const double centre = median(values);
		values.resize((values.size() + 1) / 2);
		return medianAbsoluteDeviation(std::move(values), centre);
	}
}
