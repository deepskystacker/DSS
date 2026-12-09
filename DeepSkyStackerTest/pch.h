#pragma once
#define NOMINMAX

//
// Visual Leak Detector
//
// The test is a console app so _WINDOWS isn't defined; use _WIN32 instead,
// otherwise VLDDisable()/VLDEnable() silently become no-ops (VLD itself is
// still active as ZClass pulls it in).  vld.h makes them no-ops in Release.
//
#if defined(_WIN32) && __has_include(<vld.h>)
#include <vld.h>
#else 
#define VLDEnable()
#define VLDDisable()
#endif

// Qt
#if defined (_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4996)
#pragma warning(disable: 4251)
#endif
#include <QCoreApplication>
#include <QString>
#include <QPoint>
#include <QElapsedTimer>
#include <QDateTime>
#include <QTimeZone>
#if defined (_MSC_VER)
#pragma warning(pop)
#pragma warning(disable: 4251)
#endif

#include "../DeepSkyStackerKernel/avx_includes.h"

// Std
#include <vector>
#include <algorithm>
#include <mutex>
#include <deque>
#include <set>
#include <numeric>
#include <limits>
#include <iostream>
#include <filesystem>
#include <ranges>

// Boost
#include <boost/interprocess/sync/named_mutex.hpp>
#include <boost/interprocess/sync/scoped_lock.hpp>


namespace bip = boost::interprocess;
namespace fs = std::filesystem;

using std::min;
using std::max;

// Misc global headers.
#include <omp.h>

#include "../ZClass/zdefs.h"
#include "../ZClass/ztrace.h"
#include "../ZClass/zexcept.h"
