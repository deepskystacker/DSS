#include "pch.h"
#include "StackingEngine.h"
#include "ChannelStackingEngine.h"
#include "ChannelCombine.h"
#include "ChannelCombinationSettings.h"
#include "DSSProgress.h"
#include "MemoryBitmap.h"
#include "MixedStack.h"
#include "FITSUtil.h"
#include "TIFFUtil.h"
#include "ztrace.h"
#include "Workspace.h"
#include <QScopeGuard>

namespace DSS
{
	QStringList validateChannelCombination(const CAllStackingTasks& tasks)
	{
		const ChannelCombinationSettings& settings = tasks.channelSettings();
		QStringList problems;

		// Frames of different scales and orientations are aligned using plate solving only, so
		// it must have been on when the lights were registered and every light must be solved.
		// Star matching can't be used: the filters show different stars (narrowband and
		// broadband), and the scales differ for binned frames.
		if (!Workspace{}.value("Register/PlateSolve", false).toBool())
			problems << QCoreApplication::translate("StackingEngine",
				"Channel combination needs plate solving.\n\nEnable \"Plate solve\" in the Register settings and register the light frames again.");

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
			problems << QCoreApplication::translate("StackingEngine", "None of the light frames was taken through a filter used by the Channel Combination settings.");

		// Each output channel needs something to be made from, or it would be black.
		// Luminance doesn't count: it has no colour.
		// The channels are named by letter, as in the headings of the output channel table.
		// The letters are the same in every language, so they don't need translating.
		constexpr const char* channelNames[3]{ "R", "G", "B" };
		for (int c = 0; c < 3 && anyUsed; ++c)
			if (channelSources[c].empty())
				problems << QCoreApplication::translate("StackingEngine", "No light frames are assigned to the %1 channel.").arg(channelNames[c]);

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
					problems << QCoreApplication::translate("StackingEngine", "%1 is a colour image.  Channel combination needs monochrome or Bayer (CFA) light frames.")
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
					problems << QCoreApplication::translate("StackingEngine", "There are no flat frames for the filter \"%1\".").arg(filter.isEmpty() ? QCoreApplication::translate("StackingEngine", "(none)") : filter);
				}
			}
		}

		// The comet is in a different place in every frame, so the stars and the comet can't
		// both be aligned in the one stack, and each filter is stacked on its own here
		if (tasks.IsCometAvailable() && CAllStackingTasks::GetCometStackingMode() != CSM_STANDARD)
			problems << QCoreApplication::translate("StackingEngine", "Comet stacking can't be used with channel combination.");

		// Several light tasks (of different groups, say) can give the same problem
		problems.removeDuplicates();
		return problems;
	}

	QStringList describeChannelCombination(const CAllStackingTasks& tasks)
	{
		const ChannelCombinationSettings& settings = tasks.channelSettings();
		QStringList lines;
		// Each string is given to translate() whole, as lupdate can only find literals
		lines << (settings.useLuminance ? QCoreApplication::translate("StackingEngine", "Channel combination: LRGB")
			: QCoreApplication::translate("StackingEngine", "Channel combination: RGB"));
		bool anyFilter = false;
		bool anyLuminance = false;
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
				what = QCoreApplication::translate("StackingEngine", "luminance");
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
			anyFilter = true;
			anyLuminance = anyLuminance || settings.isLuminance(filter);
		}
		// Say so, as it may be a surprise: the name of the luminance filter in the settings may
		// just not be the one in the files.  combineChannels() makes it in the same case.
		if (settings.useLuminance && anyFilter && !anyLuminance)
			lines << QCoreApplication::translate("StackingEngine", "There are no luminance frames, so a synthetic luminance will be built from the filters above.");
		return lines;
	}

	QString filterSubject(const QString& filter, const std::vector<QString>& filters)
	{
		const auto it = std::ranges::find_if(filters, [&](const QString& f) { return ChannelCombinationSettings::sameFilter(f, filter); });
		return QString("%1 (%2/%3)").arg(
			filter.isEmpty() ? QCoreApplication::translate("StackingEngine", "(none)") : filter,
			QString::number(it - filters.begin() + 1), QString::number(filters.size()));
	}

	fs::path filterStackFile(const fs::path& result, const QString& filterName, const bool asTIFF)
	{
		const QStringList tiffExtensions{ ".tif", ".tiff" };
		const QStringList fitsExtensions{ ".fits", ".fit", ".fts" };

		fs::path name = result.stem();
		fs::path extension = result.extension();
		const QString current = QString::fromStdU16String(extension.u16string());
		const bool isTIFF = tiffExtensions.contains(current, Qt::CaseInsensitive);
		const bool isFITS = fitsExtensions.contains(current, Qt::CaseInsensitive);

		// Anything else after a dot is part of the name, such as "M31.2026"
		if (!isTIFF && !isFITS)
			name = result.filename();
		if (asTIFF ? !isTIFF : !isFITS)
			extension = asTIFF ? ".tif" : ".fits";

		name += fs::path{ QString("_%1").arg(filterName).toStdU16String() };
		name += extension;
		return result.parent_path() / name;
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
//   5. stack each filter, at the size of the result, and save its stack,
//   6. combine the stacks (ChannelCombine.cpp).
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
	// added to the list whatever filters were used.  They are in the order of the settings.
	// That matters for a synthetic luminance, as the first sets the level of the others.
	std::vector<QString> filters;
	for (const QString& filter : tasks.lightFilters())
		if (settings.isUsed(filter))
			filters.push_back(filter);

	// A copy is used, as stacking changes the tasks.  It has only the lights of the filters that
	// are used, so that the others (which may not be plate solved, or be of another scale or
	// field) have no effect on the size of the result or the checks that follow.
	CAllStackingTasks work = tasks.subsetForFilters(filters);
	AddLightFramesToList(work);

	// bitmapsToStack now has every light, with its registration data, so whether each one was
	// plate solved can be checked (that it is turned on was checked with the settings, above)
	const auto filterOf = [&](const LightFrameInfo& lfi) -> const QString& { return lfi.m_filterName; };
	QStringList unsolved;
	for (const auto& lfi : bitmapsToStack)
	{
		const bool used = std::ranges::any_of(filters, [&](const QString& f) { return ChannelCombinationSettings::sameFilter(f, filterOf(lfi)); });
		if (used && !lfi.wcsInfo.ok)
			unsolved << QString::fromStdU16String(lfi.filePath.filename().generic_u16string());
	}
	if (!unsolved.isEmpty())
		return fail(QCoreApplication::translate("StackingEngine",
			"Channel combination needs every light frame to be plate solved.  These were not:\n%1\n\nRegister the light frames again with plate solving enabled.")
			.arg(unsolved.join('\n')));

	// If the lights of any filter are from different cameras or telescopes, all the filters are stacked as mixed
	// stacks.  The ordinary way leaves the distortion of the reference frame in the result, and the
	// other doesn't, so the colours wouldn't match towards the edges.
	const DSS::MixedStackCheck mixedCheck = DSS::mixedStacksEnabled() ? DSS::checkMixedStack(work) : DSS::MixedStackCheck{};
	if (!mixedCheck.problem.isEmpty())
		return fail(mixedCheck.problem);

	// One reference frame for everything: the one chosen, else the best luminance frame,
	// or if there is no luminance the best frame of the filter that matters most to green.
	// Luminance has the finest detail, and the scale of the picture is its scale.  Green
	// is the colour the eye sees most detail in, so the best second choice.  The quality
	// scores of different filters aren't comparable, so luminance always wins, then
	// the filter with the biggest multiplier, and the quality only decides between
	// frames of the same filter.  In a mixed stack that is only so for the same scale, so there
	// the finest scale comes before the quality.
	if (referenceFrame.empty())
	{
		const LightFrameInfo* best = nullptr;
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
			const auto isBetter = [&lfi, &mixedCheck](const LightFrameInfo& other)
			{
				const double scale = lfi.solvedPixelScale() * (lfi.IsSuperPixel() ? 2 : 1);
				const double otherScale = other.solvedPixelScale() * (other.IsSuperPixel() ? 2 : 1);
				if (mixedCheck.mixed && !DSS::isSameScale(scale, otherScale))
					return scale < otherScale;
				return lfi.quality > other.quality;
			};
			if (best == nullptr || priority > bestPriority || (priority == bestPriority && isBetter(*best)))
			{
				best = &lfi;
				bestPriority = priority;
			}
		}
		if (best == nullptr)
			return fail(QCoreApplication::translate("StackingEngine", "No suitable reference frame was found for channel combination."));
		referenceFrame = best->filePath;
	}
	// A reference the user chose may be a frame of a filter that isn't used, or one that isn't
	// checked.  It would not have been checked for plate solving above, and every stack is
	// aligned to it, so refuse rather than align on something unchecked.
	// AddLightFramesToList() adds such a frame to the list if it is registered, so it isn't enough
	// to look for it there.  But it is added as disabled, and nothing else is disabled yet.
	if (const auto chosen = std::ranges::find(bitmapsToStack, referenceFrame, &LightFrameInfo::filePath);
		chosen == bitmapsToStack.end() || chosen->m_bDisabled)
		return fail(QCoreApplication::translate("StackingEngine",
			"The reference frame must be a checked light frame, taken through one of the filters used by channel combination."));
	ZTRACE_RUNTIME("Channel combination reference frame: %s", referenceFrame.generic_u8string().c_str());

	// The reference sets the scale of the picture, so any frame with a finer scale
	// (smaller arc seconds per pixel) than it would lose detail.  Binned frames
	// (coarser) are the expected case, and are resampled up.  The user is
	// asked rather than refused, as it may be what they want (a wide field L).
	// Super-pixel demosaicing halves the size, so doubles the scale.
	// The 1% allows for the error in the solved scale.
	if (const auto ref = std::ranges::find(bitmapsToStack, referenceFrame, &LightFrameInfo::filePath);
		ref != bitmapsToStack.end() && ref->wcsInfo.ok && pProgress != nullptr)
	{
		const double refScale = ref->wcsInfo.pixelScale() * (ref->IsSuperPixel() ? 2 : 1);
		const bool finer = std::ranges::any_of(bitmapsToStack, [&](const LightFrameInfo& lfi)
			{ return lfi.wcsInfo.ok && lfi.wcsInfo.pixelScale() * (lfi.IsSuperPixel() ? 2 : 1) < refScale * 0.99; });
		if (finer)
		{
			const QString text = QCoreApplication::translate("StackingEngine",
				"Some of the light frames have a finer pixel scale than the reference frame, so detail in them will be lost.\n\nDo you want to continue?");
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
		engine.isMixedChannel = mixedCheck.mixed;
		engine.SetReferenceFrame(referenceFrame);
		engine.SetFileList(m_fileList);
		engine.SetSaveCalibrated(m_bSaveCalibrated);
		engine.SetSaveIntermediate(m_bSaveIntermediate);
		// The command line can choose a format (/FITS) that isn't the one in the settings, which
		// is where a new engine gets it from
		engine.OverrideIntermediateFileFormat(m_IntermediateFileFormat);
	};

	// All the stacks must be the same size: find the size once, from every frame of every filter,
	// as a rectangle in the coordinates of the reference frame.  Each stack takes its size from
	// the same rectangle, whichever frames it has (in a mosaic it may only have some of the area).
	DSSRect rect;
	std::map<fs::path, DSS::GridCorrection> corrections;
	{
		CStackingEngine sizing;
		configure(sizing);
		CAllStackingTasks everything{ work };
		everything.ResolveTasks();
		if (!sizing.ComputeRectangle(everything, pProgress, rect))
			return fail(QCoreApplication::translate("StackingEngine", "The size of the colour image could not be worked out."));
		if (mixedCheck.mixed)
			for (const LightFrameInfo& light : sizing.bitmapsToStack)
				corrections.emplace(light.filePath, light.gridCorrection);
	}
	m_rcResult = rect;

	// Where the stacks of the filters are saved: the name of the result with the filter added,
	// in the same folder.  That is the name the user chose if there is one, or else the default.
	// If there is no usable name the stacks are only kept in memory.
	// They have the same format as the result, not just to match it: if the user wants a number
	// added to the name rather than a file replaced, the number is found by looking for a result
	// with that extension, so with another one the stacks of the last run would be replaced.
	fs::path stackBase = m_outputFile;
	const bool saveAsTIFF = m_IntermediateFileFormat == IFF_TIFF;
	const bool saveStacks = !m_outputFile.empty() || GetDefaultOutputFileName(stackBase, m_fileList, saveAsTIFF);

	std::vector<DSS::FilterStack> filterStacks;
	bool ok = true;
	bool first = true;
	// The names used so far for the saved stacks of the filters, so that no two are the same
	QStringList savedNames;

	// Saves the stack of a filter, or the synthetic luminance.  They are 32 bit float, so lose nothing.
	// The characters of base must all be usable in a file name (they are replaced in the names of
	// filters, which may be called things like "Ha 7nm" or "O/III").  That can make two filters
	// ("Ha 7nm" and "Ha_7nm") one name, so the names are made different, as the second stack
	// would overwrite the first (they are compared ignoring case, as Windows does).
	const auto saveStack = [&](const std::shared_ptr<CMemoryBitmap>& stack, const QString& base)
	{
		if (!saveStacks || stackBase.empty())
			return;

		QString name = base;
		for (int n = 2; savedNames.contains(name, Qt::CaseInsensitive); ++n)
			name = QString("%1_%2").arg(base).arg(n);
		savedNames.push_back(name);
		const fs::path file = DSS::filterStackFile(stackBase, name, saveAsTIFF);
		if (saveAsTIFF)
			WriteTIFF(file, stack.get(), subBar(pProgress), TF_32BITGRAYFLOAT, TC_DEFLATE);
		else
		{
			// Written like the result, because WriteFITS() would copy the position keywords (WCS)
			// of a light frame, which aren't right for the stack.  This solves the stack instead.
			WriteFinalFITS(file, stack.get(), subBar(pProgress), FF_32BITGRAYFLOAT);
		}
	};

	// The frames of all the filters, for the recap and for the description of the result
	std::vector<LightFrameInfo> allFrames;
	m_fTotalExposure = 0;
	m_lNrStacked = 0;

	// The title of the progress display says which filter is being stacked.  It is removed
	// however we leave, as the display may go on to be used for something else.
	const auto setSubject = [pProgress](const QString& subject) { if (pProgress != nullptr) pProgress->setSubject(subject); };
	const auto removeSubject = qScopeGuard([&setSubject] { setSubject({}); });

	for (const QString& filter : filters)
	{
		setSubject(DSS::filterSubject(filter, filters));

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
		engine.channelCorrections = corrections;

		std::shared_ptr<CMemoryBitmap> filterStack;
		ZTRACE_RUNTIME("Channel combination: stacking filter '%s'", filter.toUtf8().constData());
		if (!engine.StackLightFrames(filterTasks, pProgress, filterStack) || !filterStack)
		{
			// If no frame could be aligned the stacking just stops, so say why.  There is nothing to
			// say if the user stopped it: by Cancel, or by answering No when asked whether to go
			// on with only one frame (when there is one that can be stacked).
			const bool canceled = pProgress != nullptr && pProgress->isCanceled();
			if (engine.m_lNrStackable == 0 && !canceled)
				return fail(QCoreApplication::translate("StackingEngine",
					"None of the light frames for the filter \"%1\" could be aligned with the reference frame.\n\nThey may not be registered, may be of another part of the sky, or may be mirror images of the reference frame.")
					.arg(filter.isEmpty() ? QCoreApplication::translate("StackingEngine", "(none)") : filter));
			ok = false;
			break;
		}
		filterStack->setFilterName(filter);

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
			auto existing = std::ranges::find(allFrames, lfi.filePath, &LightFrameInfo::filePath);
			if (existing == allFrames.end())
				allFrames.push_back(lfi);
			else if (existing->m_bDisabled && !lfi.m_bDisabled)
				*existing = lfi;
		}

		// Keep each filter's stack, so that a later failure doesn't lose it, and so that the user can
		// process (or re-combine) them in other software.
		saveStack(filterStack, filter.simplified().isEmpty() ? QStringLiteral("NoFilter") : DSS::ChannelCombinationSettings::fileNamePart(filter));

		filterStacks.push_back({ filter, std::move(filterStack) });
	}

	setSubject({});		// What follows is for all the filters

	if (ok)
	{
		// So that the description of the result lists all the frames of all the filters
		bitmapsToStack = std::move(allFrames);
		std::shared_ptr<CMemoryBitmap> syntheticLuminance;
		auto result = DSS::combineChannels(settings, filterStacks, syntheticLuminance, nullptr);
		const auto describe = [this](CMemoryBitmap& bitmap)
		{
			bitmap.SetExposure(m_fTotalExposure);
			bitmap.SetISOSpeed(m_lISOSpeed);
			bitmap.SetGain(m_lGain);
			bitmap.SetNrFrames(m_lNrStacked);
			bitmap.m_DateTime = m_DateTime;
			bitmap.m_ExtraInfo = m_ExtraInfo;
		};
		if (result)
		{
			describe(*result);
			rpBitmap = result;

			// Keep the synthetic luminance as well.  It comes from every filter that was
			// stacked, so it has the same exposure and number of frames as the result.
			if (syntheticLuminance)
			{
				const QString name{ "SyntheticL" };
				describe(*syntheticLuminance);
				syntheticLuminance->setFilterName(name);
				saveStack(syntheticLuminance, name);
			}
		}
		else
			ok = false;
	}

	m_pProgress = nullptr;
	return ok;
}
