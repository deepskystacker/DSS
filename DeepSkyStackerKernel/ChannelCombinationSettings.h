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
#include <vector>

namespace DSS
{
	//
	// One row of the filter matrix: the multipliers that say how much of the
	// master stacked from this filter goes into each of the output channels.
	//
	struct FilterMapping
	{
		QString filterName;
		double red{ 0.0 };
		double green{ 0.0 };
		double blue{ 0.0 };

		bool operator==(const FilterMapping&) const = default;
	};

	//
	// The user's choices for combining the stacks of several filters into
	// one colour image (RGB), or into a luminance + colour image (LRGB).
	//
	// They live in the Workspace (as Stacking/Channel_*) so that they are
	// saved in file lists and are seen by the command line program.
	//
	struct ChannelCombinationSettings
	{
		// The luminance coefficients may only differ from these by +/- 30%.
		static constexpr std::array<double, 3> defaultCoefficients{ 0.2126, 0.7152, 0.0722 };
		static constexpr double coefficientVariation{ 0.30 };

		bool enabled{ false };
		bool useLuminance{ false };		// false: RGB, true: LRGB
		std::vector<FilterMapping> matrix{ defaultMatrix() };
		std::array<QString, 2> luminanceFilter{ QStringLiteral("L"), QString{} };
		double luminanceBlend{ 1.0 };	// 0..1, only used if useLuminance
		std::array<double, 3> luminanceCoefficients{ defaultCoefficients };	// R, G, B

		static std::vector<FilterMapping> defaultMatrix();

		static double minimumCoefficient(const size_t channel) noexcept
		{
			return defaultCoefficients[channel] * (1.0 - coefficientVariation);
		}
		static double maximumCoefficient(const size_t channel) noexcept
		{
			return defaultCoefficients[channel] * (1.0 + coefficientVariation);
		}

		// Filter names are compared ignoring case and surrounding white space.
		static bool sameFilter(const QString& a, const QString& b);

		static ChannelCombinationSettings load();
		void save() const;

		// Force the coefficients and the blend into their permitted ranges
		void clamp() noexcept;

		// An empty filter name is luminance when luminance is being used.
		bool isLuminance(const QString& filter) const;
		const FilterMapping* mappingFor(const QString& filter) const;
		// Luminance, or has a non-zero multiplier
		bool isUsed(const QString& filter) const;
		// The luminance filters that are also rows of the matrix with a non-zero multiplier, which would use
		// their frames twice.  A row with all multipliers zero is allowed.
		QStringList luminanceFiltersInMatrix() const;

		// The matrix as a single line of JSON, for the Workspace
		static QString matrixToString(const std::vector<FilterMapping>& matrix);
		static std::vector<FilterMapping> matrixFromString(const QString& string);
	};
}
