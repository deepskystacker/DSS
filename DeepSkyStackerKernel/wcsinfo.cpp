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
#include "pch.h"
#include <numbers>
#include <QRegularExpression>
#include "wcsinfo.h"

namespace DSS
{
	namespace
	{
		constexpr double degToRad = std::numbers::pi / 180.0;
		constexpr double radToDeg = 180.0 / std::numbers::pi;

		// Relative test: the matrix entries are tiny (degrees/pixel) so an
		// absolute threshold is meaningless.  Non-finite values count as
		// singular too.
		bool isSingular(double cd11, double cd12, double cd21, double cd22)
		{
			const double determinant = cd11 * cd22 - cd12 * cd21;
			const double norm = fabs(cd11) + fabs(cd12) + fabs(cd21) + fabs(cd22);
			return !std::isfinite(norm) || norm == 0.0 || !(fabs(determinant) > 1e-12 * norm * norm);
		}

		// CTYPE is "cccc-ppp": a four character coordinate type padded with
		// '-' ("RA--", "DEC-"), then '-' and a three character projection
		// code.  A distortion suffix such as "-SIP" may follow, which is
		// accepted (the distortion terms themselves are ignored).  Anything
		// else after the projection code (e.g. "RA---TANX") means it isn't
		// a TAN projection.
		bool isTanAxis(const QString& ctype, QLatin1StringView coordinate)
		{
			const QString type = ctype.trimmed().toUpper();
			return type.startsWith(coordinate) &&
				type.mid(4, 4) == QLatin1StringView("-TAN") &&
				(type.size() == 8 || type.at(8) == u'-');
		}

		// CUNIT defaults to degrees for celestial axes if it is absent.
		bool isDegrees(const QString& cunit)
		{
			const QString unit = cunit.trimmed().toLower();
			return unit.isEmpty() || unit == QLatin1StringView("deg") ||
				unit == QLatin1StringView("degree") || unit == QLatin1StringView("degrees");
		}

		// The exponents (p, q) of the terms with minimum <= p + q <= maximum
		std::vector<std::pair<int, int>> polynomialTerms(int minimum, int maximum)
		{
			std::vector<std::pair<int, int>> terms;
			for (int degree = minimum; degree <= maximum; ++degree)
				for (int p = degree; p >= 0; --p)
					terms.emplace_back(p, degree - p);
			return terms;
		}

		struct Sample
		{
			double x, y;		// Input
			double f, g;		// The two values to be fitted
		};

		//
		// Least squares fit of f = sum(a.x^p.y^q), and g with coefficients b.
		// The normal equations are solved by Gaussian elimination.  Working in
		// units of "scale" pixels keeps them well conditioned.
		//
		std::optional<std::vector<SipTerm>> fitPolynomials(const std::vector<Sample>& samples,
			const std::vector<std::pair<int, int>>& terms, double scale)
		{
			const size_t n = terms.size();
			// Each row has n columns of the matrix then the two right hand sides
			std::vector<std::vector<double>> matrix(n, std::vector<double>(n + 2, 0.0));
			std::vector<double> values(n);
			for (const Sample& sample : samples)
			{
				for (size_t i = 0; i < n; ++i)
					values[i] = std::pow(sample.x / scale, terms[i].first) * std::pow(sample.y / scale, terms[i].second);
				for (size_t i = 0; i < n; ++i)
				{
					for (size_t j = 0; j < n; ++j)
						matrix[i][j] += values[i] * values[j];
					matrix[i][n] += values[i] * sample.f;
					matrix[i][n + 1] += values[i] * sample.g;
				}
			}

			for (size_t column = 0; column < n; ++column)
			{
				size_t pivot = column;
				for (size_t row = column + 1; row < n; ++row)
					if (fabs(matrix[row][column]) > fabs(matrix[pivot][column]))
						pivot = row;
				if (!(fabs(matrix[pivot][column]) > 0.0))
					return std::nullopt;
				std::swap(matrix[column], matrix[pivot]);
				for (size_t row = 0; row < n; ++row)
				{
					if (row == column)
						continue;
					const double factor = matrix[row][column] / matrix[column][column];
					for (size_t j = column; j < n + 2; ++j)
						matrix[row][j] -= factor * matrix[column][j];
				}
			}

			std::vector<SipTerm> result;
			for (size_t i = 0; i < n; ++i)
			{
				const auto [p, q] = terms[i];
				const double unit = matrix[i][i] * std::pow(scale, p + q);
				result.push_back({ p, q, matrix[i][n] / unit, matrix[i][n + 1] / unit });
			}
			return result;
		}

		std::pair<double, double> evaluate(const std::vector<SipTerm>& terms, double x, double y)
		{
			double a = 0.0, b = 0.0;
			for (const SipTerm& term : terms)
			{
				const double value = std::pow(x, term.p) * std::pow(y, term.q);
				a += term.a * value;
				b += term.b * value;
			}
			return { a, b };
		}

		//
		// Solves u + A(u, v) = U and v + B(u, v) = V for (u, v).
		//
		// The inverse terms are themselves a fit, and not as accurate as the forward
		// ones.  So they only give the starting point, and then the forward terms are
		// solved for the position by Newton's method.
		//
		std::optional<std::pair<double, double>> removeDistortion(const WCSInfo& wcs, const double U, const double V)
		{
			constexpr int MaxIterations = 5;
			constexpr double Accuracy = 1e-4;	// pixels
			const auto [startX, startY] = evaluate(wcs.sipInverse, U, V);
			double u = U + startX;
			double v = V + startY;
			for (int i = 0; i < MaxIterations; ++i)
			{
				const auto [a, b] = evaluate(wcs.sipForward, u, v);
				const double errorU = u + a - U;
				const double errorV = v + b - V;
				if (std::hypot(errorU, errorV) < Accuracy)
					return std::pair{ u, v };

				// The derivatives of (u + A, v + B)
				double uu = 1.0, uv = 0.0, vu = 0.0, vv = 1.0;
				for (const SipTerm& term : wcs.sipForward)
				{
					if (term.p > 0)
					{
						const double du = term.p * std::pow(u, term.p - 1) * std::pow(v, term.q);
						uu += term.a * du;
						vu += term.b * du;
					}
					if (term.q > 0)
					{
						const double dv = term.q * std::pow(u, term.p) * std::pow(v, term.q - 1);
						uv += term.a * dv;
						vv += term.b * dv;
					}
				}
				const double determinant = uu * vv - uv * vu;
				if (!(std::fabs(determinant) > 1e-6))
					break;
				u -= (vv * errorU - uv * errorV) / determinant;
				v -= (uu * errorV - vu * errorU) / determinant;
			}
			// The distortion terms are only valid within the image, so this is what
			// happens for a position far outside it.
			return std::nullopt;
		}
	}

	// The FITS WCS standard (Greisen & Calabretta, papers I and II) allows
	// the pixel to intermediate world coordinate transformation to be given
	// in three ways.  In order of precedence here:
	//
	//  1. CDi_j		Used directly.  If any one is present the missing
	//					ones default to 0.
	//  2. CDELTi, PCi_j	CDi_j = CDELTi * PCi_j.  Missing PCi_j default to
	//					the identity matrix and missing CDELTi to 1.
	//  3. CDELTi, CROTA2	The older AIPS convention, with rho = CROTA2
	//					(0 if absent, i.e. CDELT alone is an unrotated image):
	//						CD1_1 =  CDELT1 * cos(rho)
	//						CD1_2 = -CDELT2 * sin(rho)
	//						CD2_1 =  CDELT1 * sin(rho)
	//						CD2_2 =  CDELT2 * cos(rho)
	bool WCSInfo::setFromKeywords(const WCSKeywords& keys)
	{
		crpix1 = keys.crpix1.value_or(0.0);
		crpix2 = keys.crpix2.value_or(0.0);
		crval1 = keys.crval1.value_or(0.0);
		crval2 = keys.crval2.value_or(0.0);

		// CRPIX and CRVAL do have defaults (0), but a header without them
		// hasn't been plate solved, so don't claim to have a WCS solution.
		// Nor if any of them is NaN or infinite, which would propagate
		// into every position computed from the solution.
		const bool haveReference = keys.crpix1 && keys.crpix2 && keys.crval1 && keys.crval2 &&
			std::isfinite(crpix1) && std::isfinite(crpix2) &&
			std::isfinite(crval1) && std::isfinite(crval2);

		sipOrder = sipInverseOrder = 0;
		sipForward.clear();
		sipInverse.clear();

		matrixSource = MatrixSource::None;
		cd11 = cd12 = cd21 = cd22 = 0.0;
		const double cdelt1 = keys.cdelt1.value_or(1.0);
		const double cdelt2 = keys.cdelt2.value_or(1.0);

		if (keys.cd11 || keys.cd12 || keys.cd21 || keys.cd22)
		{
			matrixSource = MatrixSource::CD;
			cd11 = keys.cd11.value_or(0.0);
			cd12 = keys.cd12.value_or(0.0);
			cd21 = keys.cd21.value_or(0.0);
			cd22 = keys.cd22.value_or(0.0);
		}
		else if (keys.pc11 || keys.pc12 || keys.pc21 || keys.pc22)
		{
			matrixSource = MatrixSource::CdeltPC;
			cd11 = cdelt1 * keys.pc11.value_or(1.0);
			cd12 = cdelt1 * keys.pc12.value_or(0.0);
			cd21 = cdelt2 * keys.pc21.value_or(0.0);
			cd22 = cdelt2 * keys.pc22.value_or(1.0);
		}
		else if (keys.cdelt1 && keys.cdelt2)
		{
			matrixSource = MatrixSource::CdeltCrota;
			const double rho = keys.crota2.value_or(0.0) * degToRad;
			cd11 = cdelt1 * cos(rho);
			cd12 = -cdelt2 * sin(rho);
			cd21 = cdelt1 * sin(rho);
			cd22 = cdelt2 * cos(rho);
		}
		const bool haveMatrix = (matrixSource != MatrixSource::None);

		// pixelToWorld() and worldToPixel() assume axis 1 is RA and axis 2
		// is Dec, a gnomonic (TAN) projection, and degrees.
		const bool supported =
			isTanAxis(keys.ctype1, QLatin1StringView("RA--")) &&
			isTanAxis(keys.ctype2, QLatin1StringView("DEC-")) &&
			isDegrees(keys.cunit1) && isDegrees(keys.cunit2);

		ok = haveReference && haveMatrix && supported && !isSingular(cd11, cd12, cd21, cd22);
		return ok;
	}

	// FITS numbers pixels from 1 with the pixel centre at the integer
	// value, DSS from 0, so the reference pixel moves by one.
	//
	// The WCS solution always describes the pixels in the order they are
	// stored in the file.  DSS reverses the rows of a bottom-up file when
	// it loads it, so bitmap row = height - FITS row.  That mirrors the Y
	// axis, which negates the second column of the CD matrix (the
	// derivatives with respect to Y).
	//
	// For the distortion terms it changes the sign of v, and so that of the
	// terms with an odd power of v, and also of the whole of B and BP, as those
	// are offsets in the direction of v.
	void WCSInfo::toBitmapCoordinates(int height, bool bottomUp)
	{
		crpix1 -= 1.0;
		if (bottomUp)
		{
			crpix2 = height - crpix2;
			cd12 = -cd12;
			cd22 = -cd22;
			for (auto* const terms : { &sipForward, &sipInverse })
			{
				for (SipTerm& term : *terms)
				{
					if (term.q % 2 != 0)
						term.a = -term.a;
					else
						term.b = -term.b;
				}
			}
		}
		else
			crpix2 -= 1.0;
	}

	WCSInfo WCSInfo::withoutDistortion() const
	{
		WCSInfo result{ *this };
		result.sipOrder = result.sipInverseOrder = 0;
		result.sipForward.clear();
		result.sipInverse.clear();
		return result;
	}

	// Bitmap pixel centres are 0-based, FITS ones 1-based.  The rows are in
	// the same order, so the CD matrix is unchanged.
	WCSKeywords WCSInfo::toKeywords() const
	{
		ZASSERT(ok);
		WCSKeywords keys;
		keys.crpix1 = crpix1 + 1.0;
		keys.crpix2 = crpix2 + 1.0;
		keys.crval1 = crval1;
		keys.crval2 = crval2;
		keys.cd11 = cd11;
		keys.cd12 = cd12;
		keys.cd21 = cd21;
		keys.cd22 = cd22;
		keys.ctype1 = QStringLiteral("RA---TAN");
		keys.ctype2 = QStringLiteral("DEC--TAN");
		keys.cunit1 = QStringLiteral("deg");
		keys.cunit2 = QStringLiteral("deg");
		return keys;
	}

	bool WCSInfo::isWcsKeyword(const QString& name)
	{
		static const QRegularExpression pattern{ QRegularExpression::anchoredPattern(QStringLiteral(
			"WCSAXES|CRPIX\\d|CRVAL\\d|CTYPE\\d|CUNIT\\d|CDELT\\d|CROTA\\d|"
			"CD\\d_\\d|PC\\d_\\d|PV\\d_\\d+|PS\\d_\\d+|LONPOLE|LATPOLE|"
			"RADESYS|RADECSYS|EQUINOX|(A|B|AP|BP)_(ORDER|DMAX|\\d_\\d)")),
			QRegularExpression::CaseInsensitiveOption };
		return pattern.match(name.trimmed()).hasMatch();
	}

	//
	// CRPIX is put at the centre of the image and CRVAL at the sky position
	// there, so the polynomials mapping pixel offsets to the tangent plane
	// have no constant term.  Their linear terms are the CD matrix, and the
	// inverse of that applied to the rest gives the SIP A and B terms.
	//
	WCSInfo fitTanSip(int width, int height,
		const std::function<std::tuple<double, double>(double, double)>& pixelToSky, const TanSipLimits& limits)
	{
		constexpr int MaxOrder = 7;
		constexpr int MaxSipOrder = 9;
		constexpr int GridSize = 31;

		if (width < 2 || height < 2)
			return {};

		const double centreX = (width - 1) / 2.0;
		const double centreY = (height - 1) / 2.0;
		const double scale = std::max(centreX, centreY);
		const auto [ra0, dec0] = pixelToSky(centreX, centreY);

		// With this WCS worldToPixel() gives tangent plane coordinates in degrees
		WCSInfo tangentPlane;
		tangentPlane.crval1 = ra0;
		tangentPlane.crval2 = dec0;
		tangentPlane.cd11 = tangentPlane.cd22 = 1.0;
		tangentPlane.ok = true;

		std::vector<Sample> samples;
		for (int j = 0; j < GridSize; ++j)
		{
			for (int i = 0; i < GridSize; ++i)
			{
				const double u = i * (width - 1.0) / (GridSize - 1) - centreX;
				const double v = j * (height - 1.0) / (GridSize - 1) - centreY;
				const auto [ra, dec] = pixelToSky(u + centreX, v + centreY);
				const auto projected = tangentPlane.worldToPixel(ra, dec);
				if (!projected)
					return {};
				const auto [xi, eta] = *projected;
				if (!std::isfinite(xi) || !std::isfinite(eta))
					return {};
				samples.push_back({ u, v, xi, eta });
			}
		}

		WCSInfo best;
		double bestRms = std::numeric_limits<double>::infinity();

		for (int order = 1; order <= MaxOrder && bestRms > limits.good; ++order)
		{
			// Only add distortion terms if plain TAN isn't good enough
			if (order == 2 && bestRms <= limits.plainTan)
				break;

			const auto fit = fitPolynomials(samples, polynomialTerms(1, order), scale);
			if (!fit)
				break;

			WCSInfo wcs;
			wcs.crval1 = ra0;
			wcs.crval2 = dec0;
			wcs.crpix1 = centreX;
			wcs.crpix2 = centreY;
			// polynomialTerms() puts u first, then v
			wcs.cd11 = (*fit)[0].a;
			wcs.cd12 = (*fit)[1].a;
			wcs.cd21 = (*fit)[0].b;
			wcs.cd22 = (*fit)[1].b;
			if (isSingular(wcs.cd11, wcs.cd12, wcs.cd21, wcs.cd22))
				break;
			wcs.matrixSource = WCSInfo::MatrixSource::CD;
			wcs.ok = true;

			const double determinant = wcs.cd11 * wcs.cd22 - wcs.cd12 * wcs.cd21;
			const auto toPixels = [&](double xi, double eta)
				{
					return std::pair{ (wcs.cd22 * xi - wcs.cd12 * eta) / determinant,
						(-wcs.cd21 * xi + wcs.cd11 * eta) / determinant };
				};

			for (size_t k = 2; k < fit->size(); ++k)
			{
				const SipTerm& term = (*fit)[k];
				const auto [a, b] = toPixels(term.a, term.b);
				wcs.sipForward.push_back({ term.p, term.q, a, b });
			}
			wcs.sipOrder = order > 1 ? order : 0;

			double sumSquares = 0.0;
			std::vector<Sample> inverseSamples;
			for (const Sample& sample : samples)
			{
				const auto [U, V] = toPixels(sample.f, sample.g);
				const auto [a, b] = evaluate(wcs.sipForward, sample.x, sample.y);
				const double errorX = sample.x + a - U;
				const double errorY = sample.y + b - V;
				sumSquares += errorX * errorX + errorY * errorY;
				inverseSamples.push_back({ U, V, sample.x - U, sample.y - V });
			}
			const double rms = std::sqrt(sumSquares / static_cast<double>(samples.size()));

			// Only accept a higher order if it is an improvement
			if (!(rms < bestRms))
				continue;

			// The inverse of a polynomial needs a higher order to match it
			if (wcs.sipOrder != 0)
			{
				wcs.sipInverseOrder = std::min(order + 2, MaxSipOrder);
				const auto inverse = fitPolynomials(inverseSamples, polynomialTerms(0, wcs.sipInverseOrder), scale);
				if (!inverse)
					break;
				wcs.sipInverse = *inverse;
			}

			best = std::move(wcs);
			bestRms = rms;
		}

		if (!(bestRms <= limits.maximum))
			return {};

		ZTRACE_RUNTIME("TAN projection with SIP order %d fitted with rms error of %.3f pixels", best.sipOrder, bestRms);

#if defined(Q_CC_CLANG)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wnrvo"
#endif
		return best;
#if defined(Q_CC_CLANG)
#pragma clang diagnostic pop
#endif

	}

	// The CD matrix converts pixel offsets (from CRPIX) into "intermediate
	// world coordinates" (xi, eta) in degrees on the plane tangent to the
	// sky at (CRVAL1, CRVAL2).  Those must then be deprojected onto the
	// sphere (gnomonic/TAN projection, WCS Paper II section 5.1.3).
	std::tuple<double, double> WCSInfo::pixelToWorld(double x, double y) const
	{
		ZASSERT(ok);
		double deltaX = x - crpix1;
		double deltaY = y - crpix2;
		if (hasDistortion())
		{
			const auto [a, b] = evaluate(sipForward, deltaX, deltaY);
			deltaX += a;
			deltaY += b;
		}
		const double xi = (cd11 * deltaX + cd12 * deltaY) * degToRad;
		const double eta = (cd21 * deltaX + cd22 * deltaY) * degToRad;

		const double ra0 = crval1 * degToRad;
		const double dec0 = crval2 * degToRad;
		const double rho = std::hypot(xi, eta);

		double ra = ra0;
		double dec = dec0;
		if (rho != 0.0)
		{
			const double c = atan(rho);
			const double sinC = sin(c);
			const double cosC = cos(c);

			// Clamped because rounding can take the value marginally outside
			// [-1, 1] close to the poles, for which asin() returns NaN.
			dec = asin(std::clamp(cosC * sin(dec0) + eta * sinC * cos(dec0) / rho, -1.0, 1.0));
			ra = ra0 + atan2(xi * sinC, rho * cos(dec0) * cosC - eta * sin(dec0) * sinC);
		}

		// Normalise RA to [0, 360).  Adding 360 to a tiny negative value
		// rounds to exactly 360, hence the final test.
		double raDeg = fmod(ra * radToDeg, 360.0);
		if (raDeg < 0.0)
			raDeg += 360.0;
		if (raDeg >= 360.0)
			raDeg = 0.0;
		return std::make_tuple(raDeg, dec * radToDeg);
	}

	std::optional<std::tuple<double, double>> WCSInfo::worldToPixel(double ra, double dec) const
	{
		ZASSERT(ok);
		const double determinant = cd11 * cd22 - cd12 * cd21;
		if (isSingular(cd11, cd12, cd21, cd22))
			return std::nullopt;	// Cannot invert the matrix

		const double ra0 = crval1 * degToRad;
		const double dec0 = crval2 * degToRad;
		const double dRa = ra * degToRad - ra0;
		const double decR = dec * degToRad;

		// Gnomonic projection of the sphere onto the tangent plane.
		const double cosC = sin(dec0) * sin(decR) + cos(dec0) * cos(decR) * cos(dRa);
		if (cosC <= 0.0)
			return std::nullopt;	// Point is >= 90 degrees from the tangent point

		const double xi = cos(decR) * sin(dRa) / cosC * radToDeg;
		const double eta = (cos(dec0) * sin(decR) - sin(dec0) * cos(decR) * cos(dRa)) / cosC * radToDeg;

		// Invert the CD matrix.
		const double deltaX = (cd22 * xi - cd12 * eta) / determinant;
		const double deltaY = (-cd21 * xi + cd11 * eta) / determinant;
		if (!hasDistortion())
			return std::make_tuple(crpix1 + deltaX, crpix2 + deltaY);

		const auto offset = removeDistortion(*this, deltaX, deltaY);
		if (!offset)
			return std::nullopt;
		return std::make_tuple(crpix1 + offset->first, crpix2 + offset->second);
	}

	// Direction of the image +Y axis, in degrees from north, positive
	// towards west (the same sense as the FITS CROTA2 keyword).  The Dec
	// row of the matrix is used because its scale is positive for normal
	// (east-left) images, whereas cd11 is negative, which would add 180
	// degrees.
	// This only describes one axis, so it says nothing about whether the
	// image is mirrored: the difference of two of these is NOT in general
	// the rotation between two frames, use transformationTo() for that.
	double WCSInfo::rotationAngle() const
	{
		ZASSERT(ok);
		return atan2(-cd12, cd22) * radToDeg;
	}

	double WCSInfo::pixelScale() const
	{
		ZASSERT(ok);
		// sqrt(|det|) is the geometric mean scale and is unaffected by shear.
		return sqrt(fabs(cd11 * cd22 - cd12 * cd21)) * 3600.0;		// arcseconds/pixel
	}

	std::optional<std::tuple<double, double>> WCSInfo::mapTo(const WCSInfo& referenceWCSInfo, double x, double y) const
	{
		ZASSERT(ok);
		ZASSERT(referenceWCSInfo.ok);
		const auto [ra, dec] = pixelToWorld(x, y);
		return referenceWCSInfo.worldToPixel(ra, dec);
	}

	// Both frames are gnomonic projections of the same sky, so the exact
	// mapping between them is a projective one (straight lines stay
	// straight).  DSS has no transformation of that kind, so it has to be
	// approximated by one of the polynomials that it does have.  (With distortion
	// the mapping isn't projective, but is approximated in the same way.)
	//
	// For frames that overlap a lot, such as the dithered frames of one
	// target, the mapping is very nearly affine, and the DSS "bilinear"
	// transformation
	//
	//		x' = W * (a0 + a1*X + a2*Y + a3*X*Y)		X = x / W
	//		y' = H * (b0 + b1*X + b2*Y + b3*X*Y)		Y = y / H
	//
	// represents it well.  It has four coefficients per axis, so they are
	// determined exactly by where the four corners (X, Y = 0 or 1) of this
	// frame fall in the reference frame.  Working from mapped points rather
	// than from the two CD matrices also accounts for the rotation of the
	// field between two different tangent points (large near the poles).
	//
	// The frames of a mosaic, however, point in different directions, and the
	// further away from the reference frame, the more the scale changes from
	// one side of the frame to the other.  Then the positions depend on X^2 and
	// Y^2 too, which the bilinear transformation doesn't have.  It is still
	// right at the corners, but can be some pixels off in between, which shows
	// as doubled stars where two frames of the mosaic overlap.  In that case
	// the "bisquared" transformation is used, which adds the terms
	//
	//		a4*X^2 + a5*Y^2 + a6*X^2*Y + a7*X*Y^2 + a8*X^2*Y^2
	//
	// and likewise b4 ... b8.  Its nine coefficients per axis are determined
	// exactly by nine points: the corners, the middles of the edges, and the
	// centre (X, Y = 0, 1/2 or 1).
	//
	// Higher orders are known for going badly wrong away from the points they
	// were computed from.  That can't happen here, as the points are spread over
	// the whole frame, and nothing outside of the frame is ever transformed.
	//
	// With super-pixel de-Bayering each rendered pixel covers 2x2 pixels of
	// the image the WCS solution describes.  Rendered pixel r is centred
	// on WCS pixel binning * r + (binning - 1) / 2.
	std::optional<CBilinearParameters> WCSInfo::transformationTo(const WCSInfo& referenceWCSInfo,
		int renderedWidth, int renderedHeight, double binning, int referenceBinning) const
	{
		ZASSERT(ok);
		ZASSERT(referenceWCSInfo.ok);
		if (renderedWidth <= 0 || renderedHeight <= 0 || binning <= 0 || referenceBinning <= 0)
			return std::nullopt;

		const double width = renderedWidth;
		const double height = renderedHeight;
		const double binOffset = (binning - 1) / 2.0;
		const double referenceBinOffset = (referenceBinning - 1) / 2.0;

		// Where the point at (X, Y) lands, normalised in the same way as
		// the result of the polynomials.
		const auto mapPoint = [&](double X, double Y) -> std::optional<std::tuple<double, double>>
			{
				const auto mapped = mapTo(referenceWCSInfo,
					binning * X * width + binOffset, binning * Y * height + binOffset);
				if (!mapped)
					return std::nullopt;
				const auto [x, y] = *mapped;
				return std::make_tuple(
					(x - referenceBinOffset) / referenceBinning / width,
					(y - referenceBinOffset) / referenceBinning / height);
			};

		const auto corner00 = mapPoint(0.0, 0.0);
		const auto corner10 = mapPoint(1.0, 0.0);
		const auto corner01 = mapPoint(0.0, 1.0);
		const auto corner11 = mapPoint(1.0, 1.0);
		if (!corner00 || !corner10 || !corner01 || !corner11)
			return std::nullopt;

		const auto [x00, y00] = *corner00;
		const auto [x10, y10] = *corner10;
		const auto [x01, y01] = *corner01;
		const auto [x11, y11] = *corner11;

		CBilinearParameters parameters;		// Constructed as TT_BILINEAR
		parameters.fXWidth = width;
		parameters.fYWidth = height;
		parameters.a0 = x00;
		parameters.a1 = x10 - x00;
		parameters.a2 = x01 - x00;
		parameters.a3 = x11 - x10 - x01 + x00;
		parameters.b0 = y00;
		parameters.b1 = y10 - y00;
		parameters.b2 = y01 - y00;
		parameters.b3 = y11 - y10 - y01 + y00;

		// The sign of the Jacobian determinant at the centre of the frame
		// (X = Y = 0.5) tells us about parity: if it is negative one frame
		// is a mirror image of the other (e.g. one of them was taken
		// through a star diagonal, or stored in the other row order without
		// saying so), and no rotation can align them.  The different
		// normalisation of the two axes scales the off-diagonal terms by
		// H/W and W/H, which cancels in the determinant.
		const double determinant =
			(parameters.a1 + 0.5 * parameters.a3) * (parameters.b2 + 0.5 * parameters.b3) -
			(parameters.a2 + 0.5 * parameters.a3) * (parameters.b1 + 0.5 * parameters.b3);
		if (!std::isfinite(determinant) || determinant <= 0.0)
			return std::nullopt;

		//
		// Now see how good the bilinear transformation is.  It is exact at the
		// corners, and what it lacks is mainly the X^2 and Y^2 terms, whose
		// effect is largest half way between them.  So it is sufficient to look
		// at the other five of the nine points.
		//
		// points[i][j] is where the point X = i/2, Y = j/2 lands, in pixels.
		//
		std::array<std::array<QPointF, 3>, 3> points;
		double worstError = 0.0;		// In pixels of the reference frame
		for (size_t i = 0; i < 3; ++i)
		{
			for (size_t j = 0; j < 3; ++j)
			{
				const double X = static_cast<double>(i) / 2.0;
				const double Y = static_cast<double>(j) / 2.0;
				const auto point = mapPoint(X, Y);
				if (!point)
					return std::nullopt;
				points[i][j] = QPointF{ std::get<0>(*point) * width, std::get<1>(*point) * height };

				const QPointF error = parameters.transform(QPointF{ X * width, Y * height }) - points[i][j];
				worstError = std::max(worstError, std::hypot(error.x(), error.y()));
			}
		}

		// An error of a tenth of a pixel can't be seen, and is less than that of
		// the plate solution itself.  So most stacks, other than mosaics, keep
		// using the bilinear transformation, which is also faster to apply.
		constexpr double MaxBilinearError = 0.1;
		if (worstError <= MaxBilinearError)
			return parameters;

		return bisquaredThroughPoints(points, width, height);
	}
}
