#include "pch.h"
#include "Multitask.h"

int Multitask::GetNrProcessors(bool bReal)
{
	const auto nrProcessorsSetting = QSettings{}.value("MaxProcessors", uint{ 0 }).toUInt();

	const int nrProcessors = std::max(omp_get_num_procs(), 1);
	if (!bReal && nrProcessorsSetting != 0)
		return std::min(static_cast<int>(nrProcessorsSetting), nrProcessors);
	else
		return nrProcessors;
}

void Multitask::setMaxProcessors(uint processors)
{
	QSettings settings;
 
	// Get the number of available processors.
	const int nrProcessors = std::max(omp_get_num_procs(), 1);
	
	// If processors is 0, we use all available processors.
	if (0 == processors)
		processors = static_cast<uint>(nrProcessors);

	omp_set_num_threads(static_cast<int>(processors));

	if (processors == static_cast<uint>(nrProcessors))
		settings.setValue("MaxProcessors", uint{ 0 });
	else
		settings.setValue("MaxProcessors", processors);
}

void Multitask::applyMaxProcessors()
{
	// The OpenMP standard makes the number of threads a setting of the thread
	// that calls omp_set_num_threads(), and other threads start with the default
	// of all processors.  GCC and Clang do that (with MSVC it is global), so
	// setMaxProcessors() on the main thread has no effect on a worker thread.
	omp_set_num_threads(GetNrProcessors());
}

bool Multitask::GetReducedThreadsPriority()
{
	return QSettings{}.value("ReducedThreadPriority", true).toBool();
}

void Multitask::SetReducedThreadsPriority(bool bReduced)
{
	QSettings{}.setValue("ReducedThreadPriority", bReduced);
}

bool Multitask::GetUseSimd()
{
	return QSettings{}.value("UseSimd", true).toBool();
}

void Multitask::SetUseSimd(const bool bUseSimd)
{
	QSettings{}.setValue("UseSimd", bUseSimd);
}
