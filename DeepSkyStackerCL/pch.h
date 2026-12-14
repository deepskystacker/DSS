#pragma once

//
// Visual Leak Detector
//
// This is a console app so _WINDOWS isn't defined; use _WIN32 instead,
// otherwise VLDDisable()/VLDEnable() silently become no-ops (VLD itself is
// still active as ZClass pulls it in).  vld.h makes them no-ops in Release.
//
#if defined(_WIN32) && __has_include(<vld.h>)
#include <vld.h>
#else 
#define VLDEnable()
#define VLDDisable()
#endif

#include <QtCore>

#include <QImage>
#include <QPoint>
#include <QPointF>
#include <QAbstractItemModel>
#include <QIcon>
#include <QImageReader>

// Dependency Libraries
#include <exiv2/exiv2.hpp>
#include <exiv2/exif.hpp>
#include <exiv2/easyaccess.hpp>

// Standard Libraries
#include <shared_mutex>
#include <omp.h>
#include <vector>
#include <tuple>
#include <deque>
#include <set>
#include <list>
#include <type_traits>
#include <stdexcept>
#include <iostream>
#include <mutex>
#include <algorithm>
#include <numeric>
#include <float.h>
#include <cmath>
#include <future>
#include <inttypes.h>
#include <filesystem>
#include <boost/interprocess/sync/named_mutex.hpp>
#include <ranges>

namespace bip = boost::interprocess;
namespace fs = std::filesystem;
namespace chr = std::chrono;

using std::min;
using std::max;

#include <zexcept.h>
#include <ztrace.h>

// As this interface is used everywhere for error reporting.
// If it got too big, or changed a lot, then we could move out to specific cpp files.
#include "dssbase.h"