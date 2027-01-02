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
#include "RegisterEngine.h"
#include "StarFlux.h"
#include "Workspace.h"
#include "PixelTransform.h"
#include "ztrace.h"
#include "BackgroundCalibration.h"
#include "Multitask.h"
#include "avx_luminance.h"
#include "ColorHelpers.h"
#include "Filters.h"
#include "StackingTasks.h"
#include "FITSUtil.h"
#include "TIFFUtil.h"
#include "MasterFrames.h"
#include "avx_bitmap_util.h"
#include "avx_simd_check.h"

#include "PlateSolveDirectory.h"
#include "BitmapExt.h"
#include "dssbase.h"
#include "ChannelStackingEngine.h"
#include "RobustStatistics.h"
#include <QScopeGuard>

#include <skyshot/hints.hpp>
#include <skyshot/image_io.hpp>
#include <skyshot/pipeline.hpp>
#include <skyshot/wcsfit.hpp>

#include <bitset>
#include <numbers>

RegisteredFrame::RegisteredFrame()
{
	Reset();
}

void RegisteredFrame::Reset()
{
	Workspace workspace;

	m_vStars.clear();

	m_bInfoOk = false;

	m_bComet = false;
	m_fXComet = m_fYComet = -1;

	m_fMinLuminancy = workspace.value("Register/DetectionThreshold").toDouble() / 100.0;

	m_bApplyMedianFilter = workspace.value("Register/ApplyMedianFilter").toBool();
	m_fBackground = 0.0;

	m_SkyBackground.Reset();

	m_fFWHM = 0;
	quality = 0;
	whiteBalance.clear();
	imageAdjustment.clear();
	solvedWCS = {};
	solvedSip = {};
	fluxStars.clear();
	distortionMeasured = false;
	plateSolveTried = false;
}

bool RegisteredFrame::needsRegistering() const
{
	return !IsRegistered() ||
		(!registeredByPlateSolving() && Workspace{}.value("Register/PlateSolve", false).toBool());
}

//
// Martin Toeltsch, August 2024 wrote the new Quality metric calculation which replaces the old Score
//
// Quality is independent of the number of detected stars (unlike the original Score).
// This is important, because the new auto-threshold algorithm cannot guarantee an identical
// detection threshold over the series of light-frames.
// 
// Using the new quality indicator, even when using auto-threshold, the light frames can be compared.
// 
// The new quality indicator double CLightframInfo::quality; (shown as "Quality" in the GUI) is a
// much better characterises the true quality of a light-frame than the old Score.
// 
// The new Quality parameter is calculated as follows:
// 
// Take the vector of detected stars and filter out those that are inactive (e.g. removed by the
// edit stars functionality in the GUI). 
// Sort the active stars by the new parameter double CStar::m_fCircularity
// 
// From the active stars, we take at most 100.
// For those stars, calculate a weighted average of the circularity parameter.
// The weighting window is similar to a Gaussian funtion. The exact shape is not important,
// we just want to favour the best stars more than the myriads of 
// small and faint stars.
// 
// The new parameter double CStar::m_fCircularity is calculated in RegisterSubrect as:
//   (fIntensity - backgroundLevel) / (0.1 + maxDeltaRadii); where maxDeltaRadii is the maximum
//			difference of the radii (in pixels) in the 8 directions around the star center.
//  So if maxDeltaRadii == 0, the star will be additionally weighted by 10.
//	If maxDeltaRadii == 1, the star will be devaluated by 1/1.1 (0.91). And so on ...
//  So the best stars will be those, that are bright and perfectly circular.
// From all light-frames, the best (in terms of the new Quality parameter) will be those with
// bright and perfectly circular stars. The absolute number of stars is NOT important.
// 
// So it is really a quality measure for the circularity of the stars in the light-frame.
// 
// The new "Quality" metric is now displayed instead of the old "Score". Users can use it to sort the light-frames.
// 
// RegisteredFrame::ComputeScore is now public static, so it can be used from other parts of the code, too, e.g. in EditStars::computeOverallQuality().
//
//
double RegisteredFrame::ComputeScore(const STARVECTOR& stars)
{
	namespace vs = std::ranges::views;

	constexpr auto Filter = vs::filter([](const CStar& star) { return !star.m_bRemoved; });
	const auto Projector = [&stars](auto&& getter, const int ndx) {
		return std::invoke(std::forward<decltype(getter)>(getter), std::cref(stars[ndx]));
	};

	//auto activeStars = Filter(stars);

	std::vector<int> indexes(stars.size());
	std::iota(indexes.begin(), indexes.end(), 0);

	// Sort indexes descending (due to std::greater) by CStar::circularity.
	std::ranges::sort(indexes, std::ranges::greater{}, std::bind_front(Projector, &CStar::m_fCircularity));
	// Approximate a Gaussian weighting
	constexpr std::array<double, 26> weights = { 10.0, 10.0, 10.0, 10.0, 10.0, 10.0, 9.5, 9.0, 8.7, 8.3, 8.0, 7.7, 7.0, 6.5, 5.7, 5.0, 4.2, 3.4, 2.8, 2.3, 2.0, 1.7, 1.5, 1.4, 1.3, 1.2 };
	double sumWeights = 0;
	double sum = 0;
	// Sorted indexes -> get CStar -> filter out removed -> take max. 100 -> get circularity.
	for (size_t ndx = 0; const double q : indexes | vs::transform(std::bind_front(Projector, std::identity{})) | Filter | vs::take(MaxNumberOfConsideredStars) | vs::transform(&CStar::m_fCircularity))
	{
		const double w = ndx < weights.size() ? weights[ndx] : (ndx < 40 ? 1.0 : 0.1); // Star 0..26 Gaussian weights, then 1.0, above 40 0.1.
		sumWeights += w;
		sum += w * q;
		++ndx;
	}

	const double quality = sumWeights != 0 ? sum / sumWeights : 0.0;

	return quality;
}

namespace {
	bool GetNextValue(QTextStream* fileIn, QString& strVariable, QString& strValue)
	{
		bool bResult = false;
		strVariable.clear();
		strValue.clear();

		if (!fileIn->atEnd())
		{
			const QString strText = fileIn->readLine();
			auto nPos = strText.indexOf("="); // Search = sign
			if (nPos >= 0)
			{
				strVariable = strText.left(nPos - 1).trimmed();
				strValue = strText.right(strText.length() - nPos - 1).trimmed();
			}
			else
			{
				strVariable = strText.trimmed();
			}
			bResult = true;
		}
		return bResult;
	}

	constexpr char ThresholdParam[] = "ThresholdPercent";
	// Not "PlateSolveTried", which test versions of 6.3.2 wrote: they saved no
	// stars for a frame that couldn't be solved, so it must be registered again.
	constexpr char PlateSolveTriedParam[] = "PlateSolveAttempted";
	constexpr char CircularityParam[] = "Circularity";
	constexpr char QualityParam[] = "Quality";
	constexpr char WhiteBalanceParam[] = "WhiteBalance";
	constexpr char ImageAdjustmentParam[] = "ImageAdjustment";	// Brightness, red and blue scale
	constexpr char FluxStarParam[] = "FluxStar";	// X, Y, and the flux in red, green and blue

	// The RAW white balance setting, in the precedence used by RAWUtils
	QString rawWhiteBalanceSetting()
	{
		const Workspace workspace;
		if (workspace.value("RawDDP/NoWB", false).toBool())
			return QStringLiteral("None");
		if (workspace.value("RawDDP/CameraWB", false).toBool())
			return QStringLiteral("Camera");
		return QStringLiteral("Daylight");
	}

	// Empty if nothing is changed
	QString imageAdjustmentSetting()
	{
		const Workspace workspace;
		QStringList values;
		bool isChanged = false;
		for (const char* const key : { "RawDDP/Brightness", "RawDDP/RedScale", "RawDDP/BlueScale" })
		{
			const double value = workspace.value(key, 1.0).toDouble();
			isChanged = isChanged || value != 1.0;
			values << QString::number(value, 'g', 6);
		}
		return isChanged ? values.join(", ") : QString{};
	}

	const QString paramString(std::string_view param, std::string_view part2)
	{
		return QString{ param.data() } + QString{ part2.data() };
	}

	//
	// The solved WCS is saved one value per line, using the names of the
	// corresponding FITS keywords.  Note that the values are those of
	// DSS::WCSInfo, so unlike in a FITS file CRPIXn are 0-based bitmap
	// coordinates.
	//
	constexpr std::array<std::pair<const char*, double DSS::WCSInfo::*>, 8> wcsKeywords{ {
		{ "CRVAL1", &DSS::WCSInfo::crval1 },
		{ "CRVAL2", &DSS::WCSInfo::crval2 },
		{ "CRPIX1", &DSS::WCSInfo::crpix1 },
		{ "CRPIX2", &DSS::WCSInfo::crpix2 },
		{ "CD1_1", &DSS::WCSInfo::cd11 },
		{ "CD1_2", &DSS::WCSInfo::cd12 },
		{ "CD2_1", &DSS::WCSInfo::cd21 },
		{ "CD2_2", &DSS::WCSInfo::cd22 }
	} };

	//
	// The solution with distortion is saved in the same way, with the prefix "Sip", and
	// then the distortion terms with the names of their FITS keywords (e.g. A_2_0).  The
	// order comes first, and is NoSipSolution if there is no such solution.
	//
	constexpr char SipPrefix[] = "Sip";
	constexpr char SipOrderParam[] = "SipOrder";
	constexpr char SipInverseOrderParam[] = "SipInverseOrder";
	constexpr int NoSipSolution = -1;
	constexpr int MaxSipOrder = 9;		// By definition

	void saveSip(QTextStream& fileOut, const DSS::WCSInfo& sip)
	{
		fileOut << SipOrderParam << " = " << (sip.ok ? sip.sipOrder : NoSipSolution) << Qt::endl;
		if (!sip.ok)
			return;
		fileOut << SipInverseOrderParam << " = " << sip.sipInverseOrder << Qt::endl;
		for (const auto& [keyword, member] : wcsKeywords)
			fileOut << SipPrefix << keyword << " = " << QString::number(sip.*member, 'g', 12) << Qt::endl;

		const auto saveTerms = [&fileOut](const std::vector<DSS::SipTerm>& terms, const char* const first, const char* const second)
		{
			for (const auto& [p, q, a, b] : terms)
			{
				fileOut << first << "_" << p << "_" << q << " = " << QString::number(a, 'g', 12) << Qt::endl;
				fileOut << second << "_" << p << "_" << q << " = " << QString::number(b, 'g', 12) << Qt::endl;
			}
		};
		saveTerms(sip.sipForward, "A", "B");
		saveTerms(sip.sipInverse, "AP", "BP");
	}

	// Collects the lines written by saveSip()
	class SipReader
	{
		std::map<QString, double> values;

		std::optional<double> value(const QString& name) const
		{
			const auto it = values.find(name.toUpper());
			return it != values.end() ? std::make_optional(it->second) : std::nullopt;
		}

		// All the terms with minimum <= p + q <= order, or nullopt if any is missing
		std::optional<std::vector<DSS::SipTerm>> terms(const char* const first, const char* const second, const int minimum, const int order) const
		{
			std::vector<DSS::SipTerm> result;
			for (int degree = minimum; degree <= order; ++degree)
			{
				for (int p = degree; p >= 0; --p)
				{
					const int q = degree - p;
					const auto a = value(QString("%1_%2_%3").arg(first).arg(p).arg(q));
					const auto b = value(QString("%1_%2_%3").arg(second).arg(p).arg(q));
					if (!a || !b)
						return std::nullopt;
					result.emplace_back(p, q, *a, *b);
				}
			}
			return result;
		}

	public:
		void add(const QString& name, const QString& text)
		{
			static const QRegularExpression pattern{ QRegularExpression::anchoredPattern("SIP\\w+|(A|B|AP|BP)_\\d_\\d"),
				QRegularExpression::CaseInsensitiveOption };
			bool valid = false;
			const double number = text.toDouble(&valid);
			if (valid && std::isfinite(number) && pattern.match(name).hasMatch())
				values[name.toUpper()] = number;
		}

		// Returns nullopt if there are no such lines, or they are incomplete
		std::optional<DSS::WCSInfo> solution() const
		{
			const auto order = value(SipOrderParam);
			if (!order)
				return std::nullopt;
			DSS::WCSInfo sip;
			sip.sipOrder = static_cast<int>(*order);
			if (sip.sipOrder == NoSipSolution)
				return DSS::WCSInfo{};

			const auto inverseOrder = value(SipInverseOrderParam);
			if (!inverseOrder)
				return std::nullopt;
			sip.sipInverseOrder = static_cast<int>(*inverseOrder);
			if (sip.sipOrder < 0 || sip.sipOrder > MaxSipOrder || sip.sipInverseOrder < 0 || sip.sipInverseOrder > MaxSipOrder)
				return std::nullopt;
			for (const auto& [keyword, member] : wcsKeywords)
			{
				const auto number = value(QString{ SipPrefix } + keyword);
				if (!number)
					return std::nullopt;
				sip.*member = *number;
			}
			if (sip.sipOrder > 0)
			{
				// As fitTanSip(): only the inverse has terms below the second degree
				const auto forward = terms("A", "B", 2, sip.sipOrder);
				const auto inverse = terms("AP", "BP", 0, sip.sipInverseOrder);
				if (!forward || !inverse)
					return std::nullopt;
				sip.sipForward = *forward;
				sip.sipInverse = *inverse;
			}
			sip.matrixSource = DSS::WCSInfo::MatrixSource::CD;
			sip.ok = true;
			return sip;
		}
	};
}

bool RegisteredFrame::hasPresentImageSettings() const
{
	// The white balance is only known for RAW files
	return imageAdjustment == imageAdjustmentSetting() && (whiteBalance.isEmpty() || whiteBalance == rawWhiteBalanceSetting());
}

bool RegisteredFrame::SaveRegisteringInfo(const fs::path& szInfoFileName)
{
	QFile data(szInfoFileName);
	if (!data.open(QFile::WriteOnly | QFile::Truncate | QIODeviceBase::Text))
		return false;
	QByteArray buffer;

	QTextStream fileOut(&buffer);	

	fileOut << paramString(QualityParam, " = %1").arg(this->quality, 0, 'f', 2) << Qt::endl;
	fileOut << "RedXShift = 0.0" << Qt::endl;
	fileOut << "RedYShift = 0.0" << Qt::endl;
	fileOut << "BlueXShift = 0.0" << Qt::endl;
	fileOut << "BlueYShift = 0.0" << Qt::endl;
	if (!whiteBalance.isEmpty())
		fileOut << WhiteBalanceParam << " = " << whiteBalance << Qt::endl;
	if (!imageAdjustment.isEmpty())
		fileOut << ImageAdjustmentParam << " = " << imageAdjustment << Qt::endl;
	if (m_bComet)
		fileOut << QString("Comet = %1, %2").arg(m_fXComet, 0, 'f', 2).arg(m_fYComet, 0, 'f', 2) << Qt::endl;
	fileOut << QString("SkyBackground = %1").arg(m_SkyBackground.m_fLight, 0, 'f', 4) << Qt::endl;
	fileOut << paramString(ThresholdParam, " = %1").arg(100.0 * this->usedDetectionThreshold, 0, 'f', 3) << Qt::endl;
	if (plateSolveTried)
		fileOut << PlateSolveTriedParam << " = 1" << Qt::endl;
	if (solvedWCS.ok)
	{
		for (const auto& [keyword, member] : wcsKeywords)
			fileOut << keyword << " = " << QString::number(solvedWCS.*member, 'g', 12) << Qt::endl;
	}
	if (distortionMeasured)
	{
		saveSip(fileOut, solvedSip);
		// Before the number of stars, so that older versions ignore them
		for (const auto& [x, y, flux] : fluxStars)
			fileOut << FluxStarParam << " = " << QString::number(x, 'f', 2) << ", " << QString::number(y, 'f', 2) << ", "
				<< QString::number(flux[0], 'g', 7) << ", " << QString::number(flux[1], 'g', 7) << ", " << QString::number(flux[2], 'g', 7) << Qt::endl;
	}
	fileOut << "NrStars = " << m_vStars.size() << Qt::endl;

	for (int i = 0; const CStar& star : this->m_vStars)
	{
		fileOut << "Star# = " << i << Qt::endl;
		fileOut << QString("Intensity = %1").arg(star.m_fIntensity, 0, 'f', 6) << Qt::endl;
		fileOut << QString("MeanRadius = %1").arg(star.m_fMeanRadius, 0, 'f', 2) << Qt::endl;
		fileOut << paramString(CircularityParam, " = %1").arg(star.m_fCircularity, 0, 'f', 2) << Qt::endl;
		fileOut << QString("Eccentricity = %1").arg(star.eccentricity, 0, 'f', 2) << Qt::endl;
		fileOut << "Rect = " << star.m_rcStar.left << ", "
			<< star.m_rcStar.top << ", "
			<< star.m_rcStar.right << ", "
			<< star.m_rcStar.bottom << Qt::endl;
		fileOut << QString("Center = %1, %2").arg(star.m_fX, 0, 'f', 2).arg(star.m_fY, 0, 'f', 2) << Qt::endl;
		fileOut << QString("Axises = %1, %2, %3, %4, %5")
			.arg(star.m_fMajorAxisAngle, 0, 'f', 2)
			.arg(star.m_fLargeMajorAxis, 0, 'f', 2)
			.arg(star.m_fSmallMajorAxis, 0, 'f', 2)
			.arg(star.m_fLargeMinorAxis, 0, 'f', 2)
			.arg(star.m_fSmallMinorAxis, 0, 'f', 2) << Qt::endl;
		++i;
	}

	auto bytesWritten = data.write(buffer);
	ZASSERTSTATE(bytesWritten == buffer.size());

	return true;
}

/* ------------------------------------------------------------------- */

bool RegisteredFrame::LoadRegisteringInfo(const fs::path& szInfoFileName)
{
	// TODO: Convert to use std::filepath/QFile and QStrings
	ZFUNCTRACE_RUNTIME();

	const auto unsuccessfulReturn = [this]() -> bool
	{
		this->m_bInfoOk = false;
		return false;
	};

	solvedWCS = {};
	solvedSip = {};
	fluxStars.clear();
	distortionMeasured = false;
	plateSolveTried = false;
	whiteBalance.clear();
	imageAdjustment.clear();

	QFile data(szInfoFileName);
	if (!data.open(QFile::ReadOnly | QIODeviceBase::Text))
		return unsuccessfulReturn();
	QTextStream fileIn(&data);

	QString strVariable;
	QString strValue;
	int lNrStars = 0;
	bool bEnd = false;

	m_bComet = false;

	DSS::WCSInfo savedWcs;
	std::bitset<wcsKeywords.size()> wcsFound;
	SipReader sipReader;

	// Read overall quality
	while (!bEnd)
	{
		if (GetNextValue(&fileIn, strVariable, strValue) == false) // It did not even find "NrStars".
			return unsuccessfulReturn();

		if (0 == strVariable.compare(QualityParam, Qt::CaseInsensitive))
			this->quality = strValue.toDouble();

		if (0 == strVariable.compare(WhiteBalanceParam, Qt::CaseInsensitive))
			whiteBalance = strValue;

		if (0 == strVariable.compare(ImageAdjustmentParam, Qt::CaseInsensitive))
			imageAdjustment = strValue.trimmed();

		if (0 == strVariable.compare(PlateSolveTriedParam, Qt::CaseInsensitive))
			plateSolveTried = strValue.toInt() != 0;

		if (0 == strVariable.compare("Comet", Qt::CaseInsensitive))
		{
			// Parse value (X, Y)
			const QStringList items(strValue.split(","));
			if (items.count() == 2)
			{
				m_fXComet = items[0].toDouble();
				m_fYComet = items[1].toDouble();
				m_bComet = true;
			}
		}
		else if (0 == strVariable.compare("SkyBackground", Qt::CaseInsensitive))
			m_SkyBackground.m_fLight = strValue.toDouble();
		else if (0 == strVariable.compare("NrStars", Qt::CaseInsensitive))
		{
			lNrStars = strValue.toInt();
			bEnd = true;
		}

		sipReader.add(strVariable, strValue);
		if (0 == strVariable.compare(FluxStarParam, Qt::CaseInsensitive))
		{
			if (const QStringList items(strValue.split(",")); items.count() == 5)
				fluxStars.push_back({ items[0].toDouble(), items[1].toDouble(), { items[2].toDouble(), items[3].toDouble(), items[4].toDouble() } });
		}
		for (size_t i = 0; i < wcsKeywords.size(); ++i)
		{
			if (0 == strVariable.compare(QLatin1StringView{ wcsKeywords[i].first }, Qt::CaseInsensitive))
			{
				bool valid = false;
				savedWcs.*(wcsKeywords[i].second) = strValue.toDouble(&valid);
				wcsFound.set(i, valid);
			}
		}
	}

	// A saved plate solution is only usable if all of its values are there
	if (wcsFound.all())
	{
		savedWcs.matrixSource = DSS::WCSInfo::MatrixSource::CD;
		savedWcs.ok = true;
		solvedWCS = savedWcs;
	}
	if (const auto sip = sipReader.solution())
	{
		solvedSip = *sip;
		distortionMeasured = true;
	}
	else
		fluxStars.clear();

	// Jump to the first [Star#]
	GetNextValue(&fileIn, strVariable, strValue);
	bEnd = false;
	for (int i = 0; i < lNrStars && !bEnd; i++)
	{
		bool bNextStar = false;
		CStar ms;
		ms.m_fPercentage  = 0;
		ms.m_fCircularity = 0;  // Old .info.txt files don't contain that parameter.
		ms.eccentricity = 1.0;	// Old .info.txt files don't contain that parameter.		

		while (!bNextStar)
		{
			GetNextValue(&fileIn, strVariable, strValue);
			if (!strVariable.compare("Intensity", Qt::CaseInsensitive))
				ms.m_fIntensity = strValue.toDouble();
			else if (!strVariable.compare("MeanRadius", Qt::CaseInsensitive))
				ms.m_fMeanRadius = strValue.toDouble();
			else if (!strVariable.compare("Eccentricity", Qt::CaseInsensitive))
				ms.eccentricity = strValue.toDouble();
			else if (!strVariable.compare(CircularityParam, Qt::CaseInsensitive))
				ms.m_fCircularity = strValue.toDouble();
			else if (!strVariable.compare("Rect", Qt::CaseInsensitive))
			{
				const QStringList items(strValue.split(","));
				if(items.count() != 4)
					return unsuccessfulReturn();
				ms.m_rcStar.setCoords(items[0].toInt(), items[1].toInt(), items[2].toInt(), items[3].toInt());
			}
			else if (!strVariable.compare("Axises", Qt::CaseInsensitive))
			{
				const QStringList items(strValue.split(","));
				if (items.count() != 5)
					return unsuccessfulReturn();

				ms.m_fMajorAxisAngle = items[0].toDouble();
				ms.m_fLargeMajorAxis = items[1].toDouble();
				ms.m_fSmallMajorAxis = items[2].toDouble();
				ms.m_fLargeMinorAxis = items[3].toDouble();
				ms.m_fSmallMinorAxis = items[4].toDouble();
			}
			else if (!strVariable.compare("Center", Qt::CaseInsensitive))
			{
				const QStringList items(strValue.split(","));
				if (items.count() != 2)
					return unsuccessfulReturn();

				ms.m_fX = items[0].toDouble();
				ms.m_fY = items[1].toDouble();
			}
			else
			{
				bEnd = strValue.isEmpty();
				bNextStar = !strVariable.compare("Star#", Qt::CaseInsensitive) || bEnd;
			}
		}

		if (ms.IsValid())
			m_vStars.push_back(std::move(ms));
	}

	ComputeFWHM();
	m_bInfoOk = true;
	return true;
}

/* ------------------------------------------------------------------- */

LightFrameInfo::LightFrameInfo() : CFrameInfo{}, RegisteredFrame{}
{
	Reset();
}

LightFrameInfo::LightFrameInfo(const CFrameInfo& cbi) : CFrameInfo{ cbi }, RegisteredFrame{}
{
	Reset();
	chooseWcs();
}

LightFrameInfo::LightFrameInfo(QPromise<void>* const pPrg) : CFrameInfo{}, RegisteredFrame{}
{
	Reset();
	SetProgress(pPrg);
}

LightFrameInfo& LightFrameInfo::operator=(const CFrameInfo& cbi)
{
	CFrameInfo::operator=(cbi);
	chooseWcs();
	return *this;
}

//
// Decide which WCS information is used to align this frame.
//
// A plate solve of this image supersedes any WCS read from the image file.
// If plate solving is enabled but there is no solution (the solve failed, or
// the frame was registered without it), the WCS from the file must not be
// used in its place: some applications write the result of an earlier plate
// solve to the files, so it may be wrong for this frame.  Without any WCS the
// frame is aligned by matching stars, or reported as not plate solved.
//
// The WCS from the file is only used if plate solving is turned off.
//
void LightFrameInfo::chooseWcs()
{
	if (solvedWCS.ok)
		wcsInfo = solvedWCS;
	else if (wcsInfo.ok && Workspace{}.value("Register/PlateSolve", false).toBool())
	{
		ZTRACE_RUNTIME("Ignoring the WCS information in %s, as it hasn't been plate solved",
			filePath.generic_u8string().c_str());
		wcsInfo = {};
	}
}

void LightFrameInfo::Reset()
{
//	CFrameInfo::Reset();
//	RegisteredFrame::Reset();

	m_fXOffset = 0;
	m_fYOffset = 0;
	m_fAngle = 0;
	m_bDisabled = false;
	m_pProgress = nullptr;
	m_bStartingFrame = false;
	m_vVotedPairs.clear();

	m_bTransformedCometPosition = false;

	m_bRemoveHotPixels = Workspace{}.value("Register/DetectHotPixels", false).toBool();
}

void LightFrameInfo::SetHotPixelRemoval(const bool bHotPixels)
{
	m_bRemoveHotPixels = bHotPixels;
}

void LightFrameInfo::SetProgress(QPromise<void>* pProgress)
{
	m_pProgress = pProgress;
}

double LightFrameInfo::ComputeMedianValue(const CGrayBitmap& bitmap) const
{
	return makeBackgroundCalibrator(BCI_LINEAR, BCM_PERCHANNEL, RBCM_MIDDLE, 256.0).calculateModelParameters(bitmap, false, nullptr) / 256.0;
}

namespace
{
	//
	// Robust estimate of the pixel noise (sigma) of the bitmap, in the range [0, 1) like the detection threshold.
	//
	// We take the median absolute difference of horizontally adjacent pixels (on a subsample of rows and columns).
	// Differencing neighbours cancels gradients, nebulosity and galaxies, so this measures the pixel-to-pixel noise
	// rather than the image structure. For Gaussian noise sigma = 1.4826 * MAD, and the difference of two independent
	// samples has sqrt(2) times the sigma of one sample.
	//
	// Returns 0 if the estimate is not possible (tiny image) or the data is so coarsely quantised that the median
	// difference is 0, in which case the caller falls back to the fixed lowest threshold.
	//
	double estimateNoiseSigma(const CGrayBitmap& bitmap)
	{
		constexpr size_t RowStep = 8;
		constexpr size_t ColumnStep = 2;
		const size_t width = static_cast<size_t>(bitmap.Width());
		const size_t height = static_cast<size_t>(bitmap.Height());
		if (width < 2 || height < 1)
			return 0.0;

		std::vector<float> diffs;
		diffs.reserve((height / RowStep + 1) * (width / ColumnStep + 1));
		for (size_t y = 0; y < height; y += RowStep)
			for (size_t x = 0; x + 1 < width; x += ColumnStep)
				diffs.push_back(static_cast<float>(bitmap.getUncheckedValue(x + 1, y) - bitmap.getUncheckedValue(x, y)));

		// The differences are as likely to be positive as negative, so their centre is 0
		return DSS::MadToSigma * DSS::medianAbsoluteDeviation(std::move(diffs), 0.0) / std::numbers::sqrt2 / 256.0; // getUncheckedValue() is in [0, 256).
	}
}

//
// MT, August 2024
// New auto-threshold optimisation algorithm optionally available, if user ticked the checkbox in the GUI "Use automatic threshold".
// It is enabled, IF optimizeThreshold == true, ELSE the parameter 'threshold' is just used as is to register the light-frame.
// 
// IF auto-threshold enabled:
// 'threshold' is used as starting point to iteratively find that threshold, where the number of found stars is >= 'numberOfWantedStars'.
// The search algorithm is stopped, if EITHER the number of stars >= numberOfWantedStars OR the used threshold has reached the minimum,
// which is the larger of 0.05% and 3 x the noise sigma of the image (see minimumThreshold below).
// 
// If at the end of an iteration, the number of detected stars < numberOfWantedStars, the threshold is updated as follows:
//   If no stars found yet: return lastThreshold * 0.5;
//   Otherwise, the threshold is multiplied by a factor, which is the geometric mean of 2 sub-factors f1 and f2.
//   Those two factors are calculated by an exponential function 1.05 - exp(-tau * x), where x is (1) avg(n1, n2), and (2) n1 - n2.
//   n1 and n2 are the number of detected stars of this iteration and the one before, respectively.
//   Tau is ln(1.05 - 1) / (5 + numberOfWantedStars) ... this makes sure that the algorithm converges quickly to the optimum point.
//   The 2 sub-factors make sure that the algorithm converges reliably, independently of the starting threshold. 
//     If the algorithm is "too fast" (n1-n2 large) -> sub-factor is close to 1 and has no influence.
//     If the algorithm is "too slow" (n1==n2)      -> sub-factor is 0.05, so the threshold is significantly decreased.
//     If both n1 and n2 are small (e.g. 2 and 1)   -> sub-factor is small, so the threshold is significantly decreased.
// 
//   There is a special check, if the number of detected stars is too large (>= 3 x wanted stars):
//     Generally speaking, that would not be a disaster, but in this case, we make one more iteration with a slightly increased threshold.
//     Threshold multiplied by sqrt(lastThreshold / currentThreshold).
//
double LightFrameInfo::RegisterPicture(const CGrayBitmap& Bitmap, double threshold, const size_t numberOfWantedStars, const bool optimizeThreshold)
{
	ZFUNCTRACE_RUNTIME();
	// Try to find star by studying the variation of luminosity
	constexpr int SubRectWidth = STARMAXSIZE * 5;
	constexpr int SubRectHeight = STARMAXSIZE * 5;
	// int lProgress = 0;

	// First computed median value
	m_fBackground = ComputeMedianValue(Bitmap);

	m_SkyBackground.m_fLight = m_fBackground;

	if (m_pProgress != nullptr)
	{
		const int lNrSubRects = ((Bitmap.Width() - STARMAXSIZE * 2) / SubRectWidth * 2) * ((Bitmap.Height() - STARMAXSIZE * 2) / SubRectHeight * 2);
		const QString strText(QCoreApplication::translate("RegisterEngine", "Registering %1", "IDS_REGISTERINGNAME").
			arg(QString::fromStdU16String(filePath.generic_u16string())));
		m_pProgress->setProgressRange(0, lNrSubRects * 2); // lNrSubRects * 2 -> assume we will be doing 2 iterations.
		startProgressText(m_pProgress, strText);
	}

	m_vStars.clear();

	constexpr int StarMaxSize = static_cast<int>(STARMAXSIZE);
	constexpr int RectSize = 5 * StarMaxSize;
	constexpr int StepSize = RectSize / 2;
	constexpr int Separation = 3;
	const int calcHeight = Bitmap.Height() - 2 * StarMaxSize;
	const int nrSubrectsY = (calcHeight - 1) / StepSize + 1;
	const int calcWidth = Bitmap.Width() - 2 * StarMaxSize;
	const int nrSubrectsX = (calcWidth - 1) / StepSize + 1;
//	const size_t nPixels = static_cast<size_t>(Bitmap.Width()) * static_cast<size_t>(Bitmap.Height());
	const int nrEnabledThreads = Multitask::GetNrProcessors(); // Returns 1 if multithreading disabled by user, otherwise # HW threads.
	constexpr double LowestPossibleThreshold = 0.00050;

	//
	// David Partridge, December 2026
	//
	// A star whose peak is less than a few sigma above the local background cannot be distinguished from noise.
	// Lowering the threshold below that point only finds noise speckles, and is very expensive: a large fraction
	// of all pixels then pass the threshold and are tested as star candidates. On an image that contains no stars
	// (e.g. clouds) the auto-threshold search would otherwise descend all the way to LowestPossibleThreshold,
	// taking a very long time and producing many false "stars" which then make Compute Offsets extremely slow.
	// So the auto-threshold search never goes below NoiseSigmaFactor * sigma of this image.
	//
	constexpr double NoiseSigmaFactor = 3.0;
	const double noiseSigma = estimateNoiseSigma(Bitmap);
	const double minimumThreshold = std::max(LowestPossibleThreshold, NoiseSigmaFactor * noiseSigma);
	ZTRACE_RUNTIME("Noise sigma = %f %%; minimum auto-threshold = %f %%.", noiseSigma * 100, minimumThreshold * 100);

	// The starting value may come from a previous (less noisy) light-frame, so it may be below this frame's minimum.
	if (optimizeThreshold)
		threshold = std::max(threshold, minimumThreshold);

	int oneMoreIteration = 0; // 0 = continue search; 1 = one more iteration please; 2 = last iteration was already the "one more", so stop now.

	// Lambda for stopping criterion.
	// thres is the threshold that was used for the iteration just completed, so the search finishes with one pass at
	// minimumThreshold (NewThreshold() never returns less than that) unless enough stars were found before.
	// The iteration count is a safety net: because the threshold can no longer fall below minimumThreshold, a "one more
	// iteration" pass (oneMoreIteration == 1) that finds no stars at the minimum would otherwise repeat forever.
	constexpr int MaxIterations = 30;
	auto Stop = [optimizeThreshold, &oneMoreIteration, numberOfWantedStars, minimumThreshold, iteration = 0](const double thres, const size_t nStars) mutable -> bool
	{
		return !optimizeThreshold // IF optimizeThreshold == false THEN return always true (=stop after the first iteration).
			|| (++iteration >= MaxIterations)
			|| (oneMoreIteration == 2)
			|| (oneMoreIteration != 1 && (nStars >= numberOfWantedStars || thres <= minimumThreshold));
	};

	// Lambda for threshold update.
	auto NewThreshold = [&oneMoreIteration, n1 = size_t{ 0 }, n2 = size_t{ 0 }, previousThreshold = 1.0, numberOfWantedStars, optimizeThreshold, minimumThreshold](
		const double lastThreshold, const size_t nStars) mutable -> double
	{
		if (!optimizeThreshold) // IF optimizeThreshold == false THEN return last threshold.
			return lastThreshold;

		n2 = n1; // Number of detected stars of last iteration.
		n1 = nStars; // Current number of stars.

		// We multiply the last threshold by a factor.
		// If there are no stars detected yet (n1 == 0), that factor is 0.5.
		// Otherwise, the factor is the geometric mean (sqrt(a*b)) of two sub-factors f1 and f2.
		// f1 and f2 are calculated using an exponential function y = 1.05 - exp(-tau * x).
		// For f1: x = avg(n1, n2); for f2: x = n1 - n2.
		// If n1 is far beyond the number of wanted stars (3 x), we slightly increase the threshold again, but only once (one more iteration).

		double factor = 0.5;
		if (n1 != 0)
		{
			constexpr double Offset = 1.05;
			const double InfinityPoint = 5.0 + static_cast<double>(numberOfWantedStars);
			const double tau = std::log(Offset - 1.0) / (-InfinityPoint);
			const double nAvg = (1.0 + static_cast<double>(n1) + static_cast<double>(n2)) / 2.0;
			const double nDelta = static_cast<double>(n1) - static_cast<double>(n2);
			const bool tooManyStars = n1 >= std::max(3 * numberOfWantedStars, size_t{ 150 });
			oneMoreIteration = oneMoreIteration == 0 ? (tooManyStars ? 1 : 0) : 2; // IF number of stars too large -> add one iteration with increased threshold.
			factor = tooManyStars
				? std::sqrt(previousThreshold / lastThreshold) // Slightly increase threshold again (lastThreshold cannot be zero!).
				: std::sqrt((Offset - std::exp(-tau * nAvg)) * (Offset - std::exp(-tau * nDelta)));
		}
		previousThreshold = lastThreshold;
		return std::max(minimumThreshold, lastThreshold * std::clamp(factor, 0.05, 2.0));
	};

	double usedThreshold = threshold;
	STARSET stars1;
	constexpr double initVal = -std::numeric_limits<double>::infinity();
	std::vector<std::pair<double, double>> backgroundLevelCache(nrSubrectsX * nrSubrectsY, std::make_pair(initVal, initVal));
	//
	// This is the threshold optimisation loop.
	// We modify the threshold at the end of the loop-body with:
	//    threshold = newThreshold(threshold, stars1.size());
	// The loop continues until stop(threshold, stars1.size()) == true;
	//
	std::atomic<int> nrSubrects{ 0 };
	// There are only four areas that can be processed at the same time
	const int nrThreads = std::min(nrEnabledThreads, 4);
	const DSS::ProcessorLimit processorLimit{ m_pProgress, nrThreads };
	do
	{
		stars1.clear();
		STARSET stars2, stars3, stars4;
		std::atomic<size_t> nStars{ 0 };
		int masterCount{ 0 };

		const auto progress = [this, &nrSubrects, &nStars, &masterCount]() -> void
		{
			if (m_pProgress == nullptr)
				return;
			++nrSubrects;
			if (omp_get_thread_num() == 0 && (++masterCount % 25) == 0) // Only master thread
			{
				const QString strText(QCoreApplication::translate("RegisterEngine", "Registering %1 (%2 stars)", "IDS_REGISTERINGNAMEPLUSTARS")
					.arg(filePath.filename().generic_u8string().c_str())
					.arg(nStars.load()));
				m_pProgress->setProgressValueAndText(nrSubrects.load(), strText);
			}
		};

		std::array<std::exception_ptr, 5> ePointers{ nullptr, nullptr, nullptr, nullptr, nullptr };

		const auto processDisjointArea = [this, threshold, &Bitmap, &progress, &nStars, nrSubrectsX, &backgroundLevelCache](
					const int yStart, const int yEnd, const int xStart, const int xEnd, STARSET& stars, std::exception_ptr& ePointer)
		{
			try
			{
				const int rightmostColumn = static_cast<int>(Bitmap.Width()) - StarMaxSize;

				for (int rowNdx = yStart; rowNdx < yEnd; ++rowNdx)
				{
					const int top = StarMaxSize + rowNdx * StepSize;
					const int bottom = std::min(static_cast<int>(Bitmap.Height()) - StarMaxSize, top + RectSize);

					for (int colNdx = xStart; colNdx < xEnd; ++colNdx, progress())
					{
						nStars += DSS::registerSubRect(Bitmap,
							threshold,
							DSSRect(StarMaxSize + colNdx * StepSize, top, std::min(rightmostColumn, StarMaxSize + colNdx * StepSize + RectSize), bottom),
							stars,
							std::addressof(backgroundLevelCache.at(rowNdx * nrSubrectsX + colNdx)),
							m_bComet ? QPointF{ m_fXComet, m_fYComet } : QPointF{ std::numeric_limits<qreal>::quiet_NaN(), std::numeric_limits<qreal>::quiet_NaN() }
						);
					}
				}
			}
			catch (...)
			{
				ePointer = std::current_exception();
			}
		};

#pragma omp parallel default(shared) shared(stars1, stars2, stars3, stars4, ePointers, threshold) num_threads(nrThreads) if(nrEnabledThreads > 1)
{
#pragma omp sections
		{
			// Upper left area
#pragma omp section
			processDisjointArea(0, (nrSubrectsY - Separation) / 2, 0, (nrSubrectsX - Separation) / 2, stars1, ePointers[0]);
			// Upper right area
#pragma omp section
			processDisjointArea(0, (nrSubrectsY - Separation) / 2, (nrSubrectsX - Separation) / 2 + Separation, nrSubrectsX, stars2, ePointers[1]);
			// Lower left area
#pragma omp section
			processDisjointArea((nrSubrectsY - Separation) / 2 + Separation, nrSubrectsY, 0, (nrSubrectsX - Separation) / 2, stars3, ePointers[2]);
			// Lower right area
#pragma omp section
			processDisjointArea((nrSubrectsY - Separation) / 2 + Separation, nrSubrectsY, (nrSubrectsX - Separation) / 2 + Separation, nrSubrectsX, stars4, ePointers[3]);
		}

#pragma omp sections
		{
#pragma omp section
			stars1.merge(stars2);
#pragma omp section
			stars3.merge(stars4);
		}

#pragma omp single
		{
			stars1.merge(stars3);
			// Remaining areas, all are overlapping with at least one other.
			// Vertically middle band, full height
			processDisjointArea(0, nrSubrectsY, (nrSubrectsX - Separation) / 2, (nrSubrectsX - Separation) / 2 + Separation, stars1, ePointers[4]);
			// Middle left
			processDisjointArea((nrSubrectsY - Separation) / 2, (nrSubrectsY - Separation) / 2 + Separation, 0, (nrSubrectsX - Separation) / 2, stars1, ePointers[4]);
			// Middle right
			processDisjointArea((nrSubrectsY - Separation) / 2, (nrSubrectsY - Separation) / 2 + Separation, (nrSubrectsX - Separation) / 2 + Separation,
				nrSubrectsX, stars1, ePointers[4]);

//				m_vStars.assign(stars1.cbegin(), stars1.cend());
		}

#pragma omp master // There is no implied barrier.
		ZTRACE_RUNTIME("Registering with %d OpenMP threads. Threshold = %f %%; #-Stars = %zu.", omp_get_num_threads(), threshold * 100, stars1.size());
} // omp parallel

		//
		// If there was at least one exception in the parallel OpenMP code -> re-throw it.
		//
		for (std::exception_ptr e : ePointers)
		{
			if (e != nullptr)
				std::rethrow_exception(e);
		}

		usedThreshold = threshold;
		threshold = NewThreshold(threshold, stars1.size());
	} while (!Stop(usedThreshold, stars1.size())); // loop over thresholds


	m_vStars.assign(stars1.cbegin(), stars1.cend());
	this->quality = ComputeScore(m_vStars);
	ComputeFWHM();
	// We return the threshold of the last iteration. This can be used by the caller as starting value for the next light-frame.
	return usedThreshold;
}


namespace
{
	//
	// The index files are memory mapped, which is costly enough that they are
	// opened once and kept for as long as the same directory is in use.
	//
	struct PlateSolveIndexes
	{
		QString directory;
		std::shared_ptr<const skyshot::index::Index> main;
		std::shared_ptr<const skyshot::index::Index> deep;	// Narrow fields
		std::shared_ptr<const skyshot::index::Index> wide;	// Wide fields
	};

	// Throws skyshot::Error if the files can't be opened
	PlateSolveIndexes plateSolveIndexes()
	{
		static std::mutex mutex;
		static PlateSolveIndexes cache;

		const std::scoped_lock lock{ mutex };
		const QString directory = DSS::PlateSolveDirectory::current();
		const fs::path path = fs::path{ directory.toStdU16String() } / "index";
		// Also reopen if a companion has been downloaded since they were opened
		if (cache.main == nullptr || cache.directory != directory ||
			(cache.deep == nullptr && skyshot::index::companion_deep_dir(path)) ||
			(cache.wide == nullptr && skyshot::index::companion_wide_dir(path)))
		{
			// As skyshot::Engine::open(), but we need the indexes themselves
			PlateSolveIndexes indexes;
			indexes.directory = directory;
			indexes.main = skyshot::index::Index::open(path);
			if (const auto deep = skyshot::index::companion_deep_dir(path))
				indexes.deep = skyshot::index::Index::open(*deep);
			if (const auto wide = skyshot::index::companion_wide_dir(path))
				indexes.wide = skyshot::index::Index::open(*wide);
			cache = std::move(indexes);
		}
		return cache;
	}

	// The last error reported, so that it isn't repeated for every frame
	std::mutex plateSolveErrorMutex;
	QString lastPlateSolveError;

#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wthread-safety-negative"
#endif
	void reportPlateSolveError(const QString& message, const DSSBase::Severity severity)
	{
		ZTRACE_RUNTIME("%s", message.toUtf8().constData());
		{
			const std::scoped_lock lock{ plateSolveErrorMutex };
			if (message == lastPlateSolveError)
				return;
			lastPlateSolveError = message;
		}
		// Not while locked: this may show a message box and wait for the user
		if (DSSBase::instance() != nullptr)
			DSSBase::instance()->reportError(message, "", severity);
	}
#ifdef __clang__
#pragma clang diagnostic pop
#endif

	//
	// Give the solver whatever the file says about where the telescope was
	// pointing and the image scale.  It uses this to decide where to look
	// first, but doesn't trust it.
	//
	// An existing WCS solution is the best source.  Otherwise the capture
	// software may have recorded OBJCTRA/OBJCTDEC (or RA/DEC) and the focal
	// length and pixel size (FOCALLEN, XPIXSZ).
	//
	// binning is the number of file pixels along each side of an image pixel.
	//
	std::optional<skyshot::SolveHint> plateSolveHint(const BitmapInfo& info, const double binning)
	{
		const auto fileWidth = static_cast<uint32_t>(info.m_lWidth);
		const auto fileHeight = static_cast<uint32_t>(info.m_lHeight);

		std::optional<skyshot::SolveHint> fromWcs;
		if (info.wcsInfo.ok)
		{
			const auto [ra, dec] = info.wcsInfo.pixelToWorld((fileWidth - 1) / 2.0, (fileHeight - 1) / 2.0);
			fromWcs.emplace();
			fromWcs->position = skyshot::Vec2{ ra < 0 ? ra + 360.0 : ra, dec };
			fromWcs->scale_arcsec = info.wcsInfo.pixelScale();
		}

		// The solver knows how to interpret the header keywords
		skyshot::FitsHeader header;
		for (const ExtraInfo& extra : info.m_ExtraInfo.m_vExtras)
		{
			QString value = extra.m_strValue.trimmed();
			if (value.size() >= 2 && value.startsWith(u'\'') && value.endsWith(u'\''))
				value = value.sliced(1, value.size() - 2).trimmed();
			header.emplace(extra.m_strName.toStdString(), value.toStdString());
		}

		auto hint = skyshot::SolveHint::merge(fromWcs, skyshot::hint_from_fits(header, fileWidth, fileHeight));
		if (hint && hint->scale_arcsec)
			*hint->scale_arcsec *= binning;
		return hint;
	}

	//
	// Convert the solver's solution to the WCSInfo that DSS uses, which can
	// only describe a TAN (gnomonic) projection without distortion terms.
	// The solver's solution may use another projection and model distortion,
	// so fit a TAN projection to it over a grid of points covering the image.
	// If that doesn't fit well (e.g. a very wide field) ok is left false, and
	// stacking will align the frame using its stars instead.
	//
	DSS::WCSInfo toWcsInfo(const skyshot::Wcs& solved, const uint32_t width, const uint32_t height, const double binning)
	{
		constexpr double MaxRmsPixels = 1.0;
		constexpr int GridSize = 11;
		constexpr double degToRad = std::numbers::pi / 180.0;

		const double centreX = (width - 1) / 2.0;
		const double centreY = (height - 1) / 2.0;
		const auto centre = solved.pixel_to_sky(centreX, centreY);
		const double ra0 = centre[0] * degToRad;
		const double dec0 = centre[1] * degToRad;

		struct Point { double x, y, ra, dec, xi, eta; };
		std::vector<Point> points;
		for (int j = 0; j < GridSize; ++j)
		{
			for (int i = 0; i < GridSize; ++i)
			{
				const double x = i * (width - 1.0) / (GridSize - 1);
				const double y = j * (height - 1.0) / (GridSize - 1);
				const auto sky = solved.pixel_to_sky(x, y);
				const double ra = sky[0] * degToRad;
				const double dec = sky[1] * degToRad;

				// Project onto the plane tangent to the sky at the centre
				const double d = std::sin(dec0) * std::sin(dec) + std::cos(dec0) * std::cos(dec) * std::cos(ra - ra0);
				if (!(d > 0))
					return {};
				const double xi = std::cos(dec) * std::sin(ra - ra0) / d / degToRad;
				const double eta = (std::cos(dec0) * std::sin(dec) - std::sin(dec0) * std::cos(dec) * std::cos(ra - ra0)) / d / degToRad;
				points.push_back({ x, y, sky[0], sky[1], xi, eta });
			}
		}

		//
		// Least squares fit of xi = a + b.u + c.v (and the same for eta) where
		// (u, v) is the offset from the centre.  The grid is symmetrical, so
		// the terms are independent of each other.
		//
		double uu = 0, vv = 0, a = 0, b = 0, c = 0, e = 0, f = 0, g = 0;
		for (const Point& p : points)
		{
			const double u = p.x - centreX;
			const double v = p.y - centreY;
			uu += u * u;
			vv += v * v;
			a += p.xi;
			b += u * p.xi;
			c += v * p.xi;
			e += p.eta;
			f += u * p.eta;
			g += v * p.eta;
		}
		a /= static_cast<double>(points.size());
		e /= static_cast<double>(points.size());
		b /= uu;
		c /= vv;
		f /= uu;
		g /= vv;
		const double determinant = b * g - c * f;
		if (!std::isfinite(determinant) || determinant == 0.0)
			return {};

		DSS::WCSInfo result;
		result.crval1 = centre[0];
		result.crval2 = centre[1];
		result.cd11 = b;
		result.cd12 = c;
		result.cd21 = f;
		result.cd22 = g;
		// The reference pixel is where xi and eta are zero
		result.crpix1 = centreX - (g * a - c * e) / determinant;
		result.crpix2 = centreY - (b * e - f * a) / determinant;
		result.matrixSource = DSS::WCSInfo::MatrixSource::CD;
		result.ok = true;

		double sumSquares = 0;
		for (const Point& p : points)
		{
			const auto pixel = result.worldToPixel(p.ra, p.dec);
			if (!pixel)
				return {};
			const auto [x, y] = *pixel;
			sumSquares += (x - p.x) * (x - p.x) + (y - p.y) * (y - p.y);
		}
		const double rms = std::sqrt(sumSquares / static_cast<double>(points.size()));
		ZTRACE_RUNTIME("TAN projection fitted to plate solve with rms error of %.3f pixels", rms);
		if (!(rms <= MaxRmsPixels))
			return {};

		//
		// WCSInfo describes the pixels of the image file, of which there are
		// binning along each side of a pixel of the image that was solved.
		//
		result.crpix1 = binning * result.crpix1 + (binning - 1) / 2.0;
		result.crpix2 = binning * result.crpix2 + (binning - 1) / 2.0;
		result.cd11 /= binning;
		result.cd12 /= binning;
		result.cd21 /= binning;
		result.cd22 /= binning;
		result.creator = QStringLiteral("DeepSkyStacker");

#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wnrvo"
#endif

		return result;

#ifdef __clang__
#pragma clang diagnostic pop
#endif

	}

	//
	// The solver only adds distortion terms if they make the fit at least 10 % better.  For a
	// small distortion that differs between the frames of the same telescope, some having none,
	// and then their positions differ by up to about a pixel.  So if there are enough stars fit
	// terms of the same order to all of them.
	//
	skyshot::Wcs fitDistortion(const skyshot::solve::Solution& solution)
	{
		constexpr uint32_t Order = 3;
		// The fit has 20 unknowns, and each star gives two values
		constexpr size_t MinimumNrMatches = 100;

		const skyshot::Wcs& solved = *solution.wcs;
		// For a wide field the solver always fits the distortion, with terms that may be better
		if (!skyshot::is_tan(solved.proj) || solved.local_grid || (solved.sip && solved.sip->order >= Order) || solution.matches.size() < MinimumNrMatches)
			return solved;

		skyshot::wcsfit::Pairs pairs;
		for (const auto& match : solution.matches)
			pairs.push_back({ match.x, match.y, match.ra, match.dec });
		const skyshot::Vec2 tangent = solved.pixel_to_sky(solved.crpix[0], solved.crpix[1]);
		auto fit = skyshot::wcsfit::robust_fit(pairs, solved.crpix, tangent, Order);
		if (!fit)
			return solved;

		ZTRACE_RUNTIME("Distortion fitted to %zu of %zu stars", static_cast<size_t>(std::ranges::count(fit->keep, true)), pairs.size());
		return std::move(fit->wcs);
	}

	//
	// As toWcsInfo(), but with distortion terms.  The errors of toWcsInfo() are nearly the
	// same for all the frames of one telescope, so they hardly matter when those are aligned
	// with each other.  For different telescopes they do, so the limits are much stricter.
	//
	DSS::WCSInfo toTanSip(const skyshot::Wcs& solved, const uint32_t width, const uint32_t height, const double binning)
	{
		constexpr DSS::TanSipLimits Limits{ .plainTan = 0.1, .good = 0.1, .maximum = 1.0 };

		// This is done for the pixels of the image file, of which there are binning along
		// each side of a pixel of the image that was solved
		const int fileWidth = static_cast<int>(std::lround(width * binning));
		const int fileHeight = static_cast<int>(std::lround(height * binning));
		return DSS::fitTanSip(fileWidth, fileHeight, [&solved, binning](const double x, const double y)
			{
				const double offset = (binning - 1.0) / 2.0;
				const auto sky = solved.pixel_to_sky((x - offset) / binning, (y - offset) / binning);
				return std::make_tuple(sky[0], sky[1]);
			}, Limits);
	}
}

#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wthread-safety-negative"
#endif
bool DSS::preparePlateSolving()
{
	// This is a new run, so report any problem again
	{
		const std::scoped_lock lock{ plateSolveErrorMutex };
		lastPlateSolveError.clear();
	}
#ifdef __clang__
#pragma clang diagnostic pop
#endif

	if (!Workspace{}.value("Register/PlateSolve", false).toBool())
		return true;

	try
	{
		plateSolveIndexes();
		return true;
	}
	catch (const std::exception& e)
	{
		reportPlateSolveError(QCoreApplication::translate("RegisterEngine",
			"Plate solving is selected, but the star index files in %1 can't be used:\n%2\n\n"
			"Use the register settings in DeepSkyStacker to download them, or to turn plate solving off.")
			.arg(QDir::toNativeSeparators(DSS::PlateSolveDirectory::current()), QString::fromUtf8(e.what())),
			DSSBase::Severity::Critical);
		return false;
	}
}

DSS::WCSInfo DSS::plateSolveImage(const int width, const int height, const std::function<double(int, int)>& luminance,
	const CBitmapExtraInfo& extraInfo, const fs::path& file, QPromise<void>* progress)
{
	ZFUNCTRACE_RUNTIME();

	// Longer than for a single frame: stacked images can be very large
	// (drizzle, mosaics) and this is only done once.
	constexpr double SolveDeadlineMs = 60'000.0;

	if (width <= 0 || height <= 0)
		return {};

	const QString fileName = QString::fromStdU16String(file.generic_u16string());

	PlateSolveIndexes indexes;
	try
	{
		indexes = plateSolveIndexes();
	}
	catch (const std::exception& e)
	{
		// Not an error: the user may never have set up plate solving
		ZTRACE_RUNTIME("Not plate solving %s, the index files can't be used: %s", fileName.toUtf8().constData(), e.what());
		return {};
	}

	// The first progress line, as the dialog hides the second if it has no range
	if (progress != nullptr)
		progress->setProgressRange(0, 0);

	DSS::WCSInfo result;
	try
	{
		skyshot::image_io::GrayImage grayImage{ static_cast<uint32_t>(width), static_cast<uint32_t>(height), {}, std::nullopt };
		skyshot::image_io::SourceInfo sourceInfo{ skyshot::image_io::SourceFormat::Other, 16, 0.0f, std::nullopt };
		grayImage.pixels.resize(static_cast<size_t>(width) * static_cast<size_t>(height));

		const int nrProcessors = Multitask::GetNrProcessors();
#pragma omp parallel for default(shared) schedule(static) if(nrProcessors > 1)
		for (int y = 0; y < height; ++y)
		{
			for (int x = 0; x < width; ++x)
				grayImage.pixels[static_cast<size_t>(y) * width + x] = static_cast<float>(luminance(x, y) * 256.0);
		}

		BitmapInfo info;
		info.m_lWidth = width;
		info.m_lHeight = height;
		info.m_ExtraInfo = extraInfo;
		sourceInfo.hint = plateSolveHint(info, 1.0);

		skyshot::solve::SolveConfig config;
		config.deadline_ms = SolveDeadlineMs;
		config.deep_index = indexes.deep;
		config.wide_index = indexes.wide;

		const auto solved = skyshot::pipeline::solve_gray(*indexes.main, grayImage, sourceInfo, config);
		const auto& solution = solved.solution;
		if (solution.status == "solved" && solution.wcs)
		{
			ZTRACE_RUNTIME("Plate solved %s: RA=%.6f Dec=%.6f scale=%.3f\"/pixel rotation=%.3f",
				fileName.toUtf8().constData(), solution.ra, solution.dec, solution.scale_arcsec, solution.rotation_deg);
			// The solver may use other projections and distortion models
			result = DSS::fitTanSip(width, height, [&wcs = *solution.wcs](const double x, const double y)
				{
					const auto sky = wcs.pixel_to_sky(x, y);
					return std::make_tuple(sky[0], sky[1]);
				});
		}
		else
			ZTRACE_RUNTIME("Plate solve of %s was not successful: %s", fileName.toUtf8().constData(), solution.status.c_str());
	}
	catch (const std::exception& e)
	{
		// The image must still be saved, so only warn
		reportPlateSolveError(QCoreApplication::translate("RegisterEngine", "Plate solving failed: %1")
			.arg(QString::fromUtf8(e.what())), DSSBase::Severity::Warning);
	}

	// Replace the plate solving message, the caller is about to save the image
	if (progress != nullptr)
		progress->setProgressRange(0, 0);

	return result;
}

//
// Measure the flux of the brightest of the candidates that can be relied on.  The image that
// was solved has binning pixels of the image file along each side of its pixels.
//
void LightFrameInfo::measureFluxStars(const CMemoryBitmap& bitmap, std::vector<const skyshot::Star*> candidates,
	const std::vector<skyshot::Star>& detected, const double binning)
{
	constexpr size_t MaxFluxStars = 300;
	// A star nearby is no problem if it has less than this part of the flux
	constexpr double NegligibleFlux = 0.01;

	std::ranges::sort(candidates, std::ranges::greater{}, [](const skyshot::Star* star) { return star->flux; });
	fluxStars.clear();
	for (const skyshot::Star* const star : candidates)
	{
		if (fluxStars.size() == MaxFluxStars)
			break;
		// The size of the circle that is measured, and some of the light of the other star
		const double separation = 3.0 * std::max(star->fwhm, 2.0);
		const bool isCrowded = std::ranges::any_of(detected, [star, separation](const skyshot::Star& other)
			{
				return std::addressof(other) != star && other.flux > NegligibleFlux * star->flux &&
					std::hypot(other.x - star->x, other.y - star->y) < separation;
			});
		if (isCrowded || star->saturated)
			continue;

		const auto measured = DSS::measureStarFlux(bitmap, star->x, star->y, star->fwhm);
		if (!measured || measured->saturated || !std::ranges::all_of(measured->flux, [](const double flux) { return flux > 0.0; }))
			continue;

		// For the area of the pixels of the image file, as is the image scale
		const double offset = (binning - 1.0) / 2.0;
		DSS::FluxStar result{ binning * star->x + offset, binning * star->y + offset };
		std::ranges::transform(measured->flux, result.flux.begin(), [binning](const double flux) { return flux * binning * binning; });
		fluxStars.push_back(result);
	}
	ZTRACE_RUNTIME("Measured the flux of %zu stars of %zu", fluxStars.size(), candidates.size());
}

//
// Register the picture by plate solving it.  The stars recorded are the
// brightest of those that the solver identified in its catalogue, so noise,
// hot pixels, satellite trails and the like are left out.  Their positions and
// brightness are as measured in this image.
//
// bitmap is the image itself, to measure the brightness of the stars in each
// colour, and grayImage its luminance in the range [0, 65536).  If the image can't
// be solved no stars are recorded.
//
void LightFrameInfo::PlateSolvePicture(const CMemoryBitmap& bitmap, const skyshot::image_io::GrayImage& grayImage, skyshot::image_io::SourceInfo& sourceInfo)
{
	ZFUNCTRACE_RUNTIME();

	// The time allowed to solve one image
	constexpr double SolveDeadlineMs = 15'000.0;

	m_vStars.clear();
	this->quality = 0;
	m_fFWHM = 0;
	this->usedDetectionThreshold = 0;

	const QString fileName = QString::fromStdU16String(filePath.generic_u16string());

	if (m_pProgress != nullptr)
		m_pProgress->setProgressRange(0, 0);

	// In super-pixel mode the image is half the size of that in the file
	BitmapInfo info;
	const bool haveInfo = GetPictureInfo(filePath, info) && info.m_lWidth > 0 && info.m_lHeight > 0;
	const double binning = haveInfo && grayImage.width != 0
		? std::max(1.0, std::round(static_cast<double>(info.m_lWidth) / grayImage.width))
		: 1.0;

	skyshot::pipeline::PipelineResult result;
	try
	{
		const PlateSolveIndexes indexes = plateSolveIndexes();

		skyshot::solve::SolveConfig config;
		config.keep_matches = true;			// We want the identified stars
		config.deadline_ms = SolveDeadlineMs;
		config.deep_index = indexes.deep;
		config.wide_index = indexes.wide;

		if (haveInfo)
			sourceInfo.hint = plateSolveHint(info, binning);
		if (sourceInfo.hint)
		{
			const auto& hint = *sourceInfo.hint;
			ZTRACE_RUNTIME("Plate solve hint: RA=%.4f Dec=%.4f scale=%.3f\"/pixel (-999 = not known)",
				hint.position ? (*hint.position)[0] : -999.0, hint.position ? (*hint.position)[1] : -999.0,
				hint.scale_arcsec.value_or(-999.0));
		}

		result = skyshot::pipeline::solve_gray(*indexes.main, grayImage, sourceInfo, config);
		// Not set if there was an error, as it might work the next time
		plateSolveTried = true;
	}
	catch (const std::exception& e)
	{
		reportPlateSolveError(QCoreApplication::translate("RegisterEngine", "Plate solving failed: %1")
			.arg(QString::fromUtf8(e.what())), DSSBase::Severity::Warning);
	}


	const auto& solution = result.solution;
	if (solution.status != "solved" || !result.stars)
	{
		ZTRACE_RUNTIME("Plate solve of %s was not successful: %s", fileName.toUtf8().constData(), solution.status.c_str());
		return;
	}

	ZTRACE_RUNTIME("Plate solved %s: RA=%.6f Dec=%.6f scale=%.3f\"/pixel rotation=%.3f matched stars=%zu rms=%.3f",
		fileName.toUtf8().constData(), solution.ra, solution.dec, solution.scale_arcsec, solution.rotation_deg,
		solution.matches.size(), solution.rms_px);

	// Record the solution so that stacking can compute offsets from it
	if (solution.wcs)
	{
		solvedWCS = toWcsInfo(*solution.wcs, grayImage.width, grayImage.height, binning);
		solvedSip = toTanSip(fitDistortion(solution), grayImage.width, grayImage.height, binning);
		distortionMeasured = true;
	}

	//
	// A match gives the position of a star and its place in the sky.  The
	// measurements of its brightness and shape are in the list of detected
	// stars, so find the detection at that position.
	//
	std::vector<const skyshot::Star*> detected;
	detected.reserve(result.stars->stars.size());
	for (const auto& star : result.stars->stars)
		detected.push_back(&star);
	std::ranges::sort(detected, {}, [](const skyshot::Star* star) { return star->x; });

	const int width = static_cast<int>(grayImage.width);
	const int height = static_cast<int>(grayImage.height);
	const double background = m_fBackground;	// [0, 1)
	STARSET stars;								// Ordered by position, no duplicates
	std::vector<const skyshot::Star*> identified;

	for (const auto& match : solution.matches)
	{
		constexpr double Tolerance = 1.5;		// pixels
		const skyshot::Star* found = nullptr;
		double nearest = Tolerance;
		for (auto it = std::ranges::lower_bound(detected, match.x - Tolerance, {}, [](const skyshot::Star* star) { return star->x; });
			it != detected.end() && (*it)->x <= match.x + Tolerance; ++it)
		{
			const double distance = std::hypot((*it)->x - match.x, (*it)->y - match.y);
			if (distance <= nearest)
			{
				nearest = distance;
				found = *it;
			}
		}
		if (found == nullptr)
			continue;
		identified.push_back(found);

		const int x = std::clamp(static_cast<int>(std::lround(found->x)), 0, width - 1);
		const int y = std::clamp(static_cast<int>(std::lround(found->y)), 0, height - 1);

		CStar star{ found->x, found->y };

		// As for normal detection: the value of the pixel at the star, [0, 1)
		star.m_fIntensity = grayImage.pixels[static_cast<size_t>(y) * width + x] / 65536.0;

		// m_fMeanRadius * RadiusFactor is taken to be the FWHM
		star.m_fMeanRadius = found->fwhm / RadiusFactor;

		//
		// elongation is the ratio of the major to the minor axis
		//
		const double elongation = std::max(1.0, found->elongation);
		const double semiMajor = star.m_fMeanRadius * std::sqrt(elongation);
		const double semiMinor = star.m_fMeanRadius / std::sqrt(elongation);
		star.m_fLargeMajorAxis = star.m_fSmallMajorAxis = semiMajor;
		star.m_fLargeMinorAxis = star.m_fSmallMinorAxis = semiMinor;
		star.m_fMajorAxisAngle = found->pa;
		star.eccentricity = std::sqrt(1.0 - 1.0 / (elongation * elongation));

		//
		// The same measure as for normal detection: brightness above the
		// background (on a scale of 256) divided by how far from round it is
		//
		star.m_fCircularity = 256.0 * (star.m_fIntensity - background) / (0.1 + (semiMajor - semiMinor));
		star.m_fPercentage = 1.0;

		const int size = static_cast<int>(std::ceil(2.0 * star.m_fMeanRadius));
		star.m_rcStar = DSSRect{ std::max(x - size, 0), std::max(y - size, 0),
			std::min(x + size, width - 1), std::min(y + size, height - 1) };

		// Stars that couldn't be reloaded from the .info.txt file are no use
		if (!star.IsValid())
			continue;
		if (m_bComet && star.IsInRadius(m_fXComet, m_fYComet))
			continue;

		stars.insert(std::move(star));
	}

	//
	// The solver can identify a very large number of stars, so only keep the
	// brightest ones, still ordered by position.
	//
	m_vStars.resize(std::min(stars.size(), MaxNumberOfConsideredStars));
	std::ranges::partial_sort_copy(stars, m_vStars, CompareStarLuminancy);
	std::ranges::sort(m_vStars);

	measureFluxStars(bitmap, std::move(identified), result.stars->stars, binning);

	this->quality = ComputeScore(m_vStars);
	ComputeFWHM();
}


class CComputeLuminanceTask
{
public:
	CGrayBitmap* m_pGrayBitmap;
	const CMemoryBitmap* m_pBitmap;
	QPromise<void>* m_pProgress;

public:
	CComputeLuminanceTask(const CMemoryBitmap* pBm, CGrayBitmap* pGb, QPromise<void>* pPrg) :
		m_pGrayBitmap{ pGb },
		m_pBitmap{ pBm },
		m_pProgress{ pPrg }
	{}

	~CComputeLuminanceTask() = default;
	void process();
private:
	void processNonAvx(const int lineStart, const int lineEnd);
};



void CComputeLuminanceTask::process()
{
	const int nrProcessors = Multitask::GetNrProcessors();
	const int height = m_pBitmap->Height();
	int progress = 0;
	constexpr int lineBlockSize = 20;

	AvxLuminance avxLuminance{ *m_pBitmap, *m_pGrayBitmap };

#pragma omp parallel for schedule(static, 5) default(shared) firstprivate(avxLuminance) if(nrProcessors > 1)
	for (int row = 0; row < height; row += lineBlockSize)
	{
		if (omp_get_thread_num() == 0 && m_pProgress != nullptr)
			m_pProgress->setProgressValue(progress += nrProcessors * lineBlockSize);

		const int endRow = std::min(row + lineBlockSize, height);
		if (avxLuminance.computeLuminanceBitmap(row, endRow) != 0)
		{
			processNonAvx(row, endRow);
		}
	}
}

void CComputeLuminanceTask::processNonAvx(const int lineStart, const int lineEnd)
{
	const int width = m_pBitmap->Width();
	for (int row = lineStart; row < lineEnd; ++row)
	{
		for (int col = 0; col < width; ++col)
		{
			COLORREF16 crColor;
			m_pBitmap->GetPixel16(col, row, crColor);
			m_pGrayBitmap->SetPixel(col, row, GetLuminance(crColor));
		}
	}
}


std::shared_ptr<const CGrayBitmap> LightFrameInfo::ComputeLuminanceBitmap(CMemoryBitmap* pBitmap)
{
	ZFUNCTRACE_RUNTIME();

	m_lWidth = pBitmap->Width();
	m_lHeight = pBitmap->Height();

	if (m_bRemoveHotPixels)
		pBitmap->RemoveHotPixels(m_pProgress);

	// Try to find star by studying the variation of luminosity
	if (m_pProgress != nullptr)
	{
		const QString strText(QCoreApplication::translate("RegisterEngine", "Computing luminances %1", "IDS_COMPUTINGLUMINANCE")
			.arg(QString::fromStdU16String(filePath.generic_u16string())));
		m_pProgress->setProgressRange(0, m_lHeight);
		startProgressText(m_pProgress, strText);
	}

	std::shared_ptr<CGrayBitmap> pGrayBitmap = std::make_shared<CGrayBitmap>();
	ZTRACE_RUNTIME("Creating Gray memory bitmap %p (luminance)", pGrayBitmap.get());
	pGrayBitmap->Init(pBitmap->Width(), pBitmap->Height());

	CComputeLuminanceTask{ pBitmap, pGrayBitmap.get(), m_pProgress }.process();

	return pGrayBitmap;
}

// Returns the bitmap unchanged if the median filter isn't selected
std::shared_ptr<const CGrayBitmap> LightFrameInfo::applyMedianFilter(std::shared_ptr<const CGrayBitmap> bitmap) const
{
	if (!m_bApplyMedianFilter || !static_cast<bool>(bitmap))
		return bitmap;

	std::shared_ptr<const CGrayBitmap> filtered = std::dynamic_pointer_cast<const CGrayBitmap>(CMedianImageFilter{}.ApplyFilter(bitmap.get(), m_pProgress));
	if (!static_cast<bool>(filtered))
		throw std::runtime_error("applyMedianFilter: Median Image Filter did not return a GrayBitmap.");
	return filtered;
}

//
// MT, August 2024
// New option for registering light-frames: auto-threshold (in the GUI it's called "Use automatic threshold"). 
// If enabled, the user does not any more have to set a proper threshold in the GUI (using the slider), rather a good threshold is found by a search algorithm. 
// The algorithm is implemented in the member function 
//   double LightFrameInfo::RegisterPicture(const CGrayBitmap& Bitmap, double threshold, const size_t numberOfWantedStars, const bool optimizeThreshold);
// It uses the parameter 'threshold' as starting value to check, if at least 'numberOfWantedStars' are found after the first iteration. If less, 
// the threshold will be lowered and a new registering-round is done. 
// This is repeated, until the number of found stars is >= 'numberOfWantedStars'.
// The threshold can be lowered down to 0.07% (heuristically found - e.g. for very dark, short-time exposed images). 
// 
// In a series of light-frames, the first (bitmapIndex == 0) will be used to find this optimal threshold, which will be returned by the function. 
// This threshold will be used for all other images as starting threshold (the starting threshold for the first image is set to 65%).
// The parameter 'numberOfWantedStars' is set to 50 for the first image, and 30 for the others. This makes it highly probable, that all images 
// will be registered with the same (or a similar) threshold. 
// These target number of wanted stars might change in the future.
// Only if a really bad (dark or blurred) image is in the sequence, this "optimum" threshold will be lowered further down to find at least 
// the 30 wanted stars. 
// 
// bitmapIndex == 0 -> first image of a series of images.
// bitmapIndex < 0  -> the only image to register.
// In both cases, the search algorithm is started with the default values of threshold=65%, numberOfWantedStars=50.
//
// Note: Consistent results for auto-threshold registration are only guarateed if this function is called in the correct order of the lightframes. 
// This is, because the threshold used in the previous run influences the current run. 
// 
// The auto-threshold algorithm will be used if m_fMinLuminancy == 0 (read from the QSettings, which was set if the user ticked the checkbox in the GUI).
//
// David Partridge, December 2026
// 
// Add a new setting to the GUI that requests that the image be plate-solved to extract the star positions and magnitudes.
// 
// This will be used instead of the original star detection code in RegisterPicture, and will be used to register the image.
// If the image can't be solved, its stars are found by the original star detection code after all.
// 
void LightFrameInfo::RegisterPicture(CMemoryBitmap* pBitmap, const int bitmapIndex)
{
	ZFUNCTRACE_RUNTIME();

	constexpr double ThresholdStartingValue = 0.65;

	const bool thresholdOptimization = this->m_fMinLuminancy == 0;
	static double previousThreshold = ThresholdStartingValue;
	// Use minLuminancy IF auto-threshold NOT selected, ELSE: 65% for first image OR previousThreshold for the others.
	const double threshold = thresholdOptimization ? (bitmapIndex <= 0 ? ThresholdStartingValue : previousThreshold) : this->m_fMinLuminancy;
	// If auto-threshold: Try to find 80 stars in first image, then relax criterion to 65. This should make found thresholds as equal as possible.
	// Changed on Oct-28-2025.
	const size_t numberWantedStars = bitmapIndex <= 0 ? 80 : 65;

	const bool plateSolve = Workspace{}.value("Register/PlateSolve", false).toBool();

	solvedWCS = {};
	solvedSip = {};
	fluxStars.clear();
	distortionMeasured = false;
	plateSolveTried = false;

	BitmapInfo pictureInfo;
	const bool isRaw = GetPictureInfo(filePath, pictureInfo) && pictureInfo.m_strFileType == "RAW";
	whiteBalance = isRaw ? rawWhiteBalanceSetting() : QString{};
	imageAdjustment = imageAdjustmentSetting();

	// The median filter is for star detection, so isn't used when plate solving
	std::shared_ptr<const CGrayBitmap> pGrayBitmap = ComputeLuminanceBitmap(pBitmap);
	if (!plateSolve)
		pGrayBitmap = applyMedianFilter(std::move(pGrayBitmap));

	if (static_cast<bool>(pGrayBitmap))
	{
		if (plateSolve)
		{
			//
			// Convert our internal bitmap to a format that can be used by the plate-solve code.
			//
			skyshot::image_io::GrayImage grayImage{ static_cast<uint32_t>(pGrayBitmap->Width()), static_cast<uint32_t>(pGrayBitmap->Height()),{ }, std::nullopt };
			skyshot::image_io::SourceInfo sourceInfo{ skyshot::image_io::SourceFormat::Other, 16, 0.0f, std::nullopt };

			size_t imageSize = static_cast<size_t>(pGrayBitmap->Width()) * static_cast<size_t>(pGrayBitmap->Height());
			grayImage.pixels.resize(imageSize);
			auto multiplier = pGrayBitmap->GetMultiplier();
			for (size_t i = 0; i < imageSize; ++i)
			{
				grayImage.pixels[i] = static_cast<float>(pGrayBitmap->m_vPixels[i]*multiplier);
			}

			ZTRACE_RUNTIME("Registering file # %d with plate-solve", bitmapIndex);

			m_fBackground = ComputeMedianValue(*pGrayBitmap);
			m_SkyBackground.m_fLight = m_fBackground;

			PlateSolvePicture(*pBitmap, grayImage, sourceInfo);
			chooseWcs();	// Whether or not it was solved

			//
			// If it wasn't solved there are no stars, so detect them as if plate
			// solving was turned off.  Then the frames can be aligned by matching
			// their stars instead.
			//
			// previousThreshold is neither used nor changed: the frames before this
			// one were probably solved, so it may be from an unrelated image.
			//
			if (m_vStars.empty())
			{
				ZTRACE_RUNTIME("File # %d wasn't plate solved, so detecting its stars instead", bitmapIndex);
				pGrayBitmap = applyMedianFilter(std::move(pGrayBitmap));
				this->usedDetectionThreshold = RegisterPicture(*pGrayBitmap,
					thresholdOptimization ? ThresholdStartingValue : threshold, numberWantedStars, thresholdOptimization);
			}

			//
			// If the computed quality is 0, it means that no stars were found. In that case, we set the quality to a very low value
			// (0.01) to indicate that the registration was unsuccessful.
			//
			if (0.0 == quality) quality = 0.01f;

			ZTRACE_RUNTIME("Finished registering file # %d. Found %zu stars; Quality=%f",
				bitmapIndex, m_vStars.size(), this->quality);
		}
		else
		{
			const double usedThres = RegisterPicture(*pGrayBitmap, threshold, numberWantedStars, thresholdOptimization);
			// Save the optimum threshold in this member-variable, will be written to the .info.txt files.
			this->usedDetectionThreshold = usedThres;
			// IF auto-threshold: Take the threshold of the first lightframe (bitmapIndex == 0) as starting value for the following lightframes.
			previousThreshold = bitmapIndex == 0 ? usedThres : previousThreshold;

			//
			// If the computed quality is 0, it means that no stars were found. In that case, we set the quality to a very low value
			// (0.01) to indicate that the registration was unsuccessful.
			//
			if (0.0 == quality) quality = 0.01f;

			ZTRACE_RUNTIME("Finished registering file # %d. Final threshold = %f; Found %zu stars; Quality=%f",
				bitmapIndex, usedThres, m_vStars.size(), this->quality);
		}
	}
}

bool LightFrameInfo::ComputeStarShifts(CMemoryBitmap* pBitmap, CStar& star, double& fRedXShift, double& fRedYShift, double& fBlueXShift, double& fBlueYShift)
{
	// Compute star center for blue and red
	double fSumRedX = 0;
	double fSumRedY = 0;
	double fNrValuesRedX = 0;
	double fNrValuesRedY = 0;
	double fAverageRedX = 0;
	double fAverageRedY = 0;
	double fSumBlueX = 0;
	double fSumBlueY = 0;
	double fNrValuesBlueX = 0;
	double fNrValuesBlueY = 0;
	double fAverageBlueX = 0;
	double fAverageBlueY = 0;

	int lNrBlueLines = 0;
	int lNrRedLines = 0;

	for (int j = star.m_rcStar.top; j <= star.m_rcStar.bottom; j++)
	{
		fSumRedX = 0;
		fNrValuesRedX = 0;
		fSumBlueX = 0;
		fNrValuesBlueX = 0;
		for (int i = star.m_rcStar.left; i <= star.m_rcStar.right; i++)
		{
			double fRed, fGreen, fBlue;

			pBitmap->GetPixel(i, j, fRed, fGreen, fBlue);
			fSumRedX += fRed * i;
			fNrValuesRedX += fRed;
			fSumBlueX += fBlue * i;
			fNrValuesBlueX += fBlue;
		}
		if (0. != fNrValuesRedX)
		{
			fAverageRedX += fSumRedX / fNrValuesRedX;
			lNrRedLines++;
		}
		if (0. != fNrValuesBlueX)
		{
			fAverageBlueX += fSumBlueX / fNrValuesBlueX;
			lNrBlueLines++;
		}
	}
	if (lNrRedLines)
		fAverageRedX /= static_cast<double>(lNrRedLines);
	if (lNrBlueLines)
		fAverageBlueX /= static_cast<double>(lNrBlueLines);

	int lNrRedColumns = 0;
	int lNrBlueColumns = 0;
	for (int j = star.m_rcStar.left; j <= star.m_rcStar.right; j++)
	{
		fSumRedY = 0;
		fNrValuesRedY = 0;
		fSumBlueY = 0;
		fNrValuesBlueY = 0;
		for (int i = star.m_rcStar.top; i <= star.m_rcStar.bottom; i++)
		{
			double fRed, fGreen, fBlue;

			pBitmap->GetPixel(j, i, fRed, fGreen, fBlue);
			fSumRedY += fRed * i;
			fNrValuesRedY += fRed;
			fSumBlueY += fBlue * i;
			fNrValuesBlueY += fBlue;
		}
		if (0. != fNrValuesRedY)
		{
			fAverageRedY += fSumRedY / fNrValuesRedY;
			lNrRedColumns++;
		}
		if (0. != fNrValuesBlueY)
		{
			fAverageBlueY += fSumBlueY / fNrValuesBlueY;
			lNrBlueColumns++;
		}
	}
	if (lNrRedColumns)
		fAverageRedY /= static_cast<double>(lNrRedColumns);
	if (lNrBlueColumns)
		fAverageBlueY /= static_cast<double>(lNrBlueColumns);

	fRedXShift = fAverageRedX - star.m_fX;
	fRedYShift = fAverageRedY - star.m_fY;
	fBlueXShift = fAverageBlueX - star.m_fX;
	fBlueYShift = fAverageBlueY - star.m_fY;

	return (lNrRedColumns != 0) && (lNrRedLines != 0) && (lNrBlueLines != 0) && (lNrBlueColumns != 0);
}


//
// Public function to run a test registering of a light-frame using the path to the file.
// Used in: RegisterSettings::on_computeDetectedStars_clicked().
//
void LightFrameInfo::RegisterPicture(const fs::path& bitmap, double fMinLuminancy, bool bRemoveHotPixels, bool bApplyMedianFilter, QPromise<void>* pProgress)
{
	ZFUNCTRACE_RUNTIME();
	Reset();
	filePath = bitmap;
	m_fMinLuminancy		= fMinLuminancy;
	m_fBackground		= 0.0;
	m_bRemoveHotPixels  = bRemoveHotPixels;
	m_bApplyMedianFilter= bApplyMedianFilter ? true : false;
	m_pProgress			= pProgress;

	BitmapInfo			bmpInfo;
	bool				bLoaded;

	if (GetPictureInfo(filePath, bmpInfo) && bmpInfo.CanLoad())
	{
		QString strText;
		QString	strDescription;

		bmpInfo.GetDescription(strDescription);

		if (bmpInfo.m_lNrChannels == 3)
			strText = QCoreApplication::translate("RegisterEngine", "Loading %1 bit/ch %2 picture\n%3", "IDS_LOADRGBPICTURE").arg(bmpInfo.m_lBitsPerChannel)
			.arg(strDescription)
			.arg(QString::fromStdU16String(filePath.generic_u16string()));
		else
			strText = QCoreApplication::translate("RegisterEngine", "Loading %1 bits gray %2 picture\n%3", "IDS_LOADGRAYPICTURE").arg(bmpInfo.m_lBitsPerChannel)
			.arg(strDescription)
			.arg(QString::fromStdU16String(filePath.generic_u16string()));

		if (m_pProgress != nullptr)
			m_pProgress->setProgressRange(0, 0);

		std::shared_ptr<CMemoryBitmap> pBitmap;
		std::shared_ptr<QImage> pQImage;
		bLoaded = ::FetchPicture(filePath, pBitmap, m_pProgress, pQImage);


		if (bLoaded)
		{

			//
			// Apply image scaling here.
			// 
			ZTRACE_RUNTIME("Apply image adjustment");
			Workspace workspace{};

			auto greenFactor = workspace.value("RawDDP/Brightness", 1.0).toDouble();
			auto redFactor = greenFactor * workspace.value("RawDDP/RedScale", 1.0).toDouble();
			auto blueFactor = greenFactor * workspace.value("RawDDP/BlueScale", 1.0).toDouble();
			ZTRACE_RUNTIME("Image adjustment factors: R=%f, G=%f, B=%f", redFactor, greenFactor, blueFactor);


			if (1.0 != redFactor || 1.0 != greenFactor || 1.0 != blueFactor)
			{
				CMemoryBitmap* rawPtr = pBitmap.get();
				CGrayBitmap* pGrayBitmap = dynamic_cast<CGrayBitmap*>(rawPtr);
				C8BitGrayBitmap* p8BitGrayBitmap = dynamic_cast<C8BitGrayBitmap*>(rawPtr);
				C16BitGrayBitmap* p16BitGrayBitmap = dynamic_cast<C16BitGrayBitmap*>(rawPtr);
				C32BitGrayBitmap* p32BitGrayBitmap = dynamic_cast<C32BitGrayBitmap*>(rawPtr);
				C32BitFloatGrayBitmap* p32BitFloatGrayBitmap = dynamic_cast<C32BitFloatGrayBitmap*>(rawPtr);

				C24BitColorBitmap* p24BitColorBitmap = dynamic_cast<C24BitColorBitmap*>(rawPtr);
				C48BitColorBitmap* p48BitColorBitmap = dynamic_cast<C48BitColorBitmap*>(rawPtr);
				C96BitColorBitmap* p96BitColorBitmap = dynamic_cast<C96BitColorBitmap*>(rawPtr);
				C96BitFloatColorBitmap* p96BitFloatColorBitmap = dynamic_cast<C96BitFloatColorBitmap*>(rawPtr);

				if (nullptr != pGrayBitmap)
					pGrayBitmap->applyImageScaling(greenFactor);
				else if (nullptr != p8BitGrayBitmap)
					p8BitGrayBitmap->applyImageScaling(greenFactor);
				else if (nullptr != p16BitGrayBitmap)
					p16BitGrayBitmap->applyImageScaling(greenFactor);
				else if (nullptr != p32BitGrayBitmap)
					p32BitGrayBitmap->applyImageScaling(greenFactor);
				else if (nullptr != p32BitFloatGrayBitmap)
					p32BitFloatGrayBitmap->applyImageScaling(greenFactor);
				else if (nullptr != p24BitColorBitmap)
					p24BitColorBitmap->applyImageScaling(redFactor, greenFactor, blueFactor);
				else if (nullptr != p48BitColorBitmap)
					p48BitColorBitmap->applyImageScaling(redFactor, greenFactor, blueFactor);
				else if (nullptr != p96BitColorBitmap)
					p96BitColorBitmap->applyImageScaling(redFactor, greenFactor, blueFactor);
				else if (nullptr != p96BitFloatColorBitmap)
					p96BitFloatColorBitmap->applyImageScaling(redFactor, greenFactor, blueFactor);
			}

			RegisterPicture(pBitmap.get(), -1); // -1 means, we do NOT register a series of frames.
//			ComputeRedBlueShifting(pBitmap);
		}
	}

	m_pProgress = nullptr;
}

/* ------------------------------------------------------------------- */

bool LightFrameInfo::ReadInfoFileName()
{
	const bool result = LoadRegisteringInfo(infoFile);
	chooseWcs();
	return result;
};

/* ------------------------------------------------------------------- */

void LightFrameInfo::SaveRegisteringInfo()
{
	m_bInfoOk = RegisteredFrame::SaveRegisteringInfo(infoFile);
};

/* ------------------------------------------------------------------- */

void LightFrameInfo::SetBitmap(fs::path path/*, bool bProcessIfNecessary, bool bForceRegister*/)
{
	Reset();
	m_bInfoOk = false;
	filePath = path;

	infoFile = path.replace_extension("info.txt");

	ReadInfoFileName();
	//if (bForceRegister || (!ReadInfoFileName() && bProcessIfNecessary))
	//{
	//	RegisterPicture();
	//	SaveRegisteringInfo();
	//}
}

/* ------------------------------------------------------------------- */

CRegisterEngine::CRegisterEngine()
{
	m_bSaveCalibrated = CAllStackingTasks::GetSaveCalibrated();
	m_IntermediateFileFormat = CAllStackingTasks::GetIntermediateFileFormat();
	m_bSaveCalibratedDebayered = CAllStackingTasks::GetSaveCalibratedDebayered();
}

bool CRegisterEngine::SaveCalibratedLightFrame(const LightFrameInfo& lfi, std::shared_ptr<CMemoryBitmap> pBitmap, QPromise<void>* pProgress, QString& strCalibratedFile)
{
	bool bResult = false;

	if (!lfi.filePath.empty() && static_cast<bool>(pBitmap))
	{
		const QFileInfo fileInfo(lfi.filePath);
		const QString strPath(fileInfo.path() + QDir::separator());
		const QString strBaseName(fileInfo.completeBaseName());

		if (m_IntermediateFileFormat == IFF_TIFF)
		{
			strCalibratedFile = strPath + strBaseName + ".cal.tif";
		}
		else
		{
			strCalibratedFile = strPath + strBaseName + ".cal.fits";
		}
		strCalibratedFile = QDir::toNativeSeparators(strCalibratedFile);

		std::shared_ptr<CMemoryBitmap> pOutBitmap;

		if (m_bSaveCalibratedDebayered)
		{
			// Debayer the image
			if (!DebayerPicture(pBitmap.get(), pOutBitmap, pProgress))
				pOutBitmap = pBitmap;
		}
		else
			pOutBitmap = pBitmap;

		// Check and remove super pixel settings
		CFATRANSFORMATION CFATransform = CFAT_NONE;
		CCFABitmapInfo* pCFABitmapInfo = dynamic_cast<CCFABitmapInfo*>(pOutBitmap.get());
		if (pCFABitmapInfo != nullptr)
		{
			CFATransform = pCFABitmapInfo->GetCFATransformation();
			if (CFATransform == CFAT_SUPERPIXEL)
				pCFABitmapInfo->UseBilinear(true);
		}

		if (pProgress)
		{
			const QString strText(QCoreApplication::translate("RegisterEngine", "Saving Calibrated image in %1", "IDS_SAVINGCALIBRATED").arg(strCalibratedFile));
			pProgress->setProgressRange(0, 0);
		}

		const QString description("Calibrated light frame");
		if (m_IntermediateFileFormat == IFF_TIFF)
			bResult = WriteTIFF(strCalibratedFile.toStdU16String().c_str(), pOutBitmap.get(), pProgress, description, lfi.m_lISOSpeed, lfi.m_lGain, lfi.m_fExposure, lfi.m_fAperture);
		else
			bResult = WriteFITS(strCalibratedFile.toStdU16String().c_str(), pOutBitmap.get(), pProgress, description, lfi.m_lISOSpeed, lfi.m_lGain, lfi.m_fExposure);

		if (CFATransform == CFAT_SUPERPIXEL)
			pCFABitmapInfo->UseSuperPixels(true);

	}

	return bResult;
}

//
// Register all light-frames of all the stacking tasks. 
// Will call lfInfo->RegisterPicture(pBitmap.get(), successfulRegisteredPictures++); for all light-frames.
//
bool CRegisterEngine::RegisterLightFrames(CAllStackingTasks& tasks, const QString& referenceFrame, bool bForce, DSS::ProgressBars* pProgress)
{
	ZFUNCTRACE_RUNTIME();
	using ReadReturnType = std::tuple<std::shared_ptr<CMemoryBitmap>, bool, std::unique_ptr<LightFrameInfo>, std::unique_ptr<BitmapInfo>>;
	using FutureType = std::future<ReadReturnType>;

	const auto ReadTask = [bForce](const FRAMEINFOVECTOR::const_pointer pBitmap, QPromise<void>* pTaskProgress) -> ReadReturnType
	{
		if (pBitmap == nullptr)
			return std::make_tuple(std::shared_ptr<CMemoryBitmap>{}, false, std::unique_ptr<LightFrameInfo>{}, std::unique_ptr<BitmapInfo>{});

		auto lfInfo = std::make_unique<LightFrameInfo>();
		lfInfo->SetBitmap(pBitmap->filePath);
		if (!bForce && !lfInfo->needsRegistering())
			return std::make_tuple(std::shared_ptr<CMemoryBitmap>{}, false, std::unique_ptr<LightFrameInfo>{}, std::unique_ptr<BitmapInfo>{});

		auto bmpInfo = std::make_unique<BitmapInfo>();
		if (!GetPictureInfo(lfInfo->filePath, *bmpInfo) || !bmpInfo->CanLoad())
			return std::make_tuple(std::shared_ptr<CMemoryBitmap>{}, false, std::unique_ptr<LightFrameInfo>{}, std::unique_ptr<BitmapInfo>{});

		std::shared_ptr<CMemoryBitmap> outputBitmap;
		std::shared_ptr<QImage> pQImage;
		bool success = ::FetchPicture(lfInfo->filePath, outputBitmap, pTaskProgress, pQImage);
		return std::make_tuple(std::move(outputBitmap), success, std::move(lfInfo), std::move(bmpInfo));
	};

	//
	// If plate solving is going to be needed, find out now whether it can be
	// done, rather than registering every frame with no stars.  Nothing is
	// checked if all the frames are already registered, so that they can still
	// be stacked.
	//
	const bool needsRegistering = std::ranges::any_of(tasks.m_vStacks, [bForce](const auto& stack)
	{
		return stack.m_pLightTask != nullptr &&
			std::ranges::any_of(stack.m_pLightTask->m_vBitmaps, [bForce](const CFrameInfo& frame)
			{
				if (bForce)
					return true;
				LightFrameInfo info;
				info.SetBitmap(frame.filePath);
				return info.needsRegistering();
			});
	});
	if (needsRegistering && !DSS::preparePlateSolving())
		return false;

	int nrTotalImages = 0;
	for (auto it = std::cbegin(tasks.m_vStacks); it != std::cend(tasks.m_vStacks); ++it)
	{
		nrTotalImages += it->m_pLightTask == nullptr ? 0 : static_cast<int>(it->m_pLightTask->m_vBitmaps.size());
	}

	const QString strText = QCoreApplication::translate("RegisterEngine", "Registering pictures", "IDS_REGISTERING");
	if (pProgress != nullptr)
		pProgress->beginMain(strText, nrTotalImages, true);

	if (!tasks.DoAllPreTasks(pProgress))
		return false;

	// Do it again in case pretasks change the progress.
	if (pProgress != nullptr)
		pProgress->beginMain(strText, nrTotalImages, true);
	//
	// This lambda does the actual registering of the light frame.
	//
	auto DoRegister = [pProgress, this, nrTotalImages, successfulRegisteredPictures = 0, refFrame = fs::path{}](
		ReadReturnType&& data, CMasterFrames& masterFrames, const CStackingInfo& stackingInfo, const int fileNumber, const bool isReferenceFrame) mutable
	{
		if (pProgress != nullptr)
		{
			const QString strText1 = QCoreApplication::translate("RegisterEngine", "Registering %1 of %2", "IDS_REGISTERINGPICTURE").arg(fileNumber).arg(nrTotalImages);
			pProgress->setMainProgress(successfulRegisteredPictures, strText1);
		}

		auto&& [pBitmap, success, lfInfo, bmpInfo] = std::move(data);
		if (!success)
			return false;

		if (isReferenceFrame)
			refFrame = lfInfo->filePath;
		else if (lfInfo->filePath == refFrame)
			return true; // Has already been registered.

		ZTRACE_RUNTIME("Register %s file # %d: %s", isReferenceFrame ? "REFERENCE" : "", successfulRegisteredPictures, lfInfo->filePath.generic_u8string().c_str());
		// Apply offset, dark and flat to lightframe
		masterFrames.ApplyAllMasters(pBitmap, nullptr, subBar(pProgress));

		//
		// Apply image scaling here.
		// 
		ZTRACE_RUNTIME("Apply image adjustment");
		Workspace workspace{};

		auto greenFactor = workspace.value("RawDDP/Brightness", 1.0).toDouble();
		auto redFactor = greenFactor * workspace.value("RawDDP/RedScale", 1.0).toDouble();
		auto blueFactor = greenFactor * workspace.value("RawDDP/BlueScale", 1.0).toDouble();
		ZTRACE_RUNTIME("Image adjustment factors: R=%f, G=%f, B=%f", redFactor, greenFactor, blueFactor);


		if (1.0 != redFactor || 1.0 != greenFactor || 1.0 != blueFactor)
		{
			CMemoryBitmap* rawPtr = pBitmap.get();
			CGrayBitmap* pGrayBitmap = dynamic_cast<CGrayBitmap*>(rawPtr);
			C8BitGrayBitmap* p8BitGrayBitmap = dynamic_cast<C8BitGrayBitmap*>(rawPtr);
			C16BitGrayBitmap* p16BitGrayBitmap = dynamic_cast<C16BitGrayBitmap*>(rawPtr);
			C32BitGrayBitmap* p32BitGrayBitmap = dynamic_cast<C32BitGrayBitmap*>(rawPtr);
			C32BitFloatGrayBitmap* p32BitFloatGrayBitmap = dynamic_cast<C32BitFloatGrayBitmap*>(rawPtr);

			C24BitColorBitmap* p24BitColorBitmap = dynamic_cast<C24BitColorBitmap*>(rawPtr);
			C48BitColorBitmap* p48BitColorBitmap = dynamic_cast<C48BitColorBitmap*>(rawPtr);
			C96BitColorBitmap* p96BitColorBitmap = dynamic_cast<C96BitColorBitmap*>(rawPtr);
			C96BitFloatColorBitmap* p96BitFloatColorBitmap = dynamic_cast<C96BitFloatColorBitmap*>(rawPtr);

			if (nullptr != pGrayBitmap)
				pGrayBitmap->applyImageScaling(greenFactor);
			else if (nullptr != p8BitGrayBitmap)
				p8BitGrayBitmap->applyImageScaling(greenFactor);
			else if (nullptr != p16BitGrayBitmap)
				p16BitGrayBitmap->applyImageScaling(greenFactor);
			else if (nullptr != p32BitGrayBitmap)
				p32BitGrayBitmap->applyImageScaling(greenFactor);
			else if (nullptr != p32BitFloatGrayBitmap)
				p32BitFloatGrayBitmap->applyImageScaling(greenFactor);
			else if (nullptr != p24BitColorBitmap)
				p24BitColorBitmap->applyImageScaling(redFactor, greenFactor, blueFactor);
			else if (nullptr != p48BitColorBitmap)
				p48BitColorBitmap->applyImageScaling(redFactor, greenFactor, blueFactor);
			else if (nullptr != p96BitColorBitmap)
				p96BitColorBitmap->applyImageScaling(redFactor, greenFactor, blueFactor);
			else if (nullptr != p96BitFloatColorBitmap)
				p96BitFloatColorBitmap->applyImageScaling(redFactor, greenFactor, blueFactor);
		}

		QString strCalibratedFile;
		if (m_bSaveCalibrated &&
			(stackingInfo.m_pDarkTask != nullptr || stackingInfo.m_pDarkFlatTask != nullptr || stackingInfo.m_pFlatTask != nullptr || stackingInfo.m_pOffsetTask != nullptr))
		{
			SaveCalibratedLightFrame(*lfInfo, pBitmap, subBar(pProgress), strCalibratedFile);
		}

		// Then register the light frame
		lfInfo->SetProgress(subBar(pProgress));
		lfInfo->RegisterPicture(pBitmap.get(), successfulRegisteredPictures++);
		lfInfo->SaveRegisteringInfo();

		if (!strCalibratedFile.isEmpty())
		{
			fs::path file{ strCalibratedFile.toStdU16String().c_str() };
			lfInfo->RegisteredFrame::SaveRegisteringInfo(file.replace_extension(".info.txt"));
		}


		return true;
	};

	//
	// With channel combination each stack has the lights of one filter, so the title says which.
	// Only the title is set, as the bar goes on through the lights of all the filters.
	//
	const std::vector<QString> filters = tasks.isChannelCombining() ? tasks.lightFilters() : std::vector<QString>{};
	const auto showFilter = [pProgress, &filters, &strText](const CStackingInfo& stack)
	{
		if (pProgress == nullptr || filters.empty())
			return;
		pProgress->setSubject(DSS::filterSubject(stack.m_pLightTask->m_filterName, filters));
		pProgress->setTitle(strText);
	};
	const auto removeFilter = qScopeGuard([pProgress] { if (pProgress != nullptr) pProgress->setSubject({}); });

	const BlackPointSetting blackPoint;
	bool bResult = true;
	//
	// Check if there is a reference frame set by the user.
	//
	for (auto it = std::cbegin(tasks.m_vStacks); it != std::cend(tasks.m_vStacks) && bResult; ++it)
	{
		if (it->m_pLightTask == nullptr)
			continue;
		for (const CFrameInfo& frame : it->m_pLightTask->m_vBitmaps)
		{
			if (referenceFrame.compare(frame.filePath.generic_u16string()) == 0)
			{
				showFilter(*it);
				blackPoint.set(*it);
				CMasterFrames masterFrames;
				masterFrames.LoadMasters(*it, subBar(pProgress));
				DoRegister(ReadTask(&frame, subBar(pProgress)), masterFrames, *it, 0, true); // true = this is the reference frame.
				bResult = false;
				break;
			}
		}
	}
	bResult = true;
	int numberSeenFiles = 0;
	for (auto it = std::cbegin(tasks.m_vStacks); it != std::cend(tasks.m_vStacks) && bResult; ++it)
	{
		if (it->m_pLightTask == nullptr || it->m_pLightTask->m_vBitmaps.empty())
			continue;

		showFilter(*it);
		blackPoint.set(*it);
		CMasterFrames MasterFrames;
		MasterFrames.LoadMasters(*it, subBar(pProgress));

		FRAMEINFOVECTOR::const_pointer pData = it->m_pLightTask->m_vBitmaps.data(); // m_vBitmaps is not empty!
		FutureType future = std::async(std::launch::deferred, ReadTask, pData, subBar(pProgress));

		int numberOfRegisteredLightframes = 0;
		for (size_t j = 0; j < it->m_pLightTask->m_vBitmaps.size() && bResult; ++j)
		{
			pData = (j + 1) < it->m_pLightTask->m_vBitmaps.size() ? pData + 1 : nullptr;
			ReadReturnType data = future.get();
			future = std::async(std::launch::async, ReadTask, pData, nullptr);

			if (DoRegister(std::move(data), MasterFrames, *it, 1+numberSeenFiles, false))
			{
				++numberOfRegisteredLightframes;
				++numberSeenFiles;
			}

			bResult = !pProgress->isCanceled();
		}

		//
		// If at least one lightframe has been registered, then remove ALL stackinfo.txt files 
		// from that folder. This avoids alignment issues, because the stackinfo-file might 
		// contain invalid (not matching new registration info) alignment (=offset) parameters.
		//
		ZTRACE_RUNTIME("Number of actually registered lightframes in this stack = %d", numberOfRegisteredLightframes);
		if (numberOfRegisteredLightframes > 0)
		{
			for (const CFrameInfo& bitmap : it->m_pLightTask->m_vBitmaps)
			{
				fs::path toRemove{ bitmap.filePath };
				toRemove.replace_extension("stackinfo.txt");
				if (fs::exists(toRemove))
				{
					ZTRACE_RUNTIME("Removing stackinfo-file %s", toRemove.generic_u8string().c_str());
					fs::remove(toRemove);
				}
			}
		}
	} // Loop over tasks.

	// Clear stuff
	tasks.ClearCache();

	return bResult;
}
