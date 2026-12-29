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
	// stack of this filter goes into each of the output channels.
	//
	// The output channels are plain weighted sums of the stacks, so with
	// {"Ha", 1, 0, 0} and {"R", 1, 0, 0} the red channel is Ha + R, not their
	// average.  A multiplier of zero means "this filter doesn't contribute to
	// that channel"; a row with all three zero is allowed and is ignored (it
	// is how a filter can be kept in the table, but not used).
	//
	struct FilterMapping
	{
		QString filterName;		// As the user typed it, compared with sameFilter()
		double red{ 0.0 };		// Multiplier for the red output channel
		double green{ 0.0 };	// ... green
		double blue{ 0.0 };		// ... blue

		bool operator==(const FilterMapping&) const = default;
	};

	//
	// The user's choices for combining the stacks of several filters into
	// one colour image (RGB), or into a luminance + colour image (LRGB).
	//
	// They live in the Workspace (as Stacking/Channel_*) rather than in the
	// QSettings, so that they are saved in file lists with the other stacking
	// settings, and are seen by the command line program, which has no GUI to
	// set them from.  Use load() to read them and save() to write them back.
	//
	// RGB: every filter that has a non-zero multiplier is stacked and added
	// into the output channels it maps to.
	// LRGB: the same, then the luminance (the stack of the luminance filters,
	// or one made from the colour stacks if there are none) replaces the
	// brightness of the RGB image, to the extent given by luminanceBlend.
	//
	struct ChannelCombinationSettings
	{
		// How red, green and blue add up to the brightness of a pixel (Rec. 709).
		// The user may change them, but only by +/- 30%, which stops a typing
		// slip such as all three being zero (no brightness, so nothing to scale).
		static constexpr std::array<double, 3> defaultCoefficients{ 0.2126, 0.7152, 0.0722 };
		static constexpr double coefficientVariation{ 0.30 };

		bool operator==(const ChannelCombinationSettings&) const = default;

		bool enabled{ false };			// Combine the filters at all
		bool useLuminance{ false };		// false: RGB, true: LRGB
		// Which filters go into which output channels
		std::vector<FilterMapping> matrix{ defaultMatrix() };
		// The filter names of luminance frames.  The second is optional: if
		// both are given their stacks are averaged, so each counts equally
		// whatever the number of frames.  Frames with no filter name are also
		// treated as luminance when useLuminance is set.
		std::array<QString, 2> luminanceFilter{ QStringLiteral("L"), QString{} };
		// How much of the luminance replaces the brightness of the RGB image:
		// 0 leaves the RGB image as it was, 1 uses the luminance fully.
		double luminanceBlend{ 1.0 };	// 0..1, only used if useLuminance
		// The weights of R, G and B in the brightness of the RGB image, which
		// is what the luminance is matched to
		std::array<double, 3> luminanceCoefficients{ defaultCoefficients };	// R, G, B

		// The filters of a typical set: broadband R, G and B, with Ha and SII
		// (in the red) and OIII (in the blue) for narrowband data
		static std::vector<FilterMapping> defaultMatrix();

		static double minimumCoefficient(const size_t channel) noexcept
		{
			return defaultCoefficients[channel] * (1.0 - coefficientVariation);
		}
		static double maximumCoefficient(const size_t channel) noexcept
		{
			return defaultCoefficients[channel] * (1.0 + coefficientVariation);
		}

		// A filter name made safe to use as part of a file name: letters (of any
		// alphabet), digits and '-' are kept and anything else (spaces, '/', ...)
		// becomes '_'.  Used for the master flats and for the stack of each filter.
		static QString fileNamePart(const QString& filter);

		// Filter names are compared ignoring case and surrounding white space,
		// as FITS files and users are not consistent about either.
		static bool sameFilter(const QString& a, const QString& b);

		// Read the settings from the Workspace, with out of range values
		// forced into range, and save them back.
		static ChannelCombinationSettings load();
		void save() const;

		// Force the coefficients and the blend into their permitted ranges
		void clamp() noexcept;

		// Is this the filter of luminance frames?  Always false if luminance
		// isn't used.  An empty filter name counts as luminance, so that
		// unfiltered frames taken for luminance don't need a name.
		bool isLuminance(const QString& filter) const;
		// The row of the matrix for the filter, or null if it has none
		const FilterMapping* mappingFor(const QString& filter) const;
		// Do the frames of this filter go into the picture at all?  True if
		// it is luminance or has a non-zero multiplier.  Frames of other
		// filters are not stacked.
		bool isUsed(const QString& filter) const;
		// Where the filter comes in the order of stacking, the lowest first: luminance,
		// then the rows of the matrix, then the filters that aren't used.
		size_t stackingOrder(const QString& filter) const;
		// The luminance filters that are also rows of the matrix with a
		// non-zero multiplier: their frames would be used twice, as luminance
		// and as colour, so the user has to remove them from the matrix.  A row
		// with all multipliers zero is allowed.  An empty name in the result is a
		// row with no name, as frames with no filter name are luminance too.
		QStringList luminanceFiltersInMatrix() const;

		// The matrix as a single line of JSON, for the Workspace, whose values
		// are single items.  JSON also writes numbers the same way whatever the
		// locale of the user.  A string that isn't a valid matrix gives an
		// empty one.
		static QString matrixToString(const std::vector<FilterMapping>& matrix);
		static std::vector<FilterMapping> matrixFromString(const QString& string);
	};
}
