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
#include "Stars.h"
#include "SkyBackground.h"
#include "FrameInfo.h"
#include "BilinearParameters.h"
#include "MatchingStars.h"
#include "DSSProgress.h"
#include "GrayBitmap.h"
#include "StarFlux.h"
#include "FineAlignment.h"


/* ------------------------------------------------------------------- */

namespace skyshot
{
	struct Star;
}
namespace skyshot::image_io
{
	struct GrayImage;
	struct SourceInfo;
}

class RegisteredFrame
{
public:
	constexpr static double RoundnessTolerance = 2.0;
	constexpr static double RadiusFactor = 2.35 / 1.5;

	STARVECTOR		m_vStars;
	double			m_fMinLuminancy;
	bool			m_bApplyMedianFilter;
	double			m_fBackground;
	double			m_fFWHM;
	bool			m_bInfoOk;
	bool			m_bComet;
	double			m_fXComet;
	double			m_fYComet;
	CSkyBackground	m_SkyBackground;
	double quality{ 0.0 };
	//
	// The RAW white balance used when the frame was registered ("Camera",
	// "Daylight" or "None"), empty if not a RAW file or not known.  It changes
	// the pixel values, so quality is only comparable between frames that used
	// the same one.
	//
	QString whiteBalance;
	//
	// The brightness and the red and blue scales of the RAW/FITS settings that were used when the frame was
	// registered.  Empty if they were all 1, or if it was registered by an older version.
	//
	QString imageAdjustment;
	// Whether these two are the same as in the present settings.  If not, fluxStars aren't right.
	bool hasPresentImageSettings() const;
protected:
	double usedDetectionThreshold{ 0.0 };

private:
	void Reset();

public:
	RegisteredFrame();
	RegisteredFrame(const RegisteredFrame&) = default;
	RegisteredFrame(RegisteredFrame&&) = default;
	RegisteredFrame& operator=(const RegisteredFrame&) = default;
	RegisteredFrame& operator=(RegisteredFrame&&) = default;
	virtual ~RegisteredFrame() = default;


	static double ComputeScore(const STARVECTOR& stars);

	void SetDetectionThreshold(double fMinLuminancy)
	{
		m_fMinLuminancy = fMinLuminancy;
	}

	STARVECTOR GetStars() const
	{
		return m_vStars;
	}

	void SetStars(const STARVECTOR& vStars)
	{
		m_vStars = vStars;
		this->quality = RegisteredFrame::ComputeScore(m_vStars);
		ComputeFWHM();
	}

	void ComputeFWHM()
	{
		m_fFWHM = m_vStars.empty()
			? 0.0
			: std::accumulate(m_vStars.cbegin(), m_vStars.cend(), 0.0, [](const double acc, const CStar& star) { return acc + star.m_fMeanRadius * RadiusFactor; }) / static_cast<double>(m_vStars.size());
	}

	bool IsRegistered() const
	{
		return m_bInfoOk;
	}

	//
	// The astrometric solution found by plate solving, if any (ok is false
	// otherwise).  It is kept in the .info.txt file and, like a WCS read from
	// the image file, refers to the pixels of the bitmap as DSS loads it.
	//
	DSS::WCSInfo solvedWCS;

	//
	// The same solution with the distortion of the lens, which solvedWCS leaves out.
	// It is needed to align images of different telescopes.  As solvedWCS, it refers
	// to the pixels of the image file.  ok is false if there is none.
	//
	// Both are needed: without its distortion terms this is a worse solution than
	// solvedWCS, which is the best one that there is without them.
	//
	DSS::WCSInfo solvedSip;

	//
	// The brightest stars that aren't saturated or crowded, the brightest first.  They are
	// for matching the brightness of different cameras and telescopes.  m_vStars can't be used
	// for that, as many of its stars may be saturated.
	//
	std::vector<DSS::FluxStar> fluxStars;

	//
	// True if the distortion was looked for, even if solvedSip couldn't be found, and
	// fluxStars were measured.  Otherwise the frame was registered by an older
	// version, and has to be registered again before it can be used in a mixed stack.
	//
	bool distortionMeasured{ false };

	//
	// True if the frame was registered by plate solving, even if it couldn't
	// be solved.  It is kept in the .info.txt file, so that a frame that can't
	// be solved isn't registered again every time.
	//
	bool plateSolveTried{ false };

	// True if this was registered by plate solving.  Files written before
	// plateSolveTried was added only show it by having a solution.
	bool registeredByPlateSolving() const
	{
		return solvedWCS.ok || plateSolveTried;
	}

	//
	// The image scale in arc seconds per pixel of the image file, or 0 if the
	// frame wasn't plate solved.  A WCS read from the image file isn't used, as
	// it may be wrong.  Only solvedSip is there if the distortion is too large for
	// solvedWCS, and then it is the scale at the centre.
	//
	double solvedPixelScale() const
	{
		if (solvedWCS.ok)
			return solvedWCS.pixelScale();
		return solvedSip.ok ? solvedSip.pixelScale() : 0.0;
	}

	//
	// True if the frame isn't registered, or if plate solving is now selected
	// but the frame was registered without it.
	//
	bool needsRegistering() const;

	bool	SaveRegisteringInfo(const fs::path& szInfoFileName);
	bool	LoadRegisteringInfo(const fs::path& szInfoFileName);
};

namespace DSS {
	size_t registerSubRect(const CGrayBitmap& inputBitmap, const double detectionThreshold, const DSSRect& rc, STARSET& stars,
		std::pair<double, double>* backgroundLevelCache, const QPointF& comet);

	//
	// Call at the start of a registration run.  Returns false, having told the
	// user why, if plate solving is selected but its index files can't be used.
	//
	bool preparePlateSolving();

	//
	// Plate solve a finished (e.g. stacked) image so that the solution can be
	// saved with it.  luminance(x, y) must return values in the range [0, 256)
	// and be safe to call from several threads at once.  extraInfo supplies
	// any header keywords that hint where the telescope was pointing.
	//
	// The result refers to the bitmap's own pixel coordinates, and includes
	// distortion terms if they are needed.  ok is false if the image
	// couldn't be solved, e.g. because the star index files
	// haven't been downloaded.
	//
	WCSInfo plateSolveImage(int width, int height, const std::function<double(int, int)>& luminance,
		const CBitmapExtraInfo& extraInfo, const fs::path& file, QPromise<void>* progress);
}

/* ------------------------------------------------------------------- */

class LightFrameInfo : public CFrameInfo,
                        public RegisteredFrame
{
public:
	fs::path infoFile;
	bool m_bStartingFrame;
	bool m_bTransformedCometPosition;

	CBilinearParameters m_BilinearParameters;
	VOTINGPAIRVECTOR m_vVotedPairs;

	double m_fXOffset;
	double m_fYOffset;
	double m_fAngle;

	// True if m_BilinearParameters comes from the plate solutions (the WCS information)
	// of this frame and the reference frame, not from matching their stars.
	bool alignedByWCS{ false };

	// Mixed stacks: what its plate solution is out by, compared with the other lights
	DSS::GridCorrection gridCorrection{};
	// And what its pixels are multiplied by, to be as bright as the others
	std::array<double, 3> brightnessFactors{ 1.0, 1.0, 1.0 };

	// Channel combination: frame scale / reference scale (1 if the same)
	double resampleFactor{ 1.0 };

	// Size of the image when stacked: the rendered size after resampling to the reference scale
	int StackedWidth() const
	{
		return static_cast<int>(std::lround(RenderedWidth() * resampleFactor));
	}
	int StackedHeight() const
	{
		return static_cast<int>(std::lround(RenderedHeight() * resampleFactor));
	}

	bool m_bDisabled;
	QPromise<void>* m_pProgress;

	bool m_bRemoveHotPixels;

private:
	void Reset();

public:
	LightFrameInfo();
	LightFrameInfo(const LightFrameInfo&) = default;
	explicit LightFrameInfo(const CFrameInfo& cbi);
	explicit LightFrameInfo(QPromise<void>* const pPrg);
	virtual ~LightFrameInfo() override = default;

	LightFrameInfo& operator=(const LightFrameInfo&) = default;
	LightFrameInfo& operator=(const CFrameInfo& cbi);


	void SetHotPixelRemoval(const bool bHotPixels);
	void SetProgress(QPromise<void>* pProgress);
	void SetBitmap(fs::path path);

public:
	void RegisterPicture(CMemoryBitmap* pBitmap, const int bitmapIndex);
	void RegisterPicture(const fs::path& bitmap, double fMinLuminancy, bool bRemoveHotPixels, bool bApplyMedianFilter, QPromise<void>* pProgress);
	void SaveRegisteringInfo();

private:
	void measureFluxStars(const CMemoryBitmap& bitmap, std::vector<const skyshot::Star*> candidates,
		const std::vector<skyshot::Star>& detected, double binning);
	void PlateSolvePicture(const CMemoryBitmap& bitmap, const skyshot::image_io::GrayImage& grayImage, skyshot::image_io::SourceInfo& sourceInfo);
	bool ReadInfoFileName();
	void chooseWcs();
	double RegisterPicture(const CGrayBitmap& Bitmap, double threshold, const size_t numberOfWantedStars, const bool optimizeThreshold);
	double ComputeMedianValue(const CGrayBitmap& Bitmap) const;
	bool ComputeStarShifts(CMemoryBitmap * pBitmap, CStar & star, double & fRedXShift, double & fRedYShift, double & fBlueXShift, double & fBlueYShift);
	std::shared_ptr<const CGrayBitmap> ComputeLuminanceBitmap(CMemoryBitmap* pBitmap);
	std::shared_ptr<const CGrayBitmap> applyMedianFilter(std::shared_ptr<const CGrayBitmap> bitmap) const;
};


using LIGHTFRAMEINFOVECTOR = std::vector<LightFrameInfo>;


class CRegisterEngine final
{
private :
	bool						m_bSaveCalibrated;
	INTERMEDIATEFILEFORMAT		m_IntermediateFileFormat;
	bool						m_bSaveCalibratedDebayered;

private :
	bool SaveCalibratedLightFrame(const LightFrameInfo& lfi, std::shared_ptr<CMemoryBitmap> pBitmap, QPromise<void>* pProgress, QString& strCalibratedFile);

public :
	CRegisterEngine();
	~CRegisterEngine() = default;

	void OverrideIntermediateFileFormat(INTERMEDIATEFILEFORMAT fmt) { m_IntermediateFileFormat = fmt; }
	bool RegisterLightFrames(class CAllStackingTasks& tasks, const QString& referenceFrame, bool bForceRegister, DSS::ProgressBars* pProgress);
};
