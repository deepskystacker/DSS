#pragma once
#include "DSSProgressFwd.h"
#include "GrayBitmap.h"

template <typename T>
bool AHDDemosaicing(CGrayBitmapT<T> * pGrayInputBitmap, std::shared_ptr<CMemoryBitmap>& rpColorBitmap, QPromise<void>* pProgress);

extern template bool AHDDemosaicing<std::uint16_t>(CGrayBitmapT<std::uint16_t>*, std::shared_ptr<CMemoryBitmap>&, QPromise<void>*);
