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
#include <QPointF>

typedef enum TRANSFORMATIONTYPE
{
	TT_LINEAR = 0,
	TT_BILINEAR = 1,
	TT_BISQUARED = 2,
	TT_BICUBIC = 3,
	TT_NONE = 4,
	TT_LAST = 5
} TRANSFORMATIONTYPE;

inline TRANSFORMATIONTYPE getNextHigherTransformationType(const TRANSFORMATIONTYPE tt)
{
	return static_cast<TRANSFORMATIONTYPE>(static_cast<int>(tt) + 1);
}

class QPointF;
class CBilinearParameters
{
public:
	TRANSFORMATIONTYPE		Type;
	double					a0, a1, a2, a3;
	double					a4, a5, a6, a7, a8;
	double					a9, a10, a11, a12, a13, a14, a15;
	double					b0, b1, b2, b3;
	double					b4, b5, b6, b7, b8;
	double					b9, b10, b11, b12, b13, b14, b15;

	double					fXWidth, fYWidth;

private:
	bool GetNextParameter(QString& strParameters, double& fValue) const;

public:
	CBilinearParameters()
	{
		Clear();
	}

	CBilinearParameters(const CBilinearParameters& bp) = default;

	CBilinearParameters& operator=(const CBilinearParameters& bp) = default;

	void Clear() noexcept;
	void ToText(QString& strText) const;
	bool FromText(const QString& szText);
	QPointF transform(const QPointF& pt) const noexcept;
	double Angle(int lWidth) const noexcept;
	void Offsets(double& dX, double& dY) const noexcept;
	void Footprint(QPointF& pt1, QPointF& pt2, QPointF& pt3, QPointF& pt4) const noexcept;
};

//
// The bisquared transformation (TT_BISQUARED) of a frame of the given size that
// takes nine points of the frame exactly to the given positions (in pixels):
// points[i][j] is where the point x = i/2 * width, y = j/2 * height has to go.
// These are the corners, the middles of the edges, and the centre.
//
CBilinearParameters bisquaredThroughPoints(const std::array<std::array<QPointF, 3>, 3>& points, double width, double height) noexcept;
