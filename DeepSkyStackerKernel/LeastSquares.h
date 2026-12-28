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
#include <array>
#include <cmath>
#include <vector>

namespace DSS
{
	// Solves matrix * x = b for the three right hand sides in b, which is replaced by the solution.
	// The matrix must be symmetric and positive definite (Cholesky decomposition).
	inline void solveSymmetric(std::vector<double>& matrix, std::vector<std::array<double, 3>>& b)
	{
		const size_t n = b.size();
		const auto at = [&matrix, n](const size_t row, const size_t column) -> double& { return matrix[row * n + column]; };

		for (size_t row = 0; row < n; ++row)
		{
			for (size_t column = 0; column <= row; ++column)
			{
				double sum = at(row, column);
				for (size_t k = 0; k < column; ++k)
					sum -= at(row, k) * at(column, k);
				at(row, column) = row == column ? std::sqrt(sum) : sum / at(column, column);
			}
		}

		for (size_t channel = 0; channel < 3; ++channel)
		{
			for (size_t row = 0; row < n; ++row)
			{
				for (size_t k = 0; k < row; ++k)
					b[row][channel] -= at(row, k) * b[k][channel];
				b[row][channel] /= at(row, row);
			}
			for (size_t row = n; row-- > 0;)
			{
				for (size_t k = row + 1; k < n; ++k)
					b[row][channel] -= at(k, row) * b[k][channel];
				b[row][channel] /= at(row, row);
			}
		}
	}
}
