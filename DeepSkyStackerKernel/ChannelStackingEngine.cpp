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

		// Which filters have lights, and are they ones that matter?  A row of the table
		// for a filter that has no frames doesn't matter, and nor do frames of a filter
		// that isn't in the table (they are left out of the stack, and the recap says so)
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

		// Each output channel needs something to be made from, or it would be black.
		// Luminance doesn't count: it has no colour.
		constexpr const char* channelNames[3]{ "red", "green", "blue" };
		for (int c = 0; c < 3 && anyUsed; ++c)
			if (channelSources[c].empty())
				problems << tr("No light frames are assigned to the %1 channel.", "IDS_CHANNEL_NOCHANNEL").arg(channelNames[c]);

		// Frames that are neither mono nor Bayer can't be combined: a filter is a
		// single band of light, so a colour frame through one can only be a mistake
		// (or a one shot colour camera, whose colour can't be assigned to a filter)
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

		// If any flats are used, every filter has to have its own, because the vignetting
		// and dust shadows differ with the filter.  Not using flats at all is allowed.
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

		// The comet is in a different place in every frame, so the stars and the comet can't
		// both be aligned in the one stack, and each filter is stacked on its own here
		if (tasks.IsCometAvailable() && CAllStackingTasks::GetCometStackingMode() != CSM_STANDARD)
			problems << tr("Comet stacking can't be used with channel combination.", "IDS_CHANNEL_NOCOMET");

		// Several light tasks (of different groups, say) can give the same problem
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
			// The filter name is not translated, as it is whatever the user called it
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
// The steps are:
//   1. check the settings and the frames, and that plate solving was used,
//   2. pick the reference frame,
//   3. build the calibration masters once (they are shared by all the filters),
//   4. work out the size of the result from all the frames,
//   5. stack each filter into a master the size of the result, and save it,
//   6. combine the masters (ChannelCombine.cpp).
//
// The stacks are made by CStackingEngine objects of their own, in "channel mode"
// (frames become grey and are resampled to the scale of the reference), so that
// everything else (rejection, drizzle, background calibration) is as for a normal
// stack.  This engine only collects what is needed to describe the result.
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

	// Only the filters that go into the picture are stacked.  The others are
	// ignored rather than being an error, so that a night's lights can all be
	// added to the list whatever filters were used.
	std::vector<QString> filters;
	for (const QString& filter : tasks.lightFilters())
		if (settings.isUsed(filter))
			filters.push_back(filter);

	// Frames of different scales and orientations are aligned using plate solving only, so
	// it must have been on when the lights were registered and every light must be solved.
	// Star matching can't be used: the filters show different stars (narrowband and
	// broadband), and the scales differ for binned frames.
	if (!Workspace{}.value("Register/PlateSolve", false).toBool())
		return fail(QCoreApplication::translate("StackingEngine",
			"Channel combination needs plate solving.\n\nEnable \"Plate solve\" in the Register settings and register the light frames again.", "IDS_CHANNEL_PLATESOLVEOFF"));

	// A copy is used, as stacking changes the tasks, and the m_vStacks of a copy point
	// into the original's m_vTasks until ResolveTasks() is called
	CAllStackingTasks work{ tasks };
	work.ResolveTasks();
	AddLightFramesToList(work);

	// bitmapsToStack now has every light, with its registration data, so the plate solving
	// can be checked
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
	// Luminance has the finest detail, and the scale of the picture is its scale.  Green
	// is the colour the eye sees most detail in, so the best second choice.  The quality
	// scores of different filters aren't comparable, so luminance always wins, then
	// the filter with the biggest multiplier, and the quality only decides between
	// frames of the same filter.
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

	// The reference sets the scale of the picture, so any frame with a finer scale
	// (smaller arc seconds per pixel) than it would lose detail.  Binned frames
	// (coarser) are the expected case, and are resampled up.  The user is
	// asked rather than refused, as it may be what they want (a wide field L).
	// Super-pixel demosaicing halves the size, so doubles the scale.
	// The 1% allows for the error in the solved scale.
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

	// Build every calibration master once, rather than once per filter.  The
	// flats of each filter are built here, and found again by each filter's stack.
	if (!work.DoAllPreTasks(pProgress))
	{
		m_pProgress = nullptr;
		return false;
	}

	// The engines for the individual stacks are set up in the same way as this one
	const auto configure = [&](CStackingEngine& engine)
	{
		engine.SetChannelMode(true);
		engine.SetReferenceFrame(referenceFrame);
		engine.SetFileList(m_fileList);
		engine.SetSaveCalibrated(m_bSaveCalibrated);
		engine.SetSaveIntermediate(m_bSaveIntermediate);
	};

	// All the stacks must be the same size: find the size once, from every frame of every filter,
	// as a rectangle in the coordinates of the reference frame.  Each stack takes its size from
	// the same rectangle, whichever frames it has (in a mosaic it may only have some of the area).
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

	// Where the stacks of the filters are saved: the name of the result with the filter added,
	// in the same folder.  If there is no usable name the stacks are only kept in memory.
	fs::path masterBase;
	const bool saveMasters = GetDefaultOutputFileName(masterBase, m_fileList, true);

	std::vector<DSS::ChannelMaster> masters;
	bool ok = true;
	bool first = true;
	// The frames of all the filters, for the recap and for the description of the result
	std::vector<CLightFrameInfo> allFrames;
	m_fTotalExposure = 0;
	m_lNrStacked = 0;

	for (const QString& filter : filters)
	{
		// The tasks with only this filter's lights.  The calibration tasks are all kept, and
		// ResolveTasks() (in subsetForFilter) matches them to the lights again.
		CAllStackingTasks filterTasks = work.subsetForFilter(filter);
		if (filterTasks.GetNrLightFrames() == 0)
			continue;

		CStackingEngine engine;
		configure(engine);
		// The percentage kept applies to each filter in turn, as the quality scores
		// can only be compared between frames of the same filter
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

		// What the combined image reports comes from the stacks of all the filters.  The
		// ISO and gain are only reported if they were the same for all of them.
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

		// The reference is in every filter's list, but only as a stacked frame in its own filter's,
		// so a frame that is disabled in one list may be stacked in another
		for (auto& lfi : engine.bitmapsToStack)
		{
			auto existing = std::ranges::find(allFrames, lfi.filePath, &CLightFrameInfo::filePath);
			if (existing == allFrames.end())
				allFrames.push_back(lfi);
			else if (existing->m_bDisabled && !lfi.m_bDisabled)
				*existing = lfi;
		}

		// Keep each filter's stack, so that a later failure doesn't lose it, and so that the user can
		// process (or re-combine) them in other software.  They are 32 bit float, so lose nothing.
		// The name has anything but letters, digits, _ and - replaced, as filters may be called
		// things like "Ha 7nm" or "O/III".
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
		// So that the description of the result lists all the frames of all the filters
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
