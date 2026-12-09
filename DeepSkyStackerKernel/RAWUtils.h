#pragma once
#include "DSSProgressFwd.h"

class BitmapInfo;
class CMemoryBitmap;

bool IsSuperPixels();
bool IsRawBayer();
bool IsRawAHD();
bool IsRawBilinear();

void PushRAWSettings(bool bSuperPixel, bool bRawBayer);
void PopRAWSettings();

bool IsRAWPicture(const fs::path& path, QString& strModel);
bool IsRAWPicture(const fs::path& path, BitmapInfo& BitmapInfo);
bool LoadRAWPicture(const fs::path& path, std::shared_ptr<CMemoryBitmap>& rpBitmap, QPromise<void>* pProgress);
