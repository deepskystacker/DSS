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
#include "pch.h"
#include "dssrect.h"
#include "avx_includes.h"
#include "avx_avg.h"
#include "FrameCoverage.h"
#include "TaskInfo.h"
#include "avx_simd_check.h"

AvxAccumulation::AvxAccumulation(const DSSRect& resultRect, const CTaskInfo& tInfo, CMemoryBitmap& tempbm, std::shared_ptr<CMemoryBitmap> outbm, AvxEntropy& entroinfo) noexcept :
	resultWidth{ resultRect.width() },
	resultHeight{ resultRect.height() },
	tempBitmap{ tempbm },
	pOutputBitmap{ std::move(outbm) },
	taskInfo{ tInfo },
	avxEntropy{ entroinfo },
	avxEnabled{ AvxSimdCheck::checkSimdAvailability() }
{}

int AvxAccumulation::accumulate(const int nrStackedBitmaps)
{
	std::vector<std::uint16_t> nrCovering;
	if (taskInfo.m_Method == MBP_FASTAVERAGE)
		nrCovering.assign(static_cast<size_t>(resultWidth) * resultHeight, static_cast<std::uint16_t>(nrStackedBitmaps));
	return accumulate(DSS::FrameCoverage::everything(resultWidth, resultHeight), nrCovering);
}

int AvxAccumulation::accumulate(const DSS::FrameCoverage& coverage, std::vector<std::uint16_t>& nrCovering)
{
	if (!avxEnabled)
		return 1;
	return avxAccumulate(coverage, nrCovering);
}
