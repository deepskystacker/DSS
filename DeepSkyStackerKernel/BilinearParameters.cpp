#include "pch.h"
#include "BilinearParameters.h"

void CBilinearParameters::Clear() noexcept
{
	Type = TT_BILINEAR;
	a0 = a1 = a2 = a3 = a4 = a5 = a6 = a7 = a8 = 0.0;
	a9 = a10 = a11 = a12 = a13 = a14 = a15 = 0.0;
	b0 = b1 = b2 = b3 = b4 = b5 = b6 = b7 = b8 = 0.0;
	b9 = b10 = b11 = b12 = b13 = b14 = b15 = 0.0;
	a1 = 1.0;	// to have x' = x
	b2 = 1.0;	// to have y' = y

	fXWidth = fYWidth = 1.0;
}

bool CBilinearParameters::GetNextParameter(QString& strParameters, double& fValue) const
{
	if (strParameters.isEmpty())
		return false;

	QString strValue(strParameters);
	qsizetype nPos = strParameters.indexOf(",");
	if (nPos >= 0)
		strValue = strParameters.mid(0, nPos);
	fValue = strValue.toDouble();

	strParameters = strParameters.mid(nPos+1, std::max(0, static_cast<int>(strParameters.length() - strValue.length() - 1)));
	return true;
}

void CBilinearParameters::ToText(QString& strText) const
{
	if (Type == TT_NONE)
	{
		strText = QString("None(%.20g,%.20g)").arg(fXWidth, 0, 'f', 2).arg(fYWidth, 0, 'g', 20);
	}
	else if (Type == TT_BICUBIC)
	{
		strText = QString("Bicubic(%1,%2,%3,%4,%5,%6,%7,%8,%9,%10,%11,%12,%13,%14,%15,%16,%17,%18,%19,%20,%21,%22,%23,%24,%25,%26,%27,%28,%29,%30,%31,%32,%33,%34)")
			.arg(a0, 0, 'g', 20)
			.arg(a1, 0, 'g', 20)
			.arg(a2, 0, 'g', 20)
			.arg(a3, 0, 'g', 20)
			.arg(a4, 0, 'g', 20)
			.arg(a5, 0, 'g', 20)
			.arg(a6, 0, 'g', 20)
			.arg(a7, 0, 'g', 20)
			.arg(a8, 0, 'g', 20)
			.arg(a9, 0, 'g', 20)
			.arg(a10, 0, 'g', 20)
			.arg(a11, 0, 'g', 20)
			.arg(a12, 0, 'g', 20)
			.arg(a13, 0, 'g', 20)
			.arg(a14, 0, 'g', 20)
			.arg(a15, 0, 'g', 20)
			.arg(b0, 0, 'g', 20)
			.arg(b1, 0, 'g', 20)
			.arg(b2, 0, 'g', 20)
			.arg(b3, 0, 'g', 20)
			.arg(b4, 0, 'g', 20)
			.arg(b5, 0, 'g', 20)
			.arg(b6, 0, 'g', 20)
			.arg(b7, 0, 'g', 20)
			.arg(b8, 0, 'g', 20)
			.arg(b9, 0, 'g', 20)
			.arg(b10, 0, 'g', 20)
			.arg(b11, 0, 'g', 20)
			.arg(b12, 0, 'g', 20)
			.arg(b13, 0, 'g', 20)
			.arg(b14, 0, 'g', 20)
			.arg(b15, 0, 'g', 20)
			.arg(fXWidth, 0, 'g', 20)
			.arg(fYWidth, 0, 'g', 20);
	}
	else if (Type == TT_BISQUARED)
	{
		strText = QString("Bisquared(%1,%2,%3,%4,%5,%6,%7,%8,%9,%10,%11,%12,%13,%14,%15,%16,%17,%18,%19,%20)")
			.arg(a0, 0, 'g', 20)
			.arg(a1, 0, 'g', 20)
			.arg(a2, 0, 'g', 20)
			.arg(a3, 0, 'g', 20)
			.arg(a4, 0, 'g', 20)
			.arg(a5, 0, 'g', 20)
			.arg(a6, 0, 'g', 20)
			.arg(a7, 0, 'g', 20)
			.arg(a8, 0, 'g', 20)
			.arg(b0, 0, 'g', 20)
			.arg(b1, 0, 'g', 20)
			.arg(b2, 0, 'g', 20)
			.arg(b3, 0, 'g', 20)
			.arg(b4, 0, 'g', 20)
			.arg(b5, 0, 'g', 20)
			.arg(b6, 0, 'g', 20)
			.arg(b7, 0, 'g', 20)
			.arg(b8, 0, 'g', 20)
			.arg(fXWidth, 0, 'g', 20)
			.arg(fYWidth, 0, 'g', 20);
	}
	else
	{
		strText = QString("Bilinear(%1,%2,%3,%4,%5,%6,%7,%8,%9,%10)")
			.arg(a0, 0, 'g', 20)
			.arg(a1, 0, 'g', 20)
			.arg(a2, 0, 'g', 20)
			.arg(a3, 0, 'g', 20)
			.arg(b0, 0, 'g', 20)
			.arg(b1, 0, 'g', 20)
			.arg(b2, 0, 'g', 20)
			.arg(b3, 0, 'g', 20)
			.arg(fXWidth, 0, 'g', 20)
			.arg(fYWidth, 0, 'g', 20);
	};
}

bool CBilinearParameters::FromText(const QString& szText)
{
	qsizetype nPos1 = szText.indexOf("(");
	qsizetype nPos2 = szText.indexOf(")");
	if (!(nPos1 >= 0 && nPos2 > nPos1))
		return false;

	const QString strType(szText.left(nPos1));
	QString strParameters(szText.mid(nPos1 + 1, nPos2 - nPos1 - 1));
	if (strType.compare("None", Qt::CaseInsensitive) == 0)
	{
		Clear();
		Type = TT_NONE;
		return (GetNextParameter(strParameters, fXWidth) && GetNextParameter(strParameters, fYWidth));
	}
	else if (strType.compare("Bilinear", Qt::CaseInsensitive) == 0)
	{
		Type = TT_BILINEAR;
		return (GetNextParameter(strParameters, a0) &&
				GetNextParameter(strParameters, a1) &&
				GetNextParameter(strParameters, a2) &&
				GetNextParameter(strParameters, a3) &&
				GetNextParameter(strParameters, b0) &&
				GetNextParameter(strParameters, b1) &&
				GetNextParameter(strParameters, b2) &&
				GetNextParameter(strParameters, b3) &&
				GetNextParameter(strParameters, fXWidth) &&
				GetNextParameter(strParameters, fYWidth));
	}
	else if (strType.compare("Bisquared", Qt::CaseInsensitive) == 0)
	{
		Type = TT_BISQUARED;
		return (GetNextParameter(strParameters, a0) &&
				GetNextParameter(strParameters, a1) &&
				GetNextParameter(strParameters, a2) &&
				GetNextParameter(strParameters, a3) &&
				GetNextParameter(strParameters, a4) &&
				GetNextParameter(strParameters, a5) &&
				GetNextParameter(strParameters, a6) &&
				GetNextParameter(strParameters, a7) &&
				GetNextParameter(strParameters, a8) &&
				GetNextParameter(strParameters, b0) &&
				GetNextParameter(strParameters, b1) &&
				GetNextParameter(strParameters, b2) &&
				GetNextParameter(strParameters, b3) &&
				GetNextParameter(strParameters, b4) &&
				GetNextParameter(strParameters, b5) &&
				GetNextParameter(strParameters, b6) &&
				GetNextParameter(strParameters, b7) &&
				GetNextParameter(strParameters, b8) &&
				GetNextParameter(strParameters, fXWidth) &&
				GetNextParameter(strParameters, fYWidth));
	}
	else if (strType.compare("Bicubic", Qt::CaseInsensitive) == 0)
	{
		Type = TT_BICUBIC;
		return (GetNextParameter(strParameters, a0) &&
				GetNextParameter(strParameters, a1) &&
				GetNextParameter(strParameters, a2) &&
				GetNextParameter(strParameters, a3) &&
				GetNextParameter(strParameters, a4) &&
				GetNextParameter(strParameters, a5) &&
				GetNextParameter(strParameters, a6) &&
				GetNextParameter(strParameters, a7) &&
				GetNextParameter(strParameters, a8) &&
				GetNextParameter(strParameters, a9) &&
				GetNextParameter(strParameters, a10) &&
				GetNextParameter(strParameters, a11) &&
				GetNextParameter(strParameters, a12) &&
				GetNextParameter(strParameters, a13) &&
				GetNextParameter(strParameters, a14) &&
				GetNextParameter(strParameters, a15) &&
				GetNextParameter(strParameters, b0) &&
				GetNextParameter(strParameters, b1) &&
				GetNextParameter(strParameters, b2) &&
				GetNextParameter(strParameters, b3) &&
				GetNextParameter(strParameters, b4) &&
				GetNextParameter(strParameters, b5) &&
				GetNextParameter(strParameters, b6) &&
				GetNextParameter(strParameters, b7) &&
				GetNextParameter(strParameters, b8) &&
				GetNextParameter(strParameters, b9) &&
				GetNextParameter(strParameters, b10) &&
				GetNextParameter(strParameters, b11) &&
				GetNextParameter(strParameters, b12) &&
				GetNextParameter(strParameters, b13) &&
				GetNextParameter(strParameters, b14) &&
				GetNextParameter(strParameters, b15) &&
				GetNextParameter(strParameters, fXWidth) &&
				GetNextParameter(strParameters, fYWidth));
	}
	return true;
}
QPointF CBilinearParameters::transform(const QPointF& pt) const noexcept
{
	QPointF ptResult;
	qreal& x = ptResult.rx();
	qreal& y = ptResult.ry();


	if (Type == TT_BICUBIC)
	{
		qreal			X = pt.x() / fXWidth;
		qreal			X2 = X * X;
		qreal			X3 = X * X * X;
		qreal			Y = pt.y() / fYWidth;
		qreal			Y2 = Y * Y;
		qreal			Y3 = Y * Y * Y;

		x = a0 + a1 * X + a2 * Y + a3 * X * Y
			+ a4 * X2 + a5 * Y2 + a6 * X2 * Y + a7 * X * Y2 + a8 * X2 * Y2
			+ a9 * X3 + a10 * Y3 + a11 * X3 * Y + a12 * X * Y3 + a13 * X3 * Y2 + a14 * X2 * Y3 + a15 * X3 * Y3;
		y = b0 + b1 * X + b2 * Y + b3 * X * Y
			+ b4 * X2 + b5 * Y2 + b6 * X2 * Y + b7 * X * Y2 + b8 * X2 * Y2
			+ b9 * X3 + b10 * Y3 + b11 * X3 * Y + b12 * X * Y3 + b13 * X3 * Y2 + b14 * X2 * Y3 + b15 * X3 * Y3;
	}
	else if (Type == TT_BISQUARED)
	{
		qreal			X = pt.x() / fXWidth;
		qreal			X2 = X * X;
		qreal			Y = pt.y() / fYWidth;
		qreal			Y2 = Y * Y;

		x = a0 + a1 * X + a2 * Y + a3 * X * Y
			+ a4 * X2 + a5 * Y2 + a6 * X2 * Y + a7 * X * Y2 + a8 * X2 * Y2;
		y = b0 + b1 * X + b2 * Y + b3 * X * Y
			+ b4 * X2 + b5 * Y2 + b6 * X2 * Y + b7 * X * Y2 + b8 * X2 * Y2;
	}
	else
	{
		qreal			X = pt.x() / fXWidth;
		qreal			Y = pt.y() / fYWidth;

		x = a0 + a1 * X + a2 * Y + a3 * X * Y;
		y = b0 + b1 * X + b2 * Y + b3 * X * Y;
	};

	x *= fXWidth;
	y *= fYWidth;

	return ptResult;
}

double CBilinearParameters::Angle(int lWidth) const noexcept
{
	double		fAngle;
	QPointF	pt1(0, 0),
		pt2(lWidth, 0);

	pt1 = transform(pt1);
	pt2 = transform(pt2);

	fAngle = atan2(pt2.y() - pt1.y(), pt2.x() - pt1.x());

	return fAngle;
}

void CBilinearParameters::Offsets(double& dX, double& dY) const noexcept
{
	// The offset is the displacement of the centre of the frame, not of the
	// origin: with any rotation between the frames the origin moves by a
	// lever arm of up to half the frame diagonal, which swamps the real
	// translation.  This is also the convention used by other tools.
	const QPointF centre{ fXWidth / 2.0, fYWidth / 2.0 };
	const QPointF mapped = transform(centre);
	dX = mapped.x() - centre.x();
	dY = mapped.y() - centre.y();
}

void CBilinearParameters::Footprint(QPointF& pt1, QPointF& pt2, QPointF& pt3, QPointF& pt4) const noexcept
{
	pt1.rx() = pt1.ry() = 0;
	pt2.rx() = fXWidth;	pt2.ry() = 0;
	pt3.rx() = fXWidth;	pt3.ry() = fYWidth;
	pt4.rx() = 0;		pt4.ry() = fYWidth;

	pt1 = transform(pt1);
	pt2 = transform(pt2);
	pt3 = transform(pt3);
	pt4 = transform(pt4);
}

//
// In one dimension, the parabola c0 + c1*t + c2*t^2 that has the values f0, f1
// and f2 at t = 0, 1/2 and 1 is given by
//
//		c0 = f0,	c1 = -3*f0 + 4*f1 - f2,		c2 = 2*f0 - 4*f1 + 2*f2
//
// The bisquared polynomial is the product of such parabolas in X and Y, so the
// same can be done in one direction after the other: first along Y for each of
// the three columns of points, which gives three coefficients per column, and then
// along X for each of these.  The result, c[p][q], is the coefficient of X^p * Y^q.
//
// There are nine points and nine coefficients (for each of x and y), so the
// result is exact at the points, and there is nothing to be fitted.
//
CBilinearParameters bisquaredThroughPoints(const std::array<std::array<QPointF, 3>, 3>& points, const double width, const double height) noexcept
{
	// QPointF does the calculation for x and y at the same time
	using Coefficients = std::array<QPointF, 3>;
	const auto parabola = [](const QPointF& f0, const QPointF& f1, const QPointF& f2) -> Coefficients
	{
		return { f0, -3.0 * f0 + 4.0 * f1 - f2, 2.0 * f0 - 4.0 * f1 + 2.0 * f2 };
	};

	std::array<Coefficients, 3> columns;
	for (size_t i = 0; i < 3; ++i)
		columns[i] = parabola(points[i][0], points[i][1], points[i][2]);

	std::array<Coefficients, 3> c;
	for (size_t q = 0; q < 3; ++q)
	{
		const Coefficients alongX = parabola(columns[0][q], columns[1][q], columns[2][q]);
		for (size_t p = 0; p < 3; ++p)
			c[p][q] = alongX[p];
	}

	// The order of the coefficients is that of CBilinearParameters::transform(), whose
	// result is multiplied by the width and height, so they are divided by these here.
	CBilinearParameters parameters;
	parameters.Type = TT_BISQUARED;
	parameters.fXWidth = width;
	parameters.fYWidth = height;
	const auto set = [&](double& a, double& b, const QPointF& coefficient)
	{
		a = coefficient.x() / width;
		b = coefficient.y() / height;
	};
	set(parameters.a0, parameters.b0, c[0][0]);
	set(parameters.a1, parameters.b1, c[1][0]);		// X
	set(parameters.a2, parameters.b2, c[0][1]);		// Y
	set(parameters.a3, parameters.b3, c[1][1]);		// X Y
	set(parameters.a4, parameters.b4, c[2][0]);		// X^2
	set(parameters.a5, parameters.b5, c[0][2]);		// Y^2
	set(parameters.a6, parameters.b6, c[2][1]);		// X^2 Y
	set(parameters.a7, parameters.b7, c[1][2]);		// X Y^2
	set(parameters.a8, parameters.b8, c[2][2]);		// X^2 Y^2
	return parameters;
}
