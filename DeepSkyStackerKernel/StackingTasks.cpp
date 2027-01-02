#include "pch.h"

#include "StackingTasks.h"
#include "DSSProgress.h"
#include "ztrace.h"
#include "BitmapInfo.h"
#include "BitmapExt.h"
#include "RAWUtils.h"
#include "TaskInfo.h"
#include "RegisterEngine.h"
#include "TIFFUtil.h"
#include "Settings.h"
#include "zexcbase.h"
#include "MemoryBitmap.h"

using namespace DSS;

/* ------------------------------------------------------------------- */

bool	AreExposureEquals(double fExposure1, double fExposure2)
{
	bool			bResult = false;

	if (fExposure1 == fExposure2)
		bResult = true;
	else if (fExposure1 >= 1 && fExposure2 >= 1)
	{
		// Both more than 1 second - 5% difference allowed
		bResult = fabs(fExposure1 - fExposure2)/max(fExposure1, fExposure2) <= 0.05;
	}
	else if (fExposure1 < 1 && fExposure2 < 1 && fExposure1 > 0 && fExposure2 > 0)
	{
		// Both less than 1 second
		bResult = fabs(1.0/fExposure1 - 1.0/fExposure2) < 5;
	};

	return bResult;
};

void	SpaceToQString(std::uintmax_t ulSpace, QString& strSpace)
{
	double fKb(static_cast<double>(ulSpace) / 1024.0);
	double fMb(fKb / 1024.0);
	double fGb(fMb / 1024.0);

	if (fKb < 900)
		strSpace = QCoreApplication::translate("StackRecap", "%L1 kB", "IDS_RECAP_KILOBYTES")
		.arg(fKb, 0, 'f', 1);
	else if (fMb < 900)
		strSpace = QCoreApplication::translate("StackRecap", "%L1 MB", "IDS_RECAP_MEGABYTES")
		.arg(fMb, 0, 'f', 1);
	else
		strSpace = QCoreApplication::translate("StackRecap", "%L1 GB", "IDS_RECAP_GIGABYTES")
		.arg(fGb, 0, 'f', 1);
}

/* ------------------------------------------------------------------- */

bool LoadFrame(const fs::path filePath, PICTURETYPE PictureType, QPromise<void>* pProgress, std::shared_ptr<CMemoryBitmap>& rpBitmap)
{
	ZFUNCTRACE_RUNTIME();

	bool bResult = false;
	BitmapInfo bmpInfo;

	if (GetPictureInfo(filePath, bmpInfo) && bmpInfo.CanLoad())
	{
		// Always use Raw Bayer for dark, offset, and flat frames
		const bool bOverrideRAW = PictureType != PICTURETYPE_LIGHTFRAME && PictureType != PICTURETYPE_REFLIGHTFRAME;

		if (bOverrideRAW)
			PushRAWSettings(false, true); // Allways use Raw Bayer for dark, offset, and flat frames
		std::shared_ptr<QImage> pQImage;
		bResult = ::FetchPicture(filePath, rpBitmap, pProgress, pQImage);

		if (bOverrideRAW)
			PopRAWSettings();
	}

	return bResult;
}

/* ------------------------------------------------------------------- */

class CTaskBitmapCache
{
public:
	std::uint32_t m_dwOffsetTaskID;
	std::shared_ptr<CMemoryBitmap> m_pOffsetBitmap;
	std::uint32_t m_dwDarkTaskID;
	std::shared_ptr<CMemoryBitmap> m_pDarkBitmap;
	std::uint32_t m_dwDarkFlatTaskID;
	std::shared_ptr<CMemoryBitmap> m_pDarkFlatBitmap;
	std::uint32_t m_dwFlatTaskID;
	std::shared_ptr<CMemoryBitmap> m_pFlatBitmap;

public:
	CTaskBitmapCache()
	{
		m_dwOffsetTaskID = 0;
		m_dwDarkTaskID = 0;
		m_dwDarkFlatTaskID = 0;
		m_dwFlatTaskID = 0;
	}
	~CTaskBitmapCache() {}

	void ClearCache()
	{
		m_dwOffsetTaskID = 0;
		m_dwDarkTaskID = 0;
		m_dwDarkFlatTaskID = 0;
		m_dwFlatTaskID = 0;
		m_pOffsetBitmap.reset();
		m_pDarkBitmap.reset();
		m_pDarkFlatBitmap.reset();
		m_pFlatBitmap.reset();
	}

	bool GetTaskResult(const CTaskInfo* pTaskInfo, QPromise<void>* pProgress, std::shared_ptr<CMemoryBitmap>& rpBitmap)
	{
		ZFUNCTRACE_RUNTIME();

		const auto checkFrame = [&rpBitmap, pTaskInfo, pProgress](std::uint32_t& taskId, std::shared_ptr<CMemoryBitmap>& pSrcBitmap) -> bool
		{
			if (taskId == pTaskInfo->m_dwTaskID && static_cast<bool>(pSrcBitmap))
			{
				rpBitmap = pSrcBitmap;
				return true;
			}
			else
			{
				pSrcBitmap.reset();
				if (LoadFrame(pTaskInfo->m_strOutputFile, pTaskInfo->m_TaskType, pProgress, pSrcBitmap))
				{
					taskId = pTaskInfo->m_dwTaskID;
					rpBitmap = pSrcBitmap;
					return true;
				}
				else
				{
					taskId = 0;
					return false;
				}
			}
		};

		bool bResult = false;
		rpBitmap.reset();
		if (pTaskInfo != nullptr && !pTaskInfo->m_strOutputFile.empty())
		{
			switch (pTaskInfo->m_TaskType)
			{
			case PICTURETYPE_OFFSETFRAME:
				bResult = checkFrame(this->m_dwOffsetTaskID, this->m_pOffsetBitmap);
				break;
			case PICTURETYPE_DARKFRAME:
				bResult = checkFrame(this->m_dwDarkTaskID, this->m_pDarkBitmap);
				break;
			case PICTURETYPE_DARKFLATFRAME:
				bResult = checkFrame(this->m_dwDarkFlatTaskID, this->m_pDarkFlatBitmap);
				break;
			case PICTURETYPE_FLATFRAME:
				bResult = checkFrame(this->m_dwFlatTaskID, this->m_pFlatBitmap);
				break;
			default:
				break;
			}
		}

		return bResult;
	}
};

static CTaskBitmapCache g_BitmapCache;

/* ------------------------------------------------------------------- */

bool GetTaskResult(const CTaskInfo* pTaskInfo, QPromise<void>* pProgress, std::shared_ptr<CMemoryBitmap>& rpBitmap)
{
	return ::g_BitmapCache.GetTaskResult(pTaskInfo, pProgress, rpBitmap);
}

void ClearTaskCache()
{
	g_BitmapCache.ClearCache();
}

/* ------------------------------------------------------------------- */

static void BuildMasterFileNames(CTaskInfo* pTaskInfo, const QString& type, bool bExposure, const fs::path& basePath, fs::path& masterFile, fs::path& masterInfoFile)
{
	const QString ISOGain = pTaskInfo->HasISOSpeed() ? "ISO" : "Gain";
	int const lISOGain = pTaskInfo->HasISOSpeed() ? pTaskInfo->m_lISOSpeed : pTaskInfo->m_lGain;

	fs::path dir{ basePath }; dir.remove_filename();

	QString fileName;
	double exposure = pTaskInfo->m_fExposure;
	int precision = 0;
	if (bExposure)
	{
		if (exposure < 0.1)
		{
			exposure = 1.0 / (pTaskInfo->m_fExposure);
			fileName = QString("%1_%2%3_1-%4s.tif").arg(type).arg(ISOGain).arg(lISOGain).arg(exposure, 0, 'f', precision);
		}
		else
		{
			if (exposure < 1.0)
				precision = 2;
			else if (exposure < 10.0)
				precision = 1;
			else
				precision = 0;

			fileName = QString("%1_%2%3_%4s.tif").arg(type).arg(ISOGain).arg(lISOGain).arg(exposure, 0, 'f', precision);
		}
	}
	else
		fileName = QString("%1_%2%3.tif").arg(type).arg(ISOGain).arg(lISOGain);
	if (!pTaskInfo->m_masterSuffix.isEmpty())
		fileName.insert(fileName.size() - 4, pTaskInfo->m_masterSuffix);	// before ".tif"
	fs::path name{ fileName.toStdU16String() };

	masterFile = dir; masterFile.replace_filename(name);
	masterInfoFile = dir;  masterInfoFile.replace_filename(name.replace_extension("Description.txt"));
}

/* ------------------------------------------------------------------- */

static void WriteMasterTIFF(fs::path szFileName, CMemoryBitmap* pMasterBitmap, QPromise<void>* pProgress, const QString& szDescription, CTaskInfo* pTaskInfo)
{
	// A TIFF can't be told apart by its name, so the filter is kept in the file.  Without
	// it a master flat added in a later session would have no filter, and could never be
	// matched to the lights of a filter when channel combination is on.  Only tasks that are
	// per filter have a name, so this changes nothing when channel combination is off.
	if (!pTaskInfo->m_filterName.isEmpty())
		pMasterBitmap->setFilterName(pTaskInfo->m_filterName);
    WriteTIFF(szFileName, pMasterBitmap, pProgress, szDescription,
		pTaskInfo->m_lISOSpeed, pTaskInfo->m_lGain, pTaskInfo->m_fExposure, pTaskInfo->m_fAperture);
};

/* ------------------------------------------------------------------- */
bool	CStackingInfo::CheckForExistingOffset(CTaskInfo* pOffsetTask, fs::path& masterFile)
{
	ZFUNCTRACE_RUNTIME();
	bool bResult = false;

	if (pOffsetTask != nullptr && pOffsetTask->m_vBitmaps.size() > 0)
	{
		fs::path masterOffsetFile;
		fs::path masterOffsetInfoFile;

		BuildMasterFileNames(pOffsetTask, "MasterOffset", false, pOffsetTask->m_vBitmaps[0].filePath, masterOffsetFile, masterOffsetInfoFile);

		// Check that the Master Offset File is existing
		COffsetSettings bmpSettings;
		COffsetSettings newSettings;

		if (newSettings.InitFromCurrent(pOffsetTask, masterOffsetFile) && bmpSettings.ReadFromFile(masterOffsetInfoFile))
		{
			if (newSettings == bmpSettings)
			{
				masterFile = masterOffsetFile;
				bResult = true;
			}
		}
	}

	return bResult;
}

bool CStackingInfo::DoOffsetTask(CTaskInfo* pOffsetTask, DSS::ProgressBars* const pProgress)
{
	ZFUNCTRACE_RUNTIME();
	bool bResult = true;

	if (!pOffsetTask->m_bDone)
	{
		ZASSERT(pOffsetTask->m_TaskType == PICTURETYPE_OFFSETFRAME);
		if (pOffsetTask->m_vBitmaps.size() == 1)
		{
			pOffsetTask->m_strOutputFile = pOffsetTask->m_vBitmaps[0].filePath;
			pOffsetTask->m_bDone = true;
			pOffsetTask->m_bUnmodified = true;
		}
		else if (CheckForExistingOffset(pOffsetTask, pOffsetTask->m_strOutputFile))
		{
			pOffsetTask->m_bDone		 = true;
			pOffsetTask->m_bUnmodified = true;
		}
		else
		{
			// Else create the master offset
			//qDebug() << "Create Master Offset";
			QString strText(QCoreApplication::translate("StackingTasks", "Create Master Offset Frame", "IDS_CREATEMASTEROFFSET"));
			ZTRACE_RUNTIME(strText);

			if (pProgress)
				pProgress->beginMain(strText, static_cast<int>(pOffsetTask->m_vBitmaps.size()), true);

			const auto readTask = [pOffsetTask](const size_t bitmapNdx, QPromise<void>* const pPrgress) -> std::pair<std::shared_ptr<CMemoryBitmap>, bool>
			{
				if (bitmapNdx >= pOffsetTask->m_vBitmaps.size())
					return { {}, false };
				std::shared_ptr<CMemoryBitmap> pBitmap;
				const bool success = ::LoadFrame(pOffsetTask->m_vBitmaps[bitmapNdx].filePath, PICTURETYPE_OFFSETFRAME, pPrgress, pBitmap);
				return { pBitmap, success };
			};

			auto futureForRead = std::async(std::launch::deferred, readTask, 0, subBar(pProgress)); // Load first frame synchronously.

			for (size_t i = 0; i < pOffsetTask->m_vBitmaps.size() && bResult; i++)
			{
				auto [pBitmap, success] = futureForRead.get();
				futureForRead = std::async(std::launch::async, readTask, i + 1, nullptr); // Immediately load next frame asynchronously (need to set progress pointer to null).

				if (!success)
					continue;

				strText = QCoreApplication::translate("StackingTasks", "Adding Offset frame %1 of %2", "IDS_ADDOFFSET").arg(static_cast<int>(1+i)).arg(pOffsetTask->m_vBitmaps.size());
				ZTRACE_RUNTIME(strText);

				if (pProgress)
					pProgress->setMainProgress(static_cast<int>(i), strText);

				// Load the bitmap
				if (!pOffsetTask->m_pMaster)
					pOffsetTask->CreateEmptyMaster(pBitmap.get());
				
				//qDebug() << "Input bitmap" << (1 + i) 
				//	<< pBitmap->getValue(0, 0) << pBitmap->getValue(1, 0) << pBitmap->getValue(2, 0) << pBitmap->getValue(3, 0) << pBitmap->getValue(4, 0)
				//	<< pBitmap->getValue(5, 0) << pBitmap->getValue(6, 0) << pBitmap->getValue(7, 0) << pBitmap->getValue(8, 0) << pBitmap->getValue(9, 0);

				pOffsetTask->AddToMaster(pBitmap.get(), subBar(pProgress));
				if (pProgress)
					bResult = !pProgress->isCanceled();
			}

			if (bResult)
			{
				// Save the resulting master offset
				fs::path strMasterOffset;
				fs::path strMasterOffsetInfo;
				QString strMethod;
				FormatFromMethod(strMethod, pOffsetTask->m_Method, pOffsetTask->m_fKappa, pOffsetTask->m_lNrIterations);
				strText = QCoreApplication::translate("StackingTasks", "Computing master offset (%1)", "IDS_COMPUTINGMEDIANOFFSET").arg(strMethod);
				ZTRACE_RUNTIME(strText);

				if (pProgress != nullptr)
				{
					pProgress->beginMain(strText, 1, false);
					pProgress->setMainProgress(0, strText);
					pProgress->setJointProgress(true);
				}

				std::shared_ptr<CMemoryBitmap> pOffsetBitmap = pOffsetTask->GetMaster(subBar(pProgress));
				if (pProgress != nullptr)
					pProgress->setJointProgress(false);
				if (static_cast<bool>(pOffsetBitmap))
				{
					//qDebug() << "Master Offset bitmap output" 
					//	<< pOffsetBitmap->getValue(0, 0) << pOffsetBitmap->getValue(1, 0) << pOffsetBitmap->getValue(2, 0) << pOffsetBitmap->getValue(3, 0) << pOffsetBitmap->getValue(4, 0)
					//	<< pOffsetBitmap->getValue(5, 0) << pOffsetBitmap->getValue(6, 0) << pOffsetBitmap->getValue(7, 0) << pOffsetBitmap->getValue(8, 0) << pOffsetBitmap->getValue(9, 0);

					const QString strInfo{ tr("Master Offset created from %n picture(s) (%1)",
						"IDS_MEDIANOFFSETINFO",
						static_cast<int>(pOffsetTask->m_vBitmaps.size()))
						.arg(strMethod) };

					BuildMasterFileNames(pOffsetTask, "MasterOffset", /* bExposure */false, pOffsetTask->m_vBitmaps[0].filePath, strMasterOffset, strMasterOffsetInfo);

					strText = QCoreApplication::translate("StackingTasks", "Saving Master Offset", "IDS_SAVINGMASTEROFFSET");
					ZTRACE_RUNTIME(strText);

					if (pProgress != nullptr)
					{
						pProgress->beginMain(strText, 1, false);
						pProgress->setMainProgress(1, strText);
					}

					// TODO: Work out how to do this better.
					WriteMasterTIFF(strMasterOffset, pOffsetBitmap.get(), subBar(pProgress), strInfo, pOffsetTask);

					pOffsetTask->m_strOutputFile = strMasterOffset;
					pOffsetTask->m_bDone = true;

					// Save the description
					COffsetSettings s;
					s.InitFromCurrent(pOffsetTask, strMasterOffset.wstring().c_str());
					s.WriteToFile(strMasterOffsetInfo.wstring().c_str());
				}
			}
		}
	}

	return bResult;
}

bool CStackingInfo::CheckForExistingDark(fs::path& masterFile)
{
	ZFUNCTRACE_RUNTIME();
	bool bResult = false;

	if (m_pDarkTask != nullptr && m_pDarkTask->m_vBitmaps.size() > 0)
	{
		if (m_pOffsetTask == nullptr || (m_pOffsetTask != nullptr && m_pOffsetTask->m_bUnmodified))
		{
			fs::path masterDarkFile;
			fs::path masterDarkInfoFile;

			BuildMasterFileNames(m_pDarkTask, "MasterDark", true, m_pDarkTask->m_vBitmaps[0].filePath, masterDarkFile, masterDarkInfoFile);

			// Check that the Master Offset File is existing
			CDarkSettings bmpSettings;
			CDarkSettings newSettings;

			if (newSettings.InitFromCurrent(m_pDarkTask, masterDarkFile) && bmpSettings.ReadFromFile(masterDarkInfoFile))
			{
				newSettings.SetMasterOffset(m_pOffsetTask);
				if (newSettings == bmpSettings)
				{
					masterFile = masterDarkFile;
					bResult = true;
				}
			}
		}
	}

	return bResult;
}


bool CStackingInfo::DoDarkTask(DSS::ProgressBars* const pProgress)
{
	ZFUNCTRACE_RUNTIME();

	bool bResult = true;

	if (!m_pDarkTask->m_bDone)
	{
		ZASSERT(m_pDarkTask->m_TaskType == PICTURETYPE_DARKFRAME);

		if (m_pDarkTask->m_vBitmaps.size() == 1)
		{
			m_pDarkTask->m_strOutputFile = m_pDarkTask->m_vBitmaps[0].filePath;
			m_pDarkTask->m_bDone = true;
		}
		else if (CheckForExistingDark(m_pDarkTask->m_strOutputFile))
		{
			m_pDarkTask->m_bDone = true;
			m_pDarkTask->m_bUnmodified = true;
		}
		else
		{
			// Else create the master dark
			//qDebug() << "Create Master Dark";
			QString strText;
			strText = QCoreApplication::translate("StackingTasks", "Create Master Dark Frame", "IDS_CREATEMASTERDARK");
			ZTRACE_RUNTIME(strText);

			if (pProgress)
				pProgress->beginMain(strText, static_cast<int>(m_pDarkTask->m_vBitmaps.size()), true);

			// First load the master offset if available
			std::shared_ptr<CMemoryBitmap> pMasterOffset;
			if (m_pOffsetTask)
				g_BitmapCache.GetTaskResult(m_pOffsetTask, subBar(pProgress), pMasterOffset);

			//qDebug() << "Master Offset"
			//	<< pMasterOffset->getValue(0, 0) << pMasterOffset->getValue(1, 0) << pMasterOffset->getValue(2, 0) << pMasterOffset->getValue(3, 0) << pMasterOffset->getValue(4, 0)
			//	<< pMasterOffset->getValue(5, 0) << pMasterOffset->getValue(6, 0) << pMasterOffset->getValue(7, 0) << pMasterOffset->getValue(8, 0) << pMasterOffset->getValue(9, 0);

			const auto readTask = [this](const size_t bitmapNdx, QPromise<void>* const pPrgress) -> std::pair<std::shared_ptr<CMemoryBitmap>, bool>
			{
				if (bitmapNdx >= m_pDarkTask->m_vBitmaps.size())
					return { {}, false };
				std::shared_ptr<CMemoryBitmap> pBitmap;
				const bool success = ::LoadFrame(m_pDarkTask->m_vBitmaps[bitmapNdx].filePath, PICTURETYPE_DARKFRAME, pPrgress, pBitmap);
				return { pBitmap, success };
			};

			auto futureForRead = std::async(std::launch::deferred, readTask, 0, nullptr); // Load first frame synchronously.

			// First Add Dark frame
			for (size_t i = 0; i < m_pDarkTask->m_vBitmaps.size() && bResult; i++)
			{
				auto [pBitmap, success] = futureForRead.get();
				futureForRead = std::async(std::launch::async, readTask, i + 1, nullptr); // Immediately load next frame asynchronously (need to set progress pointer to null).

				if (!success)
					continue;

				strText = QCoreApplication::translate("StackingTasks", "Adding Dark frame %1 of %2", "IDS_ADDDARK").arg(static_cast<int>(1+i)).arg(m_pDarkTask->m_vBitmaps.size());
				ZTRACE_RUNTIME(strText.toUtf8().constData());

				if (pProgress)
					pProgress->setMainProgress(static_cast<int>(i), strText);

				if (!m_pDarkTask->m_pMaster)
					m_pDarkTask->CreateEmptyMaster(pBitmap.get());

				//qDebug() << "Input bitmap" << (1 + i) << "before calibration"
				//	<< pBitmap->getValue(0, 0) << pBitmap->getValue(1, 0) << pBitmap->getValue(2, 0) << pBitmap->getValue(3, 0) << pBitmap->getValue(4, 0)
				//	<< pBitmap->getValue(5, 0) << pBitmap->getValue(6, 0) << pBitmap->getValue(7, 0) << pBitmap->getValue(8, 0) << pBitmap->getValue(9, 0);

				// Subtract the offset frame from the dark frame
				if (static_cast<bool>(pMasterOffset) && !pBitmap->IsMaster())
				{
					if (pProgress != nullptr)
					{
						strText = QCoreApplication::translate("StackingTasks", "Subtracting Offset Frame", "IDS_SUBSTRACTINGOFFSET");
						ZTRACE_RUNTIME(strText.toUtf8().constData());
					}
					Subtract(pBitmap, pMasterOffset, subBar(pProgress));
				}

				//qDebug() << "Input bitmap" << (1 + i) << "after subtracting offset"
				//	<< pBitmap->getValue(0, 0) << pBitmap->getValue(1, 0) << pBitmap->getValue(2, 0) << pBitmap->getValue(3, 0) << pBitmap->getValue(4, 0)
				//	<< pBitmap->getValue(5, 0) << pBitmap->getValue(6, 0) << pBitmap->getValue(7, 0) << pBitmap->getValue(8, 0) << pBitmap->getValue(9, 0);

				// Add the dark frame
				m_pDarkTask->AddToMaster(pBitmap.get(), subBar(pProgress));

				if (pProgress)
					bResult = !pProgress->isCanceled();
			}

			if (bResult)
			{
				// Save Master Dark Frame
				fs::path strMasterDark;
				fs::path strMasterDarkInfo;
				QString strMethod;
				FormatFromMethod(strMethod, m_pDarkTask->m_Method, m_pDarkTask->m_fKappa, m_pDarkTask->m_lNrIterations);
				strText = QCoreApplication::translate("StackingTasks", "Computing master dark (%1)", "IDS_COMPUTINGMEDIANDARK").arg(strMethod);
				ZTRACE_RUNTIME(strText);

				if (pProgress != nullptr)
				{
					pProgress->beginMain(strText, 1, false);
					pProgress->setMainProgress(0, strText);
					pProgress->setJointProgress(true);
				}
				std::shared_ptr<CMemoryBitmap> pDarkBitmap = m_pDarkTask->GetMaster(subBar(pProgress));
				if (pProgress != nullptr)
					pProgress->setJointProgress(false);
				if (static_cast<bool>(pDarkBitmap))
				{
					//qDebug() << "Master Dark Output bitmap"
					//	<< pDarkBitmap->getValue(0, 0) << pDarkBitmap->getValue(1, 0) << pDarkBitmap->getValue(2, 0) << pDarkBitmap->getValue(3, 0) << pDarkBitmap->getValue(4, 0)
					//	<< pDarkBitmap->getValue(5, 0) << pDarkBitmap->getValue(6, 0) << pDarkBitmap->getValue(7, 0) << pDarkBitmap->getValue(8, 0) << pDarkBitmap->getValue(9, 0);

					const QString strInfo{ tr("Master Dark created from %n picture(s) (%1)",
						"IDS_MEDIANDARKINFO",
						static_cast<int>(m_pDarkTask->m_vBitmaps.size()))
						.arg(strMethod) };

					BuildMasterFileNames(m_pDarkTask, "MasterDark", true, m_pDarkTask->m_vBitmaps[0].filePath, strMasterDark, strMasterDarkInfo);

					strText = QCoreApplication::translate("StackingTasks", "Saving Master Dark", "IDS_SAVINGMASTERDARK");
					ZTRACE_RUNTIME(strText);

					if (pProgress != nullptr)
					{
						pProgress->beginMain(strText, 1, false);
						pProgress->setMainProgress(1, strText);
					}

					WriteMasterTIFF(strMasterDark, pDarkBitmap.get(), subBar(pProgress), strInfo, m_pDarkTask);

					m_pDarkTask->m_strOutputFile = strMasterDark;
					m_pDarkTask->m_bDone = true;

					// Save the description
					CDarkSettings s;
					s.InitFromCurrent(m_pDarkTask, strMasterDark.wstring().c_str());
					s.SetMasterOffset(m_pOffsetTask);
					s.WriteToFile(strMasterDarkInfo.wstring().c_str());
				}
			}
		}
	}

	return bResult;
}

bool CStackingInfo::CheckForExistingDarkFlat(fs::path& masterFile)
{
	ZFUNCTRACE_RUNTIME();

	bool				bResult = false;

	if (m_pDarkFlatTask != nullptr && m_pDarkFlatTask->m_vBitmaps.size() > 0)
	{
		if (!m_pFlatOffsetTask || (m_pFlatOffsetTask && m_pFlatOffsetTask->m_bUnmodified))
		{
			fs::path masterDarkFlatFile;
			fs::path masterDarkFlatInfoFile;

			BuildMasterFileNames(m_pDarkFlatTask, "MasterDarkFlat", true, m_pDarkFlatTask->m_vBitmaps[0].filePath, masterDarkFlatFile, masterDarkFlatInfoFile);

			// Check that the Master Offset File is existing
			CDarkSettings		bmpSettings;
			CDarkSettings		newSettings;

			if (newSettings.InitFromCurrent(m_pDarkFlatTask, masterDarkFlatFile) &&
				bmpSettings.ReadFromFile(masterDarkFlatInfoFile))
			{
				newSettings.SetMasterOffset(m_pFlatOffsetTask);
				if (newSettings == bmpSettings)
				{
					masterFile = masterDarkFlatFile;
					bResult = true;
				};
			};
		};
	};

	return bResult;
};

/* ------------------------------------------------------------------- */

bool	CStackingInfo::DoDarkFlatTask(DSS::ProgressBars* const pProgress)
{
	ZFUNCTRACE_RUNTIME();

	bool bResult = true;

	if (!m_pDarkFlatTask->m_bDone)
	{
		ZASSERT(m_pDarkFlatTask->m_TaskType == PICTURETYPE_DARKFLATFRAME);

		if (m_pDarkFlatTask->m_vBitmaps.size() == 1)
		{
			m_pDarkFlatTask->m_strOutputFile = m_pDarkFlatTask->m_vBitmaps[0].filePath;
			m_pDarkFlatTask->m_bDone = true;
		}
		else if (CheckForExistingDarkFlat(m_pDarkFlatTask->m_strOutputFile))
		{
			m_pDarkFlatTask->m_bDone	   = true;
			m_pDarkFlatTask->m_bUnmodified = true;
		}
		else
		{
			// Else create the master dark flat
			//qDebug() << "Create Master Dark Flat";
			std::shared_ptr<CMemoryBitmap> pMasterOffset;
			QString strText(QCoreApplication::translate("StackingTasks", "Create Master Dark Flat Frame", "IDS_CREATEMASTERDARKFLAT"));

			ZTRACE_RUNTIME(strText.toUtf8().constData());

			if (pProgress)
				pProgress->beginMain(strText, static_cast<int>(m_pDarkFlatTask->m_vBitmaps.size()), true);

			// First load the master offset if available
			if (m_pFlatOffsetTask)
				g_BitmapCache.GetTaskResult(m_pFlatOffsetTask, subBar(pProgress), pMasterOffset);

			//qDebug() << "Master Offset"
			//	<< pMasterOffset->getValue(0, 0) << pMasterOffset->getValue(1, 0) << pMasterOffset->getValue(2, 0) << pMasterOffset->getValue(3, 0) << pMasterOffset->getValue(4, 0)
			//	<< pMasterOffset->getValue(5, 0) << pMasterOffset->getValue(6, 0) << pMasterOffset->getValue(7, 0) << pMasterOffset->getValue(8, 0) << pMasterOffset->getValue(9, 0);

			// First Add Dark flat frame
			for (size_t i = 0; i < m_pDarkFlatTask->m_vBitmaps.size() && bResult; i++)
			{
				std::shared_ptr<CMemoryBitmap> pBitmap;

				strText = QCoreApplication::translate("StackingTasks", "Adding Dark Flat frame %1 of %2", "IDS_ADDDARKFLAT").arg(static_cast<int>(1+i)).arg(m_pDarkFlatTask->m_vBitmaps.size());
				ZTRACE_RUNTIME(strText.toUtf8().constData());

				if (pProgress)
					pProgress->setMainProgress(static_cast<int>(i), strText);

				if (::LoadFrame(m_pDarkFlatTask->m_vBitmaps[i].filePath, PICTURETYPE_DARKFLATFRAME, subBar(pProgress), pBitmap))
				{
					if (!m_pDarkFlatTask->m_pMaster)
						m_pDarkFlatTask->CreateEmptyMaster(pBitmap.get());

					// Subtract the offset frame from the dark frame
					if (static_cast<bool>(pMasterOffset) && !pBitmap->IsMaster())
					{
						//qDebug() << "Input bitmap" << (1 + i) << "before calibration"
						//	<< pBitmap->getValue(0, 0) << pBitmap->getValue(1, 0) << pBitmap->getValue(2, 0) << pBitmap->getValue(3, 0) << pBitmap->getValue(4, 0)
						//	<< pBitmap->getValue(5, 0) << pBitmap->getValue(6, 0) << pBitmap->getValue(7, 0) << pBitmap->getValue(8, 0) << pBitmap->getValue(9, 0);

						if (pProgress != nullptr)
						{
							strText = QCoreApplication::translate("StackingTasks", "Subtracting Offset Frame", "IDS_SUBSTRACTINGOFFSET");
							ZTRACE_RUNTIME(strText.toUtf8().constData());

						}
						Subtract(pBitmap, pMasterOffset, subBar(pProgress));
					}

					//qDebug() << "Input bitmap" << (1 + i) << "after subtracting offset"
					//	<< pBitmap->getValue(0, 0) << pBitmap->getValue(1, 0) << pBitmap->getValue(2, 0) << pBitmap->getValue(3, 0) << pBitmap->getValue(4, 0)
					//	<< pBitmap->getValue(5, 0) << pBitmap->getValue(6, 0) << pBitmap->getValue(7, 0) << pBitmap->getValue(8, 0) << pBitmap->getValue(9, 0);

					// Add the dark frame
					m_pDarkFlatTask->AddToMaster(pBitmap.get(), subBar(pProgress));
				}

				if (pProgress)
					bResult = !pProgress->isCanceled();
			}

			if (bResult)
			{
				// Save Master Dark Frame
				fs::path strMasterDarkFlat;
				fs::path strMasterDarkFlatInfo;
				QString strMethod;

				FormatFromMethod(strMethod, m_pDarkFlatTask->m_Method, m_pDarkFlatTask->m_fKappa, m_pDarkFlatTask->m_lNrIterations);
				strText = QCoreApplication::translate("StackingTasks", "Computing master dark flat (%1)", "IDS_COMPUTINGMEDIANDARKFLAT").arg(strMethod);
				ZTRACE_RUNTIME(strText);

				if (pProgress)
				{
					pProgress->beginMain(strText, 1, false);
					pProgress->setMainProgress(0, strText);
					pProgress->setJointProgress(true);
				};
				std::shared_ptr<CMemoryBitmap> pDarkFlatBitmap = m_pDarkFlatTask->GetMaster(subBar(pProgress));
				if (pProgress)
					pProgress->setJointProgress(false);
				if (static_cast<bool>(pDarkFlatBitmap))
				{
					//qDebug() << "Master DarkFlat Output bitmap"
					//	<< pDarkFlatBitmap->getValue(0, 0) << pDarkFlatBitmap->getValue(1, 0) << pDarkFlatBitmap->getValue(2, 0) << pDarkFlatBitmap->getValue(3, 0) << pDarkFlatBitmap->getValue(4, 0)
					//	<< pDarkFlatBitmap->getValue(5, 0) << pDarkFlatBitmap->getValue(6, 0) << pDarkFlatBitmap->getValue(7, 0) << pDarkFlatBitmap->getValue(8, 0) << pDarkFlatBitmap->getValue(9, 0);

					const QString strInfo{ tr("Master Dark Flat created from %n picture(s) (%1)",
						"IDS_MEDIANDARKFLATINFO",
						static_cast<int>(m_pDarkFlatTask->m_vBitmaps.size()))
						.arg(strMethod) };

					BuildMasterFileNames(m_pDarkFlatTask, "MasterDarkFlat", true, m_pDarkFlatTask->m_vBitmaps[0].filePath, strMasterDarkFlat, strMasterDarkFlatInfo);
					strText = QCoreApplication::translate("StackingTasks", "Saving Master Dark Flat", "IDS_SAVINGMASTERDARKFLAT");
					ZTRACE_RUNTIME(strText);

					if (pProgress)
					{
						pProgress->beginMain(strText, 1, false);
						pProgress->setMainProgress(1, strText);
					};

					WriteMasterTIFF(strMasterDarkFlat, pDarkFlatBitmap.get(), subBar(pProgress), strInfo, m_pDarkFlatTask);

					m_pDarkFlatTask->m_strOutputFile = strMasterDarkFlat;
					m_pDarkFlatTask->m_bDone = true;

					// Save the description
					CDarkSettings		s;

					s.InitFromCurrent(m_pDarkFlatTask, strMasterDarkFlat.wstring().c_str());
					s.SetMasterOffset(m_pFlatOffsetTask);
					s.WriteToFile(strMasterDarkFlatInfo.wstring().c_str());
				};
			};
		};
	};

	return bResult;
};

/* ------------------------------------------------------------------- */

class CRunningStatistics
{
public :
	double				m_fSum;
	double				m_fPowSum;
	int				m_lNrValues;

	mutable double		m_fMean;
	mutable double		m_fStdDev;

private :
	void	CopyFrom(const CRunningStatistics & s)
	{
		m_fSum			= s.m_fSum;
		m_fPowSum		= s.m_fPowSum;
		m_fMean			= s.m_fMean;
		m_fStdDev		= s.m_fStdDev;
		m_lNrValues		= s.m_lNrValues;
	}

	void	ComputeStatistics() const
	{
		if (m_lNrValues)
		{
			m_fMean		= m_fSum/m_lNrValues;
			m_fStdDev	= sqrt(m_fPowSum/m_lNrValues - pow(m_fSum/m_lNrValues, 2));
		}
		else
		{
			m_fMean		= 0;
			m_fStdDev	= 0;
		};
	}

public :
	CRunningStatistics()
	{
		m_fSum			= 0;
		m_fPowSum		= 0;
		m_fMean			= 0;
		m_fStdDev		= 0;
		m_lNrValues		= 0;
	}

	CRunningStatistics(const CRunningStatistics & rs)
	{
		CopyFrom(rs);
	}

	virtual ~CRunningStatistics()
	{
	}

	CRunningStatistics & operator = (const CRunningStatistics & rs)
	{
		CopyFrom(rs);
		return (*this);
	}

	void		AddValue(double fValue)
	{
		m_lNrValues++;
		m_fSum += fValue;
		m_fPowSum += fValue*fValue;
	}

	double		Normalize(double fValue) const
	{
		if (m_lNrValues && m_fStdDev == 0)
			ComputeStatistics();

		if (0. != m_fStdDev)
		{
			fValue -= m_fMean;
			fValue /= m_fStdDev;
		};

		return fValue;
	}

	double		NormalizeInvert(double fValue) const
	{
		if (m_lNrValues && m_fStdDev == 0.)
			ComputeStatistics();

		fValue *= m_fStdDev;
		fValue += m_fMean;

		return fValue;
	}
};

/* ------------------------------------------------------------------- */

class CFlatCalibrationParameters
{
public :
	std::vector<CRunningStatistics>		m_vStats;
	bool								m_bInitialized;

private :
	void	AdjustValue(double & fValue)
	{
		fValue = min(max(0.0, fValue), 255.0);
	}

public :
	CFlatCalibrationParameters()
	{
		m_vStats.resize(BAYER_NRCOLORS);
		m_bInitialized = false;
	}

	bool	IsInitialized()
	{
		return m_bInitialized;
	}

	void	ComputeParameters(CMemoryBitmap* pBitmap, QPromise<void>* pProgress);
	void	ApplyParameters(CMemoryBitmap * pBitmap, const CFlatCalibrationParameters & fcp, QPromise<void>* pProgress);
};

/* ------------------------------------------------------------------- */

void	CFlatCalibrationParameters::ComputeParameters(CMemoryBitmap* pBitmap, QPromise<void>* pProgress)
{
	if (pProgress)
	{
		QString			strText;

		strText = QCoreApplication::translate("StackingTasks", "Computing Flat Calibration Parameters", "IDS_COMPUTINGFLATCALIBRATION");
		ZTRACE_RUNTIME(strText);

		pProgress->setProgressRange(0, pBitmap->RealWidth());
		startProgressText(pProgress, strText);
	};

	for (int i = 0;i<pBitmap->RealWidth();i++)
	{
		for (int j = 0;j<pBitmap->RealHeight();j++)
		{
			if (pBitmap->IsMonochrome())
			{
				double			fGray;

				pBitmap->GetPixel(i, j, fGray);
				m_vStats[pBitmap->GetBayerColor(i, j)].AddValue(fGray);
			}
			else
			{
				double			fRed, fGreen, fBlue;

				pBitmap->GetPixel(i, j, fRed, fGreen, fBlue);
				m_vStats[BAYER_RED].AddValue(fRed);
				m_vStats[BAYER_GREEN].AddValue(fGreen);
				m_vStats[BAYER_BLUE].AddValue(fBlue);
			};
		};

		if (pProgress)
			pProgress->setProgressValue(i+1);
	};

	m_bInitialized = true;
};

/* ------------------------------------------------------------------- */

void	CFlatCalibrationParameters::ApplyParameters(CMemoryBitmap * pBitmap, const CFlatCalibrationParameters & fcp, QPromise<void>* pProgress)
{
	if (pProgress)
	{
		QString			strText;

		strText = QCoreApplication::translate("StackingTasks", "Applying Flat Calibration Parameters", "IDS_APPLYINGFLATCALIBRATION");
		ZTRACE_RUNTIME(strText);

		pProgress->setProgressRange(0, pBitmap->RealWidth());
		startProgressText(pProgress, strText);
	};

	for (int i = 0;i<pBitmap->RealWidth();i++)
	{
		for (int j = 0;j<pBitmap->RealHeight();j++)
		{
			if (pBitmap->IsMonochrome())
			{
				double			fGray;

				pBitmap->GetPixel(i, j, fGray);
				fGray = fcp.m_vStats[static_cast<int>(pBitmap->GetBayerColor(i, j))].Normalize(fGray);
				fGray = m_vStats[static_cast<int>(pBitmap->GetBayerColor(i, j))].NormalizeInvert(fGray);
				AdjustValue(fGray);
				pBitmap->SetPixel(i, j, fGray);
			}
			else
			{
				double			fRed, fGreen, fBlue;

				pBitmap->GetPixel(i, j, fRed, fGreen, fBlue);
				fRed	= fcp.m_vStats[static_cast<int>(BAYER_RED)].Normalize(fRed);
				fGreen	= fcp.m_vStats[static_cast<int>(BAYER_GREEN)].Normalize(fGreen);
				fBlue	= fcp.m_vStats[static_cast<int>(BAYER_BLUE)].Normalize(fBlue);
				fRed	= m_vStats[static_cast<int>(BAYER_RED)].NormalizeInvert(fRed);
				fGreen	= m_vStats[static_cast<int>(BAYER_GREEN)].NormalizeInvert(fGreen);
				fBlue	= m_vStats[static_cast<int>(BAYER_BLUE)].NormalizeInvert(fBlue);
				AdjustValue(fRed);
				AdjustValue(fGreen);
				AdjustValue(fBlue);
				pBitmap->SetPixel(i, j, fRed, fGreen, fBlue);
			};
		};

		if (pProgress)
			pProgress->setProgressValue(i+1);
	};
};

/* ------------------------------------------------------------------- */

bool CStackingInfo::CheckForExistingFlat(fs::path& strMasterFile)
{
	ZFUNCTRACE_RUNTIME();

	bool bResult = false;

	if (m_pFlatTask != nullptr && m_pFlatTask->m_vBitmaps.size() > 0)
	{
		if (m_pFlatOffsetTask == nullptr || (m_pFlatOffsetTask != nullptr && m_pFlatOffsetTask->m_bUnmodified))
		{
			fs::path strMasterFlat;
			fs::path strMasterFlatInfo;

			BuildMasterFileNames(m_pFlatTask, "MasterFlat", false, m_pFlatTask->m_vBitmaps[0].filePath, strMasterFlat, strMasterFlatInfo);

			// Check that the Master Offset File is existing
			CFlatSettings bmpSettings;
			CFlatSettings newSettings;

			if (newSettings.InitFromCurrent(m_pFlatTask, strMasterFlat.wstring().c_str()) && bmpSettings.ReadFromFile(strMasterFlatInfo.wstring().c_str()))
			{
				newSettings.SetMasterOffset(m_pFlatOffsetTask);
				newSettings.SetMasterDarkFlat(m_pDarkFlatTask);
				if (newSettings == bmpSettings)
				{
					strMasterFile = strMasterFlat;
					bResult = true;
				}
			}
		}
	}

	return bResult;
}


bool CStackingInfo::DoFlatTask(DSS::ProgressBars* const pProgress)
{
	ZFUNCTRACE_RUNTIME();

	bool bResult = true;

	if (!m_pFlatTask->m_bDone)
	{
		ZASSERT(m_pFlatTask->m_TaskType == PICTURETYPE_FLATFRAME);

		if (m_pFlatTask->m_vBitmaps.size() == 1)
		{
			m_pFlatTask->m_strOutputFile = m_pFlatTask->m_vBitmaps[0].filePath;
			m_pFlatTask->m_bDone = true;
		}
		else if (CheckForExistingFlat(m_pFlatTask->m_strOutputFile))
		{
			m_pFlatTask->m_bDone = true;
			m_pFlatTask->m_bUnmodified = true;
		}
		else
		{
			// Else create the master flat
			// qDebug() << "Creating Master Flat";
			QString strText;
			std::shared_ptr<CMemoryBitmap> pMasterOffset;
			std::shared_ptr<CMemoryBitmap> pMasterDarkFlat;
			CFlatCalibrationParameters fcpBase;

			strText = QCoreApplication::translate("StackingTasks", "Create Master Flat Frame", "IDS_CREATEMASTERFLAT");
			ZTRACE_RUNTIME(strText);

			if (pProgress != nullptr)
				pProgress->beginMain(strText, static_cast<int>(m_pFlatTask->m_vBitmaps.size()), true);

			// First load the master offset if available
			if (m_pFlatOffsetTask != nullptr)
			{
				g_BitmapCache.GetTaskResult(m_pFlatOffsetTask, subBar(pProgress), pMasterOffset);
				// getValue() only implemented for grey bitmaps
				//if (pMasterOffset->IsMonochrome())
				//{
				//	qDebug() << "Master Offset"
				//		<< pMasterOffset->getValue(0, 0) << pMasterOffset->getValue(1, 0) << pMasterOffset->getValue(2, 0) << pMasterOffset->getValue(3, 0) << pMasterOffset->getValue(4, 0)
				//		<< pMasterOffset->getValue(5, 0) << pMasterOffset->getValue(6, 0) << pMasterOffset->getValue(7, 0) << pMasterOffset->getValue(8, 0) << pMasterOffset->getValue(9, 0);
				//}
			}

			if (m_pDarkFlatTask != nullptr)
			{
				g_BitmapCache.GetTaskResult(m_pDarkFlatTask, subBar(pProgress), pMasterDarkFlat);
				// getValue() only implemented for grey bitmaps
				//if (pMasterDarkFlat->IsMonochrome())
				//{
				//	qDebug() << "Master DarkFlat"
				//		<< pMasterDarkFlat->getValue(0, 0) << pMasterDarkFlat->getValue(1, 0) << pMasterDarkFlat->getValue(2, 0) << pMasterDarkFlat->getValue(3, 0) << pMasterDarkFlat->getValue(4, 0)
				//		<< pMasterDarkFlat->getValue(5, 0) << pMasterDarkFlat->getValue(6, 0) << pMasterDarkFlat->getValue(7, 0) << pMasterDarkFlat->getValue(8, 0) << pMasterDarkFlat->getValue(9, 0);
				//}
			}

			const auto readTask = [this](const size_t bitmapNdx, QPromise<void>* const progress) -> std::pair<std::shared_ptr<CMemoryBitmap>, bool>
			{
				if (bitmapNdx >= m_pFlatTask->m_vBitmaps.size())
					return { {}, false };
				std::shared_ptr<CMemoryBitmap> pBitmap;
				const bool success = ::LoadFrame(m_pFlatTask->m_vBitmaps[bitmapNdx].filePath, PICTURETYPE_FLATFRAME, progress, pBitmap);
				return { pBitmap, success };
			};

			auto futureForRead = std::async(std::launch::deferred, readTask, 0, subBar(pProgress)); // First frame synchronously.

			for (size_t i = 0; i < m_pFlatTask->m_vBitmaps.size() && bResult; i++)
			{
				auto [pBitmap, success] = futureForRead.get();
				futureForRead = std::async(std::launch::async, readTask, i + 1, nullptr); // Other frames asynchronously.

				if (!success)
					continue;

				strText = QCoreApplication::translate("StackingTasks", "Adding Flat frame %1 of %2", "IDS_ADDFLAT").arg(static_cast<int>(1+i)).arg(m_pFlatTask->m_vBitmaps.size());
				ZTRACE_RUNTIME(strText.toUtf8().constData());

				if (pProgress)
					pProgress->setMainProgress(static_cast<int>(i), strText);

				if (!m_pFlatTask->m_pMaster)
					m_pFlatTask->CreateEmptyMaster(pBitmap.get());

				//if (static_cast<bool>(pBitmap) && pBitmap->IsMonochrome()) { // getValue() only implemented for grey bitmaps
				//	qDebug() << "Input bitmap" << (1 + i) << "before calibration"
				//		<< pBitmap->getValue(0, 0) << pBitmap->getValue(1, 0) << pBitmap->getValue(2, 0) << pBitmap->getValue(3, 0) << pBitmap->getValue(4, 0)
				//		<< pBitmap->getValue(5, 0) << pBitmap->getValue(6, 0) << pBitmap->getValue(7, 0) << pBitmap->getValue(8, 0) << pBitmap->getValue(9, 0);
				//}

				// Subtract the offset frame from the dark frame
				if (static_cast<bool>(pMasterOffset) && !pBitmap->IsMaster())
				{
					strText = QCoreApplication::translate("StackingTasks", "Subtracting Offset Frame", "IDS_SUBSTRACTINGOFFSET");
					ZTRACE_RUNTIME(strText.toUtf8().constData());

					Subtract(pBitmap, pMasterOffset, subBar(pProgress));
				}

				if (static_cast<bool>(pMasterDarkFlat) && !pBitmap->IsMaster())
				{
					strText = QCoreApplication::translate("StackingTasks", "Subtracting Dark Frame", "IDS_SUBSTRACTINGDARK");
					ZTRACE_RUNTIME(strText.toUtf8().constData());

					Subtract(pBitmap, pMasterDarkFlat, subBar(pProgress));
				}

				//if (static_cast<bool>(pBitmap) && pBitmap->IsMonochrome()) { // getValue() only implemented for grey bitmaps
				//	qDebug() << "Input bitmap" << (1 + i) << "after master subtraction"
				//		<< pBitmap->getValue(0, 0) << pBitmap->getValue(1, 0) << pBitmap->getValue(2, 0) << pBitmap->getValue(3, 0) << pBitmap->getValue(4, 0)
				//		<< pBitmap->getValue(5, 0) << pBitmap->getValue(6, 0) << pBitmap->getValue(7, 0) << pBitmap->getValue(8, 0) << pBitmap->getValue(9, 0);
				//}

				if (!fcpBase.IsInitialized())
				{
					// This is the first flat
					fcpBase.ComputeParameters(pBitmap.get(), subBar(pProgress));
				}
				else
				{
					CFlatCalibrationParameters fcpBitmap;
					fcpBitmap.ComputeParameters(pBitmap.get(), subBar(pProgress));
					fcpBase.ApplyParameters(pBitmap.get(), fcpBitmap, subBar(pProgress));
				}

				//if (static_cast<bool>(pBitmap) && pBitmap->IsMonochrome()) { // getValue() only implemented for grey bitmaps
				//	qDebug() << "Input bitmap" << (1 + i) << "after calibration"
				//		<< pBitmap->getValue(0, 0) << pBitmap->getValue(1, 0) << pBitmap->getValue(2, 0) << pBitmap->getValue(3, 0) << pBitmap->getValue(4, 0)
				//		<< pBitmap->getValue(5, 0) << pBitmap->getValue(6, 0) << pBitmap->getValue(7, 0) << pBitmap->getValue(8, 0) << pBitmap->getValue(9, 0);
				//}

				// Add the flat frame
				m_pFlatTask->AddToMaster(pBitmap.get(), subBar(pProgress));

				if (pProgress != nullptr)
					bResult = !pProgress->isCanceled();
			}

			if (bResult)
			{
				// Save Master Flat Frame
				fs::path strMasterFlat;
				fs::path strMasterFlatInfo;
				QString strMethod;

				FormatFromMethod(strMethod, m_pFlatTask->m_Method, m_pFlatTask->m_fKappa, m_pFlatTask->m_lNrIterations);
				strText = QCoreApplication::translate("StackingTasks", "Computing master flat (%1)","IDS_COMPUTINGMEDIANFLAT").arg(strMethod);
				ZTRACE_RUNTIME(strText);

				if (pProgress != nullptr)
				{
					pProgress->beginMain(strText, 1, false);
					pProgress->setMainProgress(0, strText);
					pProgress->setJointProgress(true);
				}

				std::shared_ptr<CMemoryBitmap> pFlatBitmap = m_pFlatTask->GetMaster(subBar(pProgress));
				if (pProgress != nullptr)
					pProgress->setJointProgress(false);

				if (static_cast<bool>(pFlatBitmap))
				{
					//if (pFlatBitmap->IsMonochrome()) { // getValue() only implemented for grey bitmaps
					//	qDebug() << "Master Flat Output bitmap"
					//		<< pFlatBitmap->getValue(0, 0) << pFlatBitmap->getValue(1, 0) << pFlatBitmap->getValue(2, 0) << pFlatBitmap->getValue(3, 0) << pFlatBitmap->getValue(4, 0)
					//		<< pFlatBitmap->getValue(5, 0) << pFlatBitmap->getValue(6, 0) << pFlatBitmap->getValue(7, 0) << pFlatBitmap->getValue(8, 0) << pFlatBitmap->getValue(9, 0);
					//}

					const QString strInfo{ tr("Master Flat created from %n picture(s) (%1)",
						"IDS_MEDIANFLATINFO",
						static_cast<int>(m_pFlatTask->m_vBitmaps.size()))
						.arg(strMethod) };

					BuildMasterFileNames(m_pFlatTask, "MasterFlat", false, m_pFlatTask->m_vBitmaps[0].filePath, strMasterFlat, strMasterFlatInfo);
					strText = QCoreApplication::translate("StackingTasks", "Saving Master Flat", "IDS_SAVINGMASTERFLAT");
					ZTRACE_RUNTIME(strText);

					if (pProgress != nullptr)
					{
						pProgress->beginMain(strText, 1, false);
						pProgress->setMainProgress(1, strText);
					}

					WriteMasterTIFF(strMasterFlat, pFlatBitmap.get(), subBar(pProgress), strInfo, m_pFlatTask);

					m_pFlatTask->m_strOutputFile = strMasterFlat;
					m_pFlatTask->m_bDone = true;

					// Save the description
					CFlatSettings s;
					s.InitFromCurrent(m_pFlatTask, strMasterFlat.wstring().c_str());
					s.SetMasterOffset(m_pFlatOffsetTask);
					s.SetMasterDarkFlat(m_pDarkFlatTask);
					s.WriteToFile(strMasterFlatInfo.wstring().c_str());
				}
			}
		}
	}

	return bResult;
}


inline bool	IsTaskGroupOk(const CTaskInfo & BaseTask, CTaskInfo * pCurrentTask, CTaskInfo * pNewTask)
{
	bool				bResult = false;

	if (pCurrentTask)
	{
		if (pCurrentTask->m_groupID)
		{
			if (pNewTask->m_groupID == pCurrentTask->m_groupID)
				bResult = true;
		}
		else
		{
			if ((pNewTask->m_groupID == BaseTask.m_groupID) ||
				 !pNewTask->m_groupID)
				bResult = true;
		};
	}
	else if ((pNewTask->m_groupID == BaseTask.m_groupID) ||
		     !pNewTask->m_groupID)
		bResult = true;

	return bResult;
};

/* ------------------------------------------------------------------- */

namespace
{
	// When channel combining, lights and flats are per filter.  Dark flats may carry a
	// filter name, but it is ignored so that they apply to every flat.
	bool isFilterSpecific(const PICTURETYPE type) noexcept
	{
		return type == PICTURETYPE_LIGHTFRAME || type == PICTURETYPE_FLATFRAME;
	}

}

bool CAllStackingTasks::IsTaskCompatible(const CTaskInfo& baseTask, const CTaskInfo* pCurrentTask, const CTaskInfo* pNewTask) const
{
	if (!IsTaskGroupOk(baseTask, const_cast<CTaskInfo*>(pCurrentTask), const_cast<CTaskInfo*>(pNewTask)))
		return false;

	// Frames of different sizes (other cameras, or binned and unbinned) can't be calibrated by each other
	if (pNewTask->m_width != baseTask.m_width || pNewTask->m_height != baseTask.m_height)
		return false;

	if (!channel.enabled)
	{
		// The pattern isn't always known, and CFrameInfo::IsCompatible() allows some frames
		// without one, so only a pattern that is definitely another one is refused.
		return pNewTask->m_cfaType == baseTask.m_cfaType || pNewTask->m_cfaType == CFATYPE_NONE || baseTask.m_cfaType == CFATYPE_NONE;
	}

	// Nor can mono and CFA ones
	if (pNewTask->m_cfaType != baseTask.m_cfaType)
		return false;
	// A flat has to be taken through the filter of the light it calibrates
	if (pNewTask->m_TaskType == PICTURETYPE_FLATFRAME && !DSS::ChannelCombinationSettings::sameFilter(pNewTask->m_filterName, baseTask.m_filterName))
		return false;
	return true;
}

void CAllStackingTasks::AddFileToTask(const CFrameInfo& frameInfo, const std::uint32_t dwGroupID)
{
	bool bFound = false;
	const bool colour = channel.enabled;

	// Add this frame to an already existing task, IF (1) same picture type, (2) same file group, (3) same size, (4) same ISO or gain, (5) same exposure.
	for (CTaskInfo& task : m_vTasks)
	{
		if (task.m_TaskType == frameInfo.m_PictureType && task.m_groupID == dwGroupID &&
			task.m_width == frameInfo.m_lWidth && task.m_height == frameInfo.m_lHeight &&
			(!colour || (task.m_cfaType == frameInfo.GetCFAType() &&
				(!isFilterSpecific(task.m_TaskType) || DSS::ChannelCombinationSettings::sameFilter(task.m_filterName, frameInfo.m_filterName)))))
		{
			// Check ISO, gain and exposure time
			if ((task.HasISOSpeed() ? (task.m_lISOSpeed == frameInfo.m_lISOSpeed) : (task.m_lGain == frameInfo.m_lGain)) &&
				AreExposureEquals(task.m_fExposure, frameInfo.m_fExposure))
			{
				bFound = true;
				task.m_vBitmaps.push_back(frameInfo);
				break;
			}
		}
	}

	if (!bFound)
	{
		// Create a new task for this file
//		CTaskInfo ti;
//		ti.m_dwTaskID  = (int)m_vTasks.size()+1;
//		ti.m_groupID = dwGroupID;
//		ti.m_fExposure = frameInfo.m_fExposure;
//		ti.m_fAperture = frameInfo.m_fAperture;
//		ti.m_lISOSpeed = frameInfo.m_lISOSpeed;
//		ti.m_lGain     = frameInfo.m_lGain;
//		ti.m_TaskType  = frameInfo.m_PictureType;
//		ti.m_vBitmaps.push_back(frameInfo);
//		m_vTasks.push_back(ti);

		m_vTasks.emplace_back(CTaskInfo{ .m_dwTaskID = static_cast<std::uint32_t>(m_vTasks.size() + 1),
			.m_groupID = dwGroupID,
			.m_TaskType = frameInfo.m_PictureType,
			.m_lISOSpeed = frameInfo.m_lISOSpeed,
			.m_lGain = frameInfo.m_lGain,
			.m_fExposure = frameInfo.m_fExposure,
			.m_fAperture = frameInfo.m_fAperture,
			.m_vBitmaps{ frameInfo }
		});

		CTaskInfo& task = m_vTasks.back();
		task.m_width = frameInfo.m_lWidth;
		task.m_height = frameInfo.m_lHeight;
		task.m_cfaType = frameInfo.GetCFAType();

		if (colour)
		{
			if (isFilterSpecific(task.m_TaskType))
				task.m_filterName = frameInfo.m_filterName.simplified();

			// Keep the master files of different filters and sizes apart
			const QString sizePart = QString("_%1x%2").arg(task.m_width).arg(task.m_height);
			task.m_masterSuffix = sizePart;
			if (task.m_TaskType == PICTURETYPE_FLATFRAME && !task.m_filterName.isEmpty())
			{
				// Different filters can have the same name once it is made safe for a file name
				// ("Ha 7nm" and "Ha_7nm"), and the second master flat would replace the first.  So
				// add a number if a flat of another filter has the name (ignoring case, as Windows
				// does).  The numbers depend on the order of the files, which is safe as a master
				// is only used again if its description matches the frames it is wanted for.
				const QString filterPart = "_" + DSS::ChannelCombinationSettings::fileNamePart(task.m_filterName);
				const auto taken = [&](const QString& suffix)
				{
					return std::ranges::any_of(m_vTasks, [&](const CTaskInfo& other)
						{
							return other.m_TaskType == PICTURETYPE_FLATFRAME
								&& 0 == other.m_masterSuffix.compare(suffix, Qt::CaseInsensitive)
								&& !DSS::ChannelCombinationSettings::sameFilter(other.m_filterName, task.m_filterName);
						});
				};
				task.m_masterSuffix = filterPart + sizePart;
				for (int n = 2; taken(task.m_masterSuffix); ++n)
					task.m_masterSuffix = QString("%1_%2%3").arg(filterPart).arg(n).arg(sizePart);
			}
		}
	}

	if (!m_bUsingJPEG && (frameInfo.m_strInfos.left(4) == "JPEG"))
		m_bUsingJPEG = true;
	if (!m_bUsingFITS && (frameInfo.m_strInfos.left(4) == "FITS"))
		m_bUsingFITS = true;
	if (!m_bCalibrating && !frameInfo.IsLightFrame())
		m_bCalibrating = true;
	if (!m_bUsingBayer && (frameInfo.GetCFAType() != CFATYPE_NONE))
		m_bUsingBayer = true;
	if (!m_bUsingColorImages && (m_bUsingBayer || frameInfo.m_lNrChannels>1))
		m_bUsingColorImages = true;

	if (frameInfo.IsDarkFrame())
	{
		m_bDarkUsed = true;
		m_lNrDarkFrames++;
	}
	else if (frameInfo.IsDarkFlatFrame())
	{
		m_bDarkUsed = true;
		m_lNrDarkFlatFrames++;
	}
	else if (frameInfo.IsFlatFrame())
	{
		m_bFlatUsed = true;
		m_lNrFlatFrames++;
	}
	else if (frameInfo.IsOffsetFrame())
	{
		m_bBiasUsed = true;
		m_lNrBiasFrames++;
	}
	else
	{
		m_lNrLightFrames++;
		m_fMaxExposureTime = std::max(m_fMaxExposureTime, frameInfo.m_fExposure);
	}
}

/* ------------------------------------------------------------------- */

CTaskInfo *	CAllStackingTasks::FindBestMatchingTask(const CTaskInfo & BaseTask, PICTURETYPE TaskType)
{
	// ZFUNCTRACE_RUNTIME();

	CTaskInfo *			pResult = nullptr;
	size_t			j;
	// A dark flat has to match the flat's exposure, just as a dark matches
	// the light's.  (BaseTask is the flat when resolving a dark flat.)
	bool				bExposureFirst = (TaskType == PICTURETYPE_DARKFRAME);
	bExposureFirst |= (TaskType == PICTURETYPE_DARKFLATFRAME);

	if (bExposureFirst)
	{
		// Try to find in same group or in the common group if it's impossible
		// Try same ISO (gain) and same exposure
		for (j = 0;j<m_vTasks.size();j++)
		{
			if (m_vTasks[j].m_TaskType == TaskType)
			{
				if (IsTaskCompatible(BaseTask, pResult, &m_vTasks[j]))
				{
					if ((BaseTask.HasISOSpeed() ? (BaseTask.m_lISOSpeed == m_vTasks[j].m_lISOSpeed) : (BaseTask.m_lGain == m_vTasks[j].m_lGain)) &&
						AreExposureEquals(BaseTask.m_fExposure, m_vTasks[j].m_fExposure))
					{
						if (pResult)
						{
							if ((pResult->m_groupID == m_vTasks[j].m_groupID) &&
								     (pResult->m_vBitmaps.size() < m_vTasks[j].m_vBitmaps.size()))
								pResult = &m_vTasks[j];
						}
						else
							pResult = &m_vTasks[j];
					};
				};
			};
		};
		if (!pResult)
		{
			// Try to find in same group or in the common group if it's impossible
			// Try same ISO (gain) and closest exposure
			for (j = 0;j<m_vTasks.size();j++)
			{
				if (m_vTasks[j].m_TaskType == TaskType)
				{
					if (IsTaskCompatible(BaseTask, pResult, &m_vTasks[j]))
					{
						if (BaseTask.HasISOSpeed() ? (BaseTask.m_lISOSpeed == m_vTasks[j].m_lISOSpeed) : (BaseTask.m_lGain == m_vTasks[j].m_lGain))
						{
							if (pResult)
							{
								if (fabs(BaseTask.m_fExposure - m_vTasks[j].m_fExposure) < fabs(BaseTask.m_fExposure - pResult->m_fExposure))
									pResult = &m_vTasks[j];
								else if (fabs(BaseTask.m_fExposure - m_vTasks[j].m_fExposure) == fabs(BaseTask.m_fExposure - pResult->m_fExposure))
								{
									if (pResult->m_vBitmaps.size() < m_vTasks[j].m_vBitmaps.size())
										pResult = &m_vTasks[j];
								};
							}
							else
								pResult = &m_vTasks[j];
						};
					};
				};
			};
		};

		if (!pResult)
		{
			// Try closest exposure
			for (j = 0;j<m_vTasks.size();j++)
			{
				if (m_vTasks[j].m_TaskType == TaskType)
				{
					if (IsTaskCompatible(BaseTask, pResult, &m_vTasks[j]))
					{
						if (pResult)
						{
							if (fabs(BaseTask.m_fExposure - m_vTasks[j].m_fExposure) < fabs(BaseTask.m_fExposure - pResult->m_fExposure))
								pResult = &m_vTasks[j];
							else if (fabs(BaseTask.m_fExposure - m_vTasks[j].m_fExposure) == fabs(BaseTask.m_fExposure - pResult->m_fExposure))
							{
								if (pResult->m_vBitmaps.size() < m_vTasks[j].m_vBitmaps.size())
									pResult = &m_vTasks[j];
							};
						}
						else
							pResult = &m_vTasks[j];
					};
				};
			};
		};
	}
	else
	{
		// Try same ISO (gain)
		for (j = 0;j<m_vTasks.size();j++)
		{
			if (m_vTasks[j].m_TaskType == TaskType)
			{
				if (IsTaskCompatible(BaseTask, pResult, &m_vTasks[j]))
				{
					if (BaseTask.HasISOSpeed() ? (BaseTask.m_lISOSpeed == m_vTasks[j].m_lISOSpeed) : (BaseTask.m_lGain == m_vTasks[j].m_lGain))
					{
						if (pResult)
						{
							if (pResult->m_vBitmaps.size() < m_vTasks[j].m_vBitmaps.size())
								pResult = &m_vTasks[j];
						}
						else
							pResult = &m_vTasks[j];
					};
				};
			};
		};

		if (!pResult)
		{
			// Try closest ISO (gain)
			for (j = 0;j<m_vTasks.size();j++)
			{
				if (m_vTasks[j].m_TaskType == TaskType)
				{
					if (IsTaskCompatible(BaseTask, pResult, &m_vTasks[j]))
					{
						if (BaseTask.HasISOSpeed())
						{
							if (m_vTasks[j].m_lISOSpeed)
							{
								if (pResult)
								{
									if (labs(pResult->m_lISOSpeed - BaseTask.m_lISOSpeed) > labs(m_vTasks[j].m_lISOSpeed - BaseTask.m_lISOSpeed))
										pResult = &m_vTasks[j];
									else if (labs(pResult->m_lISOSpeed - BaseTask.m_lISOSpeed) == labs(m_vTasks[j].m_lISOSpeed - BaseTask.m_lISOSpeed))
									{
										if (pResult->m_vBitmaps.size() < m_vTasks[j].m_vBitmaps.size())
											pResult = &m_vTasks[j];
									};
								}
								else
									pResult = &m_vTasks[j];
							};
						}
						else
						{
							if (m_vTasks[j].m_lGain >= 0)
							{
								if (pResult)
								{
									if (labs(pResult->m_lGain - BaseTask.m_lGain) > labs(m_vTasks[j].m_lGain - BaseTask.m_lGain))
										pResult = &m_vTasks[j];
									else if (labs(pResult->m_lGain - BaseTask.m_lGain) == labs(m_vTasks[j].m_lGain - BaseTask.m_lGain))
									{
										if (pResult->m_vBitmaps.size() < m_vTasks[j].m_vBitmaps.size())
											pResult = &m_vTasks[j];
									};
								}
								else
									pResult = &m_vTasks[j];
							};
						};
					};
				};
			};
		};

		if (!pResult)
		{
			// Get any ISO (gain)
			for (j = 0;j<m_vTasks.size();j++)
			{
				if (m_vTasks[j].m_TaskType == TaskType)
				{
					if (IsTaskCompatible(BaseTask, pResult, &m_vTasks[j]))
					{
						if (pResult)
						{
							if (pResult->m_vBitmaps.size() < m_vTasks[j].m_vBitmaps.size())
								pResult = &m_vTasks[j];
						}
						else
							pResult = &m_vTasks[j];
					};
				};
			};
		};
	};

	return pResult;
};

/* ------------------------------------------------------------------- */

//
// The name of a master file has the type, ISO (gain) and exposure of its frames, and it is put in
// the folder of the first of them.  So if frames of several groups are in the same folder, their
// masters could have the same name.  As all the masters are made before any is used, the last one
// would be used for all the groups.
//
// The first keeps its name, so that masters that exist already are used again.  A name that depends
// on which other groups there are is safe, as a master is only used again if its description matches
// the frames that it is wanted for.
//
void CAllStackingTasks::makeMasterNamesUnique()
{
	const auto masterName = [](CTaskInfo& task) -> QString
	{
		// A master is only made from two frames or more
		if (task.m_vBitmaps.size() < 2)
			return {};

		QString type;
		bool exposure = true;
		switch (task.m_TaskType)
		{
		case PICTURETYPE_OFFSETFRAME: type = "MasterOffset"; exposure = false; break;
		case PICTURETYPE_DARKFRAME: type = "MasterDark"; break;
		case PICTURETYPE_DARKFLATFRAME: type = "MasterDarkFlat"; break;
		case PICTURETYPE_FLATFRAME: type = "MasterFlat"; exposure = false; break;
		default: return {};
		}
		fs::path master;
		fs::path info;
		BuildMasterFileNames(&task, type, exposure, task.m_vBitmaps[0].filePath, master, info);
		// Windows and macOS ignore the case of file names
		return QString::fromStdU16String(master.generic_u16string()).toCaseFolded();
	};

	QStringList used;
	for (CTaskInfo& task : m_vTasks)
	{
		QString name = masterName(task);
		if (name.isEmpty())
			continue;

		const QString suffix = task.m_masterSuffix;
		for (int n = 1; used.contains(name); ++n)
		{
			task.m_masterSuffix = QString("%1_Group%2").arg(suffix).arg(task.m_groupID);
			if (n > 1)
				task.m_masterSuffix += QString("_%1").arg(n);
			name = masterName(task);
		}
		used.append(name);
	}
}

void CAllStackingTasks::ResolveTasks()
{
	ZFUNCTRACE_RUNTIME();
	Workspace workspace;

	makeMasterNamesUnique();

	m_vStacks.clear();
	for (auto& task : this->m_vTasks)
	{
		if (task.m_TaskType == PICTURETYPE_LIGHTFRAME)
		{
			// Create a new stacking info
			CStackingInfo		si;

			si.m_pLightTask = std::addressof(task);

			// Try to find the best offset task for this task
			// same ISO (gain) if possible
			// else the closest ISO (gain), else 0
			// (tie breaker is number of frames in the offset task)
			si.m_pOffsetTask = FindBestMatchingTask(task, PICTURETYPE_OFFSETFRAME);

			//
			// If there's an offset/bias task then set black point to zero
			//
			// This is for showing images.  Stacking uses BlackPointSetting, as there may be
			// stacks with and without an offset.
			//
			const bool blackPointToZero = si.blackPointToZero();
			//ZTRACE_RUNTIME("***************************************");
			//ZTRACE_RUNTIME(" Offset task was %s therefore",(blackPointToZero ? "found," : "not found,"));
			//ZTRACE_RUNTIME(" Setting RawDDP/BlackPointTo0 %s",(blackPointToZero ? "true" : "false"));
			//ZTRACE_RUNTIME("***************************************");
			workspace.setValue("RawDDP/BlackPointTo0", blackPointToZero);

			// Try to find the best dark task for this task
			// same ISO (gain) and exposure, else same ISO (gain) and closest exposure
			// else no ISO (gain) and closest exposure
			// (tie breaker is number of frames in the dark task)
			si.m_pDarkTask = FindBestMatchingTask(task, PICTURETYPE_DARKFRAME);

			// Try to find the best flat task for this task
			// same ISO (gain) if possible, else the closest ISO (gain), else 0
			// (tie breaker is number of frames in the flat task)
			si.m_pFlatTask = FindBestMatchingTask(task, PICTURETYPE_FLATFRAME);

			// Flats, dark flats and their bias frames share an ISO (gain),
			// which may differ from the lights', so the dark flat is matched
			// against the flat rather than the light:
			// same ISO (gain) and exposure, else same ISO (gain) and closest
			// exposure, else any ISO (gain) and closest exposure
			// (tie breaker is number of frames in the dark flat task)
			const CTaskInfo& flatReference = si.m_pFlatTask ? *si.m_pFlatTask : task;
			si.m_pDarkFlatTask = FindBestMatchingTask(flatReference, PICTURETYPE_DARKFLATFRAME);

			// The bias for the flat and dark flat is the one matching their
			// ISO (gain), not the lights'.  Same rules as for the light's offset.
			const CTaskInfo* const calibrationReference = si.m_pFlatTask ? si.m_pFlatTask : si.m_pDarkFlatTask;
			if (calibrationReference != nullptr)
				si.m_pFlatOffsetTask = FindBestMatchingTask(*calibrationReference, PICTURETYPE_OFFSETFRAME);

			m_vStacks.push_back(si);
		}
	}

	// List the stacks in the order that channel combination does them, which is the user's
	// choice, and not the order that the files were added.  A stable sort, so that several for
	// the same filter (of different groups, say) stay as they were.  Only the stacks are
	// sorted, as they have pointers to the tasks.
	if (isChannelCombining())
		std::ranges::stable_sort(m_vStacks, {}, [this](const CStackingInfo& stack) { return channelSettings().stackingOrder(stack.m_pLightTask->m_filterName); });

	UpdateTasksMethods();
}

/* ------------------------------------------------------------------- */

CAllStackingTasks CAllStackingTasks::subsetForFilter(const QString& filter) const
{
	return subsetForFilters({ filter });
}

CAllStackingTasks CAllStackingTasks::subsetForFilters(const std::vector<QString>& filters) const
{
	// A copy has m_vStacks pointing into the original's m_vTasks, so they are made again below
	CAllStackingTasks result{ *this };
	result.m_vStacks.clear();

	std::erase_if(result.m_vTasks, [&](const CTaskInfo& task)
	{
		return task.m_TaskType == PICTURETYPE_LIGHTFRAME && std::ranges::none_of(filters,
			[&](const QString& filter) { return DSS::ChannelCombinationSettings::sameFilter(task.m_filterName, filter); });
	});

	result.m_lNrLightFrames = 0;
	for (const auto& task : result.m_vTasks)
		if (task.m_TaskType == PICTURETYPE_LIGHTFRAME)
			result.m_lNrLightFrames += static_cast<int>(task.m_vBitmaps.size());

	result.ResolveTasks();
	return result;
}

std::vector<QString> CAllStackingTasks::lightFilters() const
{
	std::vector<QString> filters;
	for (const auto& task : m_vTasks)
	{
		if (task.m_TaskType != PICTURETYPE_LIGHTFRAME || task.m_vBitmaps.empty())
			continue;
		if (std::ranges::none_of(filters, [&](const QString& f) { return DSS::ChannelCombinationSettings::sameFilter(f, task.m_filterName); }))
			filters.push_back(task.m_filterName);
	}
	if (isChannelCombining())
		std::ranges::stable_sort(filters, {}, [this](const QString& filter) { return channelSettings().stackingOrder(filter); });
	return filters;
}

std::vector<fs::path> CAllStackingTasks::lightFramesToStack() const
{
	std::vector<fs::path> files;
	for (const auto& task : m_vTasks)
	{
		// Channel combination leaves out the filters that aren't in its settings, on purpose
		if (task.m_TaskType == PICTURETYPE_LIGHTFRAME
			&& (!isChannelCombining() || channelSettings().isUsed(task.m_filterName)))
		{
			for (const auto& frame : task.m_vBitmaps)
				files.push_back(frame.filePath);
		}
	}
	return files;
}

QString DSS::fileNamesForMessage(const QStringList& names)
{
	constexpr qsizetype MaxNames = 10;
	QString result = names.first(std::min(names.size(), MaxNames)).join('\n');
	if (names.size() > MaxNames)
		result += '\n' + QCoreApplication::translate("DSS::FrameList", "and %1 more").arg(names.size() - MaxNames);
	return result;
}

QString DSS::describeScaleDifferences(const CAllStackingTasks& tasks)
{
	// The frames with the smallest and largest scale, for each filter with channel combination
	struct Range
	{
		QString filter;
		double smallest, largest;
		QString smallestFile, largestFile;
	};
	std::vector<Range> ranges;

	for (const CTaskInfo& task : tasks.m_vTasks)
	{
		if (task.m_TaskType != PICTURETYPE_LIGHTFRAME
			|| (tasks.isChannelCombining() && !tasks.channelSettings().isUsed(task.m_filterName)))
			continue;
		for (const CFrameInfo& frame : task.m_vBitmaps)
		{
			CLightFrameInfo info;
			info.SetBitmap(frame.filePath);
			const double scale = info.solvedPixelScale();
			if (!(scale > 0.0))
				continue;
			const QString name = QString::fromStdU16String(frame.filePath.filename().generic_u16string());

			// Without channel combination the tasks have no filter name, so there is one range
			const auto range = std::ranges::find_if(ranges, [&task](const Range& r)
				{ return ChannelCombinationSettings::sameFilter(r.filter, task.m_filterName); });
			if (range == ranges.end())
				ranges.push_back({ task.m_filterName, scale, scale, name, name });
			else if (scale < range->smallest)
			{
				range->smallest = scale;
				range->smallestFile = name;
			}
			else if (scale > range->largest)
			{
				range->largest = scale;
				range->largestFile = name;
			}
		}
	}

	// Less than this can be due to focusing, or the accuracy of the plate solution
	constexpr double Tolerance = 1.01;
	for (const Range& range : ranges)
	{
		if (range.largest > range.smallest * Tolerance)
		{
			return QCoreApplication::translate("StackingTasks",
				"The light frames have different image scales, so they may be from different telescopes:\n"
				"%1: %2 arc seconds per pixel\n%3: %4 arc seconds per pixel\n\n"
				"They may not be aligned well, and their flat frames may not be right for all of them.")
				.arg(range.smallestFile, QString::number(range.smallest, 'f', 2), range.largestFile, QString::number(range.largest, 'f', 2));
		}
	}
	return {};
}

/* ------------------------------------------------------------------- */

BlackPointSetting::BlackPointSetting() :
	original{ Workspace{}.value("RawDDP/BlackPointTo0", false).toBool() }
{}

BlackPointSetting::~BlackPointSetting()
{
	Workspace{}.setValue("RawDDP/BlackPointTo0", original);
}

void BlackPointSetting::set(const CStackingInfo& stack) const
{
	Workspace{}.setValue("RawDDP/BlackPointTo0", stack.blackPointToZero());
}

/* ------------------------------------------------------------------- */

void CAllStackingTasks::ResetTasksStatus()
{
	for (auto& task : m_vTasks)
		task.m_bDone = false;
}

/* ------------------------------------------------------------------- */

int CAllStackingTasks::FindStackID(const fs::path& szLightFrame)
{
	int lResult = 0;

	// Find in which stack this light frame is located
	for (size_t i = 0; i < m_vStacks.size() && lResult == 0; i++)
	{
		if (m_vStacks[i].m_pLightTask)
		{
			for (size_t j = 0; j < m_vStacks[i].m_pLightTask->m_vBitmaps.size() && lResult == 0; j++)
			{
				if (!m_vStacks[i].m_pLightTask->m_vBitmaps[j].filePath.compare(szLightFrame))
					lResult = static_cast<int>(m_vStacks[i].m_pLightTask->m_dwTaskID);
			}
		}
	}

	return lResult;
}

/* ------------------------------------------------------------------- */

void CAllStackingTasks::UpdateTasksMethods()
{
	ZFUNCTRACE_RUNTIME();

	Workspace					workspace;
	MULTIBITMAPPROCESSMETHOD	LightMethod = MBP_AVERAGE;
	double						fLightKappa = 2.0;
	unsigned int				lLightIteration = 5;
	MULTIBITMAPPROCESSMETHOD	DarkMethod	= MBP_MEDIAN;
	double						fDarkKappa	= 2.0;
	unsigned int				lDarkIteration = 5;
	MULTIBITMAPPROCESSMETHOD	FlatMethod	= MBP_MEDIAN;
	double						fFlatKappa	= 2.0;
	unsigned int				lFlatIteration = 5;
	MULTIBITMAPPROCESSMETHOD	OffsetMethod	= MBP_MEDIAN;
	double						fOffsetKappa	= 2.0;
	unsigned int				lOffsetIteration = 5;

	unsigned int				dwMethod;

	dwMethod = workspace.value("Stacking/Light_Method", static_cast<uint>(MBP_AVERAGE)).toUInt();
	if (dwMethod)
		LightMethod = static_cast<MULTIBITMAPPROCESSMETHOD>(dwMethod);
	lLightIteration = workspace.value("Stacking/Light_Iteration", static_cast<uint>(5)).toUInt();
	fLightKappa = workspace.value("Stacking/Light_Kappa", 2.0).toDouble();


	dwMethod = workspace.value("Stacking/Dark_Method", static_cast<uint>(MBP_MEDIAN)).toUInt();
	if (dwMethod)
		DarkMethod = static_cast<MULTIBITMAPPROCESSMETHOD>(dwMethod);
	lDarkIteration = workspace.value("Stacking/Dark_Iteration", static_cast<uint>(5)).toUInt();
	fDarkKappa = workspace.value("Stacking/Dark_Kappa", 2.0).toDouble();

	dwMethod = workspace.value("Stacking/Flat_Method", static_cast<uint>(MBP_MEDIAN)).toUInt();
	if (dwMethod)
		FlatMethod = static_cast<MULTIBITMAPPROCESSMETHOD>(dwMethod);
	lFlatIteration = workspace.value("Stacking/Flat_Iteration", static_cast<uint>(5)).toUInt();
	fFlatKappa = workspace.value("Stacking/Flat_Kappa", 2.0).toDouble();

	dwMethod = workspace.value("Stacking/Offset_Method", static_cast<uint>(MBP_MEDIAN)).toUInt();
	if (dwMethod)
		OffsetMethod = static_cast<MULTIBITMAPPROCESSMETHOD>(dwMethod);
	lOffsetIteration = workspace.value("Stacking/Offset_Iteration", static_cast<uint>(5)).toUInt();
	fOffsetKappa = workspace.value("Stacking/Offset_Kappa", 2.0).toDouble();

	for (auto& stack : this->m_vStacks)
	{
		if (stack.m_pLightTask)
			stack.m_pLightTask->SetMethod(LightMethod, fLightKappa, lLightIteration);
		if (stack.m_pDarkTask)
			stack.m_pDarkTask->SetMethod(DarkMethod, fDarkKappa, lDarkIteration);
		if (stack.m_pDarkFlatTask)
			stack.m_pDarkFlatTask->SetMethod(DarkMethod, fDarkKappa, lDarkIteration);
		if (stack.m_pOffsetTask)
			stack.m_pOffsetTask->SetMethod(OffsetMethod, fOffsetKappa, lOffsetIteration);
		if (stack.m_pFlatOffsetTask)
			stack.m_pFlatOffsetTask->SetMethod(OffsetMethod, fOffsetKappa, lOffsetIteration);
		if (stack.m_pFlatTask)
			stack.m_pFlatTask->SetMethod(FlatMethod, fFlatKappa, lFlatIteration);
	}
}

/* ------------------------------------------------------------------- */

bool CAllStackingTasks::DoOffsetTasks(DSS::ProgressBars* pProgress)
{
	ZFUNCTRACE_RUNTIME();
	bool				bResult = true;

	// 1. create all the offset masters: the one for the lights (and darks) and
	// the one for the flats (and dark flats), which may be at a different ISO.
	// A task shared between stacks or roles is only built once (m_bDone).
	const BlackPointSetting blackPoint;
	for (size_t i = 0; i < m_vStacks.size() && bResult; i++)
	{
		blackPoint.set(m_vStacks[i]);
		for (CTaskInfo* const pOffsetTask : { m_vStacks[i].m_pOffsetTask, m_vStacks[i].m_pFlatOffsetTask })
		{
			if (pOffsetTask != nullptr && !pOffsetTask->m_bDone && bResult)
			{
				ZTRACE_RUNTIME("------------------------------\nCreate Master Offset");
				bResult = m_vStacks[i].DoOffsetTask(pOffsetTask, pProgress);
				ZTRACE_RUNTIME("--> Output File: %s", pOffsetTask->m_strOutputFile.u8string().c_str());
				if (!bResult)
					ZTRACE_RUNTIME("Abort");
			}
		}
	};

	return bResult;
};

/* ------------------------------------------------------------------- */

bool CAllStackingTasks::DoDarkTasks(DSS::ProgressBars* pProgress)
{
	ZFUNCTRACE_RUNTIME();
	bool				bResult = true;

	// 2. create all the dark masters (using the offset master if necessary)
	const BlackPointSetting blackPoint;
	for (size_t i = 0; i < m_vStacks.size() && bResult; i++)
	{
		blackPoint.set(m_vStacks[i]);
		if (m_vStacks[i].m_pDarkTask)
		{
			if (!m_vStacks[i].m_pDarkTask->m_bDone)
			{
				ZTRACE_RUNTIME("------------------------------\nCreate Master Dark");

				if (m_vStacks[i].m_pOffsetTask)
					// Load the master offset
					ZTRACE_RUNTIME("Load Master Offset: %s", m_vStacks[i].m_pOffsetTask->m_strOutputFile.u8string().c_str());
				else
					ZTRACE_RUNTIME("No Master Offset");

				// CTaskInfo *			pTaskInfo = m_vStacks[i].m_pDarkTask;

				bResult = m_vStacks[i].DoDarkTask(pProgress);
				ZTRACE_RUNTIME("--> Output File: %s", m_vStacks[i].m_pDarkTask->m_strOutputFile.u8string().c_str());
				if (!bResult)
					ZTRACE_RUNTIME("Abort");
			};
		};
	};

	return bResult;
};

bool CAllStackingTasks::DoDarkFlatTasks(DSS::ProgressBars* pProgress)
{
	ZFUNCTRACE_RUNTIME();
	bool				bResult = true;

	// 2. create all the dark masters (using the offset master if necessary)
	const BlackPointSetting blackPoint;
	for (size_t i = 0; i < m_vStacks.size() && bResult; i++)
	{
		blackPoint.set(m_vStacks[i]);
		if (m_vStacks[i].m_pDarkFlatTask)
		{
			if (!m_vStacks[i].m_pDarkFlatTask->m_bDone)
			{
				ZTRACE_RUNTIME("------------------------------\nCreate Master Dark Flat");

				if (m_vStacks[i].m_pFlatOffsetTask)
					// Load the master offset
					ZTRACE_RUNTIME("Load Master Offset: %s", m_vStacks[i].m_pFlatOffsetTask->m_strOutputFile.u8string().c_str());
				else
					ZTRACE_RUNTIME("No Master Offset");

				// CTaskInfo *			pTaskInfo = m_vStacks[i].m_pDarkFlatTask;

				bResult = m_vStacks[i].DoDarkFlatTask(pProgress);
				ZTRACE_RUNTIME("--> Output File: %s", m_vStacks[i].m_pDarkFlatTask->m_strOutputFile.u8string().c_str());
				if (!bResult)
					ZTRACE_RUNTIME("Abort");
			};
		};
	};

	return bResult;
};

bool CAllStackingTasks::DoAllPreTasks(DSS::ProgressBars* pProgress)
{
	if (!DoOffsetTasks(pProgress)) return false;
	if (!DoDarkTasks(pProgress)) return false;
	if (!DoDarkFlatTasks(pProgress)) return false;
	if (!DoFlatTasks(pProgress)) return false;
	return true;
}

bool CAllStackingTasks::DoFlatTasks(DSS::ProgressBars* pProgress)
{
	ZFUNCTRACE_RUNTIME();
	bool bResult = true;

	// 3. create all the flat masters (using the offset master if necessary)
	const BlackPointSetting blackPoint;
	for (auto& stack : m_vStacks)
	{
		if (!bResult)
			break;
		blackPoint.set(stack);

		if (stack.m_pFlatTask)
		{
			if (!stack.m_pFlatTask->m_bDone)
			{
				ZTRACE_RUNTIME("------------------------------\nCreate Master Flat");

				if (stack.m_pFlatOffsetTask)
					// Load the master offset
					ZTRACE_RUNTIME("Load Master Offset: %s", stack.m_pFlatOffsetTask->m_strOutputFile.u8string().c_str());
				else
					ZTRACE_RUNTIME("No Master Offset");

				// CTaskInfo* pTaskInfo = stack.m_pFlatTask;

				bResult = stack.DoFlatTask(pProgress);
				ZTRACE_RUNTIME("--> Output File: %s", stack.m_pFlatTask->m_strOutputFile.u8string().c_str());
				if (!bResult)
					ZTRACE_RUNTIME("Abort");
			}
		}
	}
	return bResult;
}

/* ------------------------------------------------------------------- */

bool CAllStackingTasks::checkReadOnlyStatus(QStringList & folders)
{
	std::set<fs::path>			sFolders;

	for (size_t i = 0; i < m_vTasks.size(); i++)
	{
		for (size_t j = 0; j < m_vTasks[i].m_vBitmaps.size(); j++)
		{
			QString		strFileName;

			auto& file = m_vTasks[i].m_vBitmaps[j].filePath;
			if (!m_vTasks[i].m_vBitmaps[j].IsMasterFrame())
			{
				fs::path directory;

				if (file.has_parent_path())
					directory = file.parent_path();
				else
					directory = file.root_path();
				
				sFolders.insert(directory);
			};
		};
	};

	// Check that it is possible to write a file in all the folders
	for (auto it = sFolders.begin(); it != sFolders.end(); it++)
	{
		bool			bDirOk = true;
		fs::path dir{ *it };
		auto file = dir / "DSS260FTR.testfile.txt";

		if (std::FILE* hFile =
#if defined(Q_OS_WIN)
			_wfopen(file.generic_wstring().c_str(), L"wt")
#else
			std::fopen(reinterpret_cast<const char*>(file.generic_u8string().c_str()), "wt")
#endif
			)
		{
			auto result = fprintf(hFile, "DeepSkyStacker: This is a test file to check that it is possible to write in this folder");
			if (result<=0)
				bDirOk = false;
			fclose(hFile);
			fs::remove(file);
		}
		else
			bDirOk = false;

		if (!bDirOk)
			folders.append(QString::fromStdU16String(dir.generic_u16string()));
	};

	return folders.isEmpty();
};

/* ------------------------------------------------------------------- */

std::uintmax_t	CAllStackingTasks::computeNecessaryDiskSpace(const DSSRect& rcOutput)
{
	std::uintmax_t				ulResult = 0;
	std::uintmax_t				ulLightSpace = 0,
						ulFlatSpace = 0,
						ulDarkSpace = 0,
						ulDarkFlatSpace = 0,
						ulOffsetSpace = 0;
	std::uintmax_t				ulPixelSize = 0;

	ulPixelSize = GetPixelSizeMultiplier();
	ulPixelSize *= ulPixelSize;

	for (size_t i = 0; i < m_vStacks.size(); i++)
	{
		int lWidth,
			lHeight,
			lNrChannels,
			lNrBytesPerChannel;
		std::uintmax_t	ulSpace;
		std::uintmax_t	ulLSpace;

		if (m_vStacks[i].m_pLightTask && m_vStacks[i].m_pLightTask->m_vBitmaps.size())
		{
			lWidth = m_vStacks[i].m_pLightTask->m_vBitmaps[0].m_lWidth;
			lHeight = m_vStacks[i].m_pLightTask->m_vBitmaps[0].m_lHeight;
			lNrChannels = m_vStacks[i].m_pLightTask->m_vBitmaps[0].m_lNrChannels;
			lNrBytesPerChannel = m_vStacks[i].m_pLightTask->m_vBitmaps[0].m_lBitsPerChannel/8;

			ulSpace	= static_cast<std::uintmax_t>(lWidth) * lHeight * lNrBytesPerChannel * lNrChannels;
			ulLSpace = static_cast<std::uintmax_t>(lWidth) * lHeight * 2 * 3;

			if (!rcOutput.isEmpty())
				ulLSpace = rcOutput.width() * rcOutput.height() * 2 * 3;

			if (m_vStacks[i].m_pLightTask->m_Method == MBP_AVERAGE && (!IsCometAvailable() || GetCometStackingMode() != CSM_COMETSTAR))
			{
				m_vStacks[i].m_pLightTask->m_Method = MBP_FASTAVERAGE;
			}

			if (m_vStacks[i].m_pLightTask->m_Method != MBP_FASTAVERAGE
				&& m_vStacks[i].m_pLightTask->m_Method != MBP_MAXIMUM
				&& m_vStacks[i].m_pLightTask->m_Method != MBP_ENTROPYAVERAGE)
			{
				ulLightSpace += ulLSpace * m_vStacks[i].m_pLightTask->m_vBitmaps.size() * ulPixelSize;
			}

			if (m_vStacks[i].m_pLightTask->m_Method == MBP_FASTAVERAGE)
				m_vStacks[i].m_pLightTask->m_Method = MBP_AVERAGE;

			if (m_vStacks[i].m_pOffsetTask)
				ulOffsetSpace = std::max(ulOffsetSpace, static_cast<std::uintmax_t>(ulSpace * m_vStacks[i].m_pOffsetTask->m_vBitmaps.size()));

			if (m_vStacks[i].m_pFlatOffsetTask)
				ulOffsetSpace = std::max(ulOffsetSpace, static_cast<std::uintmax_t>(ulSpace * m_vStacks[i].m_pFlatOffsetTask->m_vBitmaps.size()));

			if (m_vStacks[i].m_pDarkTask)
				ulDarkSpace =std::max(ulDarkSpace, static_cast<std::uintmax_t>(ulSpace * m_vStacks[i].m_pDarkTask->m_vBitmaps.size()));

			if (m_vStacks[i].m_pDarkFlatTask)
				ulDarkFlatSpace = std::max(ulDarkFlatSpace, static_cast<std::uintmax_t>(ulSpace * m_vStacks[i].m_pDarkFlatTask->m_vBitmaps.size()));

			if (m_vStacks[i].m_pFlatTask)
				ulFlatSpace = std::max(ulFlatSpace, static_cast<std::uintmax_t>(ulSpace * m_vStacks[i].m_pFlatTask->m_vBitmaps.size()));
		};
	};

	ulResult = std::max(ulLightSpace, std::max(ulFlatSpace, std::max(ulOffsetSpace, std::max(ulDarkSpace, ulDarkFlatSpace))));
	ulResult *= 11; ulResult /= 10; // Times 1.10 but integers

	return ulResult;
};

/* ------------------------------------------------------------------- */

STACKINGMODE CAllStackingTasks::getStackingMode() const
{
	Workspace workspace;
	//
	// If a custom rectangle is enabled and available return Custom Rectangle Mode
	//
	if (customRectEnabled && !customRect.isEmpty())
		return SM_CUSTOM;
	else
		return static_cast<STACKINGMODE>(workspace.value("Stacking/Mosaic", uint(0)).toUInt());
}

std::uintmax_t CAllStackingTasks::computeNecessaryDiskSpace()
{
	DSSRect rcOutput;

	if (customRectEnabled)
		rcOutput = customRect;

	return computeNecessaryDiskSpace(rcOutput);
};

/* ------------------------------------------------------------------- */

std::uintmax_t CAllStackingTasks::AvailableDiskSpace(fs::path& strDrive)
{
	fs::path path;
	GetTemporaryFilesFolder(path);
	
	auto [cap, _, avail] = std::filesystem::space(path);

	strDrive = path.root_name();
	return avail;
};

/* ------------------------------------------------------------------- */

void CAllStackingTasks::GetTemporaryFilesFolder(fs::path& tempPath)
{
	QSettings	settings;

	tempPath = settings.value("Stacking/TemporaryFilesFolder", QString("")).toString().toStdU16String();

	//
	// If it is a directory, check we can write a file to it and return its name if so.
	//
	if (fs::file_type::directory == status(tempPath).type())
	{
		// Check that we can write to it
		auto file = tempPath / "Temp.txt";

		if (std::FILE* f =
#if defined(Q_OS_WIN)
			_wfopen(file.c_str(), L"wb")
#else
			std::fopen(file.c_str(), "wb")
#endif
			)
		{
			fclose(f);
			fs::remove(file);
			return;
		}
	}
	//
	// If it's not a directory or we can't write to it return the default
	// system temp directory
	//
	tempPath = fs::temp_directory_path();
};

QString CAllStackingTasks::GetTemporaryFilesFolder()
{
	fs::path path;
	GetTemporaryFilesFolder(path);
	return QString::fromStdU16String(path.u16string());
};

/* ------------------------------------------------------------------- */

void CAllStackingTasks::SetTemporaryFilesFolder(QString strFolder)
{
	ZFUNCTRACE_RUNTIME();
	QSettings settings;
	fs::path path{ strFolder.toStdU16String() };
	ZASSERT(fs::file_type::directory == status(path).type());
	settings.setValue("Stacking/TemporaryFilesFolder", strFolder);
};

/* ------------------------------------------------------------------- */

BACKGROUNDCALIBRATIONMODE CAllStackingTasks::GetBackgroundCalibrationMode()
{
	Workspace workspace{};

	const bool backgroundCalibration = workspace.value("Stacking/BackgroundCalibration", true).toBool();
	const bool perChannelCalibration = workspace.value("Stacking/PerChannelBackgroundCalibration", false).toBool();

	if (backgroundCalibration)
		return BCM_RGB;
	else if (perChannelCalibration)
		return BCM_PERCHANNEL;
	else
		return BCM_NONE;
}

/* ------------------------------------------------------------------- */

BACKGROUNDCALIBRATIONINTERPOLATION CAllStackingTasks::GetBackgroundCalibrationInterpolation()
{
	int interpolation = static_cast<int>(BCI_RATIONAL);
	interpolation = Workspace{}.value("Stacking/BackgroundCalibrationInterpolation").toUInt();
	return static_cast<BACKGROUNDCALIBRATIONINTERPOLATION>(interpolation);
}

/* ------------------------------------------------------------------- */

RGBBACKGROUNDCALIBRATIONMETHOD CAllStackingTasks::GetRGBBackgroundCalibrationMethod()
{
	const int method = Workspace{}.value("Stacking/RGBBackgroundCalibrationMethod", static_cast<int>(RBCM_MAXIMUM)).toUInt();
	return static_cast<RGBBACKGROUNDCALIBRATIONMETHOD>(method);
}

/* ------------------------------------------------------------------- */

bool	CAllStackingTasks::GetDarkOptimization()
{
	Workspace			workspace;

	bool value = workspace.value("Stacking/DarkOptimization", false).toBool();

	return value;
};

/* ------------------------------------------------------------------- */

double	CAllStackingTasks::GetDarkFactor()
{
	double				value = 1.0;
	Workspace			workspace;

	if (workspace.value("Stacking/UseDarkFactor", false).toBool())
	{
		value = workspace.value("Stacking/DarkFactor", 1.0).toDouble();
	};

	return value;
};

/* ------------------------------------------------------------------- */

bool CAllStackingTasks::GetHotPixelsDetection()
{
	Workspace			workspace;

	bool value = workspace.value("Stacking/HotPixelsDetection", true).toBool();

	return value;
};

/* ------------------------------------------------------------------- */

bool CAllStackingTasks::GetBadLinesDetection()
{
	Workspace			workspace;

	bool value = workspace.value("Stacking/BadLinesDetection", false).toBool();

	return value;
};

/* ------------------------------------------------------------------- */

/* ------------------------------------------------------------------- */

bool CAllStackingTasks::GetCreateIntermediates()
{
	Workspace			workspace;

	bool value = workspace.value("Stacking/CreateIntermediates", false).toBool();

	return value;
};

/* ------------------------------------------------------------------- */

bool CAllStackingTasks::GetSaveCalibrated()
{
	Workspace			workspace;

	bool value = workspace.value("Stacking/SaveCalibrated", false).toBool();

	return value;
};

/* ------------------------------------------------------------------- */

bool CAllStackingTasks::GetSaveCalibratedDebayered()
{
	Workspace			workspace;

	bool value = workspace.value("Stacking/SaveCalibratedDebayered", false).toBool();

	return value;
};

/* ------------------------------------------------------------------- */

std::uint16_t CAllStackingTasks::GetAlignmentMethod()
{
	return static_cast<std::uint16_t>(Workspace{}.value("Stacking/AlignmentTransformation", 0).toUInt());
}

/* ------------------------------------------------------------------- */

int	CAllStackingTasks::GetPixelSizeMultiplier()
{
	Workspace			workspace;

	int value = workspace.value("Stacking/PixelSizeMultiplier", 1).toUInt();

	return value;
};

/* ------------------------------------------------------------------- */

bool	CAllStackingTasks::GetChannelAlign()
{
	Workspace			workspace;

	return workspace.value("Stacking/AlignChannels", false).toBool();
};

/* ------------------------------------------------------------------- */

bool	CAllStackingTasks::GetSaveIntermediateCometImages()
{
	Workspace			workspace;

	bool value = workspace.value("Stacking/SaveCometImages", false).toBool();

	return value;
};

/* ------------------------------------------------------------------- */

bool	CAllStackingTasks::GetApplyMedianFilterToCometImage()
{
	//Workspace			workspace;

	//bool value = workspace.value("Stacking/ApplyFilterToCometImages", true).toBool();

	return false; //value;
};

/* ------------------------------------------------------------------- */

INTERMEDIATEFILEFORMAT CAllStackingTasks::GetIntermediateFileFormat()
{
	Workspace			workspace;

	int value = workspace.value("Stacking/IntermediateFileFormat", 1).toUInt();

	if (value != IFF_TIFF && value != IFF_FITS)
		value = IFF_TIFF;

	return static_cast<INTERMEDIATEFILEFORMAT>(value);
};

/* ------------------------------------------------------------------- */

COMETSTACKINGMODE CAllStackingTasks::GetCometStackingMode()
{
	Workspace			workspace;

	int value = workspace.value("Stacking/CometStackingMode", 0).toUInt();

	if (value != CSM_STANDARD && value != CSM_COMETONLY)
		value = CSM_COMETSTAR;

	return static_cast<COMETSTACKINGMODE>(value);
};

/* ------------------------------------------------------------------- */

void CAllStackingTasks::GetPostCalibrationSettings(CPostCalibrationSettings & pcs)
{
	Workspace			workspace;
	
	pcs.m_bHot = workspace.value("Stacking/PCS_DetectCleanHot", false).toBool();

	pcs.m_lHotFilter = workspace.value("Stacking/PCS_HotFilter", 1).toUInt();

	pcs.m_fHotDetection = workspace.value("Stacking/PCS_HotDetection", 500.0).toDouble()/10.0;

	pcs.m_bCold = workspace.value("Stacking/PCS_DetectCleanCold", false).toBool();

	pcs.m_lColdFilter = workspace.value("Stacking/PCS_ColdFilter", 1U).toUInt();

	pcs.m_fColdDetection = workspace.value("Stacking/PCS_ColdDetection", 500.0).toDouble()/10.0;
	 
	pcs.m_bSaveDeltaImage = workspace.value("Stacking/PCS_SaveDeltaImage", false).toBool();

	pcs.m_Replace = static_cast<COSMETICREPLACE>(workspace.value("Stacking/PCS_ReplaceMethod", static_cast<int>(CR_MEDIAN)).toInt());
};

/* ------------------------------------------------------------------- */

void CAllStackingTasks::SetPostCalibrationSettings(const CPostCalibrationSettings & pcs)
{
	Workspace			workspace;

	workspace.setValue("Stacking/PCS_DetectCleanHot", pcs.m_bHot);

	workspace.setValue("Stacking/PCS_HotFilter", pcs.m_lHotFilter);

	workspace.setValue("Stacking/PCS_HotDetection", pcs.m_fHotDetection*10.0);

	workspace.setValue("Stacking/PCS_DetectCleanCold", pcs.m_bCold);

	workspace.setValue("Stacking/PCS_ColdFilter", pcs.m_lColdFilter);

	workspace.setValue("Stacking/PCS_ColdDetection", pcs.m_fColdDetection*10.0);

	workspace.setValue("Stacking/PCS_SaveDeltaImage", pcs.m_bSaveDeltaImage);

	workspace.setValue("Stacking/PCS_ReplaceMethod", static_cast<int>(pcs.m_Replace));
};

/* ------------------------------------------------------------------- */

void CAllStackingTasks::GetOutputSettings(COutputSettings & os)
{
	QSettings settings;

	os.m_bOutput = settings.value("Output/Output", true).toBool();

	os.m_bOutputHTML = settings.value("Output/OutputHTML", false).toBool();

	bool temp = settings.value("Output/FileName", false).toBool();
	os.m_bAutosave = !temp;
	os.m_bFileList = temp;

	os.m_bAppend = settings.value("Output/AppendNumber", true).toBool();

	int tempInt = settings.value("Output/OutputFolder", 0).toUInt();
	os.m_bRefFrameFolder = (tempInt == 0);
	os.m_bFileListFolder = (tempInt == 1);
	os.m_bOtherFolder	 = (tempInt == 2);

	os.m_strFolder = settings.value("Output/OutputFolderName").toString();
};

/* ------------------------------------------------------------------- */

void CAllStackingTasks::SetOutputSettings(const COutputSettings & os)
{
	QSettings settings;

	settings.setValue("Output/Output", os.m_bOutput);

	settings.setValue("Output/OutputHTML", os.m_bOutputHTML);

	// 
	// Save value of false if m_bAutosave is true
	//
	settings.setValue("Output/FileName", (os.m_bAutosave ? false : true));

	settings.setValue("Output/AppendNumber",  os.m_bAppend);

	int	tempInt;
	if (os.m_bRefFrameFolder)
		tempInt = 0;
	else if (os.m_bFileListFolder)
		tempInt = 1;
	else
		tempInt = 2;
	settings.setValue("Output/OutputFolder", tempInt);

	settings.setValue("Output/OutputFolderName", os.m_strFolder);
};

/* ------------------------------------------------------------------- */

void CAllStackingTasks::ClearCache()
{
	g_BitmapCache.ClearCache();
};

/* ------------------------------------------------------------------- */
