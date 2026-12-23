#include "pch.h"
#include "StackingEngine.h"
#include "ChannelStackingEngine.h"
#include "ChannelCombine.h"
#include "ChannelCombinationSettings.h"
#include "DSSProgress.h"
#include "MemoryBitmap.h"
#include "TIFFUtil.h"
#include "ztrace.h"
#include "Workspace.h"

namespace DSS
{
	QStringList validateChannelCombination(const CAllStackingTasks& tasks)
	{
		const auto tr = [](const char* text, const char* id) { return QCoreApplication::translate("StackingEngine", text, id); };
		const ChannelCombinationSettings& settings = tasks.channelSettings();
		QStringList problems;

		// Which filters have lights, and are they ones that matter?
		std::vector<const FilterMapping*> channelSources[3];
		bool anyUsed = false;
		for (const auto& task : tasks.m_vTasks)
		{
			if (task.m_TaskType != PICTURETYPE_LIGHTFRAME || task.m_vBitmaps.empty())
				continue;
			if (!settings.isUsed(task.m_filterName))
				continue;
			anyUsed = true;
			if (const auto* mapping = settings.mappingFor(task.m_filterName))
			{
				if (mapping->red != 0.0)
					channelSources[0].push_back(mapping);
				if (mapping->green != 0.0)
					channelSources[1].push_back(mapping);
				if (mapping->blue != 0.0)
					channelSources[2].push_back(mapping);
			}
		}
		if (!anyUsed)
			problems << tr("None of the light frames was taken through a filter used by the Channel Combination settings.", "IDS_CHANNEL_NOFILTERS");

		constexpr const char* channelNames[3]{ "red", "green", "blue" };
		for (int c = 0; c < 3 && anyUsed; ++c)
			if (channelSources[c].empty())
				problems << tr("No light frames are assigned to the %1 channel.", "IDS_CHANNEL_NOCHANNEL").arg(channelNames[c]);

		// Frames that are neither mono nor Bayer can't be combined
		for (const auto& task : tasks.m_vTasks)
		{
			if (task.m_TaskType != PICTURETYPE_LIGHTFRAME || !settings.isUsed(task.m_filterName))
				continue;
			for (const auto& frame : task.m_vBitmaps)
			{
				if (frame.m_lNrChannels == 3 && frame.GetCFAType() == CFATYPE_NONE)
				{
					problems << tr("%1 is a colour image.  Channel combination needs monochrome or Bayer (CFA) light frames.", "IDS_CHANNEL_COLOURLIGHT")
						.arg(QString::fromStdU16String(frame.filePath.filename().generic_u16string()));
					break; // One is enough
				}
			}
		}

		// If any flats are used, every filter has to have its own
		const bool anyFlats = std::ranges::any_of(tasks.m_vTasks, [](const CTaskInfo& t) { return t.m_TaskType == PICTURETYPE_FLATFRAME && !t.m_vBitmaps.empty(); });
		if (anyFlats)
		{
			for (const auto& stack : tasks.m_vStacks)
			{
				if (stack.m_pLightTask != nullptr && !stack.m_pLightTask->m_vBitmaps.empty()
					&& settings.isUsed(stack.m_pLightTask->m_filterName) && stack.m_pFlatTask == nullptr)
				{
					const QString& filter = stack.m_pLightTask->m_filterName;
					problems << tr("There are no flat frames for the filter \"%1\".", "IDS_CHANNEL_NOFLAT").arg(filter.isEmpty() ? tr("(none)", "IDS_CHANNEL_NOFILTER") : filter);
				}
			}
		}

		if (tasks.IsCometAvailable() && CAllStackingTasks::GetCometStackingMode() != CSM_STANDARD)
			problems << tr("Comet stacking can't be used with channel combination.", "IDS_CHANNEL_NOCOMET");

		problems.removeDuplicates();
		return problems;
	}

	QStringList describeChannelCombination(const CAllStackingTasks& tasks)
	{
		const ChannelCombinationSettings& settings = tasks.channelSettings();
		QStringList lines;
		lines << QCoreApplication::translate("StackingEngine", settings.useLuminance ? "Channel combination: LRGB" : "Channel combination: RGB", "IDS_CHANNEL_MODE");
		for (const auto& filter : tasks.lightFilters())
		{
			if (!settings.isUsed(filter))
				continue;
			int frames = 0;
			for (const auto& task : tasks.m_vTasks)
				if (task.m_TaskType == PICTURETYPE_LIGHTFRAME && ChannelCombinationSettings::sameFilter(task.m_filterName, filter))
					frames += static_cast<int>(task.m_vBitmaps.size());

			QString what;
			if (settings.isLuminance(filter))
				what = QCoreApplication::translate("StackingEngine", "luminance", "IDS_CHANNEL_LUMINANCE");
			if (const auto* mapping = settings.mappingFor(filter))
			{
				if (!what.isEmpty())
					what += ", ";
				// Numbers are shown the way the user's locale does
				const QLocale locale;
				what += QString("R x%1, G x%2, B x%3").arg(locale.toString(mapping->red, 'f', 1), locale.toString(mapping->green, 'f', 1), locale.toString(mapping->blue, 'f', 1));
			}
			lines << QString("%1: %2 - %3").arg(filter.isEmpty() ? QStringLiteral("-") : filter).arg(frames).arg(what);
		}
		return lines;
	}
}

//
// Channel combination.  Every filter is stacked on its own, all of them onto the
// one reference frame, so that the stacks are the same size and already aligned.
// The stacks are then combined as the channel combination settings say.
//
bool CStackingEngine::stackChannels(CAllStackingTasks& tasks, DSS::ProgressBars* const pProgress, std::shared_ptr<CMemoryBitmap>& rpBitmap)
{
	ZFUNCTRACE_RUNTIME();
	using DSS::ChannelCombinationSettings;

	const ChannelCombinationSettings settings = tasks.channelSettings();
	m_pProgress = pProgress;
	const auto fail = [&](const QString& message)
	{
		DSSBase::instance()->reportError(message, "");
		m_pProgress = nullptr;
		return false;
	};

	if (const QStringList problems = DSS::validateChannelCombination(tasks); !problems.isEmpty())
		return fail(problems.join('\n'));

	// Only the filters that go into the picture are stacked
	std::vector<QString> filters;
	for (const QString& filter : tasks.lightFilters())
		if (settings.isUsed(filter))
			filters.push_back(filter);

	// Frames of different scales and orientations are aligned using plate solving only, so
	// it must have been on when the lights were registered and every light must be solved.
	if (!Workspace{}.value("Register/PlateSolve", false).toBool())
		return fail(QCoreApplication::translate("StackingEngine",
			"Channel combination needs plate solving.\n\nEnable \"Plate solve\" in the Register settings and register the light frames again.", "IDS_CHANNEL_PLATESOLVEOFF"));

	CAllStackingTasks work{ tasks };
	work.ResolveTasks();
	AddLightFramesToList(work);

	const auto filterOf = [&](const CLightFrameInfo& lfi) -> const QString& { return lfi.m_filterName; };
	QStringList unsolved;
	for (const auto& lfi : bitmapsToStack)
	{
		const bool used = std::ranges::any_of(filters, [&](const QString& f) { return ChannelCombinationSettings::sameFilter(f, filterOf(lfi)); });
		if (used && !lfi.wcsInfo.ok)
			unsolved << QString::fromStdU16String(lfi.filePath.filename().generic_u16string());
	}
	if (!unsolved.isEmpty())
		return fail(QCoreApplication::translate("StackingEngine",
			"Channel combination needs every light frame to be plate solved.  These were not:\n%1\n\nRegister the light frames again with plate solving enabled.", "IDS_CHANNEL_NOTSOLVED")
			.arg(unsolved.join('\n')));

	// One reference frame for everything: the one chosen, else the best luminance frame,
	// or if there is no luminance the best frame of the filter that matters most to green.
	if (referenceFrame.empty())
	{
		const CLightFrameInfo* best = nullptr;
		double bestPriority = -1.0;
		for (const auto& lfi : bitmapsToStack)
		{
			if (!lfi.wcsInfo.ok)
				continue;
			double priority = 0.0;
			if (settings.isLuminance(filterOf(lfi)))
				priority = 1e9;
			else if (const auto* mapping = settings.mappingFor(filterOf(lfi)))
				priority = mapping->green;
			if (priority <= 0.0)
				continue;
			if (best == nullptr || priority > bestPriority || (priority == bestPriority && lfi.quality > best->quality))
			{
				best = &lfi;
				bestPriority = priority;
			}
		}
		if (best == nullptr)
			return fail(QCoreApplication::translate("StackingEngine", "No suitable reference frame was found for channel combination.", "IDS_CHANNEL_NOREFERENCE"));
		referenceFrame = best->filePath;
	}
	ZTRACE_RUNTIME("Channel combination reference frame: %s", referenceFrame.generic_u8string().c_str());

	// The frames must not be coarser than the reference, or detail would be lost
	if (const auto ref = std::ranges::find(bitmapsToStack, referenceFrame, &CLightFrameInfo::filePath);
		ref != bitmapsToStack.end() && ref->wcsInfo.ok && pProgress != nullptr)
	{
		const double refScale = ref->wcsInfo.pixelScale() * (ref->IsSuperPixel() ? 2 : 1);
		const bool finer = std::ranges::any_of(bitmapsToStack, [&](const CLightFrameInfo& lfi)
			{ return lfi.wcsInfo.ok && lfi.wcsInfo.pixelScale() * (lfi.IsSuperPixel() ? 2 : 1) < refScale * 0.99; });
		if (finer)
		{
			const QString text = QCoreApplication::translate("StackingEngine",
				"Some of the light frames have a finer pixel scale than the reference frame, so detail in them will be lost.\n\nDo you want to continue?", "IDS_CHANNEL_COARSEREFERENCE");
			if (!pProgress->warning(text))
			{
				m_pProgress = nullptr;
				return false;
			}
		}
	}

	// Build every calibration master once
	if (!work.DoAllPreTasks(pProgress))
	{
		m_pProgress = nullptr;
		return false;
	}

	const auto configure = [&](CStackingEngine& engine)
	{
		engine.SetChannelMode(true);
		engine.SetReferenceFrame(referenceFrame);
		engine.SetFileList(m_fileList);
		engine.SetSaveCalibrated(m_bSaveCalibrated);
		engine.SetSaveIntermediate(m_bSaveIntermediate);
	};

	// All the stacks must be the same size: find the size once, from every frame of every filter
	DSSRect rect;
	{
		CStackingEngine sizing;
		configure(sizing);
		CAllStackingTasks everything{ work };
		everything.ResolveTasks();
		if (!sizing.ComputeRectangle(everything, pProgress, rect))
			return fail(QCoreApplication::translate("StackingEngine", "The size of the colour image could not be worked out.", "IDS_CHANNEL_NORECT"));
	}
	m_rcResult = rect;

	fs::path masterBase;
	const bool saveMasters = GetDefaultOutputFileName(masterBase, m_fileList, true);

	std::vector<DSS::ChannelMaster> masters;
	bool ok = true;
	bool first = true;
	std::vector<CLightFrameInfo> allFrames;
	m_fTotalExposure = 0;
	m_lNrStacked = 0;

	for (const QString& filter : filters)
	{
		CAllStackingTasks filterTasks = work.subsetForFilter(filter);
		if (filterTasks.GetNrLightFrames() == 0)
			continue;

		CStackingEngine engine;
		configure(engine);
		engine.SetKeptPercentage(m_fKeptPercentage);
		engine.SetFixedRectangle(rect);

		std::shared_ptr<CMemoryBitmap> master;
		ZTRACE_RUNTIME("Channel combination: stacking filter '%s'", filter.toUtf8().constData());
		if (!engine.StackLightFrames(filterTasks, pProgress, master) || !master)
		{
			ok = false;
			break;
		}
		master->setFilterName(filter);

		// What the combined image reports comes from the stacks of all the filters
		m_fTotalExposure += engine.m_fTotalExposure;
		m_lNrStacked += engine.m_lNrStacked;
		m_lNrStackable += engine.m_lNrStackable.load();
		if (first)
		{
			m_lISOSpeed = engine.m_lISOSpeed;
			m_lGain = engine.m_lGain;
			m_DateTime = engine.m_DateTime;
			m_ExtraInfo = engine.m_ExtraInfo;
			first = false;
		}
		else
		{
			if (m_lISOSpeed != engine.m_lISOSpeed)
				m_lISOSpeed = 0;
			if (m_lGain != engine.m_lGain)
				m_lGain = -1;
		}

		// The reference is in every filter's list, but only as a stacked frame in its own filter's
		for (auto& lfi : engine.bitmapsToStack)
		{
			auto existing = std::ranges::find(allFrames, lfi.filePath, &CLightFrameInfo::filePath);
			if (existing == allFrames.end())
				allFrames.push_back(lfi);
			else if (existing->m_bDisabled && !lfi.m_bDisabled)
				*existing = lfi;
		}

		// Keep each filter's stack, so that a later failure doesn't lose it
		if (saveMasters && !masterBase.empty())
		{
			QString name = filter.isEmpty() ? QStringLiteral("L") : filter;
			name.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_-]+")), QStringLiteral("_"));
			fs::path file = masterBase;
			file.replace_filename(masterBase.stem().native() + fs::path{ QString("_%1").arg(name).toStdU16String() }.native() + masterBase.extension().native());
			WriteTIFF(file, master.get(), subBar(pProgress), TF_32BITGRAYFLOAT, TC_DEFLATE);
		}

		masters.push_back({ filter, std::move(master) });
	}

	if (ok)
	{
		bitmapsToStack = std::move(allFrames);
		bool synthetic = false;
		auto result = DSS::combineChannels(settings, masters, synthetic, nullptr);
		if (result)
		{
			result->SetExposure(m_fTotalExposure);
			result->SetISOSpeed(m_lISOSpeed);
			result->SetGain(m_lGain);
			result->SetNrFrames(m_lNrStacked);
			result->m_DateTime = m_DateTime;
			result->m_ExtraInfo = m_ExtraInfo;
			rpBitmap = result;
		}
		else
			ok = false;
	}

	m_pProgress = nullptr;
	return ok;
}
