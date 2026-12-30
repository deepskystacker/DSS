#pragma once

class Multitask
{
public:
	Multitask() = default;

	static int GetNrProcessors(bool bReal = false);
	static void	setMaxProcessors(uint processors);
	// Make the calling thread keep to the maximum number of processors
	static void applyMaxProcessors();
	static bool	GetReducedThreadsPriority();
	static void	SetReducedThreadsPriority(bool bReduced);
	static bool GetUseSimd();
	static void SetUseSimd(const bool bUseSimd);
};
