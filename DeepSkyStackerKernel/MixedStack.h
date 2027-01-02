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
#include <cstdint>
#include <functional>
#include <QStringList>
#include "wcsinfo.h"

class CAllStackingTasks;
class CFrameInfo;
class RegisteredFrame;

//
// A mixed stack is one whose lights were taken with different cameras or telescopes.
// Each combination of these is called a setup.  The lights are aligned by their
// plate solutions and resampled to a common grid, see SkyResampler.h.
//
namespace DSS
{
	// The name of the setting that permits mixed stacks, in the workspace
	inline constexpr const char* MixedImagesKey = "Stacking/MixedImages";
	bool mixedStacksEnabled();

	// What is wrong with the other settings for a mixed stack.  Each element is a sentence
	// without a full stop.
	QStringList mixedStackSettingProblems();

	// The same for the filters of the mono lights, or empty.  If there are colour lights too, the mono
	// lights are used as luminance, see MonoLuminance.h.  So they can't have any other filter.
	QString mixedFilterProblem(bool anyColour, const QStringList& monoFilters);
	bool isColourLight(const CFrameInfo& frame);

	struct MixedStackCheck
	{
		bool mixed{ false };	// Otherwise it is to be stacked in the ordinary way
		QString problem{};		// Why this mixed stack isn't possible, otherwise empty
		QString warning{};		// See describeScaleDifferences(), otherwise empty
	};
	//
	// Whether the lights are to be stacked as a mixed stack, which depends on their
	// types and image scales.  So they must have been registered.
	//
	// If only the scales differ, it is a mixed stack only if those of each group are the
	// same and nothing is in the Main Group.  Otherwise there is no way to know which
	// calibration frames belong to which telescope.
	//
	// With channel combination each filter is stacked by itself, so only the lights of the same filter are
	// compared.  It is a mixed stack if that is so for any of the filters.  The others are ignored if
	// channel combination doesn't use them.
	//
	MixedStackCheck checkMixedStack(const CAllStackingTasks& tasks);

	struct MixedStackDescription
	{
		QStringList lines{};		// What is stacked, one line for each setup.  Empty if it isn't a mixed stack
		QStringList notes{};		// Settings that are replaced by others, and what to expect
		QStringList warnings{};
	};
	//
	// What the user is told before a mixed stack is started.  This may be before the lights have been
	// registered, so some of the scales may not be known yet.
	// The reference frame is the one that the user has chosen, and is empty if there is none.
	//
	MixedStackDescription describeMixedStack(const CAllStackingTasks& tasks, const QString& referenceFrame,
		const std::function<QString(std::uint32_t)>& groupName);

	// Whether two image scales are the same, given the accuracy of a plate solution
	bool isSameScale(double first, double second);

	// The plate solution of a light with the distortion if that is known, otherwise without.
	// ok is false if it wasn't solved.
	const WCSInfo& bestSolution(const RegisteredFrame& frame);
}
