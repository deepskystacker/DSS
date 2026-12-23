#pragma once
#include "StackingTasks.h"

namespace DSS
{
	//
	// Checks that the frames and the channel combination settings can be stacked together.
	// Returns a description of each problem found; empty if all is well.
	//
	QStringList validateChannelCombination(const CAllStackingTasks& tasks);

	// A summary of the settings for the recap, one line per output channel
	QStringList describeChannelCombination(const CAllStackingTasks& tasks);
}
