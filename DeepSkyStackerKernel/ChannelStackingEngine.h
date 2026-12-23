#pragma once
#include "StackingTasks.h"

// The stacking of the filters one at a time, and the checks that go before it.
// CStackingEngine::stackChannels (declared in StackingEngine.h, defined in
// ChannelStackingEngine.cpp) is the entry point: StackLightFrames calls it
// when channel combination is enabled.  The maths of combining the stacks is
// in ChannelCombine.h.

namespace DSS
{
	//
	// Checks that the frames and the channel combination settings can be stacked together.
	// Returns a description of each problem found; empty if all is well.
	//
	// It looks only at the file lists and the settings, not the images, so it is
	// quick, and is used by the recap (to tell the user before they start) as well
	// as just before stacking.  Plate solving isn't checked here, as whether frames
	// were solved is only known once their registration data has been read.
	//
	QStringList validateChannelCombination(const CAllStackingTasks& tasks);

	// A summary of the settings for the recap: one line for the mode, then one
	// line for each filter that is used, with its frame count and what it is for
	QStringList describeChannelCombination(const CAllStackingTasks& tasks);
}
