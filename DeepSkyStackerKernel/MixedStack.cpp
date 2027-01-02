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
		if (workspace.value("Stacking/Channel_Enabled", false).toBool())
			problems << QCoreApplication::translate("StackingEngine",
				"Images of one filter that are from different cameras or telescopes can't be used for channel combination yet");
		if (workspace.value("Stacking/Mosaic", 0U).toUInt() == static_cast<uint>(SM_MOSAIC))
			problems << QCoreApplication::translate("StackingEngine",
				"Images from different cameras or telescopes can't be stacked as a mosaic yet.  Choose another mode on the Result tab of the Stacking settings");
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
		if (!mixedStacksEnabled() || tasks.isChannelCombining())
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
		Range all;
		std::map<std::uint32_t, Range> groups;
		const CFrameInfo* first = nullptr;
		bool sameType = true;
		bool anyColour = false;
		QStringList monoFilters;
		bool mainGroupUsed = false;
		QStringList unsolved, outdated;

		for (const CTaskInfo& task : tasks.m_vTasks)
		{
			mainGroupUsed = mainGroupUsed || (task.m_groupID == 0 && !task.m_vBitmaps.empty());
			if (task.m_TaskType != PICTURETYPE_LIGHTFRAME)
				continue;
			for (const CFrameInfo& frame : task.m_vBitmaps)
			{
				if (first == nullptr)
					first = &frame;
				else
					sameType = sameType && first->IsCompatible(frame);
				if (isColourLight(frame))
					anyColour = true;
				else
					monoFilters << frame.m_filterName;

				LightFrameInfo info;
				info.SetBitmap(frame.filePath);
				const QString name = QString::fromStdU16String(frame.filePath.filename().generic_u16string());
				if (const double scale = info.solvedPixelScale(); scale > 0.0)
				{
					all.add(scale);
					groups[task.m_groupID].add(scale);
					if (!info.distortionMeasured)
						outdated << name;
				}
				else
					unsolved << name;
			}
		}

		const bool oneScalePerGroup = std::ranges::all_of(groups, [](const auto& group) { return group.second.isOneScale(); });
		if (!oneScalePerGroup || (sameType && mainGroupUsed))
			result.warning = describeScaleDifferences(tasks);
		result.mixed = !sameType || (!all.isOneScale() && oneScalePerGroup && !mainGroupUsed);
		if (!result.mixed)
			return result;

		QStringList problems = mixedStackSettingProblems();
		if (const QString filters = mixedFilterProblem(anyColour, monoFilters); !filters.isEmpty())
			problems << filters;
		if (tasks.IsCometAvailable() && CAllStackingTasks::GetCometStackingMode() != CSM_STANDARD)
			problems << QCoreApplication::translate("StackingEngine", "Comet stacking can't be used for images from different cameras or telescopes");
		if (!unsolved.isEmpty())
			problems << QCoreApplication::translate("StackingEngine",
				"Images from different cameras or telescopes can only be aligned by plate solving, but these light frames haven't been solved:\n%1").arg(fileNamesForMessage(unsolved));
		if (!outdated.isEmpty())
			problems << QCoreApplication::translate("StackingEngine",
				"These light frames were registered by an older version, and have to be registered again:\n%1").arg(fileNamesForMessage(outdated));
		result.problem = problems.join("\n\n");
		return result;
	}

	void applyBackgroundCalibration(CMemoryBitmap& resampled, const BackgroundCalibrator& calibrator)
	{
		if (std::holds_alternative<NoneModel>(calibrator.getCalibratorVariant()))
			return;

		auto* const colour = dynamic_cast<C96BitFloatColorBitmap*>(&resampled);
		auto* const grey = dynamic_cast<C32BitFloatGrayBitmap*>(&resampled);
		ZASSERTSTATE(colour != nullptr || grey != nullptr);
		float* const red = colour != nullptr ? colour->m_Red.m_vPixels.data() : grey->m_vPixels.data();
		float* const green = colour != nullptr ? colour->m_Green.m_vPixels.data() : red;
		float* const blue = colour != nullptr ? colour->m_Blue.m_vPixels.data() : red;

		const int height = resampled.Height();
		const size_t width = static_cast<size_t>(resampled.Width());
		const int nrProcessors = Multitask::GetNrProcessors();
		// A pixel that has data must not become 0, as that means "no data"
		constexpr double Smallest = 1e-3;
#pragma omp parallel for schedule(static) default(shared) if(nrProcessors > 1)
		for (int y = 0; y < height; ++y)
		{
			const size_t begin = static_cast<size_t>(y) * width;
			for (size_t i = begin; i < begin + width; ++i)
			{
				if (red[i] == 0.0f && green[i] == 0.0f && blue[i] == 0.0f)
					continue;
				const auto [r, g, b] = calibrator.calibratePixel(red[i], green[i], blue[i]);
				red[i] = static_cast<float>(std::max(r, Smallest));
				if (colour != nullptr)
				{
					green[i] = static_cast<float>(std::max(g, Smallest));
					blue[i] = static_cast<float>(std::max(b, Smallest));
				}
			}
		}
	}
}
