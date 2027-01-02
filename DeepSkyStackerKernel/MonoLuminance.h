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
#include <QString>

class CMemoryBitmap;

//
// Mixed stacks with both colour and mono lights.  Adding the mono lights equally to red, green and
// blue would dilute the colours.  So the two kinds are stacked separately, and then the brightness
// of the colour stack is made to follow a luminance that is made from both.
//
namespace DSS
{
	// Whether mono lights taken with this filter can be used as luminance.  Those without a filter
	// name can, as there is no way to know better.
	bool isLuminanceFilter(const QString& filter);

	//
	// Changes the brightness of the colour stack, keeping its colours.  Both stacks are of the same
	// grid, and have the value 0 where they have no data.
	//
	// - Where both have data the brightness is that of both, weighted by their signal to noise
	//   ratios.  The faint background, where the colours are hardly above the noise, isn't changed.
	// - Where there is only colour it isn't changed.
	// - Where there are only mono lights the result is grey.
	//
	// Returns false, and changes nothing, if the brightness of the two can't be compared because
	// they have too little in common.
	//
	bool applyMonoLuminance(CMemoryBitmap& colour, const CMemoryBitmap& mono);
}
