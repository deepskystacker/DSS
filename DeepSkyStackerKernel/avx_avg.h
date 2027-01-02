#pragma once
/****************************************************************************
**
** Copyright (C) 2024, 2025 Martin Toeltsch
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
#include "BitmapBase.h"
#include "avx_entropy.h"

class CTaskInfo;
class DSSRect;
class CMemoryBitmap;
class AvxEntropy;
namespace DSS { class FrameCoverage; }

class AvxAccumulation
{
	int resultWidth, resultHeight;
	CMemoryBitmap& tempBitmap;
	std::shared_ptr<CMemoryBitmap> pOutputBitmap;
	const CTaskInfo& taskInfo;
	AvxEntropy& avxEntropy;
	bool avxEnabled;
public:
	AvxAccumulation() = delete;
	AvxAccumulation(const DSSRect& resultRect, const CTaskInfo& tInfo, CMemoryBitmap& tempbm, std::shared_ptr<CMemoryBitmap> outbm, AvxEntropy& entroinfo) noexcept;
	AvxAccumulation(const AvxAccumulation&) = delete;
	AvxAccumulation(AvxAccumulation&&) = delete;
	AvxAccumulation& operator=(const AvxAccumulation&) = delete;

	// As if all the bitmaps covered everything
	int accumulate(const int nrStackedBitmaps);

	// coverage:  the pixels that the bitmap covers.  Only the fast average uses it.
	// nrCovering: for each pixel, the number of bitmaps so far that cover it.  The fast average
	//             divides by it, and counts the new one.
	int accumulate(const DSS::FrameCoverage& coverage, std::vector<std::uint16_t>& nrCovering);
private:
	int avxAccumulate(const DSS::FrameCoverage& coverage, std::vector<std::uint16_t>& nrCovering);

	template <class T_IN, class T_OUT>
	int doAccumulate(const DSS::FrameCoverage& coverage, std::vector<std::uint16_t>& nrCovering);
};
