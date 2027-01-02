#pragma once
#include "DSSProgressFwd.h"
#include "BackgroundCalibration.h"
#include "MatchingStars.h"


class CMemoryBitmap;
class LightFrameInfo;

class CRunningStackingEngine
{
private:
	std::shared_ptr<CMemoryBitmap> m_pStackedBitmap{};	// The sum of the images
	std::vector<std::uint16_t> nrCovering;	// How many of them cover each pixel of it
	std::shared_ptr<CMemoryBitmap> m_pPublicBitmap{};
	std::unique_ptr<BackgroundCalibrator> backgroundCalibration{};
	int m_lNrStacked{ 0 };
	double m_fTotalExposure{ 0 };
	CMatchingStars m_MatchingStars{};

private:
	void CreatePublicBitmap();

public:
	CRunningStackingEngine() = default;
	~CRunningStackingEngine() = default;

	bool ComputeOffset(LightFrameInfo& lfi);
	bool AddImage(LightFrameInfo& lfi, QPromise<void>* pProgress);
	std::shared_ptr<CMemoryBitmap> getStackedImage()
	{
		return m_pPublicBitmap;
	}

	int	GetNrStackedImages() const
	{
		return m_lNrStacked;
	}

	double GetTotalExposure() const
	{
		return m_fTotalExposure;
	}

	void Clear()
	{
		m_pStackedBitmap.reset();
		nrCovering.clear();
		m_pPublicBitmap.reset();
		m_lNrStacked = 0;
		m_fTotalExposure = 0;
	}
};

