#pragma once
//
// Forward declarations for code that only passes progress around (see
// DSSProgress.h): bars are driven by QPromise<void>, and the code that runs
// a sequence of operations has a ProgressBars.
//
template <typename T> class QPromise;

namespace DSS
{
	class ProgressBars;
}
