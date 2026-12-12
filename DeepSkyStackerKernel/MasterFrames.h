#pragma once
#include "DSSProgressFwd.h"
#include "DarkFrame.h"
#include "FlatFrame.h"

class CMemoryBitmap;
class CStackingInfo;
class CMasterFrames final
{
private:
	std::shared_ptr<CMemoryBitmap> m_pMasterOffset;
	CDarkFrame m_MasterDark;
	CFlatFrame m_MasterFlat;
	const CStackingInfo* currentStackinfo; // Store the stackinfo of the last LoadMasters() call.
	bool m_fDebloom;

public :
	CMasterFrames();
	~CMasterFrames() = default;

	void ApplyMasterOffset(std::shared_ptr<CMemoryBitmap> pBitmap, QPromise<void>* pProgress);
	void ApplyMasterDark(std::shared_ptr<CMemoryBitmap> pBitmap, const STARVECTOR*, QPromise<void>* pProgress);
	void ApplyMasterFlat(std::shared_ptr<CMemoryBitmap> pBitmap, QPromise<void>* pProgress);
	void ApplyHotPixelInterpolation(std::shared_ptr<CMemoryBitmap> pBitmap, QPromise<void>* pProgress);
	void ApplyAllMasters(std::shared_ptr<CMemoryBitmap> pBitmap, const STARVECTOR* pStars, QPromise<void>* pProgress);

	bool LoadMasters(const CStackingInfo& stackingInfo, QPromise<void>* pProgress);
};
