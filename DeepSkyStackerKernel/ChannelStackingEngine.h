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
	// as just before stacking, and by DeepSkyStackerCL before registering.  Plate
	// solving must be turned on, but whether the frames were solved isn't checked here,
	// as that is only known once their registration data has been read.
	//
	QStringList validateChannelCombination(const CAllStackingTasks& tasks);

	// A summary of the settings for the recap: one line for the mode, then one
	// line for each filter that is used, with its frame count and what it is for
	QStringList describeChannelCombination(const CAllStackingTasks& tasks);

	//
	// The file for the stack of one filter: that of the result with the filter added, so
	// "M31.tif" gives "M31_Ha.tif".  filterName must already be usable in a file name.
	// The stacks may not have the format of the result (its name can be anything if the user
	// chose it), so the extension is changed if it is wrong for the format of the stacks.
	//
	fs::path filterStackFile(const fs::path& result, const QString& filterName, bool asTIFF);

	// Which of the filters is being worked on, e.g. "Red (2/4)", for the title of the
	// progress display (see ProgressBars::setSubject())
	QString filterSubject(const QString& filter, const std::vector<QString>& filters);
}
