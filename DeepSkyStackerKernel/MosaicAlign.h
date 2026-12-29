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
#include <functional>
#include <optional>
#include <vector>
#include <QPointF>
#include "BilinearParameters.h"

//
// Alignment of the frames of a mosaic that do not overlap the reference frame.
//
// Star matching can only align two frames that show enough of the same stars.
// Every light frame is matched with the reference frame, so in a mosaic whose
// reference frame is at the edge, the frames on the far side can't be aligned.
//
// They can be aligned step by step, though: a frame that has been aligned can
// itself be used to align the frames that overlap it, and so on outwards until
// the whole mosaic is covered:
//
//      +-----+
//      |  R  +--+-----+        A overlaps the reference R, so it is matched
//      |     |  |     +--+     with R directly.  B doesn't, but overlaps A:
//      +-----+  |  A  |  |     B is matched with A, and as it is known where
//            |  |     |B |     the stars of A are in R, so are those of B.
//            +--+-----+--+
//
// It does not matter how the first frames were aligned.  In a mosaic where only
// some of the frames could be plate solved, those are placed by their plate
// solutions, wherever they are.  Each of them is then a starting point from which
// its neighbours can be aligned, so there need not be an unbroken chain of
// matching frames all the way from the reference frame.
//
// This code knows nothing about files or the stacking engine: it works on
// lists of star positions only, so that it can be tested by itself.
//
namespace DSS
{
	struct MosaicFrame
	{
		// The positions of the stars in the frame, the brightest star first.
		// A frame without stars is never aligned, nor used to align others.
		std::vector<QPointF> stars;

		// True if the frame is to be stacked.  The others (those that are not
		// among the best x % of the frames) are only used as stepping stones,
		// if there are frames to be stacked that can't be aligned otherwise.
		bool wanted{ true };

		// Transforms positions in this frame to positions in the reference
		// frame.  Empty as long as the frame is not aligned.
		std::optional<CBilinearParameters> toReference;

		// Set by the caller if toReference comes from plate solving.  Such a frame is
		// used to align others like any other frame, but is itself never changed.
		//
		// A plate solution is computed from stars all over the frame, so it is right
		// everywhere, even if the frame has little or no overlap with the reference
		// frame.  Computing it again from the stars in a narrow overlap would only make
		// it worse.
		bool plateSolved{ false };

		// Set by alignMosaicFrames() for the frames that it aligned.
		bool alignedIndirectly{ false };

		// Set by alignMosaicFrames() for the frames that already were aligned, but
		// whose transformation it has replaced by a more accurate one.
		bool refined{ false };
	};

	// Called with the number of frames aligned so far, and the number there
	// are to align.  Returns false to cancel.  It is only ever called on the
	// thread that called alignMosaicFrames().
	using MosaicProgress = std::function<bool(int aligned, int total)>;

	//
	// Aligns as many as possible of the frames that have no transformation yet,
	// using those that have one.
	//
	// The transformations of frames that only have a narrow overlap with the
	// reference frame are improved first.  They are accurate in the overlap, but
	// may be many pixels off at the opposite edge, which is just where the next
	// frame is aligned to them.  This is not done for plate solved frames, which don't
	// have that problem.  It is done even if there are no frames left to align, as the
	// frames must also fit to each other where they don't overlap the reference frame.
	//
	// frames:        frames[0] is the reference frame, and must have a
	//                transformation (the identity).  The wanted frames without
	//                one must be those that could not be matched with frames[0]:
	//                that is not tried again.  They should be in order of
	//                quality, as the first ones are preferred for aligning others.
	// width, height: the size of the frames, which must be the same for all.
	// allowBilinear: false if the transformations may only be linear.  Otherwise they
	//                are bilinear where that is safe, or bisquared if some of the
	//                frames are plate solved, to fit to those exactly.
	//
	// Returns false if it was cancelled.  Frames may have been aligned even so.
	//
	bool alignMosaicFrames(std::vector<MosaicFrame>& frames, int width, int height,
		bool allowBilinear, const MosaicProgress& progress = {});
}
