#include "pch.h"
#include "FrameList.h"
#include "MixedStack.h"
#include "ImageListModel.h"
#include "zexcept.h"
#include "StackingTasks.h"
#include "Workspace.h"
#include "ztrace.h"
#include "RegisterEngine.h"
#include <cinttypes>
#include <limits>

namespace {

	bool parseLine(QString line, int& lChecked, QString& strType, QString& strFile)
	{
		bool result = false;

		//
		// trailing \n has been removed by .trimmed() before calling this mf
		//
		auto list = line.split(QLatin1Char('\t'));

		//
		// line should now be split into three sections each in its own entry in the QStringList
		// list = [ "checked", "Type", "File" ] 
		//
		if (list.size() == 3)
		{
			lChecked = list[0].toInt();
			strType = list[1];
			strFile = list[2];
			result = true;
		}
		return result;
	}

	bool isChangeGroupLine(QString line, int& groupId, QString& groupName)
	{
		bool bResult = false;

		if (line.left(9) == "#GROUPID#")
		{
			line.remove(0, 9);	// Strip off the identifier

			auto list = line.split(QLatin1Char('\t'));
			//
			// line should now be split into one or two sections each in its own entry in the QStringList
			// list = [ "groupId", "groupName"] 
			//

			groupId = list[0].toInt();
			if (2 == list.size())
				groupName = list[1];

			bResult = true;
		}

		return bResult;
	}

} // namespace

/* ------------------------------------------------------------------- */

namespace DSS
{
	size_t FrameList::checkedImageCount(const PICTURETYPE type, const int id) const
	{
		size_t result = 0;

		// Iterate over all groups.
		for (size_t i = 0; i != imageGroups.size(); ++i)
		{
			// If the group number passed in was -1 then want to count the number of
			// checked images of the relevant type in ALL groups.  Otherwise only
			// count checked images for the passed group number.
			if (-1 == id || static_cast<size_t>(id) == i)
			{
				for (auto it = imageGroups[i].pictures->cbegin(); it != imageGroups[i].pictures->cend(); ++it)
				{
					if (it->m_PictureType == type && it->m_bChecked == Qt::Checked)
						++result;
				}
			}
		}

		return result;
	}

	size_t FrameList::countUnregisteredCheckedLightFrames(const int id) const
	{
		size_t result = 0;
		// The same rule as RegisteredFrame::needsRegistering(), which decides which
		// frames are registered.  The setting may have changed since they were loaded.
		const bool plateSolve = Workspace{}.value("Register/PlateSolve", false).toBool();

		// Iterate over all groups
		for (const auto& group : imageGroups)
		{
			// If the group number passed in was -1 then want to count the number of
			// checked images of the relevant type in ALL groups.  Otherwise only
			// count checked images for the passed group number.
			if (-1 == id || id == static_cast<int>(group.index()))
			{
				for (auto it = group.pictures->cbegin(); it != group.pictures->cend(); ++it)
				{
					if (it->IsLightFrame() && it->m_bChecked == Qt::Checked &&
						(!it->m_bRegistered || (plateSolve && !it->registeredByPlateSolving)))
						++result;
				}
			}
		}
		return result;
	}



	void FrameList::clearOffsets()
	{
		for (auto& group : imageGroups)
		{
			int row = 0;

			for (auto it = group.pictures->begin(); it != group.pictures->end(); ++it)
			{
				if (it->IsLightFrame())
					it->m_bDeltaComputed = false;
				if (index == static_cast<int>(group.index()))
				{
					//
					// Tell the table view which columns have been impacted
					//
					imageGroups[index].pictures->emitChanged(row, row,
						static_cast<int>(Column::dX),
						static_cast<int>(Column::Angle));
				}
				++row;
			}
		}
	}

	void FrameList::clearOffset(fs::path file)
	{
		const int group = Group::whichGroupContains(file);

		ZASSERTSTATE(-1 != group);
		int row = 0;
		for (auto it = imageGroups[group].pictures->begin(); it != imageGroups[group].pictures->end(); ++it)
		{
			if (file == it->filePath)
			{
				it->m_bDeltaComputed = false;
				//
				// Ask the Table Model to tell the table view which rows/columns have changed
				//
				if (index == group)
				{
					imageGroups[group].pictures->emitChanged(row, row,
						static_cast<int>(Column::dX),
						static_cast<int>(Column::Angle));
				}
				return;
			}
			++row;
		}
	}

	void FrameList::updateOffset(fs::path file, double xOffset, double yOffset, double angle, const CBilinearParameters& transform, const VOTINGPAIRVECTOR& vVotedPairs)
	{
		const int group = Group::whichGroupContains(file);

		ZASSERTSTATE(-1 != group);
		auto& pics = imageGroups[group].pictures;

		int row = 0;
		for (auto it = pics->begin(); it != pics->end(); ++it)
		{
			if (file == it->filePath)
			{
				it->m_bDeltaComputed = true;
				pics->setData(row, Column::dX, xOffset);
				pics->setData(row, Column::dY, yOffset);
				pics->setData(row, Column::Angle, angle);
				it->m_Transformation = transform;
				it->m_vVotedPairs = vVotedPairs;

				return;
			}
			++row;
		}
	}

	QString FrameList::getReferenceFrame() const
	{
		for (const auto& group : imageGroups)
		{
			for (auto it = group.pictures->cbegin(); it != group.pictures->cend(); ++it)
			{
				if (it->IsLightFrame() && it->IsUseAsStarting())
				{
					return QString::fromStdU16String(it->filePath.generic_u16string());
				}
			}
		}
		return QString();
	}

	void FrameList::toggleReferenceFrame(const int row)
	{
		constexpr int QualityColumn = static_cast<int>(Column::Quality);	// Where the mark is shown

		ImageListModel* const current = currentTableModel();
		if (row < 0 || row >= current->rowCount())
			return;
		const bool wasReference = std::next(current->begin(), row)->m_bUseAsStarting;

		// The old one may be in any of the groups
		for (auto& group : imageGroups)
		{
			for (int r = 0; auto& image : *group.pictures)
			{
				if (image.m_bUseAsStarting)
				{
					image.m_bUseAsStarting = false;
					group.pictures->emitChanged(r, r, QualityColumn, QualityColumn);
				}
				++r;
			}
		}

		if (auto& image = *std::next(current->begin(), row); !wasReference && image.IsLightFrame())
		{
			image.m_bUseAsStarting = true;
			current->emitChanged(row, row, QualityColumn, QualityColumn);
		}
	}

	bool FrameList::isQualityAvailable() const
	{
		for (const Group& group : imageGroups)
		{
			for (auto it = group.pictures->cbegin(); it != group.pictures->cend(); ++it)
			{
				// Is it a checked light-frame?
				// IF yes -> is quality missing?
				// IF yes again -> return false (not all checked light-frames have 'quality' set).
				if (it->IsLightFrame() && it->m_bChecked == Qt::Checked && (!std::isfinite(it->quality) || it->quality <= 0.0))
					return false;
			}
		}
		return true;
	}

	fs::path FrameList::getFirstCheckedLightFrame() const
	{
		for (const auto& group : imageGroups)
		{
			for (auto it = group.pictures->cbegin(); it != group.pictures->cend(); ++it)
			{
				if (it->IsLightFrame() && it->m_bChecked == Qt::Checked)
				{
					return it->filePath;
				}
			}
		}

		return fs::path();
	}

	void FrameList::fillTasks(CAllStackingTasks& tasks)
	{
		ZFUNCTRACE_RUNTIME();
		size_t				comets = 0;
//		bool				bReferenceFrameHasComet = false;
		bool				bReferenceFrameSet = false;
		double				fMaxScore = std::numeric_limits<double>::min();

		// Must be set before any file is added: it changes how the tasks are keyed.
		tasks.setChannelSettings(ChannelCombinationSettings::load());

		// Iterate over all groups.
		for (std::uint32_t group = 0; group != imageGroups.size(); ++group)
		{
			ZTRACE_RUNTIME("Adding %zu images to stacking task for group %" PRId32, imageGroups[group].pictures->size(), group);

			// and then over each image in the group.
			// it = deque<ListBitMap>::const_iterator.
			for (auto it = imageGroups[group].pictures->cbegin(); it != imageGroups[group].pictures->cend(); ++it)
			{
				if (it->m_bChecked == Qt::Checked)
				{
					if (it->m_bUseAsStarting)
					{
						bReferenceFrameSet = true;
//						bReferenceFrameHasComet = it->m_bComet;
					}
					if (!bReferenceFrameSet && (it->quality > fMaxScore))
					{
						fMaxScore = it->quality;
//						bReferenceFrameHasComet = it->m_bComet;
					}
					const ListBitMap& image = *it;
					tasks.AddFileToTask(image, group);
					if (it->m_bComet)
						comets++;
				}
			}
		}

		// 15-Oct-2023, Martin Toeltsch: It is not required for the comet mode that the reference frame has a comet position set.
		if (comets > 1 /* && bReferenceFrameHasComet */)
			tasks.SetCometAvailable(true);
		tasks.ResolveTasks();
	}

	/* ------------------------------------------------------------------- */

	FrameList& FrameList::saveListToFile(fs::path file)
	{
		if (std::FILE* hFile =
#if defined(Q_OS_WIN)
			_wfopen(file.c_str(), L"wt")
#else
			std::fopen(file.c_str(), "wt")
#endif
			)
		{
			const fs::path directory = file.has_parent_path() ? file.parent_path() : file.root_path();

			fprintf(hFile, "DSS file list\n");
			fprintf(hFile, "CHECKED\tTYPE\tFILE\n");

			decltype(ListBitMap::m_groupId) groupId = 0;

			for (auto& g : imageGroups)
			{
				// and then over each image in the group
				for (auto it = g.pictures->cbegin(); it != g.pictures->cend(); ++it) 
				{
					int checked = 0;
					QString type;

					if (groupId != it->m_groupId)
					{
						groupId = it->m_groupId;
						fprintf(hFile, "#GROUPID#%hu\t%s\n", groupId, g.name().toUtf8().constData());
					}
					checked = it->m_bChecked == Qt::Checked ? 1 : 0;
					if (it->IsLightFrame())
					{
						if (it->m_bUseAsStarting)
							type = "reflight";
						else
							type = "light";
					}
					else if (it->IsDarkFrame())
						type = "dark";
					else if (it->IsDarkFlatFrame())
						type = "darkflat";
					else if (it->IsOffsetFrame())
						type = "offset";
					else if (it->IsFlatFrame())
						type = "flat";

					//
					// Convert the path to the file to one that is relative to
					// the directory containing the file list file of that's possible.
					// If not just leave it as the absolute path.
					//
					fs::path path{ it->filePath.lexically_proximate(directory) };
#if defined (_MSC_VER)
#pragma warning (suppress:4477)
#endif
					fprintf(hFile, "%d\t%s\t%s\n", checked,
						type.toUtf8().constData(),
						const_cast<char *>(reinterpret_cast<const char *>(path.generic_u8string().c_str())));
				}
				g.setDirty(false);
			}

			//
			// Save workspace settings
			//
			Workspace workspace;
			workspace.SaveToFile(hFile);
			workspace.resetDirty();

			fclose(hFile);
		}
		return *this;
	}

	/* ------------------------------------------------------------------- */

	void FrameList::reportMissingFiles(const fs::path& fileList, const QStringList& missing) const
	{
		if (missing.isEmpty())
			return;

		const QString message = QCoreApplication::translate("DSS::FrameList",
			"These files are in the file list %1, but could not be found, so they will not be used:\n\n%2")
			.arg(QString::fromStdU16String(fileList.generic_u16string()), fileNamesForMessage(missing));

		// (Batch stacking keeps this until all the lists have been processed)
		DSSBase::instance()->reportError(message, "", DSSBase::Severity::Warning);
	}

	/* ------------------------------------------------------------------- */

	FrameList& FrameList::loadFilesFromList(fs::path fileList)
	{
		int groupId = 0;
		QStringList missing;
		std::error_code ec;

		//
		// Remember current directory and extract directory containing filelist
		//
		const fs::path directory = fileList.has_parent_path() ? fileList.parent_path() : fileList.root_path();
		const fs::path oldCWD = fs::current_path(ec); // Save CWD

		if (ec)
		{
			ZTRACE_RUNTIME("fs::current_path() failed with error code %ld, %s",
				ec.value(), ec.message().c_str());
			ZTRACE_RUNTIME("oldCWD: %s", oldCWD.generic_string().c_str());
		}

		if (std::FILE* hFile =
#if defined(Q_OS_WIN)
			_wfopen(fileList.c_str(), L"rt")
#else
			std::fopen(fileList.c_str(), "rt")
#endif
			)
		{
			char			charBuffer[10000];
			QString			strValue;
			bool			bContinue = false;

			fs::current_path(directory, ec);				// Set CWD to fileList dir
			if (!ec)
				bContinue = true;
			else
			{
				ZTRACE_RUNTIME("fs::current_path(%s) failed with error code %ld, %s",
					directory.generic_u8string().c_str(), ec.value(), ec.message().c_str());
				bContinue = false;
			}

			// Read scan line
			if (fgets(charBuffer, sizeof(charBuffer), hFile))
			{
				strValue = QString::fromUtf8(charBuffer).trimmed();	// Remove trailing whitespace
				if (!strValue.compare("DSS file list", Qt::CaseInsensitive))
					bContinue = true;
			}

			if (bContinue)
			{
				bContinue = false;
				if (fgets(charBuffer, sizeof(charBuffer), hFile))
				{
					strValue = QString::fromUtf8(charBuffer).trimmed();	// Remove trailing whitespace
					if (!strValue.compare("CHECKED\tTYPE\tFILE", Qt::CaseInsensitive))
						bContinue = true;
				}
			}

			if (bContinue)
			{
				// Read the file info
				Workspace workspace;

				while (fgets(charBuffer, sizeof(charBuffer), hFile))
				{
					int checkState = Qt::Unchecked;
					QString			strType;
					QString			strFile;
					QString			strGroupName;
					QString			strLine{ QString::fromUtf8(charBuffer).trimmed() };

					if (workspace.ReadFromString(strLine))
					{
					}
					else if (isChangeGroupLine(strLine, groupId, strGroupName))
					{
						//
						// Group numbers can be missing, as empty groups aren't saved, so add
						// every group up to this one.  That way the files stay in the group
						// with the number (and so the default name) that they were saved with.
						// A number that can't be a group is an error, and mustn't add groups.
						//
						ZASSERTSTATE(groupId >= 0
							&& groupId <= std::numeric_limits<decltype(ListBitMap::m_groupId)>::max());
						while (imageGroups.size() <= static_cast<size_t>(groupId))
							addGroup();

						setGroup(groupId);	// Select the group in question
						if (!strGroupName.isEmpty())
							imageGroups[groupId].setName(strGroupName);
					}
					else if (parseLine(strLine, checkState, strType, strFile))
					{
						PICTURETYPE		Type = PICTURETYPE_UNKNOWN;

						if ("light" == strType)
							Type = PICTURETYPE_LIGHTFRAME;
						else if ("dark" == strType)
							Type = PICTURETYPE_DARKFRAME;
						else if ("darkflat" == strType)
							Type = PICTURETYPE_DARKFLATFRAME;
						else if ("flat" == strType)
							Type = PICTURETYPE_FLATFRAME;
						else if ("offset" == strType)
							Type = PICTURETYPE_OFFSETFRAME;
						else if ("reflight" == strType)
						{
							Type = PICTURETYPE_REFLIGHTFRAME;
						}

						if (Type != PICTURETYPE_UNKNOWN)
						{
							//
							// Convert relative path to absolute path. 
							//
							fs::path filePath{ strFile.toStdU16String() };

							// If it's not already an absolute path
							if (!filePath.is_absolute())
							{
								filePath = fs::absolute(filePath, ec);
							}

							if (ec)
							{
								ZTRACE_RUNTIME("fs::absolute(%s) failed with error code %ld, %s",
									filePath.generic_u8string().c_str(), ec.value(), ec.message().c_str());
							}

							// Check that the file exists and that it hasn't already been loaded
							// (if that can't be found out, such as when a network drive isn't
							// connected, then it can't be loaded either)
							std::error_code fileError;
							if (fs::is_regular_file(filePath, fileError))
							{
								//
								// Check all groups to see if this file has already been loaded
								//
								if (groupId = Group::whichGroupContains(filePath); groupId >= 0)
								{
									//
									// If the file has already been loaded and we are not running BatchStacking, complain
									//
									if (!batchStacking_)
									{
										QString errorMessage(
											QCoreApplication::translate("DSS::StackingDlg", "File %1 was not loaded because it was already loaded in group %2 (%3)")
											.arg(filePath.generic_u8string().c_str())
											.arg(groupId)
											.arg(groupName(groupId)));

										DSSBase::instance()->reportError(errorMessage, "Already loaded", DSSBase::Severity::Warning, DSSBase::Method::QErrorMessage);
									}
								}
								else
								{
									beginInsertRows(1);
									addFile(filePath, Type, (checkState == 1));
									endInsertRows();
								}
							}
							// Unchecked files wouldn't have been used, and it is quite usual to
							// uncheck the bad frames and then delete them, so don't mention those.
							// But the reference frame matters even if it isn't checked.
							else if (checkState == 1 || PICTURETYPE_REFLIGHTFRAME == Type)
								missing.append(QString::fromStdU16String(filePath.generic_u16string()));
						}
					}
				}
				workspace.resetDirty();
			}
			fclose(hFile);
		}

		fs::current_path(oldCWD, ec);
		setDirty(false);
		reportMissingFiles(fileList, missing);
		return *this;
	}

	void FrameList::blankCheckedItemScores() const
	{
		// Iterate over all groups.
		for (auto& group : imageGroups)
		{
			// and then over each image in the group
			for (auto it = group.pictures->begin(); it != group.pictures->end(); ++it)
			{
				if (it->m_bChecked == Qt::Checked && it->IsLightFrame())
				{
					it->m_bRegistered = false;
				}
			}
		}
	}

	//
	// Which frames have to match depends on what they are used for:
	//
	// - The lights of a group must all match, as a group is for the frames of one
	//   camera and telescope.
	// - The calibration frames of a group are only used for the lights of that group,
	//   so must match those.  Without any lights they aren't used at all.
	// - The calibration frames of the Main Group can be used for the lights of every
	//   group, so must match those.
	// - Lights of different groups may differ.  If they do it is a mixed stack, and
	//   then nothing in the Main Group can be right for all the groups.
	//
	// With channel combination each filter is stacked on its own, and the filters may
	// have different image sizes (e.g. binned colour frames with an unbinned luminance).
	// So lights only have to match the other lights of their filter, and a calibration
	// frame has to match at least one of the lights that it can be used for.
	//
	FrameList::CompatibilityResult FrameList::checkCompatibility() const
	{
		const bool channels = ChannelCombinationSettings::load().enabled;
		constexpr size_t MainGroup = 0;

		struct Reference
		{
			const ListBitMap* light;	// The first light of a group (and filter)
			size_t group;
		};
		std::vector<Reference> references;

		const auto sameStack = [channels](const ListBitMap& left, const ListBitMap& right)
		{
			return !channels || ChannelCombinationSettings::sameFilter(left.m_filterName, right.m_filterName);
		};
		const auto describe = [this](const ListBitMap& frame, const size_t group)
		{
			return QCoreApplication::translate("DSS::FrameList", "%1 (%2)").arg(frame.m_strFile, groupName(static_cast<int>(group)));
		};
		// light.IsCompatible(frame) must have been called, and returned false
		const auto mismatch = [&describe](const Reference& reference, const ListBitMap& frame, const size_t group)
		{
			QString why = reference.light->incompatibilityReason;
			if (why.isEmpty())	// It isn't always set
				why = QCoreApplication::translate("DSS::StackingDlg", "Number of channels mismatch");
			return QCoreApplication::translate("DSS::FrameList", "%1 doesn't match %2: %3")
				.arg(describe(frame, group), describe(*reference.light, reference.group), why);
		};
		const auto matches = [](const Reference& reference, const ListBitMap& frame)
		{
			// Or there may be the reason of an earlier comparison
			reference.light->incompatibilityReason.clear();
			return reference.light->IsCompatible(frame);
		};

		// The lights of each group
		for (size_t group = 0; group < imageGroups.size(); ++group)
		{
			const auto& pictures = imageGroups[group].pictures;
			for (auto it = pictures->cbegin(); it != pictures->cend(); ++it)
			{
				if (it->m_bChecked != Qt::Checked || !it->IsLightFrame())
					continue;
				const auto reference = std::ranges::find_if(references,
					[&](const Reference& r) { return r.group == group && sameStack(*r.light, *it); });
				if (reference == references.end())
					references.push_back({ std::addressof(*it), group });
				else if (!matches(*reference, *it))
					return { Compatibility::Incompatible, mismatch(*reference, *it, group) };
			}
		}

		// The lights of different groups
		CompatibilityResult result;
		for (size_t i = 0; i < references.size() && result.verdict == Compatibility::Compatible; ++i)
		{
			for (size_t j = i + 1; j < references.size(); ++j)
			{
				if (sameStack(*references[i].light, *references[j].light) && !matches(references[i], *references[j].light))
				{
					result = { Compatibility::Mixed, mismatch(references[i], *references[j].light, references[j].group) };
					break;
				}
			}
		}

		// The calibration frames, and in a mixed stack anything in the Main Group
		for (size_t group = 0; group < imageGroups.size(); ++group)
		{
			const auto& pictures = imageGroups[group].pictures;
			for (auto it = pictures->cbegin(); it != pictures->cend(); ++it)
			{
				if (it->m_bChecked != Qt::Checked)
					continue;
				if (group == MainGroup && result.verdict == Compatibility::Mixed)
				{
					result = { Compatibility::Incompatible, result.reason + "\n\n" +
						QCoreApplication::translate("DSS::FrameList", "When the light frames are from different cameras or telescopes there must be no checked "
							"images in the %1, but %2 is there.  Move it to the group for its camera and telescope")
							.arg(groupName(static_cast<int>(MainGroup)), it->m_strFile) };
					return result;
				}
				if (it->IsLightFrame())
					continue;

				const Reference* different = nullptr;
				bool matched = false;
				for (const Reference& reference : references)
				{
					if (group != MainGroup && reference.group != group)
						continue;
					if (matches(reference, *it))
					{
						matched = true;
						break;
					}
					if (different == nullptr)
						different = &reference;
				}
				if (!matched && different != nullptr)
				{
					// Again, for the reason, as others may have been compared since
					std::ignore = matches(*different, *it);
					result = { Compatibility::Incompatible, mismatch(*different, *it, group) };
					return result;
				}
			}
		}
		return result;
	}

	QString FrameList::whyIncompatible(const bool registerOnly) const
	{
		const auto [verdict, reason] = checkCompatibility();
		if (verdict == Compatibility::Compatible || (verdict == Compatibility::Mixed && registerOnly))
			return {};
		if (verdict == Compatibility::Incompatible)
			return reason;

		if (!mixedStacksEnabled())
			return reason + "\n\n" + QCoreApplication::translate("DSS::FrameList", "If they are from different cameras or telescopes, turn on "
				"\"Stack images from different cameras or telescopes\" on the Light tab of the Stacking settings");

		// Registering can take a long time, so report now what would only stop the stacking later
		QStringList problems = mixedStackSettingProblems();
		bool anyColour = false;
		QStringList monoFilters;
		for (const auto& group : imageGroups)
			for (auto it = group.pictures->cbegin(); it != group.pictures->cend(); ++it)
			{
				if (it->m_bChecked != Qt::Checked || !it->IsLightFrame())
					continue;
				if (isColourLight(*it))
					anyColour = true;
				else
					monoFilters << it->m_filterName;
			}
		// With channel combination all the lights become grey, and the filter says what they are for
		if (const QString filters = mixedFilterProblem(anyColour && !ChannelCombinationSettings::load().enabled, monoFilters); !filters.isEmpty())
			problems << filters;
		return problems.isEmpty() ? QString{} : reason + "\n\n" + problems.join("\n\n");
	}

	/* ------------------------------------------------------------------- */


	void FrameList::updateCheckedItemScores()
	{
		// Iterate over all groups.
		for (auto& group : imageGroups)
		{
			// and then over each image in the group
			int row = 0;
			for (auto it = group.pictures->begin(); it != group.pictures->end(); ++it, ++row)
			{
				if (it->m_bChecked == Qt::Checked && it->IsLightFrame())
				{
					LightFrameInfo bmpInfo;
					bmpInfo.SetBitmap(it->filePath);

					//
					// Update list information, but beware that you must use setData() for any of the columns
					// that are defined in the Column enumeration as they are used for the 
					// QTableView.   If this isn't done, the image list view won't get updated.
					//
					// The "Sky Background" (Column::BackgroundCol) is a special case it's a class, not a primitive, so the model 
					// class has a specific member function to set that.
					//
					// Other member of ListBitMap (e.g.) m_bRegistered and m_bComet can be updated directly.
					//
					if (bmpInfo.m_bInfoOk)
					{
						it->m_bRegistered = true;
						it->registeredByPlateSolving = bmpInfo.registeredByPlateSolving();
						group.pictures->setData(row, Column::Quality, bmpInfo.quality);
						group.pictures->setData(row, Column::FWHM, bmpInfo.m_fFWHM);
						it->m_bComet = bmpInfo.m_bComet;		// MUST Set this Before updating Column::Stars
						group.pictures->setData(row, Column::Stars, static_cast<int>(bmpInfo.m_vStars.size()));
						group.pictures->setData(row, Column::Background, static_cast<int>(bmpInfo.m_vStars.size()));
						group.pictures->setSkyBackground(row, bmpInfo.m_SkyBackground);
						group.pictures->setData(row, Column::Scale, bmpInfo.solvedPixelScale());
					}
					else
					{
						it->m_bRegistered = false;
					}
				}
			}
		}
	}

	void FrameList::updateItemScores(const fs::path& fileName)
	{
		int row = 0;
		auto& group = imageGroups[index];

		for (auto it = group.pictures->begin(); it != group.pictures->end(); ++it)
		{
			if (it->filePath == fileName && it->IsLightFrame())
			{
				LightFrameInfo bmpInfo;
				bmpInfo.SetBitmap(it->filePath);

				//
				// Update list information, but beware that you must use setData() for any of the columns
				// that are defined in the Column enumeration as they are used for the 
				// QTableView.   If this isn't done, the image list view won't get updated.
				//
				// The "Sky Background" (Column::BackgroundCol) is a special case it's a class, not a primitive, so the model 
				// class has a specific member function to set that.
				//
				// Other member of ListBitMap (e.g.) m_bRegistered and m_bComet can be updated directly.
				//
				if (bmpInfo.m_bInfoOk)
				{
					it->m_bRegistered = true;
					it->registeredByPlateSolving = bmpInfo.registeredByPlateSolving();
					group.pictures->setData(row, Column::Quality, bmpInfo.quality);
					group.pictures->setData(row, Column::FWHM, bmpInfo.m_fFWHM);
					it->m_bComet = bmpInfo.m_bComet;		// MUST Set this Before updating Column::Stars
					group.pictures->setData(row, Column::Stars, static_cast<int>(bmpInfo.m_vStars.size()));
					group.pictures->setData(row, Column::Background, static_cast<int>(bmpInfo.m_vStars.size()));
					group.pictures->setSkyBackground(row, bmpInfo.m_SkyBackground);
					group.pictures->setData(row, Column::Scale, bmpInfo.solvedPixelScale());
				}
				else
				{
					it->m_bRegistered = false;
				}
			}
			++row;
		}
	}
	//
	// The function template 'checkSelective' is used as a common function for the below checkAllDarks(), checkAllFlats(), etc.
	// Selector is a non-type-template-parameter, it needs to be invocable (i.e. a lambda).
	//          It is called to decide, if the current file shall be checked or unchecked (i.e. file.m_bChecked set to a Qt::CheckState).
	//          It must return a pair<bool, Qt::CheckState>.
	// checkSelective() accepts a variable number of arguments, which are forwarded to the Selector.
	//                  By that we can use Selectors with different arguments (used e.g. in checkImage() below).
	// If the template parameter bool ImmediateReturn is true, the function will be escaped after the first found file.
	//
	template <auto Selector, bool ImmediateReturn, typename... Args>
	requires (std::invocable<decltype(Selector), ListBitMap&, bool, const Args&...>)
	void FrameList::checkSelective(const bool check, const Args&... args)
	{
		for (auto& group : imageGroups)
		{
			for (int fileIndex = 0; auto& file : group.pictures->mydata)
			{
				if (const auto [fileIncluded, checkState] = Selector(file, check, args...); fileIncluded == true)
				{
					file.m_bChecked = checkState;
					const QModelIndex changedRow = group.pictures->createIndex(fileIndex, 0);
					group.pictures->dataChanged(changedRow, changedRow, QList<int>{ Qt::CheckStateRole });
					group.setDirty();
					if constexpr (ImmediateReturn)
						return;
				}
				++fileIndex;
			}
		}
	}

	void FrameList::checkAll(bool check)
	{
		const auto checkState = check ? Qt::Checked : Qt::Unchecked;

		for (auto& group : imageGroups)
		{
			for (auto& file : group.pictures->mydata)
			{
				file.m_bChecked = checkState;
			}
			// The range is inclusive, and there's nothing to report if empty
			if (const int rows = group.pictures->rowCount(); rows > 0)
			{
				group.pictures->dataChanged(
					group.pictures->createIndex(0, 0),
					group.pictures->createIndex(rows - 1, 0),
					QList<int>{ Qt::CheckStateRole }
				);
			}
			group.setDirty();
		}
	}

	void FrameList::checkAllDarks(bool check)
	{
		constexpr auto Selector = [](const auto& file, const bool ischecked) { return std::make_pair(file.IsDarkFrame(), ischecked ? Qt::Checked : Qt::Unchecked); };
		checkSelective<Selector, false>(check);
		//for (auto& group : imageGroups)
		//{
		//	for (auto& file : group.pictures->mydata)
		//	{
		//		if (file.IsDarkFrame())
		//		{
		//			if (check)
		//				file.m_bChecked = Qt::Checked;
		//			else
		//				file.m_bChecked = Qt::Unchecked;
		//		}
		//		QModelIndex start{ group.pictures->createIndex(index, 0) };
		//		QModelIndex end{ group.pictures->createIndex(index, 0) };
		//		const QVector<int> role{ Qt::CheckStateRole };
		//		group.pictures->dataChanged(start, end, role);
		//	}
		//	group.setDirty();
		//}
	}
	/* ------------------------------------------------------------------- */

	void FrameList::checkAllFlats(bool check)
	{
		constexpr auto Selector = [](const auto& file, const bool ischecked) { return std::make_pair(file.IsFlatFrame(), ischecked ? Qt::Checked : Qt::Unchecked); };
		checkSelective<Selector, false>(check);
		//for (auto& group : imageGroups)
		//{
		//	for (auto& file : group.pictures->mydata)
		//	{
		//		if (file.IsFlatFrame())
		//		{
		//			if (check) 
		//				file.m_bChecked = Qt::Checked;
		//			else 
		//				file.m_bChecked = Qt::Unchecked;
		//		}
		//		QModelIndex start{ group.pictures->createIndex(index, 0) };
		//		QModelIndex end{ group.pictures->createIndex(index, 0) };
		//		const QVector<int> role{ Qt::CheckStateRole };
		//		group.pictures->dataChanged(start, end, role);
		//	}
		//	group.setDirty();
		//}
	}

	/* ------------------------------------------------------------------- */

	void FrameList::checkAllOffsets(bool check)
	{
		constexpr auto Selector = [](const auto& file, const bool ischecked) { return std::make_pair(file.IsOffsetFrame(), ischecked ? Qt::Checked : Qt::Unchecked); };
		checkSelective<Selector, false>(check);
		//for (auto& group : imageGroups)
		//{
		//	for (auto& file : group.pictures->mydata)
		//	{
		//		if (file.IsOffsetFrame())
		//		{
		//			if (check) 
		//				file.m_bChecked = Qt::Checked;
		//			else 
		//				file.m_bChecked = Qt::Unchecked;
		//		}
		//		QModelIndex start{ group.pictures->createIndex(index, 0) };
		//		QModelIndex end{ group.pictures->createIndex(index, 0) };
		//		const QVector<int> role{ Qt::CheckStateRole };
		//		group.pictures->dataChanged(start, end, role);
		//	}
		//	group.setDirty();
		//}
	}

	/* ------------------------------------------------------------------- */

	void FrameList::checkAllLights(bool check)
	{
		constexpr auto Selector = [](const auto& file, const bool ischecked) { return std::make_pair(file.IsLightFrame(), ischecked ? Qt::Checked : Qt::Unchecked); };
		checkSelective<Selector, false>(check);
		//for (auto& group : imageGroups)
		//{
		//	for (int idx = 0; idx < group.pictures->mydata.size(); ++idx)
		//	{
		//		auto& file = group.pictures->mydata[idx];
		//		if (file.IsLightFrame())
		//		{
		//			if (check) 
		//				file.m_bChecked = Qt::Checked;
		//			else 
		//				file.m_bChecked = Qt::Unchecked;
		//			QModelIndex start{ group.pictures->createIndex(idx, 0) };
		//			QModelIndex end{ group.pictures->createIndex(idx, 0) };
		//			const QVector<int> role{ Qt::CheckStateRole };
		//			group.pictures->dataChanged(start, end, role);
		//		}
		//	}
		//	group.setDirty();
		//}
	}

	void FrameList::checkImage(const fs::path& image, bool checked)
	{
		constexpr auto Selector = [](const auto& file, const bool ischecked, const fs::path& theimage) {
			return std::make_pair(theimage == file.filePath && file.IsLightFrame(), ischecked ? Qt::Checked : Qt::Unchecked);
		};
		checkSelective<Selector, true>(checked, image);
		//for (auto& group : imageGroups)
		//{
		//	for (int idx = 0; idx < group.pictures->mydata.size(); ++idx)
		//	{
		//		auto& file = group.pictures->mydata[idx];
		//		if (image == file.m_strFile && file.IsLightFrame())
		//		{
		//			if (check) 
		//				file.m_bChecked = Qt::Checked;
		//			else 
		//				file.m_bChecked = Qt::Unchecked;
		//			group.setDirty();
		//			QModelIndex start{ group.pictures->createIndex(idx, 0) };
		//			QModelIndex end{ group.pictures->createIndex(idx, 0) };
		//			const QVector<int> role{ Qt::CheckStateRole };
		//			group.pictures->dataChanged(start, end, role);
		//			return;
		//		}
		//	}
		//}
	}
	/* ------------------------------------------------------------------- */


	void FrameList::checkAbove(const double threshold)
	{
		constexpr auto Selector = [](const auto& file, const bool, const double thrshold) {
			return std::make_pair(file.IsLightFrame(), file.quality >= thrshold ? Qt::Checked : Qt::Unchecked);
		};
		checkSelective<Selector, false>(true, threshold);
		//for (auto& group : imageGroups)
		//{
		//	for (int idx = 0; idx != group.pictures->mydata.size(); ++idx)
		//	{
		//		auto& file = group.pictures->mydata[idx];
		//		if (file.IsLightFrame())
		//		{
		//			file.m_bChecked =
		//				(file.m_fOverallQuality >= threshold) ? Qt::Checked : Qt::Unchecked;
		//			QModelIndex start{ group.pictures->createIndex(idx, 0) };
		//			QModelIndex end{ group.pictures->createIndex(idx, 0) };
		//			const QVector<int> role{ Qt::CheckStateRole };
		//			group.pictures->dataChanged(start, end, role);
		//		}
		//	}
		//	group.setDirty();
		//}
	}

	/* ------------------------------------------------------------------- */

	void FrameList::changePictureType(int, PICTURETYPE)
	{
		qDebug() << "In " <<
#ifdef __FUNCSIG__
			__FUNCSIG__;
#elif defined(__PRETTY_FUNCTION__)
			__PRETTY_FUNCTION__;
#else
			__FUNCTION__;
#endif
	}

	class ScoredLightFrame
	{
	private:
		double qualityParameter;
	public:
		std::uint32_t index;
		std::uint16_t group;

	public:
		explicit ScoredLightFrame(const double value, const size_t ndx, const unsigned int grp) :
			qualityParameter{ value },
			index{ static_cast<std::uint32_t>(ndx) },
			group{ static_cast<std::uint16_t>(grp) }
		{}

		ScoredLightFrame(const ScoredLightFrame& rhs) = delete;
		ScoredLightFrame(ScoredLightFrame&& rhs) = default;

		ScoredLightFrame& operator=(const ScoredLightFrame& rhs) = delete;
		ScoredLightFrame& operator=(ScoredLightFrame&& rhs) = default;

		friend constexpr bool operator==(ScoredLightFrame const& lhs, ScoredLightFrame const& rhs) noexcept
		{
			return lhs.qualityParameter == rhs.qualityParameter;
		}
		friend constexpr auto operator<=>(ScoredLightFrame const& lhs, ScoredLightFrame const& rhs) noexcept
		{
			return lhs.qualityParameter <=> rhs.qualityParameter;
		}
	};

	void FrameList::checkBest(double fPercent)
	{
		ZASSERTSTATE(fPercent >= 0.0);

		std::vector<ScoredLightFrame> lightFrames;

		for (auto& group : imageGroups)
		{
			for (size_t i = 0; i != group.pictures->mydata.size(); ++i)
			{
				const auto& file = group.pictures->mydata[i];
				if (file.IsLightFrame())
				{
					lightFrames.emplace_back(file.quality, i, group.index());
				}
			}
			group.setDirty();
		}

		const size_t last = static_cast<size_t>(fPercent * static_cast<double>(lightFrames.size()) / 100.0);
		//
		// Sort in descending order
		std::ranges::sort(lightFrames, std::ranges::greater{});

		for (size_t i = 0; i < lightFrames.size(); i++)
		{
			const auto id = lightFrames[i].group;
			const auto idx = lightFrames[i].index;

			imageGroups[id].pictures->mydata[idx].m_bChecked = (i <= last) ? Qt::Checked : Qt::Unchecked;
			QModelIndex start	{ imageGroups[id].pictures->createIndex(idx, 0) };
			QModelIndex end		{ imageGroups[id].pictures->createIndex(idx, 0) };
			const QVector<int> role{ Qt::CheckStateRole };
			imageGroups[id].pictures->dataChanged(start, end, role);
		}
	}

	// Change the name of the specified group
	void FrameList::setGroupName(int id, const QString& name)
	{
		ZASSERTSTATE(id == -1 || static_cast<size_t>(id) < imageGroups.size()); // MT, April 2024: Note: Be very careful with signed/unsigned comparisons! -1 < imageGroups.size() IS FALSE!
		if (-1 == id)
			id = index;	// set to current group

		imageGroups[id].setName(name);
	}

	/* ------------------------------------------------------------------- */

	ListBitMap* FrameList::getListBitMap(const int row)
	{
		return &imageGroups[index].pictures->mydata[row];
	}

	void FrameList::clear()
	{
		for (auto& group : imageGroups)
		{
			group.pictures->clear();
		}
		imageGroups.resize(1);
		Group::reset();
		addGroup();
		// The current group may not exist any longer, and the files at the start of the
		// next list that is loaded belong in the Main Group
		index = 0;
	}

	size_t FrameList::groupSize(const int id) const
	{
		ZASSERTSTATE(static_cast<size_t>(id) < imageGroups.size());
		ZASSERTSTATE(id >= 0);
		return imageGroups[static_cast<size_t>(id)].size();
	}

	bool FrameList::isLightFrame(const fs::path& name) const
	{
		return imageGroups[index].pictures->isLightFrame(name);
	}

	bool FrameList::isChecked(const fs::path& name) const
	{
		return imageGroups[index].pictures->isChecked(name);
	}

	bool FrameList::getTransformation(const QString name, CBilinearParameters& transformation, VOTINGPAIRVECTOR& vVotedPairs) const
	{
		return imageGroups[index].pictures->getTransformation(name, transformation, vVotedPairs);
	}

	FrameList& FrameList::beginInsertRows(const int count)
	{
		auto first{ imageGroups[index].pictures->rowCount() };	// Insert after end
		auto last{ first + count - 1 };
		imageGroups[index].pictures->beginInsertRows(QModelIndex(), first, last);
		return *this;
	}

	FrameList& FrameList::endInsertRows()
	{
		imageGroups[index].pictures->endInsertRows();
		return *this;
	}

	bool FrameList::addFile(fs::path file, PICTURETYPE PictureType, bool bCheck, int)
	{
		// There can only be one reference frame, but a file list saved by an earlier version may
		// have one in several groups, or a second list may be loaded.  The first is kept, as
		// that is the one that was used for stacking.
		if (PictureType == PICTURETYPE_REFLIGHTFRAME && !getReferenceFrame().isEmpty())
			PictureType = PICTURETYPE_LIGHTFRAME;
		imageGroups[index].addFile(file, PictureType, bCheck);
		return true;
	}

	void FrameList::retranslateUi()
	{
		int i = 0;
		for (auto& group : imageGroups)
		{
			if (0 == i)
				group.Name = QCoreApplication::translate("DSS::StackingDlg", "Main Group", "IDS_MAINGROUP");
			else if (!group.nameChanged)
				group.Name = QCoreApplication::translate("DSS::StackingDlg", "Group %1", "IDS_GROUPIDMASK").arg(i);

			++i;
		}
	}
}
