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
#include <limits>
#include <map>
#include "MixedStack.h"
#include "MonoLuminance.h"
#include "ColorBitmap.h"
#include "GrayBitmap.h"
#include "Multitask.h"
#include "RegisterEngine.h"
#include "StackingTasks.h"
#include "Workspace.h"

namespace DSS
{
	bool mixedStacksEnabled()
	{
		return Workspace{}.value(MixedImagesKey, false).toBool();
	}

	QStringList mixedStackSettingProblems()
	{
		const Workspace workspace;
		QStringList problems;
		if (!workspace.value("Register/PlateSolve", false).toBool())
			problems << QCoreApplication::translate("StackingEngine",
				"Stacking images from different cameras or telescopes needs plate solving.  Enable \"Plate solve\" in the Register settings and register the light frames again");
		if (workspace.value("Stacking/Light_Method", static_cast<uint>(MBP_AVERAGE)).toUInt() == static_cast<uint>(MBP_ENTROPYAVERAGE))
			problems << QCoreApplication::translate("StackingEngine",
				"The entropy weighted average can't be used for images from different cameras or telescopes.  Choose another method on the Light tab of the Stacking settings");
		return problems;
	}

	QString mixedFilterProblem(const bool anyColour, const QStringList& monoFilters)
	{
		if (!anyColour)
			return {};
		QStringList wrong;
		for (const QString& filter : monoFilters)
			if (!isLuminanceFilter(filter) && !wrong.contains(filter.simplified(), Qt::CaseInsensitive))
				wrong << filter.simplified();
		if (wrong.isEmpty())
			return {};
		return QCoreApplication::translate("StackingEngine",
			"When monochrome and colour light frames are stacked together the monochrome ones are used as luminance, which isn't possible with the filter %1.  "
			"Use channel combination for these light frames instead").arg(wrong.join(", "));
	}

	bool isColourLight(const CFrameInfo& frame)
	{
		return frame.m_lNrChannels == 3 || frame.GetCFAType() != CFATYPE_NONE;
	}

	bool isSameScale(const double first, const double second)
	{
		// Less than this can be due to focusing, or the accuracy of the plate solution
		constexpr double Tolerance = 1.01;
		return std::max(first, second) <= std::min(first, second) * Tolerance;
	}

	const WCSInfo& bestSolution(const RegisteredFrame& frame)
	{
		return frame.solvedSip.ok ? frame.solvedSip : frame.solvedWCS;
	}

	MixedStackCheck checkMixedStack(const CAllStackingTasks& tasks)
	{
		MixedStackCheck result;
		if (!mixedStacksEnabled())
		{
			result.warning = describeScaleDifferences(tasks);
			return result;
		}

		struct Range
		{
			double smallest{ std::numeric_limits<double>::max() };
			double largest{ 0.0 };
			void add(const double scale)
			{
				smallest = std::min(smallest, scale);
				largest = std::max(largest, scale);
			}
			bool isOneScale() const { return largest == 0.0 || isSameScale(smallest, largest); }
		};
		// The lights that are stacked together: those of one filter with channel combination, otherwise all
		struct Lights
		{
			QString filter;
			Range all{};
			std::map<std::uint32_t, Range> groups{};
			const CFrameInfo* first{ nullptr };
			bool sameType{ true };
		};
		std::vector<Lights> stacks;
		const bool channels = tasks.isChannelCombining();
		bool anyColour = false;
		QStringList monoFilters;
		bool mainGroupUsed = false;
		QStringList unsolved, outdated, changed;

		for (const CTaskInfo& task : tasks.m_vTasks)
		{
			if (task.m_TaskType == PICTURETYPE_LIGHTFRAME && channels && !tasks.channelSettings().isUsed(task.m_filterName))
				continue;
			mainGroupUsed = mainGroupUsed || (task.m_groupID == 0 && !task.m_vBitmaps.empty());
			if (task.m_TaskType != PICTURETYPE_LIGHTFRAME)
				continue;
			const auto isSameStack = [&](const Lights& stack) { return !channels || ChannelCombinationSettings::sameFilter(stack.filter, task.m_filterName); };
			auto lights = std::ranges::find_if(stacks, isSameStack);
			if (lights == stacks.end())
				lights = stacks.insert(stacks.end(), Lights{ task.m_filterName });
			for (const CFrameInfo& frame : task.m_vBitmaps)
			{
				if (lights->first == nullptr)
					lights->first = &frame;
				else
					lights->sameType = lights->sameType && lights->first->IsCompatible(frame);
				if (isColourLight(frame))
					anyColour = true;
				else
					monoFilters << frame.m_filterName;

				LightFrameInfo info;
				info.SetBitmap(frame.filePath);
				const QString name = QString::fromStdU16String(frame.filePath.filename().generic_u16string());
				if (const double scale = info.solvedPixelScale(); scale > 0.0)
				{
					lights->all.add(scale);
					lights->groups[task.m_groupID].add(scale);
					if (!info.distortionMeasured)
						outdated << name;
					else if (!info.hasPresentImageSettings())
						changed << name;
				}
				else
					unsolved << name;
			}
		}

		for (const Lights& lights : stacks)
		{
			const bool oneScalePerGroup = std::ranges::all_of(lights.groups, [](const auto& group) { return group.second.isOneScale(); });
			if (result.warning.isEmpty() && (!oneScalePerGroup || (lights.sameType && mainGroupUsed)))
				result.warning = describeScaleDifferences(tasks);
			result.mixed = result.mixed || !lights.sameType || (!lights.all.isOneScale() && oneScalePerGroup && !mainGroupUsed);
		}
		if (!result.mixed)
			return result;

		QStringList problems = mixedStackSettingProblems();
		// With channel combination all the lights become grey, and the filter says what they are for
		if (const QString filters = mixedFilterProblem(anyColour && !channels, monoFilters); !filters.isEmpty())
			problems << filters;
		if (tasks.IsCometAvailable() && CAllStackingTasks::GetCometStackingMode() != CSM_STANDARD)
			problems << QCoreApplication::translate("StackingEngine", "Comet stacking can't be used for images from different cameras or telescopes");
		if (!unsolved.isEmpty())
			problems << QCoreApplication::translate("StackingEngine",
				"Images from different cameras or telescopes can only be aligned by plate solving, but these light frames haven't been solved:\n%1").arg(fileNamesForMessage(unsolved));
		if (!outdated.isEmpty())
			problems << QCoreApplication::translate("StackingEngine",
				"These light frames were registered by an older version, and have to be registered again:\n%1").arg(fileNamesForMessage(outdated));
		if (!changed.isEmpty())
			problems << QCoreApplication::translate("StackingEngine",
				"The white balance, brightness or colour scales in the RAW/FITS settings have changed since these light frames were registered, so they have to be registered again:\n%1")
				.arg(fileNamesForMessage(changed));
		result.problem = problems.join("\n\n");
		return result;
	}
}
