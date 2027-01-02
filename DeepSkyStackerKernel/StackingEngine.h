#pragma once
#include "DSSProgressFwd.h"

#include "RegisterEngine.h"
#include "PixelTransform.h"
#include "BackgroundCalibration.h"
#include "ColorBitmap.h"
#include "StackingTasks.h"
#include "wcsinfo.h"

class CComputeOffsetTask;

/* ------------------------------------------------------------------- */

class CImageCometShift
{
public:
	int m_lImageIndex{ 0 };
	double m_fXShift{ 0.0 };
	double m_fYShift{ 0.0 };

public:
	CImageCometShift() noexcept = default;
	CImageCometShift(const int lIndex, const double fXShift, const double fYShift) noexcept :
		m_lImageIndex{ lIndex },
		m_fXShift{ fXShift },
		m_fYShift{ fYShift }
	{}
	CImageCometShift(const CImageCometShift&) noexcept = default;
	CImageCometShift(CImageCometShift&&) noexcept = default;
	~CImageCometShift() = default;
	CImageCometShift& operator=(const CImageCometShift&) noexcept = default;

	friend constexpr bool operator==(CImageCometShift const& lhs, CImageCometShift const& rhs) noexcept
	{
		return lhs.m_fXShift == rhs.m_fXShift && lhs.m_fYShift == rhs.m_fYShift;
	}
	friend constexpr auto operator<=>(CImageCometShift const& lhs, CImageCometShift const& rhs) noexcept
	{
		const auto cmp = lhs.m_fXShift <=> rhs.m_fXShift;
		return cmp != 0 ? cmp : lhs.m_fYShift <=> rhs.m_fYShift;
//		if (m_fXShift < ics.m_fXShift)
//			return true;
//		else if (m_fXShift > ics.m_fXShift)
//			return false;
//		else
//			return (m_fYShift < ics.m_fYShift);
	}
};


struct CLightFrameStackingInfo final
{
	fs::path file{};
	QString m_strInfoFileName{};
	CBilinearParameters m_BilinearParameters{};

	CLightFrameStackingInfo() = default;
	explicit CLightFrameStackingInfo(const fs::path& path) :
		file { path }
	{}

	~CLightFrameStackingInfo() = default;
	CLightFrameStackingInfo(const CLightFrameStackingInfo&) = default;
	CLightFrameStackingInfo(CLightFrameStackingInfo&&) = default;
	CLightFrameStackingInfo& operator=(const CLightFrameStackingInfo&) = default;

	friend bool operator==(CLightFrameStackingInfo const& lhs, CLightFrameStackingInfo const& rhs) noexcept
	{
		return lhs.file == rhs.file;
	}
	friend auto operator<=>(CLightFrameStackingInfo const& lhs, CLightFrameStackingInfo const& rhs) noexcept
	{
		return (lhs.file <=> rhs.file);
	}
};


class CLightFramesStackingInfo final
{
private:
	fs::path referenceFrame {};
	QString m_strStackingFileInfo {};
	std::vector<CLightFrameStackingInfo> m_vLightFrameStackingInfo {};

private:
	QString GetInfoFileName(const fs::path& lightFrame) const;

public:
	CLightFramesStackingInfo() = default;
	~CLightFramesStackingInfo() = default;

	void SetReferenceFrame(const fs::path& szReferenceFrame);
	void AddLightFrame(const fs::path& szLightFrame, const CBilinearParameters& bp);
	bool GetParameters(const fs::path& szLightFrame, CBilinearParameters& bp) const;
	void Save();
	void Clear()
	{
		referenceFrame.clear();
		m_strStackingFileInfo.clear();
		m_vLightFrameStackingInfo.clear();
	}
};


namespace DSS
{
	// What is needed to work out how much of each colour a frame gave to each
	// output pixel, when stacking with Bayer drizzle
	struct BayerDrizzleFrame
	{
		CPixelTransform transform;	// Has the drizzle factor too
		int width{ 0 };				// Size of the input frame, not of the output
		int height{ 0 };
		CFATYPE cfaType{ CFATYPE_NONE };
		int xOffset{ 0 };			// Offsets of the Bayer pattern
		int yOffset{ 0 };
	};

	// Adds the coverage of one frame to coverage, which has the size of the output
	void addBayerDrizzleCoverage(C96BitFloatColorBitmap& coverage, const BayerDrizzleFrame& frame, QPromise<void>* progress = nullptr);

	// Sets the pixels along the edges of a registered frame to zero, i.e. "no data", if
	// the frame only covers a part of them.
	// width, height: size of the frame before it was registered.
	// margin: how many rows and columns of the frame are to be left out on each side.
	void clearIncompleteEdges(CMemoryBitmap& registered, const CPixelTransform& transform, int width, int height, int margin);
}

class CStackingEngine final
{
private:
	LIGHTFRAMEINFOVECTOR bitmapsToStack;
	CLightFramesStackingInfo m_StackingInfo;
	DSS::ProgressBars* m_pProgress;
	fs::path referenceFrame;
	int m_lNrCurrentStackable;
	std::atomic<int> m_lNrStackable;
	std::atomic<int> m_lNrCometStackable;
	int m_lISOSpeed;
	int m_lGain;
	QDateTime m_DateTime;
	CBitmapExtraInfo m_ExtraInfo;
	DSSRect m_rcResult;
	double m_fTotalExposure;
	std::shared_ptr<CMemoryBitmap> m_pOutput;
	std::shared_ptr<CMemoryBitmap> m_pEntropyCoverage;
	// For the fast average: the number of lights so far that cover each pixel of m_pOutput
	std::vector<std::uint16_t> nrCoveringLights;
	std::shared_ptr<CMemoryBitmap> m_pComet;
	std::vector<CImageCometShift> m_vCometShifts;
	double m_fStarTrailsAngle;
	std::vector<DSS::BayerDrizzleFrame> bayerDrizzleFrames;
	std::shared_ptr<BackgroundCalibrator> backgroundCalib{};
	// For mosaics with background calibration, see matchMosaicSky(). Same indexes as bitmapsToStack, otherwise empty.
	std::vector<std::optional<std::array<double, 3>>> mosaicSkyOffsets;
	std::shared_ptr<CMultiBitmap> m_pMasterLight;
	CTaskInfo* pTaskInfo;
	double m_fKeptPercentage;
	int m_lNrStacked;
	bool m_bSaveCalibrated;
	bool m_bSaveIntermediate;
	bool m_bSaveCalibratedDebayered;
	fs::path currentLightFrame;
	int m_lPixelSizeMultiplier;
	INTERMEDIATEFILEFORMAT m_IntermediateFileFormat;
	bool m_bCometStacking;
	bool m_bCometInterpolating;
	bool m_bCreateCometImage;
	bool m_bSaveIntermediateCometImages;
	bool m_bApplyFilterToCometImage;
	CPostCalibrationSettings m_PostCalibrationSettings;
	bool m_bChannelAlign;
	fs::path m_outputFile{};
	fs::path m_fileList{};
	bool m_bChannelMode{ false };
	bool m_hasFixedRect{ false };
	DSSRect m_rcFixed{};
	// For channel combination: whether any of the filters is a mixed stack.  Then all of them are stacked in
	// that way, so that they have the same grid.  The corrections are those of the lights of all the filters
	// together, so that the colours match.
	bool isMixedChannel{ false };
	std::map<fs::path, DSS::GridCorrection> channelCorrections{};
	// The lights are of different cameras or telescopes, so they are aligned by their plate
	// solutions and resampled to resultGrid (see MixedStack.h)
	bool isMixedStack{ false };
	DSS::WCSInfo resultGrid{};
	// Colour and mono lights of a mixed stack are stacked separately.  True while only the colour lights
	// are stacked, false for the mono ones, and nullopt for all of them.
	std::optional<bool> stackedKind{};
	// The sky level that the lights of a mixed stack are adjusted to, set by the first of them or by matchMosaicSky()
	std::optional<std::array<double, 3>> mixedReferenceSky{};

	std::mutex mutex;

public:
	CStackingEngine() :
		m_pProgress { nullptr },
		m_lNrCurrentStackable { 0 },
		m_lNrStackable{ 0 },
		m_lNrCometStackable{ 0 },
		m_lISOSpeed{ 0 },
		m_lGain{ -1 },
		m_fTotalExposure{ 0 },
		m_fStarTrailsAngle{ 0.0 },
		pTaskInfo{ nullptr },
		m_fKeptPercentage{ 100.0 },
		m_lNrStacked{ 0 },
		m_bSaveCalibrated{ CAllStackingTasks::GetSaveCalibrated() },
		m_bSaveIntermediate{ CAllStackingTasks::GetCreateIntermediates() },
		m_bSaveCalibratedDebayered{ CAllStackingTasks::GetSaveCalibratedDebayered() },
		m_lPixelSizeMultiplier{ CAllStackingTasks::GetPixelSizeMultiplier() },
		m_IntermediateFileFormat{ CAllStackingTasks::GetIntermediateFileFormat() },
		m_bCometStacking{ false },
		m_bCometInterpolating{ false },
		m_bCreateCometImage{ false },
		m_bSaveIntermediateCometImages{ CAllStackingTasks::GetSaveIntermediateCometImages() },
		m_bApplyFilterToCometImage{ CAllStackingTasks::GetApplyMedianFilterToCometImage() },
		m_bChannelAlign{ CAllStackingTasks::GetChannelAlign() }


	{
		CAllStackingTasks::GetPostCalibrationSettings(m_PostCalibrationSettings);
	}

	~CStackingEngine() = default;

	bool ComputeLightFrameOffset(const size_t lBitmapIndice);
	void OverrideIntermediateFileFormat(INTERMEDIATEFILEFORMAT fmt) { m_IntermediateFileFormat = fmt; }
	inline void incStackable() { ++m_lNrStackable; }
	inline void incCometStackableIfBitmapHasComet(const int n) {
		if (this->bitmapsToStack[n].m_bComet)
			++m_lNrCometStackable;
	}

private:
	bool	AddLightFramesToList(CAllStackingTasks & tasks);
//	void	ComputeMissingCometPositions();
	// mosaic: also align the frames that only overlap other frames, not the reference frame
	void	ComputeOffsets(bool mosaic);
	bool	alignRemainingMosaicFrames(int nrBitmaps);
	bool	prepareMixedStack(const CAllStackingTasks& tasks);
	void	computeMixedOffsets(bool mosaic);
	std::optional<DSSRect> computeMixedMosaicRectangle() const;
	void	measureMixedBrightness();
	bool	isStackedInColour(const LightFrameInfo& light) const;
	bool	isStackedNow(const LightFrameInfo& light) const;
	bool	stackColourAndMono(CAllStackingTasks& tasks, std::shared_ptr<CMemoryBitmap>& rpBitmap);
	DSS::WCSInfo makeGrid(double pixelSizeMultiplier, const DSSRect& rect) const;
	bool	matchMosaicSky(CAllStackingTasks& tasks);
	bool	isLightFrameStackable(const fs::path& file) const;
	void	RemoveNonStackableLightFrames(CAllStackingTasks & tasks);
	void	GetResultISOSpeed();
	void	GetResultGain();
	void	GetResultDateTime();
	void	GetResultExtraInfo();
	bool	computeResultRectangle(CAllStackingTasks& tasks);
	// Channel combination: stacks each filter separately and combines them (ChannelStackingEngine.cpp)
	bool	stackChannels(CAllStackingTasks& tasks, DSS::ProgressBars* pProgress, std::shared_ptr<CMemoryBitmap>& rpBitmap);
	DSSRect	computeLargestRectangle();
	bool	computeSmallestRectangle(DSSRect & rc);
	int	findBitmapIndex(const fs::path& file) const;
	void	ComputeBitmap();
	std::shared_ptr<CMultiBitmap> CreateMasterLightMultiBitmap(const CMemoryBitmap* pInBitmap, const bool bColor);
	bool StackAll(CAllStackingTasks & tasks, std::shared_ptr<CMemoryBitmap>& rpBitmap);
	template <class FutureType>
	std::pair<bool, FutureType> StackLightFrame(std::shared_ptr<CMemoryBitmap> pBitmap, size_t bitmapIndex, CPixelTransform& PixTransform, double fExposure, bool bComet, FutureType futureForWrite);
	bool	AdjustEntropyCoverage();
	bool	AdjustBayerDrizzleCoverage();
	bool	SaveCalibratedAndRegisteredLightFrame(CMemoryBitmap * pBitmap) const;
	bool	SaveCalibratedLightFrame(std::shared_ptr<CMemoryBitmap> pBitmap) const;
	bool	SaveDeltaImage(CMemoryBitmap* pBitmap) const;
	bool	SaveCometImage(CMemoryBitmap* pBitmap) const;
	bool	SaveCometlessImage(CMemoryBitmap* pBitmap) const;
	TRANSFORMATIONTYPE GetTransformationType() const;

public:
	LightFrameInfo& getBitmap(const int n)
	{
		return this->bitmapsToStack[n];
	}

	void SetReferenceFrame(const fs::path& path)
	{
		referenceFrame = path;
	}

	// Channel combination: every light is stacked as a grey image, scaled to the
	// pixel scale of the reference frame and aligned to it using WCS.
	void SetChannelMode(bool on)
	{
		m_bChannelMode = on;
		if (on)
			m_bChannelAlign = false; // There is only one channel
	}

	// The file list being stacked, used to name the output files
	void SetFileList(const fs::path& fileList)
	{
		m_fileList = fileList;
	}

	// The file the caller will save the result in, if it isn't the default one.  The
	// engine doesn't save the result, but names the stacks of the filters after it.
	void SetOutputFile(const fs::path& file)
	{
		m_outputFile = file;
	}

	bool channelMode() const noexcept
	{
		return m_bChannelMode;
	}

	// All the filters must give images of the same size, so the rectangle is worked out once for them all
	void SetFixedRectangle(const DSSRect& rc)
	{
		m_rcFixed = rc;
		m_hasFixedRect = true;
	}

	// Registers all the lights in the tasks and works out the rectangle of the result
	bool ComputeRectangle(CAllStackingTasks& tasks, DSS::ProgressBars* pProgress, DSSRect& rc);

	void SetSaveIntermediate(bool bSaveIntermediate)
	{
		m_bSaveIntermediate = bSaveIntermediate;
	}

	void SetSaveCalibrated(bool bSaveCalibrated)
	{
		m_bSaveCalibrated= bSaveCalibrated;
	}

	void SetKeptPercentage(double fPercent)
	{
		m_fKeptPercentage = fPercent;
	}

	void ComputeOffsets(CAllStackingTasks& tasks, DSS::ProgressBars* pProgress);
	bool StackLightFrames(CAllStackingTasks& tasks, DSS::ProgressBars* const pProgress, std::shared_ptr<CMemoryBitmap>& rpBitmap);

	LIGHTFRAMEINFOVECTOR& LightFrames()
	{
		return bitmapsToStack;
	}

	// After stacking: a message with the names of the frames that were left out, or empty if there
	// are none.  wanted is from CAllStackingTasks::lightFramesToStack().
	QString describeUnstacked(const std::vector<fs::path>& wanted) const;

	void SetCometInterpolating(bool bSet)
	{
		m_bCometInterpolating = bSet;
	}

	bool GetDefaultOutputFileName(fs::path& strFileName, const fs::path& szFileList, bool bTIFF = true) const;
	void WriteDescription(CAllStackingTasks& tasks, const fs::path& outputFile) const;
};
