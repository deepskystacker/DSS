#include "pch.h"
#include <numbers>
#include "StackingEngine.h"

#include "MasterFrames.h"
#include "MatchingStars.h"
#include "MosaicAlign.h"
#include "MosaicSky.h"
#include "MixedStack.h"
#include "FrameCoverage.h"
#include "SkyResampler.h"
#include "MonoLuminance.h"
#include "BrightnessMatch.h"
#include "PixelTransform.h"
#include "EntropyInfo.h"
#include "TIFFUtil.h"
#include "FITSUtil.h"
#include "Multitask.h"
#include "histogram.h"
#include "Filters.h"
#include "CosmeticEngine.h"
#include "ChannelAlign.h"
#include "FrameInfoSupport.h"
#include "avx.h"
#include "avx_avg.h"
#include "ztrace.h"
#include "Workspace.h"
#include "MultiBitmap.h"
#include "ColorBitmap.h"
#include "ColorMultiBitmap.h"
#include "GreyMultiBitmap.h"
#include "AHDDemosaicing.h"
#include "BitmapIterator.h"
#include "wcsinfo.h"
#include "ChannelCombine.h"

#if !defined(__cpp_lib_atomic_ref)
#include <boost/atomic/atomic_ref.hpp>
	namespace STD_or_BOOST {
		using boost::atomic_ref;
	}
#else
	namespace STD_or_BOOST {
		using std::atomic_ref;
	}
#endif

void CLightFramesStackingInfo::SetReferenceFrame(const fs::path& path)
{
	ZFUNCTRACE_RUNTIME();
	ZTRACE_RUNTIME("Reference Frame: %s", path.generic_u8string().c_str());

	const QFileInfo fileInfo(path);

	referenceFrame = path;
	m_strStackingFileInfo = QDir::toNativeSeparators(QString("%1%2%3.stackinfo.txt").arg(fileInfo.path()).arg(QDir::separator()).arg(fileInfo.completeBaseName()));

	unsigned int dwAlignmentTransformation = 2;
	Workspace workspace;

	dwAlignmentTransformation = workspace.value("Stacking/AlignmentTransformation", 2U).toUInt();

	// Init from the file
	m_vLightFrameStackingInfo.clear();
	
	QFile file(m_strStackingFileInfo);
	if (!file.open(QIODevice::Text | QIODevice::ReadOnly | QIODeviceBase::Text))
		return;

	// Process line by line.
	QTextStream stream(&file);
	QString currentLine;

	bool			bEnd = false;
	static const int nMaxRead = 10000;

	currentLine = file.readLine(nMaxRead).simplified();
	if (currentLine.isEmpty())
	{
		bEnd = true;
	}
	else
	{
		bool bOK = false;
		int lSavedAlignmentTransformation = currentLine.toInt(&bOK);

		if (lSavedAlignmentTransformation != static_cast<int>(dwAlignmentTransformation))
			bEnd = true;
	}

	if (!bEnd)
	{
		currentLine = file.readLine(nMaxRead).simplified();
		if (currentLine.isEmpty())
		{
			bEnd = true;
		}
		else
		{
			const QString strStoredInfoFileName(currentLine);
			const QString strInfoFileName = GetInfoFileName(referenceFrame);
			if (strInfoFileName.compare(strStoredInfoFileName, Qt::CaseInsensitive))
				bEnd = true;
		}
	}

	while (!bEnd)
	{
		CLightFrameStackingInfo		lfsi;
		bool						bResult = true;

		currentLine = file.readLine(nMaxRead).simplified();
		if (currentLine.isEmpty())
		{
			bEnd = true;
		}
		else
		{
			lfsi.m_strInfoFileName = currentLine;
		}

		currentLine = file.readLine(nMaxRead).simplified();
		if (currentLine.isEmpty())
		{
			bEnd = true;
		}
		else
		{
			lfsi.file = currentLine.toStdU16String().c_str();
		}

		currentLine = file.readLine(nMaxRead).simplified();
		if (currentLine.isEmpty())
		{
			bEnd = true;
		}
		else
		{
			QString strParameters(currentLine);
			bResult = lfsi.m_BilinearParameters.FromText(strParameters);
		}

		if (!bEnd && bResult)
			m_vLightFrameStackingInfo.push_back(lfsi);
	};

	file.close();
	std::ranges::sort(m_vLightFrameStackingInfo);
}

/* ------------------------------------------------------------------- */

QString CLightFramesStackingInfo::GetInfoFileName(const fs::path& lightFrame) const
{
	//ZFUNCTRACE_RUNTIME();
	fs::path file{ lightFrame };
	file.replace_extension(".info.txt");
	QFileInfo info{ file };

	//
	// Get the file creation date/time if possible. If not get the last modified date/time
	//
	QDateTime birthTime{ info.birthTime() };
	if (!birthTime.isValid())
	{
		birthTime = info.lastModified();
	}

	//
	// File doesn't exist
	// 
	if (!birthTime.isValid())
	{
		return {};
	}
	else
	{
		return QString{ "%1 [%2]" }.arg(file.generic_u16string().c_str()).arg(birthTime.toString("yyyy/MM/dd hh:mm:ss"));
	}
}


void CLightFramesStackingInfo::AddLightFrame(const fs::path& szLightFrame, const CBilinearParameters & bp)
{
	ZFUNCTRACE_RUNTIME();

	CLightFrameStackingInfo lfsi{ szLightFrame };

	const auto it = std::ranges::lower_bound(m_vLightFrameStackingInfo, lfsi);
	if (it != std::ranges::end(m_vLightFrameStackingInfo) && it->file.compare(szLightFrame) == 0)
	{
		// There is already this light frame
		it->m_strInfoFileName = GetInfoFileName(szLightFrame);
		it->m_BilinearParameters = bp;
	}
	else
	{
		// New light frame
		lfsi.m_strInfoFileName = GetInfoFileName(szLightFrame);
		lfsi.m_BilinearParameters = bp;

		m_vLightFrameStackingInfo.push_back(std::move(lfsi));
		std::ranges::sort(m_vLightFrameStackingInfo);
	}
}


bool CLightFramesStackingInfo::GetParameters(const fs::path& szLightFrame, CBilinearParameters& bp) const
{
	// ZFUNCTRACE_RUNTIME();

	const auto it = std::ranges::lower_bound(m_vLightFrameStackingInfo, CLightFrameStackingInfo{ szLightFrame });
	if (it != std::ranges::end(m_vLightFrameStackingInfo) && it->file.compare(szLightFrame) == 0)
	{
		const QString strInfoFileName = GetInfoFileName(szLightFrame);
		if (strInfoFileName.compare(it->m_strInfoFileName, Qt::CaseInsensitive) == 0) // strings equal
		{
			bp = it->m_BilinearParameters;
			return true;
		}
	}

	return false;
}


void CLightFramesStackingInfo::Save()
{
	ZFUNCTRACE_RUNTIME();

	if (!referenceFrame.empty() && !m_strStackingFileInfo.isEmpty())
	{
		QFile file(m_strStackingFileInfo);
		if (!file.open(QIODevice::Text | QIODevice::WriteOnly | QIODevice::Truncate))
			return;
		QByteArray buffer;
		QTextStream stream(&buffer);

		// Save the alignment transformation used
		unsigned int dwAlignmentTransformation = 2;
		dwAlignmentTransformation = Workspace{}.value("Stacking/AlignmentTransformation", 2U).toUInt();
		stream << dwAlignmentTransformation << Qt::endl;

		stream << GetInfoFileName(referenceFrame) << Qt::endl;

		for (const auto& stackingInfo : m_vLightFrameStackingInfo)
		{
			stream << stackingInfo.m_strInfoFileName << Qt::endl;
			stream << QString::fromStdU16String(stackingInfo.file.generic_u16string().c_str()) << Qt::endl;

			QString strParameters;
			stackingInfo.m_BilinearParameters.ToText(strParameters);
			stream << strParameters << Qt::endl;
		}

		auto bytesWritten = file.write(buffer);
		ZASSERTSTATE(bytesWritten == buffer.size());
		file.close();
	}
}

#if (0)
void RemoveStars(CMemoryBitmap* pBitmap, CPixelTransform& PixTransform, const STARVECTOR& vStars)
{
	ZFUNCTRACE_RUNTIME();

	if (pBitmap != nullptr)
	{
		const double fWidth = pBitmap->Width();
		const double fHeight = pBitmap->Height();
		//const bool bMonochrome = pBitmap->IsMonochrome();

		//for (int k = 0; k < vStars.size(); k++)
		for (const auto& star : vStars)
		{
			double			fRadius = star.m_fMeanRadius * 2.35 * 1.0;// /1.5;
			QPointF		ptCenter(star.m_fX, star.m_fY);
			//double			fIntensity = 0;
			//int			lNrIntensities = 0;

			ptCenter = PixTransform.transform(ptCenter);

			for (double i = std::max(0.0, ptCenter.x() - 2.0 * fRadius); i <= std::min(ptCenter.x() + 2.0 * fRadius, fWidth - 1); i++)
			{
				for (double j = std::max(0.0, ptCenter.y() - 2.0 * fRadius); j <= std::min(ptCenter.y() + 2.0 * fRadius, fHeight - 1); j++)
				{
					// Compute the distance to the center
					const double fXDistance = fabs(i - ptCenter.x());
					const double fYDistance = fabs(j - ptCenter.y());
					const double fDistance = sqrt(fXDistance * fXDistance + fYDistance * fYDistance);

					if (fDistance <= fRadius)
					{
						/*
						if (fDistance<=fRadius/2)
						{
							double			fGray;

							pBitmap->GetPixel(i+0.5, j+0.5, fGray);
							fIntensity += fGray;
							lNrIntensities ++;
						};*/
						pBitmap->SetPixel(static_cast<size_t>(i + 0.5), static_cast<size_t>(j + 0.5), 0.0);
					}
				}
			}
			/*
			if (lNrIntensities)
				fIntensity/=lNrIntensities;

			for (double i = max(0, ptCenter.X - 2.0*fRadius);i<=min(ptCenter.X + 2.0*fRadius, fWidth-1);i++)
			{
				for (double j = max(0, ptCenter.X - 2.0*fRadius);j<=min(ptCenter.Y + 2.0*fRadius, fHeight-1);j++)
				{
					// Compute the distance to the center
					double		fDistance;
					double		fXDistance = fabs(i-ptCenter.X);
					double		fYDistance = fabs(j-ptCenter.Y);
					double		fGray;

					pBitmap->GetPixel(i+0.5, j+0.5, fGray);

					fDistance = sqrt(fXDistance * fXDistance + fYDistance * fYDistance);

					if ((fDistance<=fRadius*2) && (fGray>=fIntensity/4))
						pBitmap->SetPixel(i+0.5, j+0.5, 0.0);
				};
			};*/
		}
/*
		for (int k = 0;k<vStars.size();k++)
		{
			double			fRadius = vStars[k].m_fMeanRadius*2.35;// /1.5;
			QPointF		ptCenter(vStars[k].m_fX, vStars[k].m_fY);
			double			fIntensity = 0;
			int			lNrIntensities = 0;

			ptCenter = PixTransform.Transform(ptCenter);

			for (double i = max(0, ptCenter.X - 2.0*fRadius);i<=min(ptCenter.X + 2.0*fRadius, fWidth-1);i++)
			{
				for (double j = max(0, ptCenter.X - 2.0*fRadius);j<=min(ptCenter.Y + 2.0*fRadius, fHeight-1);j++)
				{
					// Compute the distance to the center
					if (bMonochrome)
					{
						double		fGray;
						pBitmap->GetPixel(i+0.5, j+0.5, fGray);

						if (fGray)
							vGrays.push_back(fGray);
					}
					else
					{
						double		fRed, fGreen, fBlue;
						pBitmap->GetPixel(i+0.5, j+0.5, fRed, fGreen, fBlue);
						if (fRed || fGreen || fBlue)
						{
							vReds.push_back(fRed);
							vGreens.push_back(fGreen);
							vBlues.push_back(fBlue);
						};
					};
				};
			};
			double				fMedianRed   = Median(vReds),
								fMedianGreen = Median(vGreens),
								fMedianBlue  = Median(vBlues),
								fMedianGray  = Median(vGrays);
			for (double i = max(0, ptCenter.X - 2.0*fRadius);i<=min(ptCenter.X + 2.0*fRadius, fWidth-1);i++)
			{
				for (double j = max(0, ptCenter.X - 2.0*fRadius);j<=min(ptCenter.Y + 2.0*fRadius, fHeight-1);j++)
				{
					// Compute the distance to the center
					if (bMonochrome)
					{
						double		fGray;
						pBitmap->GetPixel(i+0.5, j+0.5, fGray);

						if (!fGray)
							pBitmap->SetPixel(i+0.5, j+0.5, fMedianGray);
					}
					else
					{
						double		fRed, fGreen, fBlue;
						pBitmap->GetPixel(i+0.5, j+0.5, fRed, fGreen, fBlue);
						if (!fRed && !fGreen && !fBlue)
							pBitmap->SetPixel(i+0.5, j+0.5, fMedianRed, fMedianGreen, fMedianBlue);
					};
				};
			};
		};*/
	}
}
#endif

TRANSFORMATIONTYPE CStackingEngine::GetTransformationType() const
{
	ZFUNCTRACE_RUNTIME();

	TRANSFORMATIONTYPE TTResult = TT_BILINEAR;
	unsigned int dwAlignmentTransformation = 2;
	Workspace workspace;

	dwAlignmentTransformation = workspace.value("Stacking/AlignmentTransformation", 2U).toUInt();

	switch (dwAlignmentTransformation)
	{
	case 1:
		TTResult = TT_LINEAR;
		break;
	case 2:
		TTResult = TT_BILINEAR;
		break;
	case 3:
		TTResult = TT_BISQUARED;
		break;
	case 4:
		TTResult = TT_BICUBIC;
		break;
	case 5:
		TTResult = TT_NONE;
		break;
	default: break;
	}

	return TTResult;
}


bool CStackingEngine::AddLightFramesToList(CAllStackingTasks& tasks)
{
	ZFUNCTRACE_RUNTIME();

	bool bReferenceFrameFound = referenceFrame.empty();
//	if (!referenceFrame.empty())
//		bReferenceFrameFound = false;
//	else
//		bReferenceFrameFound = true;

	bitmapsToStack.clear();

	for (const CTaskInfo& task : tasks.m_vTasks)
	{
		if (task.m_TaskType == PICTURETYPE_LIGHTFRAME)
		{
			for (const CFrameInfo& bitmap : task.m_vBitmaps)
			{
				LightFrameInfo lfi;
				lfi.SetBitmap(bitmap.filePath);

				if (lfi.IsRegistered())
				{
					lfi = bitmap; // Copy FrameInfo part
					lfi.RefreshSuperPixel();

					if (referenceFrame.compare(lfi.filePath) == 0)
					{
						lfi.m_bStartingFrame = true;
						bReferenceFrameFound = true;
					}
					bitmapsToStack.push_back(std::move(lfi));
				}
			}
		}
	}

	// Look for the reference frame and add it to the list
	if (!bReferenceFrameFound)
	{
		CFrameInfo fi;
		if (fi.InitFromFile(referenceFrame, PICTURETYPE_LIGHTFRAME))
		{
			LightFrameInfo lfi;
			lfi.SetBitmap(referenceFrame);
			if (lfi.IsRegistered())
			{
				lfi = fi;
				lfi.m_bStartingFrame = true;
				lfi.m_bDisabled = true;
				bitmapsToStack.push_back(std::move(lfi));
			}
		}
	}

	return true;
}


bool CStackingEngine::ComputeLightFrameOffset(const size_t lBitmapIndice)
{
	// ZFUNCTRACE_RUNTIME();

	bool bResult = false;
	CBilinearParameters	BilinearParameters;

	LightFrameInfo& bitmap = bitmapsToStack[lBitmapIndice];

#if defined(Q_CC_CLANG)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wthread-safety-negative"
#endif
	{
		const std::lock_guard<std::mutex> lock(mutex);
		bResult = m_StackingInfo.GetParameters(bitmapsToStack[lBitmapIndice].filePath, BilinearParameters);
	}
#if defined(Q_CC_CLANG)
#pragma clang diagnostic pop
#endif


	if (bResult)
	{
		BilinearParameters.Offsets(bitmapsToStack[lBitmapIndice].m_fXOffset, bitmapsToStack[lBitmapIndice].m_fYOffset);
		bitmap.m_fAngle = BilinearParameters.Angle(bitmap.RenderedWidth());
		bitmap.m_BilinearParameters = BilinearParameters;
	}
	else if (GetTransformationType() == TT_NONE)
	{
		// Automatic acknowledgment of the transformation
		const std::lock_guard<std::mutex> lock(mutex);
		m_StackingInfo.AddLightFrame(bitmap.filePath, BilinearParameters);

		bResult = true;
	}
	else if (
		(bitmap.m_vStars.size() > 4) &&
		((bitmap.m_vStars.size() > bitmapsToStack[0].m_vStars.size() / 5) || (bitmap.m_vStars.size() >= 30))
		)
	{
		// Try to identify patterns in the placement of stars

		STARVECTOR& vStarsOrg = bitmapsToStack[0].m_vStars;
		STARVECTOR& vStarsDst = bitmap.m_vStars;

		{
			const std::lock_guard<std::mutex> lock{ mutex };
			std::ranges::sort(vStarsOrg, CompareStarLuminancy);
			std::ranges::sort(vStarsDst, CompareStarLuminancy);
		}

		CMatchingStars matchingStars;
		if (!matchingStars.IsReferenceSet())
		{
			const double fXRatio = static_cast<double>(bitmap.RenderedWidth()) / static_cast<double>(bitmapsToStack[0].RenderedWidth());
			const double fYRatio = static_cast<double>(bitmap.RenderedHeight()) / static_cast<double>(bitmapsToStack[0].RenderedHeight());

			for (size_t i = 0; i < std::min(vStarsOrg.size(), MaxNumberOfConsideredStars); i++)
			{
				matchingStars.AddReferenceStar(vStarsOrg[i].m_fX * fXRatio, vStarsOrg[i].m_fY * fYRatio);
			}
		}

		matchingStars.ClearTarget();
		for (size_t i = 0; i < std::min(vStarsDst.size(), MaxNumberOfConsideredStars); i++)
		{
			matchingStars.AddTargetedStar(vStarsDst[i].m_fX, vStarsDst[i].m_fY);
		}

		matchingStars.SetSizes(bitmap.RenderedWidth(), bitmap.RenderedHeight());
		bResult = matchingStars.ComputeCoordinateTransformation(BilinearParameters);

		if (bResult)
		{
			BilinearParameters.Offsets(bitmap.m_fXOffset, bitmap.m_fYOffset);
			bitmap.m_fAngle = BilinearParameters.Angle(bitmap.RenderedWidth());
			bitmap.m_BilinearParameters = BilinearParameters;
			bitmap.m_vVotedPairs = matchingStars.GetVotedPairsCopy();
			const std::lock_guard<std::mutex> lock(mutex);
			m_StackingInfo.AddLightFrame(bitmap.filePath, BilinearParameters);
		}
	}

	return bResult;
}

namespace
{
	bool interpolateCometPositions(CStackingEngine& stackingEngine)
	{
		ZFUNCTRACE_RUNTIME();

		if (stackingEngine.LightFrames().empty())
			return false;

		using ValT = double;
		using VecT = std::vector<ValT>;

		VecT times;
		VecT xPositions;
		VecT yPositions;
		times.reserve(8);
		xPositions.reserve(8);
		yPositions.reserve(8);

		const LightFrameInfo& firstLightframe = stackingEngine.getBitmap(0);

		std::for_each(stackingEngine.LightFrames().cbegin(), stackingEngine.LightFrames().cend(),
			[&times, &xPositions, &yPositions, &firstLightframe](const LightFrameInfo& lightframe) {
				// We use all lightframes (even those that are below a possible quality threshold), so there's no check for !lightframe.m_bDisabled.
				if (lightframe.m_bComet)
				{
					const QPointF position = lightframe.m_BilinearParameters.transform(QPointF{ lightframe.m_fXComet, lightframe.m_fYComet });
					times.emplace_back(firstLightframe.m_DateTime.secsTo(lightframe.m_DateTime));
					xPositions.push_back(position.x());
					yPositions.push_back(position.y());
				}
			}
		);

		if (times.size() < 2)
			return false;

		const auto average = [](const VecT& vec) {
			return std::accumulate(vec.cbegin(), vec.cend(), 0.0, [](const ValT accu, const ValT value) { return accu + value; }) / static_cast<ValT>(vec.size());
			};
		const auto secondMoment = [](const VecT& vec, const ValT avg) {
			return std::accumulate(vec.cbegin(), vec.cend(), 0.0, [avg](const ValT accu, const ValT value) { const ValT y = value - avg; return accu + y * y; });
			};
		const auto crossCorrelation = [](const VecT& r, const ValT rMean, const VecT& s, const ValT sMean) {
			return std::inner_product(r.cbegin(), r.cend(), s.cbegin(), 0.0,
				[](const ValT product, const ValT accu) { return accu + product; },
				[rMean, sMean](const ValT rVal, const ValT sVal) { return (rVal - rMean) * (sVal - sMean); }
			);
			};

		const ValT tAvg = average(times);
		const ValT xAvg = average(xPositions);
		const ValT yAvg = average(yPositions);
		const ValT tSecondMoment = secondMoment(times, tAvg);

		if (tSecondMoment == 0.0) // All elapsed times are equal?
			return false;

		const ValT xGradient = crossCorrelation(times, tAvg, xPositions, xAvg) / tSecondMoment;
		const ValT xOffset = xAvg - xGradient * tAvg;

		const ValT yGradient = crossCorrelation(times, tAvg, yPositions, yAvg) / tSecondMoment;
		const ValT yOffset = yAvg - yGradient * tAvg;

		// Check if the deviations of the given comet positions is within +- 3*sigma of the linear regression.
		// Works with at least 3 positions.
		// It is an indication of an incorrectly marked comet position if the deviation is too large.
		// So we present a warning.
		if (times.size() > 2)
		{
			VecT deviations{ times };
			auto vIt = deviations.begin();
			auto tIt = times.cbegin();
			for (const ValT val : xPositions)
				*vIt++ = val - (*tIt++ * xGradient) - xOffset; // Given x-pos minus estimation_from_linear_regression (= time * gradient + offset)
			const ValT xVariance = secondMoment(deviations, average(deviations)) / static_cast<ValT>(times.size() - 1); // sigma^2 of x-deviations

			for (const ValT d : deviations)
				if ((d * d) > 9 * xVariance)
				{
					// TO DO
					// Shall we show a warning if the x-deviation of this position is larger than 3*sigma?
				}

			vIt = deviations.begin();
			tIt = times.cbegin();
			for (const ValT val : yPositions)
				*vIt++ = val - (*tIt++ * yGradient) - yOffset; // Given y-pos minus estimation_from_linear_regression (= time * gradient + offset)
			const ValT yVariance = secondMoment(deviations, average(deviations)) / static_cast<ValT>(times.size() - 1); // sigma^2 of y-deviations

			for (const ValT d : deviations)
				if ((d * d) > 9 * yVariance)
				{
					// TO DO
					// Shall we show a warning if the y-deviation of this position is larger than 3*sigma?
				}

			constexpr ValT MaxVariance = 25;
			ZTRACE_RUNTIME("interpolateCometPositions: x-stddev=%.1f, y-stddev=%.1f", std::sqrt(xVariance), std::sqrt(yVariance));

			if (xVariance > MaxVariance || yVariance > MaxVariance)
			{
				// Show a warning if the standard deviation is larger than 5 pixels
				const QString errorMessage{ QCoreApplication::translate(
					"StackingEngine",
					"The standard deviations of the marked comet positions are unusually large (x: %L1 pixels, y: %L2 pixels).\nThey should be smaller than %L3 pixels, so please check the defined comet centres.")
					.arg(std::sqrt(xVariance), 0, 'f', 1)
					.arg(std::sqrt(yVariance), 0, 'f', 1)
					.arg(std::sqrt(MaxVariance), 0, 'f', 1) };
				DSSBase::instance()->reportError(errorMessage, "", DSSBase::Severity::Warning);
			}
		}

		for (int i = 0; LightFrameInfo& lightframe : stackingEngine.LightFrames())
		{
			// All active lightframes (those that are NOT disabled) without a comet position will get one using the linear regression.
			if (!lightframe.m_bComet && !lightframe.m_bDisabled)
			{
				const ValT time = static_cast<ValT>(firstLightframe.m_DateTime.secsTo(lightframe.m_DateTime));
				lightframe.m_fXComet = xGradient * time + xOffset;
				lightframe.m_fYComet = yGradient * time + yOffset;
				lightframe.m_bTransformedCometPosition = true;
				lightframe.m_bComet = true;
				stackingEngine.incCometStackableIfBitmapHasComet(i);
			}
			++i;
		}

		return true;
	}

	// How many times bigger the pixels of the frame must be made to match the pixel scale of the
	// reference.  The scale of a rendered pixel is the WCS pixel scale times the super-pixel binning.
	double resampleFactorFor(const LightFrameInfo& frame, const LightFrameInfo& reference)
	{
		if (!frame.wcsInfo.ok || !reference.wcsInfo.ok)
			return 1.0;
		const double frameScale = frame.wcsInfo.pixelScale() * (frame.IsSuperPixel() ? 2 : 1);
		const double referenceScale = reference.wcsInfo.pixelScale() * (reference.IsSuperPixel() ? 2 : 1);
		if (referenceScale <= 0.0 || frameScale <= 0.0)
			return 1.0;
		const double factor = frameScale / referenceScale;
		// Within 1 % is the same scale
		return std::fabs(factor - 1.0) < 0.01 ? 1.0 : factor;
	}

	// Returns:
	//   true:  offsets have been computed.
	//   false: offset calculation was stopped by pressing "Cancel".
	//
	// mosaic: frames may be aligned in different ways, see below.
	bool computeOffsets(CStackingEngine* const pStackingEngine, DSS::ProgressBars* const pProg, const int nrBitmaps, const bool mosaic)
	{
		ZFUNCTRACE_RUNTIME();
		const int nrProcessors = Multitask::GetNrProcessors();

		std::atomic_bool stop{ false };
		std::atomic<int> nLoopCount{ 1 };
		const QString strText(QCoreApplication::translate("StackingEngine", "Computing offsets", "IDS_COMPUTINGOFFSETS"));

		//
		// Check if all the bitmaps have valid WCS valid information.
		// If not, we will not use the WCS information for the offset calculation, even for those bitmaps that have it,
		// except for a mosaic (see mixedAlignment below).
		//
		bool haveWCS = true;
		for (const auto& bitmap : pStackingEngine->LightFrames())
		{
			if (!bitmap.wcsInfo.ok)
			{
				haveWCS = false;
				break;
			}
		}
		Workspace workspace;
		//
		// Channel combination aligns everything on the one reference frame by WCS, always.
		//
		// If plate solving is enabled our own solutions are used, whatever "Use WCS" is set to: that setting is only
		// for the WCS data in FITS files.  LightFrameInfo::chooseWcs() ensures that with plate solving the frames
		// never have the WCS data of the file, so if one wasn't solved haveWCS is false, and the stars are matched.
		//
		const bool useWCS = pStackingEngine->channelMode() ||
			workspace.value("Register/PlateSolve", false).toBool() ||
			workspace.value("Stacking/UseWCS", false).toBool();

		LIGHTFRAMEINFOVECTOR& lightFrames = pStackingEngine->LightFrames();
		const DSS::WCSInfo& referenceWCSInfo = lightFrames[0].wcsInfo; // Get the WCS Info of the reference frame.

		//
		// In a mosaic where only some of the frames have WCS information, use it for those, and match the stars of
		// the others.
		//
		// Normally it is all or nothing, because the two ways of aligning don't give exactly the same result: a plate
		// solution may be off by a fraction of a pixel, or more if the optics have a lot of distortion.  If all the
		// frames show the same stars nothing is gained by mixing the two, but the stars might get less sharp.
		//
		// In a mosaic there is much to gain: many frames don't overlap the reference frame, so star matching can't
		// align them directly, whereas a plate solution places a frame wherever it is.  The frames that neither of
		// the two can align now are aligned later, using their neighbours (alignRemainingMosaicFrames()).
		//
		// This needs a plate solved reference frame: a plate solution says where a frame is in the sky, and that only
		// tells us where it is in relation to the reference frame if we know where that is in the sky too.
		//
		// Channel combination is excluded as it never uses star matching.
		//
		const bool mixedAlignment = mosaic && useWCS && !haveWCS && referenceWCSInfo.ok && !pStackingEngine->channelMode();
		if (mixedAlignment)
			ZTRACE_RUNTIME("Mosaic with only some plate solved frames: using WCS information for those, and star matching for the others");

		if (pProg != nullptr)
			pProg->setMainProgress(0, strText);

		// Aligning by WCS is so quick that it isn't worth using more than one thread
		const bool parallel = nrProcessors > 1 && !(haveWCS && useWCS);
		const DSS::ProcessorLimit processorLimit{ mainBar(pProg), parallel ? nrProcessors : 1 };

	#pragma omp parallel for schedule(dynamic) default(shared) shared(stop, nLoopCount, strText) if(parallel)
		for (int i = 1; i < nrBitmaps; ++i)
		{
			// OpenMP loops need to loop till the end, breaking earlier is difficult. 
			// Therefore, if "Cancel" has been pressed, we finish the loop by calling continue.
			if (stop.load())
				continue;

			if (omp_get_thread_num() == 0 && pProg != nullptr)
				pProg->setMainProgress(nLoopCount.load(), strText);

			bool offsetComputed = false;

			// Whether both this frame and the reference frame have WCS information that is to be used.  With mixed
			// alignment this differs from frame to frame, otherwise it is the same for all of them.
			const bool frameHasWCS = haveWCS || (mixedAlignment && lightFrames[i].wcsInfo.ok);
			lightFrames[i].alignedByWCS = false;

			// In channel mode the WCS is the only way: star matching can't match frames of
			// different filters, or scales, and what it found would be for the frame before
			// it was resampled.  A frame the WCS can't place is left out instead.
			if ((frameHasWCS && useWCS) || pStackingEngine->channelMode())
			{
				// Get a reference to the current Frameinfo of this bitmap
				LightFrameInfo& frameInfo = lightFrames[i];
				// Get a const reference to the WCS info of this bitmap
				const DSS::WCSInfo& wcsInfo = frameInfo.wcsInfo;

				// Compute the transformation that maps this frame onto the
				// reference frame from the WCS information of the two frames.
				// There is none if e.g. a matrix is singular, or one frame is
				// a mirror image of the other.
				// With channel combination frames of a different scale to the reference
				// are resampled to it before stacking, so the transformation is for the
				// resampled image: its pixels are 1 / resampleFactor of a rendered pixel.
				if (pStackingEngine->channelMode())
					frameInfo.resampleFactor = resampleFactorFor(frameInfo, lightFrames[0]);
				const auto wcsTransformation = frameHasWCS ? wcsInfo.transformationTo(referenceWCSInfo,
					frameInfo.StackedWidth(), frameInfo.StackedHeight(),
					(frameInfo.IsSuperPixel() ? 2.0 : 1.0) / frameInfo.resampleFactor, lightFrames[0].IsSuperPixel() ? 2 : 1)
					: std::nullopt;
				const bool wcsUsable = wcsTransformation.has_value();

				if (wcsUsable)
				{
					//
					// Set the transformation, and derive the offsets and the
					// angle (radians) from it exactly as is done for the
					// transformation that star matching produces.
					//
					frameInfo.m_BilinearParameters = *wcsTransformation;
					frameInfo.alignedByWCS = true;
					wcsTransformation->Offsets(frameInfo.m_fXOffset, frameInfo.m_fYOffset);
					frameInfo.m_fAngle = wcsTransformation->Angle(frameInfo.StackedWidth());
					ZTRACE_RUNTIME("Frame %d WCS offset to reference frame: x=%.3f, y=%.3f, rotation: %.3f deg",
						i, frameInfo.m_fXOffset, frameInfo.m_fYOffset, frameInfo.m_fAngle * 180.0 / std::numbers::pi);
				}
				else
					ZTRACE_RUNTIME("Frame %d: no usable transformation from WCS information", i);

				// If the WCS was unusable, fall back to star matching (but not in channel mode).
				offsetComputed = wcsUsable || (!pStackingEngine->channelMode() && pStackingEngine->ComputeLightFrameOffset(i));
			}
			else
			{
				offsetComputed = pStackingEngine->ComputeLightFrameOffset(i);
			}

			if (offsetComputed)
			{
				pStackingEngine->getBitmap(i).m_bDisabled = false;
				pStackingEngine->incStackable();
				pStackingEngine->incCometStackableIfBitmapHasComet(i);

 				if (omp_get_thread_num() == 0 && pProg != nullptr)
 				{
					pProg->setMainProgress(nLoopCount.load(), strText);
 					stop = pProg->isCanceled();
 				}
			}
			else
			{
				if (omp_get_thread_num() == 0 && pProg != nullptr)
				{
					pProg->setMainProgress(nLoopCount.load(), strText);
					stop = pProg->isCanceled();
				}
				pStackingEngine->getBitmap(i).m_bDisabled = true;			
			}

			++nLoopCount; // Note: For atomic<> ++x is faster than x++.
		}
		return !stop;
	}


	constexpr auto QualityComp = [](const LightFrameInfo& l, const LightFrameInfo& r)
	{
		// The reference frame comes first.  But it mustn't come before itself, which a sort may
		// ask: then the order would be invalid, and the sort might do anything.
		if (l.m_bStartingFrame != r.m_bStartingFrame)
			return l.m_bStartingFrame;
		return l.quality > r.quality;
	};
}

//
// In a mosaic, frames may not overlap the reference frame at all (or not enough),
// in particular if the reference frame is not in the centre.  This aligns them by
// means of the frames between them and the reference frame, see MosaicAlign.h.
//
// It also improves the frames that do match the reference frame, but only have a
// narrow overlap with it.  So it is needed even if there are no frames missing.
//
// If the mosaic has plate solved frames, these have been placed already, wherever
// they are, and help to align the frames around them that could not be solved.
//
// It is only done in mosaic mode: in the other modes the result does not extend
// beyond the reference frame, or is even limited to what all the frames have in
// common, so there such frames are of no use.
//
// The first nrBitmaps of bitmapsToStack are those that are to be stacked.
//
// Returns false if it was cancelled.
//
bool CStackingEngine::alignRemainingMosaicFrames(const int nrBitmaps)
{
	ZFUNCTRACE_RUNTIME();

	const size_t nrWanted = std::min(static_cast<size_t>(std::max(nrBitmaps, 0)), bitmapsToStack.size());

	// If all the frames were placed by their plate solutions there is nothing to do, as
	// those are never changed.  Frame 0 is the reference frame, which needs no alignment.
	if (std::ranges::all_of(bitmapsToStack | std::views::take(nrWanted) | std::views::drop(1),
		[](const LightFrameInfo& bitmap) { return !bitmap.m_bDisabled && bitmap.alignedByWCS; }))
		return true;

	const int width = bitmapsToStack[0].RenderedWidth();
	const int height = bitmapsToStack[0].RenderedHeight();

	// The elements have the same index as in bitmapsToStack, which is already sorted
	// by quality.  The frames that aren't among the best x % are included too, as
	// one of them may be the only link between two parts of the mosaic.
	std::vector<DSS::MosaicFrame> frames(bitmapsToStack.size());
	for (size_t i = 0; i < frames.size(); ++i)
	{
		const LightFrameInfo& bitmap = bitmapsToStack[i];
		DSS::MosaicFrame& frame = frames[i];
		frame.wanted = i < nrWanted;
		if (i == 0)
			frame.toReference = CBilinearParameters{};	// The identity
		else if (frame.wanted && !bitmap.m_bDisabled)
		{
			frame.toReference = bitmap.m_BilinearParameters;
			// Makes sure that a transformation from a plate solution isn't changed
			frame.plateSolved = bitmap.alignedByWCS;
		}

		// Frames of a different size are left without stars, so they are ignored: all the
		// transformations here are in units of the one frame size.
		if (bitmap.RenderedWidth() != width || bitmap.RenderedHeight() != height)
			continue;

		// Sort a copy, as the order of the stars in the frame matters elsewhere
		STARVECTOR stars = bitmap.m_vStars;
		std::ranges::sort(stars, CompareStarLuminancy);
		frame.stars.reserve(stars.size());
		for (const CStar& star : stars)
			frame.stars.emplace_back(star.m_fX, star.m_fY);
	}

	const QString strText(QCoreApplication::translate("StackingEngine", "Aligning the frames that don't overlap the reference frame"));
	bool started = false;
	const auto progress = [this, &strText, &started](const int aligned, const int total) -> bool
	{
		if (m_pProgress == nullptr)
			return true;
		if (!started)
			m_pProgress->beginMain(strText, total, true);
		started = true;
		m_pProgress->setMainProgress(aligned, strText);
		return !m_pProgress->isCanceled();
	};

	// With the "bilinear" setting and above more than linear transformations are allowed.
	// The choice between "bilinear", "bisquared" and "bicubic" makes no difference: which
	// kind is safe to use for a frame depends on where in the frame the overlaps are.
	const bool allowBilinear = GetTransformationType() != TT_LINEAR;
	const bool completed = DSS::alignMosaicFrames(frames, width, height, allowBilinear, progress);

	for (size_t i = 1; i < nrWanted; ++i)
	{
		if (!frames[i].alignedIndirectly && !frames[i].refined)
			continue;

		LightFrameInfo& bitmap = bitmapsToStack[i];
		bitmap.m_BilinearParameters = *frames[i].toReference;
		bitmap.m_BilinearParameters.Offsets(bitmap.m_fXOffset, bitmap.m_fYOffset);
		bitmap.m_fAngle = bitmap.m_BilinearParameters.Angle(width);

		// A frame that was only refined has been counted already, and its star pairs are
		// still right.
		if (!frames[i].alignedIndirectly)
			continue;

		// These are pairs of stars of this frame and the reference frame: there are none
		bitmap.m_vVotedPairs.clear();
		bitmap.m_bDisabled = false;
		incStackable();
		incCometStackableIfBitmapHasComet(static_cast<int>(i));

		// The transformation is deliberately not added to m_StackingInfo.  What is saved
		// there is used whatever the mode, so afterwards these frames would also be
		// stacked in e.g. intersection mode, where they would leave no common area.
	}
	return completed;
}

void CStackingEngine::ComputeOffsets(const bool mosaic)
{
	ZFUNCTRACE_RUNTIME();

	if (bitmapsToStack.empty())
		return;

	if (isMixedStack)
	{
		computeMixedOffsets(mosaic);
		return;
	}

	std::ranges::sort(bitmapsToStack, QualityComp);

	this->m_lNrStackable = bitmapsToStack[0].m_bDisabled ? 0 : std::min(static_cast<int>(bitmapsToStack.size()), 1);
	this->m_lNrCometStackable = 0;

	const QString strText(QCoreApplication::translate("StackingEngine", "Computing offsets", "IDS_COMPUTINGOFFSETS"));

	// In channel mode the reference frame is the first, but if it is of another filter it is only
	// there to be aligned to and isn't stacked.  It mustn't count towards the percentage kept (or a
	// filter with few frames would have none, and the whole stack would fail), so the percentage
	// is of the frames of this filter, with at least one kept.
	int lLast;
	if (m_bChannelMode && bitmapsToStack[0].m_bDisabled)
	{
		const double ownFrames = static_cast<double>(bitmapsToStack.size() - 1);
		lLast = 1 + std::max(1, static_cast<int>(ownFrames * m_fKeptPercentage / 100.0));
	}
	else
		lLast = static_cast<int>(static_cast<double>(bitmapsToStack.size()) * m_fKeptPercentage / 100.0);

	if (m_pProgress)
		m_pProgress->beginMain(strText, lLast, true);

	// The first bitmap is the best one
	if (bitmapsToStack.size() > 1)
	{
		auto& bitmapZero = bitmapsToStack[0];
		std::ranges::sort(bitmapZero.m_vStars);

		std::for_each(bitmapsToStack.begin() + 1, bitmapsToStack.end(), [](auto& bitmap) { bitmap.m_bDisabled = true; });

		if (bitmapZero.m_bComet)
			++m_lNrCometStackable;

		m_StackingInfo.SetReferenceFrame(bitmapZero.filePath);

		if (computeOffsets(this, this->m_pProgress, lLast, mosaic)) // Offset calculation was successful (not stopped by pressing "Cancel")
		{
			// Save the offsets first, so that they are kept if the next step is cancelled.
			m_StackingInfo.Save();

			// This has to be done before the comet positions are interpolated, as that
			// needs the final transformations of all the frames.
			if (mosaic && !m_bChannelMode && !alignRemainingMosaicFrames(lLast))
				return;

			interpolateCometPositions(*this);
//			ComputeMissingCometPositions();
		}
	}
}


// Finds out whether this is a mixed stack.  Returns false, having said why, if it is one that
// can't be stacked.
bool CStackingEngine::prepareMixedStack(const CAllStackingTasks& tasks)
{
	isMixedStack = false;
	resultGrid = {};
	// For channel combination stackChannels() has done the check, for all the filters together
	if (m_bChannelMode)
	{
		isMixedStack = isMixedChannel;
		return true;
	}
	// The check reads the registration data of all the lights, so avoid it if possible
	if (!DSS::mixedStacksEnabled())
		return true;

	const DSS::MixedStackCheck check = DSS::checkMixedStack(tasks);
	isMixedStack = check.mixed;
	if (check.problem.isEmpty())
		return true;
	DSSBase::instance()->reportError(check.problem, "");
	return false;
}

// The grid of a mixed stack, which has the centre, rotation and scale of the reference frame.
// rect is in pixels of the result.
DSS::WCSInfo CStackingEngine::makeGrid(const double pixelSizeMultiplier, const DSSRect& rect) const
{
	const LightFrameInfo& reference = bitmapsToStack.front();
	return DSS::makeResultGrid(DSS::bestSolution(reference), reference.m_lWidth, reference.m_lHeight,
		pixelSizeMultiplier / (reference.IsSuperPixel() ? 2 : 1), rect);
}

//
// In a mixed stack the lights are aligned by their plate solutions alone, when they are
// resampled.  So all there is to do here is to choose the reference frame and the lights to
// stack, and to work out the offsets that are shown to the user.
//
// Unlike ordinary stacks, the best x % are those of each setup.  The quality depends on the
// camera and the telescope, so otherwise all the lights of a setup might be left out.
//
void CStackingEngine::computeMixedOffsets(const bool mosaic)
{
	ZFUNCTRACE_RUNTIME();
	m_lNrStackable = 0;
	m_lNrCometStackable = 0;

	// Scale of the pixels that are stacked
	const auto scaleOf = [](const LightFrameInfo& light) { return light.solvedPixelScale() * (light.IsSuperPixel() ? 2 : 1); };
	const auto isSameSetup = [&scaleOf](const LightFrameInfo& left, const LightFrameInfo& right)
	{
		return left.IsCompatible(right) && DSS::isSameScale(scaleOf(left), scaleOf(right));
	};

	//
	// The reference frame decides the scale of the result.  If the user didn't choose one, it is the
	// best light of the setup with the finest scale, so that no detail is lost.
	//
	std::ranges::sort(bitmapsToStack, QualityComp);
	if (!bitmapsToStack.front().m_bStartingFrame)
	{
		const auto finest = std::ranges::min_element(bitmapsToStack, {}, scaleOf);
		const auto best = std::ranges::find_if(bitmapsToStack, [&](const LightFrameInfo& light) { return isSameSetup(*finest, light); });
		std::rotate(bitmapsToStack.begin(), best, std::next(best));
	}

	// The reference frame may be one that isn't to be stacked, so it hasn't been checked before
	const LightFrameInfo& reference = bitmapsToStack.front();
	const int width = reference.RenderedWidth();
	const int height = reference.RenderedHeight();
	const DSS::WCSInfo grid = makeGrid(1.0, DSSRect{ 0, 0, width, height });
	if (!grid.ok)
	{
		DSSBase::instance()->reportError(QCoreApplication::translate("StackingEngine",
			"The reference frame %1 hasn't been plate solved, so the images from different cameras or telescopes can't be aligned.")
			.arg(QString::fromStdU16String(reference.filePath.generic_u16string())), "");
		for (LightFrameInfo& light : bitmapsToStack)
			light.m_bDisabled = true;
		return;
	}

	// The number of lights that each setup has, and that have been used so far.  They are in the order of
	// their quality, except that the reference frame is always the first.
	struct Setup
	{
		const LightFrameInfo* light;
		int nrLights;
		int nrUsed;
	};
	std::vector<Setup> setups;
	std::vector<size_t> setupOf(bitmapsToStack.size());
	for (size_t i = 0; i < bitmapsToStack.size(); ++i)
	{
		const LightFrameInfo& light = bitmapsToStack[i];
		const auto setup = std::ranges::find_if(setups, [&](const Setup& s) { return isSameSetup(*s.light, light); });
		setupOf[i] = static_cast<size_t>(std::distance(setups.begin(), setup));
		if (setup == setups.end())
			setups.push_back({ &light, 0, 0 });
		// A reference frame that isn't to be stacked doesn't count
		if (!light.m_bDisabled)
			++setups[setupOf[i]].nrLights;
	}

	QStringList tooFarAway;
	for (size_t i = 0; i < bitmapsToStack.size(); ++i)
	{
		LightFrameInfo& light = bitmapsToStack[i];
		if (light.m_bDisabled)
			continue;
		light.m_bDisabled = true;

		Setup& setup = setups[setupOf[i]];
		if (setup.nrUsed >= std::max(1, static_cast<int>(setup.nrLights * m_fKeptPercentage / 100.0)))
			continue;
		++setup.nrUsed;

		const DSS::WCSInfo& solution = DSS::bestSolution(light);
		const DSS::LightArea area{ solution, light.m_lWidth, light.m_lHeight };
		if (mosaic)
		{
			// It needn't overlap the reference frame, as the result is made as large as necessary
			if (!DSS::boundingRectangle(grid, std::span{ &area, 1 }))
			{
				tooFarAway << QString::fromStdU16String(light.filePath.filename().generic_u16string());
				continue;
			}
		}
		else if (!DSS::overlapsGrid(grid, width, height, area))
		{
			ZTRACE_RUNTIME("%s doesn't overlap the reference frame", light.filePath.generic_u8string().c_str());
			continue;
		}
		light.m_bDisabled = false;
		light.alignedByWCS = true;
		incStackable();

		// How far the centre of the light is from the centre of the reference frame, and its angle
		const auto toGrid = [&](const double x, const double y)
		{
			const auto [ra, dec] = solution.pixelToWorld(x, y);
			const auto [gridX, gridY] = grid.worldToPixel(ra, dec).value_or(std::tuple{ 0.0, 0.0 });
			return QPointF{ gridX, gridY };
		};
		const double centreX = 0.5 * (light.m_lWidth - 1);
		const double centreY = 0.5 * (light.m_lHeight - 1);
		const QPointF centre = toGrid(centreX, centreY);
		const QPointF direction = toGrid(centreX + 100.0, centreY) - centre;
		light.m_fXOffset = centre.x() - 0.5 * (width - 1);
		light.m_fYOffset = centre.y() - 0.5 * (height - 1);
		light.m_fAngle = std::atan2(direction.y(), direction.x());
		ZTRACE_RUNTIME("%s: %.2f arc seconds per pixel, offset x=%.1f, y=%.1f, rotation %.2f deg", light.filePath.generic_u8string().c_str(),
			light.solvedPixelScale(), light.m_fXOffset, light.m_fYOffset, light.m_fAngle * 180.0 / std::numbers::pi);
	}

	// With channel combination the engine that finds the size of the result has all the lights, and has said so
	if (!tooFarAway.isEmpty() && !m_hasFixedRect)
		DSSBase::instance()->reportError(QCoreApplication::translate("StackingEngine",
			"These light frames are too far away from the reference frame on the sky to be part of the same mosaic, so they won't be stacked:\n%1")
			.arg(DSS::fileNamesForMessage(tooFarAway)), "", DSSBase::Severity::Warning);

	// The plate solutions aren't exact, so compare the positions of the stars that the lights share
	std::vector<LightFrameInfo*> stackedLights;
	std::vector<DSS::LightStars> lightStars;
	for (LightFrameInfo& light : bitmapsToStack)
	{
		light.gridCorrection = {};
		light.brightnessFactors = { 1.0, 1.0, 1.0 };
		if (light.m_bDisabled)
			continue;
		stackedLights.push_back(&light);
		lightStars.push_back({ { DSS::bestSolution(light), light.m_lWidth, light.m_lHeight }, light.fluxStars });
	}
	const auto corrections = channelCorrections.empty() ? DSS::measureGridCorrections(grid, lightStars) : std::vector<DSS::GridCorrection>{};
	for (size_t i = 0; i < stackedLights.size(); ++i)
	{
		LightFrameInfo& light = *stackedLights[i];
		if (!corrections.empty())
			light.gridCorrection = corrections[i];
		else if (const auto known = channelCorrections.find(light.filePath); known != channelCorrections.end())
			light.gridCorrection = known->second;
		const auto& [factor, shift, measured] = light.gridCorrection;
		if (measured)
			ZTRACE_RUNTIME("%s: corrected by x=%.3f, y=%.3f pixels, rotation %.4f deg, scale %.6f", light.filePath.generic_u8string().c_str(),
				shift.real() / grid.pixelScale(), shift.imag() / grid.pixelScale(), std::arg(factor) * 180.0 / std::numbers::pi, std::abs(factor));
		else
			ZTRACE_RUNTIME("%s: not corrected, its plate solution is used as it is", light.filePath.generic_u8string().c_str());
	}
}


bool CStackingEngine::isLightFrameStackable(const fs::path& file) const
{
	ZFUNCTRACE_RUNTIME();

	return std::ranges::find_if(
		this->bitmapsToStack,
		[&file](const LightFrameInfo& bitmapToStack) { return !bitmapToStack.m_bDisabled && bitmapToStack.filePath.compare(file) == 0; }
	) != std::ranges::end(this->bitmapsToStack);
/*
	for (const auto& bitmap : this->bitmapsToStack)
	{
		if (bitmap.filePath.compare(file) == 0)
		{
			if (!bitmap.m_bDisabled)
				return true;
		}
	}

	return false;
*/
}


// Frames are left out if they aren't registered (because they couldn't be read) or can't be
// aligned.  The stacking itself only says so if there is just one frame left.
QString CStackingEngine::describeUnstacked(const std::vector<fs::path>& wanted) const
{
	QStringList unstacked;
	for (const fs::path& file : wanted)
	{
		if (!isLightFrameStackable(file))
			unstacked.append(QString::fromStdU16String(file.generic_u16string()));
	}
	if (unstacked.isEmpty())
		return {};

	return QCoreApplication::translate("StackingEngine",
		"%1 of %2 light frames were not stacked, as they could not be registered or aligned:\n%3")
		.arg(QString::number(unstacked.size()), QString::number(wanted.size()), DSS::fileNamesForMessage(unstacked));
}


void CStackingEngine::RemoveNonStackableLightFrames(CAllStackingTasks& tasks)
{
	ZFUNCTRACE_RUNTIME();

	for (CTaskInfo& taskInfo : tasks.m_vTasks)
	{
		if (taskInfo.m_TaskType == PICTURETYPE_LIGHTFRAME)
		{
			FRAMEINFOVECTOR newFrameInfoList;
			for (const CFrameInfo& frameInfo : taskInfo.m_vBitmaps)
			{
				// Search for the filepath in our internal LightFrameInfoVector (bitmapsToStack) and check if it is enabled.
				if (isLightFrameStackable(frameInfo.filePath))
					newFrameInfoList.push_back(frameInfo);
			}

			const bool nothingToDo = newFrameInfoList.empty();

			// Remove non stackable light frames from the list.
			if (newFrameInfoList.size() < taskInfo.m_vBitmaps.size())
				taskInfo.m_vBitmaps.swap(newFrameInfoList);

			// If the list was empty, consider that the task is done.
			if (nothingToDo)
				taskInfo.m_bDone = true;
		}
	}
}


void CStackingEngine::GetResultISOSpeed()
{
	ZFUNCTRACE_RUNTIME();

	m_lISOSpeed = bitmapsToStack[0].m_lISOSpeed;

	for (size_t i = 1; i < bitmapsToStack.size(); i++)
	{
		if (!bitmapsToStack[i].m_bDisabled && bitmapsToStack[i].m_lISOSpeed != m_lISOSpeed)
		{
			m_lISOSpeed = 0;
		}
	}
}


void CStackingEngine::GetResultGain()
{
	ZFUNCTRACE_RUNTIME();

	m_lGain = bitmapsToStack[0].m_lGain;

	for (size_t i = 1; i < bitmapsToStack.size(); i++)
	{
		if (!bitmapsToStack[i].m_bDisabled && bitmapsToStack[i].m_lGain != m_lGain)
		{
			m_lGain = -1;
		}
	}
}


void CStackingEngine::GetResultDateTime()
{
	m_DateTime = bitmapsToStack[0].m_DateTime;
}


void CStackingEngine::GetResultExtraInfo()
{
	// StackAll(), which calls this, can be run twice for one result
	m_ExtraInfo.m_vExtras.clear();
	const auto& extraVector = bitmapsToStack[0].m_ExtraInfo.m_vExtras;

	for (size_t i = 0; i < extraVector.size(); i++)
	{
		if (extraVector[i].m_bPropagate)
			m_ExtraInfo.AddInfo(extraVector[i]);
	}
}

namespace {
	void ExpandWithPoint(int& lLeft, int& lRight, int& lTop, int& lBottom, const QPointF& pt)
	{
		lLeft = std::min(lLeft, static_cast<int>(pt.x()));
		lRight = std::max(lRight, static_cast<int>(pt.x()));
		lTop = std::min(lTop, static_cast<int>(pt.y()));
		lBottom = std::max(lBottom, static_cast<int>(pt.y()));
	}
}

DSSRect CStackingEngine::computeLargestRectangle()
{
	ZFUNCTRACE_RUNTIME();
	DSSRect result;

	bool bFirst = true;
	int lLeft = 0;
	int lRight = 0;
	int lTop = 0;
	int lBottom = 0;

	for (const auto& bitmap : bitmapsToStack)
	{
		if (!bitmap.m_bDisabled)
		{
			QPointF pt1(0, 0);
			QPointF pt2(0, bitmap.StackedHeight());
			QPointF pt3(bitmap.StackedWidth(), 0);
			QPointF pt4(bitmap.StackedWidth(), bitmap.StackedHeight());
			QPointF pt5(0, bitmap.StackedHeight() / 2);
			QPointF pt6(bitmap.StackedWidth(), bitmap.StackedHeight() / 2);
			QPointF pt7(bitmap.StackedWidth() / 2, 0);
			QPointF pt8(bitmap.StackedWidth()/2, bitmap.StackedHeight());

			CPixelTransform PixTransform(bitmap.m_BilinearParameters);

			PixTransform.SetPixelSizeMultiplier(m_lPixelSizeMultiplier);

			pt1 = PixTransform.transform(pt1);
			pt2 = PixTransform.transform(pt2);
			pt3 = PixTransform.transform(pt3);
			pt4 = PixTransform.transform(pt4);
			pt5 = PixTransform.transform(pt5);
			pt6 = PixTransform.transform(pt6);
			pt7 = PixTransform.transform(pt7);
			pt8 = PixTransform.transform(pt8);

			if (bFirst)
			{
				lLeft = lRight = static_cast<int>(pt1.x());
				lTop  = lBottom = static_cast<int>(pt1.y());
				bFirst = false;
			}
			else
			{
				ExpandWithPoint(lLeft, lRight, lTop, lBottom, pt1);
			}

			ExpandWithPoint(lLeft, lRight, lTop, lBottom, pt2);
			ExpandWithPoint(lLeft, lRight, lTop, lBottom, pt3);
			ExpandWithPoint(lLeft, lRight, lTop, lBottom, pt4);
			ExpandWithPoint(lLeft, lRight, lTop, lBottom, pt5);
			ExpandWithPoint(lLeft, lRight, lTop, lBottom, pt6);
			ExpandWithPoint(lLeft, lRight, lTop, lBottom, pt7);
			ExpandWithPoint(lLeft, lRight, lTop, lBottom, pt8);
		}
	}

	result.setCoords(lLeft, lTop, lRight, lBottom);
	return result;
}


bool CStackingEngine::computeSmallestRectangle(DSSRect& rc)
{
	ZFUNCTRACE_RUNTIME();

	bool bResult = false;
	bool bFirst = true;
	int lLeft = 0;
	int lRight = 0;
	int lTop = 0;
	int lBottom = 0;

	for (const auto& bitmap : bitmapsToStack)
	{
		if (!bitmap.m_bDisabled)
		{
			QPointF pt1(0, 0);
			QPointF pt2(0, bitmap.StackedHeight());
			QPointF pt3(bitmap.StackedWidth(), 0);
			QPointF pt4(bitmap.StackedWidth(), bitmap.StackedHeight());

			CPixelTransform PixTransform(bitmap.m_BilinearParameters);

			PixTransform.SetPixelSizeMultiplier(m_lPixelSizeMultiplier);

			pt1 = PixTransform.transform(pt1);
			pt2 = PixTransform.transform(pt2);
			pt3 = PixTransform.transform(pt3);
			pt4 = PixTransform.transform(pt4);

			if (bFirst)
			{
				lLeft = static_cast<int>(pt1.x());
				lRight = static_cast<int>(pt4.x());
				lTop = static_cast<int>(pt1.y());
				lBottom = static_cast<int>(pt4.y());
				bFirst = false;
			}
			else
			{
				//
				// Code changes contributed by Peter Wolsley to correct incorrect image cropping
				// of intersection mode stacking where a meridian flip has been done. 
				//
				if (pt1.x() > pt4.x())	// Meridian flipped image
				{
					lLeft = std::max(std::max(lLeft, static_cast<int>(pt4.x())), static_cast<int>(pt3.x()));
					lRight = std::min(std::min(lRight, static_cast<int>(pt1.x())), static_cast<int>(pt2.x()));
					lTop = std::max(std::max(lTop, static_cast<int>(pt4.y())), static_cast<int>(pt2.y()));
					lBottom = std::min(std::min(lBottom, static_cast<int>(pt1.y())), static_cast<int>(pt3.y()));
				}
				else                    // Same orientation as reference frame
				{
					lLeft = std::max(std::max(lLeft, static_cast<int>(pt1.x())), static_cast<int>(pt2.x()));
					lRight = std::min(std::min(lRight, static_cast<int>(pt4.x())), static_cast<int>(pt3.x()));
					lTop = std::max(std::max(lTop, static_cast<int>(pt1.y())), static_cast<int>(pt3.y()));
					lBottom = std::min(std::min(lBottom, static_cast<int>(pt4.y())), static_cast<int>(pt2.y()));
				}
			}
		}
	}

	if ((lLeft + 50 < lRight) && (lTop + 50 < lBottom))
	{
		rc.setCoords(lLeft + 2, lTop + 2, lRight - 2, lBottom - 2);
		bResult = true;
	}

	return bResult;
}


int CStackingEngine::findBitmapIndex(const fs::path& file) const
{
	ZFUNCTRACE_RUNTIME();

	const auto it = std::ranges::find_if(
		this->bitmapsToStack,
		[&file](LightFrameInfo const& bitmapToStack) { return bitmapToStack.filePath.compare(file) == 0; }
	);
	return it == std::ranges::end(bitmapsToStack) ? -1 : static_cast<int>(std::ranges::distance(std::ranges::begin(bitmapsToStack), it));
/*
	for (size_t i = 0; i < bitmapsToStack.size(); i++)
	{
		if (bitmapsToStack[i].filePath.compare(file) == 0)
		{
			return static_cast<int>(i);
		}
	}

	return -1;
*/
}


void CStackingEngine::ComputeBitmap()
{
	ZFUNCTRACE_RUNTIME();

	if (static_cast<bool>(m_pMasterLight) && m_pMasterLight->GetNrAddedBitmaps() != 0)
	{
		if (m_pProgress != nullptr)
		{
			QString strMethod;
			FormatFromMethod(strMethod, pTaskInfo->m_Method, pTaskInfo->m_fKappa, pTaskInfo->m_lNrIterations);

			const QString strText(QCoreApplication::translate("StackingEngine", "Computing Final Picture (%1)", "IDS_COMPUTINGMEDIANLIGHT").arg(strMethod));

			m_pProgress->beginMain(strText, 1, true);
			m_pProgress->setMainProgress(0, strText);
			m_pProgress->setJointProgress(true);
		}

#if defined(Q_CC_CLANG)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wnrvo"
#endif
		constexpr auto ImageIndexVector = [](const auto& cometShifts)
		{
			std::vector<int> vImageOrder(cometShifts.size(), 0);
			std::ranges::transform(cometShifts, std::begin(vImageOrder), &CImageCometShift::m_lImageIndex);
			return vImageOrder;
		};
#if defined(Q_CC_CLANG)
#pragma clang diagnostic pop
#endif


		ZTRACE_RUNTIME("Compute resulting bitmap");
		if (!m_vCometShifts.empty())
		{
			std::ranges::sort(m_vCometShifts, std::ranges::less{});
			m_pMasterLight->SetImageOrder(ImageIndexVector(m_vCometShifts));

			const double fX1 = m_vCometShifts.cbegin()->m_fXShift; // First one
			const double fY1 = m_vCometShifts.cbegin()->m_fYShift;
			const double fX2 = m_vCometShifts.crbegin()->m_fXShift; // Last one
			const double fY2 = m_vCometShifts.crbegin()->m_fYShift;

			m_fStarTrailsAngle = std::atan2(fY2 - fY1, fX2 - fX1);
		}

		m_pOutput = m_pMasterLight->GetResult(subBar(m_pProgress));
		m_pMasterLight.reset();

		if (m_pProgress)
			m_pProgress->setJointProgress(false);
	}
}


bool CStackingEngine::AdjustEntropyCoverage()
{
	ZFUNCTRACE_RUNTIME();

	bool bResult = false;

	if (static_cast<bool>(m_pEntropyCoverage))
	{
		ZTRACE_RUNTIME("Adjust Entropy Coverage");

		const bool bColor = !m_pEntropyCoverage->IsMonochrome();

		for (int j = 0; j < m_pEntropyCoverage->Height(); j++)
		{
			for (int i = 0; i < m_pEntropyCoverage->Width(); i++)
			{
				constexpr auto ScaleColor = [](const double color, const double entropy) -> double
				{
					return entropy == 0.0 ? color : color / entropy;
				};

				if (bColor)
				{
					double fRed, fGreen, fBlue;
					double fEntropyRed, fEntropyGreen, fEntropyBlue;

					m_pEntropyCoverage->GetValue(i, j, fEntropyRed, fEntropyGreen, fEntropyBlue);
					m_pOutput->GetValue(i, j, fRed, fGreen, fBlue);

					fRed = ScaleColor(fRed, fEntropyRed);
					fGreen = ScaleColor(fGreen, fEntropyGreen);
					fBlue = ScaleColor(fBlue, fEntropyBlue);

					m_pOutput->SetValue(i, j, fRed, fGreen, fBlue);
				}
				else
				{
					double fGray, fEntropyGray;
					m_pEntropyCoverage->GetValue(i, j, fEntropyGray);
					m_pOutput->GetValue(i, j, fGray);
					m_pOutput->SetValue(i, j, ScaleColor(fGray, fEntropyGray));
				}
			}
		}
		m_pEntropyCoverage.reset();
		bResult = true;
	}

	return bResult;
}

/* ------------------------------------------------------------------- */

// Bayer drizzle gives each output pixel a different amount of each colour, so the
// stack has to be divided by those amounts.  They are only right if they are added up
// exactly as AvxStacking::stack() adds the pixels, so this goes over the pixels of the
// input frame, and spreads each of them over the same output pixels.
void DSS::addBayerDrizzleCoverage(C96BitFloatColorBitmap& coverage, const BayerDrizzleFrame& frame, QPromise<void>* const progress)
{
	const int width = coverage.Width();
	const int height = coverage.Height();
	const DSSRect resultRect{ 0, 0, width, height };

	float* const pRed = coverage.GetRedPixel(0, 0);
	float* const pGreen = coverage.GetGreenPixel(0, 0);
	float* const pBlue = coverage.GetBluePixel(0, 0);
	ZASSERTSTATE((reinterpret_cast<ptrdiff_t>(pRed) & (STD_or_BOOST::atomic_ref<float>::required_alignment - 1)) == 0);
	ZASSERTSTATE((reinterpret_cast<ptrdiff_t>(pRed + 1) & (STD_or_BOOST::atomic_ref<float>::required_alignment - 1)) == 0);
	ZASSERTSTATE((reinterpret_cast<ptrdiff_t>(pGreen) & (STD_or_BOOST::atomic_ref<float>::required_alignment - 1)) == 0);
	ZASSERTSTATE((reinterpret_cast<ptrdiff_t>(pBlue) & (STD_or_BOOST::atomic_ref<float>::required_alignment - 1)) == 0);

#pragma omp parallel default(shared) if(Multitask::GetNrProcessors() > 1)
	{
		// One for each thread, so that memory isn't allocated for every pixel
		PIXELDISPATCHVECTOR dispatches;
		dispatches.reserve(16);

#pragma omp for schedule(static, 250)
		for (int j = 0; j < frame.height; ++j)
		{
			for (int i = 0; i < frame.width; ++i)
			{
				const QPointF ptOut = frame.transform.transform(QPointF(i, j));
				if (!resultRect.contains(ptOut))
					continue;

				// Each pixel of the frame only has one colour
				float* plane = nullptr;
				switch (GetBayerColor(i, j, frame.cfaType, frame.xOffset, frame.yOffset))
				{
				case BAYER_RED:
					plane = pRed; break;
				case BAYER_GREEN:
					plane = pGreen; break;
				case BAYER_BLUE:
					plane = pBlue; break;
				default:
					continue;
				}

				// With 2x or 3x drizzle a pixel is spread over a larger area
				dispatches.clear();
				ComputePixelDispatch(ptOut, frame.transform.m_lPixelSizeMultiplier, dispatches);

				for (const CPixelDispatch& pixel : dispatches)
				{
					if (pixel.m_lX >= 0 && pixel.m_lX < width && pixel.m_lY >= 0 && pixel.m_lY < height)
					{
						// Atomic, as other threads can be adding to the same output pixel
						const size_t offset = static_cast<size_t>(width) * pixel.m_lY + pixel.m_lX;
						STD_or_BOOST::atomic_ref{ plane[offset] } += static_cast<float>(pixel.m_fPercentage);
					}
				}
			}
			if (progress != nullptr && omp_get_thread_num() == 0)
				progress->setProgressValue(j);
		}
	}
}

/* ------------------------------------------------------------------- */

// Sets the pixels that the frame only covers partly to zero.  Most stacking methods ignore zeros,
// but would use such a pixel as if it were a complete, but much darker one.  Where only a few
// frames overlap, as in a mosaic, that is visible as a dark line along the edge of each frame.
//
void DSS::clearIncompleteEdges(CMemoryBitmap& registered, const CPixelTransform& transform, const int width, const int height, const int margin)
{
	const bool isColor = !registered.IsMonochrome();
	forEachIncompletePixel(transform, width, height, margin, registered.Width(), registered.Height(), [&registered, isColor](const int x, const int y)
		{
			if (isColor)
				registered.SetPixel(x, y, 0.0, 0.0, 0.0);
			else
				registered.SetPixel(x, y, 0.0);
		});
}

/* ------------------------------------------------------------------- */

bool CStackingEngine::AdjustBayerDrizzleCoverage()
{
	ZFUNCTRACE_RUNTIME();

	if (bayerDrizzleFrames.empty())
		return false;

	ZTRACE_RUNTIME("Adjust Bayer Drizzle Coverage");

	std::unique_ptr<C96BitFloatColorBitmap> pCover = std::make_unique<C96BitFloatColorBitmap>();
	pCover->Init(m_rcResult.width(), m_rcResult.height());

	QString strText = QCoreApplication::translate("StackingEngine", "Stacking - Adjust Bayer - Compute adjustment", "IDS_STACKING_COMPUTINGADJUSTMENT");
	if (m_pProgress != nullptr)
		m_pProgress->beginMain(strText, static_cast<int>(bayerDrizzleFrames.size()), false);

	for (int lNrBitmaps = 1; const DSS::BayerDrizzleFrame& frame : bayerDrizzleFrames)
	{
		if (m_pProgress != nullptr)
		{
			strText = QCoreApplication::translate("StackingEngine", "Compute adjustment %1 of %2", "IDS_COMPUTINGADJUSTMENT").arg(lNrBitmaps).arg(bayerDrizzleFrames.size());
			m_pProgress->setMainProgress(lNrBitmaps, strText);
			subBar(m_pProgress)->setProgressRange(0, frame.height);
		}

		DSS::addBayerDrizzleCoverage(*pCover, frame, subBar(m_pProgress));

		if (m_pProgress != nullptr && omp_get_thread_num() == 0)
			m_pProgress->endSub();
		++lNrBitmaps;
	}

	bayerDrizzleFrames.clear();

	if (m_pProgress != nullptr)
	{
		strText = QCoreApplication::translate("StackingEngine", "Stacking - Adjust Bayer - Apply adjustment", "IDS_STACKING_APPLYINGADJUSTMENT");
		m_pProgress->beginMain(strText, 2, false);
		strText = QCoreApplication::translate("StackingEngine", "Compute maximum adjustment", "IDS_STACKING_COMPUTEMAXADJUSTMENT");
		subBar(m_pProgress)->setProgressRange(0, m_rcResult.width() * m_rcResult.height());
		startProgressText(subBar(m_pProgress), strText);
	}

	//
	// Compute the maximum coverage
	//
	double fMaxCoverage = 0;
	BitmapIteratorConst<const C96BitFloatColorBitmap*> it{ pCover.get() };
	for (int j = 0; j < m_rcResult.height(); j++)
	{
		it.Reset(0, j);
		for (int i = 0; i < m_rcResult.width(); i++, ++it)
		{
			double fRedCover, fGreenCover, fBlueCover;

//				pCover->GetValue(i, j, fRedCover, fGreenCover, fBlueCover);
			it.GetPixel(fRedCover, fGreenCover, fBlueCover);

			fMaxCoverage = std::max(fMaxCoverage, fRedCover);
			fMaxCoverage = std::max(fMaxCoverage, fGreenCover);
			fMaxCoverage = std::max(fMaxCoverage, fBlueCover);
		}

		if (m_pProgress != nullptr)
			subBar(m_pProgress)->setProgressValue(j * m_rcResult.width());
	}

	if (m_pProgress != nullptr)
	{
		m_pProgress->endSub();
		m_pProgress->mainBar().setProgressValue(1);
		strText = QCoreApplication::translate("StackingEngine", "Applying adjustment", "IDS_STACKING_APPLYADJUSTMENT");
		subBar(m_pProgress)->setProgressRange(0, m_rcResult.width() * m_rcResult.height());
		startProgressText(subBar(m_pProgress), strText);
	}

	//
	// Adjust the coverage of all pixels
	//
	BitmapIterator<std::shared_ptr<CMemoryBitmap>> outIt{ m_pOutput };
	for (int j = 0; j < m_rcResult.height(); j++)
	{
		it.Reset(0, j);
		outIt.Reset(0, j);
		for (int i = 0; i < m_rcResult.width(); i++, ++it, ++outIt)
		{
			double fRedCover, fGreenCover, fBlueCover;
			double fRed, fGreen, fBlue;

//				pCover->GetValue(i, j, fRedCover, fGreenCover, fBlueCover);
			it.GetPixel(fRedCover, fGreenCover, fBlueCover);
//				m_pOutput->GetValue(i, j, fRed, fGreen, fBlue);
			outIt.GetPixel(fRed, fGreen, fBlue);

			if (fRedCover > 0)
				fRed *= fMaxCoverage / fRedCover;
			if (fGreenCover > 0)
				fGreen *= fMaxCoverage / fGreenCover;
			if (fBlueCover > 0)
				fBlue *= fMaxCoverage / fBlueCover;

//				m_pOutput->SetValue(i, j, fRed, fGreen, fBlue);
			outIt.SetPixel(fRed, fGreen, fBlue);
		}

		if (m_pProgress != nullptr)
			subBar(m_pProgress)->setProgressValue(j * m_rcResult.width());
	}

	if (m_pProgress != nullptr)
		m_pProgress->endSub();

	return true;
}

/* ------------------------------------------------------------------- */

bool CStackingEngine::SaveCalibratedAndRegisteredLightFrame(CMemoryBitmap* pBitmap) const
{
	ZFUNCTRACE_RUNTIME();

	bool				bResult = false;

	if (!currentLightFrame.empty() && pBitmap != nullptr)
	{
		const QFileInfo fileInfo(currentLightFrame);		
		const QString strPath(fileInfo.path() + QDir::separator());
		const QString strBaseName(fileInfo.completeBaseName());
		QString strOutputFile;

		if (m_IntermediateFileFormat == IFF_TIFF)
			strOutputFile = strPath + strBaseName + ".reg.tif";
		else
		{
			strOutputFile = strPath + strBaseName + ".reg.fits";
		}
		strOutputFile = QDir::toNativeSeparators(strOutputFile);

		if (m_pProgress)
		{
			const QString strText(QCoreApplication::translate("StackingEngine", "Saving Registered and Calibrated image in %1", "IDS_SAVINGINTERMEDIATE").arg(strOutputFile));
		}
		const QString description("Registered and Calibrated light frame");
		if (m_IntermediateFileFormat == IFF_TIFF)
		{
			bResult = WriteTIFF(strOutputFile.toStdU16String(), pBitmap, subBar(m_pProgress), TF_UNKNOWN, TC_NONE, description,
				pTaskInfo->m_lISOSpeed, pTaskInfo->m_lGain, pTaskInfo->m_fExposure, pTaskInfo->m_fAperture
			);
		}
		else
		{
			bResult = WriteFITS(strOutputFile.toStdU16String(), pBitmap, subBar(m_pProgress), description,
				pTaskInfo->m_lISOSpeed, pTaskInfo->m_lGain, pTaskInfo->m_fExposure
			);
		}

		if (m_pProgress)
			m_pProgress->endSub();
	}

	return bResult;
};


bool CStackingEngine::SaveCalibratedLightFrame(std::shared_ptr<CMemoryBitmap> pBitmap) const
{
	ZFUNCTRACE_RUNTIME();

	bool				bResult = false;

	if (!currentLightFrame.empty() && static_cast<bool>(pBitmap))
	{
		const QFileInfo fileInfo(currentLightFrame);
		const QString strPath(fileInfo.path() + QDir::separator());
		const QString strBaseName(fileInfo.completeBaseName());
		QString strOutputFile;

		if (m_IntermediateFileFormat == IFF_TIFF)
			strOutputFile = strPath + strBaseName + ".cal.tif";
		else
		{
			strOutputFile = strPath + strBaseName + ".cal.fits";
		}
		strOutputFile = QDir::toNativeSeparators(strOutputFile);

		if (m_pProgress)
		{
			const QString strText(QCoreApplication::translate("StackingEngine", "Saving Calibrated image in %1", "IDS_SAVINGCALIBRATED").arg(strOutputFile));
		}

		std::shared_ptr<CMemoryBitmap> pOutBitmap;

		if (m_bSaveCalibratedDebayered)
		{
			// Debayer the image
			if (!DebayerPicture(pBitmap.get(), pOutBitmap, subBar(m_pProgress)))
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
		const QString description("Calibrated light frame");
		if (m_IntermediateFileFormat == IFF_TIFF)
		{
			bResult = WriteTIFF(strOutputFile.toStdU16String(), pOutBitmap.get(), subBar(m_pProgress), TF_UNKNOWN, TC_NONE, description,
				pTaskInfo->m_lISOSpeed, pTaskInfo->m_lGain, pTaskInfo->m_fExposure, pTaskInfo->m_fAperture
			);
		}
		else
		{
			bResult = WriteFITS(strOutputFile.toStdU16String(), pOutBitmap.get(), subBar(m_pProgress), description,
				pTaskInfo->m_lISOSpeed, pTaskInfo->m_lGain, pTaskInfo->m_fExposure
			);
		}

		if ((CFATransform == CFAT_SUPERPIXEL) && pCFABitmapInfo)
			pCFABitmapInfo->UseSuperPixels(true);
	
		if (m_pProgress)
			m_pProgress->endSub();
	}

	return bResult;
};


bool CStackingEngine::SaveDeltaImage( CMemoryBitmap* pBitmap) const
{
	ZFUNCTRACE_RUNTIME();

	bool				bResult = false;

	if (!currentLightFrame.empty() && pBitmap != nullptr)
	{
		const QFileInfo fileInfo(currentLightFrame);
		const QString strPath(fileInfo.path() + QDir::separator());
		const QString strBaseName(fileInfo.completeBaseName());
		QString strOutputFile;

		if (m_IntermediateFileFormat == IFF_TIFF)
			strOutputFile = strPath + strBaseName + ".cosmetic.tif";
		else
		{
			strOutputFile = strPath + strBaseName + ".cosmetic.fits";
		}
		strOutputFile = QDir::toNativeSeparators(strOutputFile);

		if (m_pProgress)
			subBar(m_pProgress)->setProgressRange(0, 0);
		
		const QString description("Delta Cosmetic Image");
		if (m_IntermediateFileFormat == IFF_TIFF)
			bResult = WriteTIFF(strOutputFile.toStdU16String(), pBitmap, subBar(m_pProgress), TF_UNKNOWN, TC_NONE, description);
		else
			bResult = WriteFITS(strOutputFile.toStdU16String(), pBitmap, subBar(m_pProgress), description);
		if (m_pProgress)
			m_pProgress->endSub();
	}

	return bResult;
};


bool CStackingEngine::SaveCometImage(CMemoryBitmap* pBitmap) const
{
	ZFUNCTRACE_RUNTIME();

	bool bResult = false;

	if (!currentLightFrame.empty() && pBitmap != nullptr)
	{
		const QFileInfo fileInfo(currentLightFrame);
		const QString strPath(fileInfo.path() + QDir::separator());
		const QString strBaseName(fileInfo.completeBaseName());
		QString strOutputFile;

		if (m_IntermediateFileFormat == IFF_TIFF)
			strOutputFile = strPath + strBaseName + ".Comet.tif";
		else
		{
			strOutputFile = strPath + strBaseName + ".Comet.fits";
		}
		strOutputFile = QDir::toNativeSeparators(strOutputFile);

		if (m_pProgress)
		{
			const QString strText(QCoreApplication::translate("StackingEngine", "Saving Calibrated image in %1", "IDS_SAVINGCALIBRATED").arg(strOutputFile));
		}
		const QString description("Comet alone");
		if (m_IntermediateFileFormat == IFF_TIFF)
			bResult = WriteTIFF(strOutputFile.toStdU16String(), pBitmap, subBar(m_pProgress), description);
		else
			bResult = WriteFITS(strOutputFile.toStdU16String(), pBitmap, subBar(m_pProgress), description);
		if (m_pProgress)
			m_pProgress->endSub();
	}

	return bResult;
};


bool CStackingEngine::SaveCometlessImage(CMemoryBitmap* pBitmap) const
{
	ZFUNCTRACE_RUNTIME();

	bool bResult = false;

	if (!currentLightFrame.empty() && pBitmap != nullptr)
	{
		const QFileInfo fileInfo(currentLightFrame);
		const QString strPath(fileInfo.path() + QDir::separator());
		const QString strBaseName(fileInfo.completeBaseName());
		QString strOutputFile;

		if (m_IntermediateFileFormat == IFF_TIFF)
			strOutputFile = strPath + strBaseName + ".Cometless.tif";
		else
		{
			strOutputFile = strPath + strBaseName + ".Cometless.fits";
		}
		strOutputFile = QDir::toNativeSeparators(strOutputFile);

		if (m_pProgress)
		{
			const QString strText(QCoreApplication::translate("StackingEngine", "Saving Calibrated image in %1", "IDS_SAVINGCALIBRATED").arg(strOutputFile));
		}

		const QString description("Cometless image");
		if (m_IntermediateFileFormat == IFF_TIFF)
			bResult = WriteTIFF(strOutputFile.toStdU16String(), pBitmap, subBar(m_pProgress), description);
		else
			bResult = WriteFITS(strOutputFile.toStdU16String(), pBitmap, subBar(m_pProgress), description);

		if (m_pProgress)
			m_pProgress->endSub();
	}

	return bResult;
}


namespace
{
	class CStackTask final
	{
	public:
		CEntropyInfo m_EntropyWindow{};
		std::shared_ptr<CMemoryBitmap> m_pTempBitmap{};
	private:
		QPromise<void>* m_pProgress;
		std::shared_ptr<CMemoryBitmap> m_pBitmap;
		CPixelTransform m_PixTransform{};
		CTaskInfo* pStackTaskInfo{ nullptr };
		BackgroundCalibrator const& bgCal;
		DSSRect m_rcResult{};
		std::shared_ptr<CMemoryBitmap> m_pOutput{};
		AvxEntropy* m_pAvxEntropy{ nullptr };
		int m_lPixelSizeMultiplier{ 0 };

	public:
		CStackTask() = delete;
		~CStackTask() = default;
		// Note: pBitmap and bgc are by-value and will be moved into the member variables.
		explicit CStackTask(std::shared_ptr<CMemoryBitmap> pBitmap, BackgroundCalibrator const& bgc, QPromise<void>* pProgress) :
			m_pProgress{ pProgress },
			m_pBitmap{ std::move(pBitmap) },
			bgCal{ bgc }
		{}
		CStackTask(CStackTask const&) = delete;

		void init(CPixelTransform const& pixTr, CTaskInfo *pTi, DSSRect const& rect, int const pixSize, std::shared_ptr<CMemoryBitmap> pOut, AvxEntropy *pEnt);
		void process();
	};

	void CStackTask::init(CPixelTransform const& pixTr, CTaskInfo* pTi, DSSRect const& rect, int const pixSize, std::shared_ptr<CMemoryBitmap> pOut, AvxEntropy* pEnt)
	{
		m_PixTransform = pixTr;
		pStackTaskInfo = pTi;
		m_rcResult = rect;
		m_lPixelSizeMultiplier = pixSize;
		static_assert(!std::is_reference_v<decltype(pOut)>);
		m_pOutput = std::move(pOut);
		m_pAvxEntropy = pEnt;
	}

	void CStackTask::process()
	{
		ZFUNCTRACE_RUNTIME();
		const int height = m_pBitmap->Height();
		const int nrProcessors = Multitask::GetNrProcessors();
		constexpr int lineBlockSize = 50;
		int progress = 0;
		std::atomic_bool runOnlyOnce{ false };

		AvxStacking avxStacking(0, 0, *m_pBitmap, *m_pTempBitmap, m_rcResult, *m_pAvxEntropy);

#pragma omp parallel for default(shared) firstprivate(avxStacking) if(nrProcessors > 1) // No "schedule" clause gives fastest result.
		for (int row = 0; row < height; row += lineBlockSize)
		{
			const int endRow = std::min(row + lineBlockSize, height);
			avxStacking.init(row, endRow);
			avxStacking.stack(m_PixTransform, *pStackTaskInfo, bgCal, m_pOutput, m_lPixelSizeMultiplier);

			if (runOnlyOnce.exchange(true) == false) // If it was false before -> we are the first one.
				ZTRACE_RUNTIME("AvxStacking::stack %d rows in chunks of size %d", height, lineBlockSize);

			if (omp_get_thread_num() == 0 && m_pProgress != nullptr)
				m_pProgress->setProgressValue(progress += nrProcessors * lineBlockSize);
		}
	}

} // namespace

std::shared_ptr<CMultiBitmap> CStackingEngine::CreateMasterLightMultiBitmap(const CMemoryBitmap* pInBitmap, const bool bColor)
{
	ZFUNCTRACE_RUNTIME();
	if (dynamic_cast<const C96BitColorBitmap*>(pInBitmap) != nullptr || dynamic_cast<const C32BitGrayBitmap*>(pInBitmap) != nullptr)
		if (bColor)
			return std::make_shared<CColorMultiBitmapT<std::uint32_t, float>>();
		else
			return std::make_shared<CGrayMultiBitmapT<std::uint32_t, float>>();
	else if (dynamic_cast<const C96BitFloatColorBitmap*>(pInBitmap) != nullptr || dynamic_cast<const C32BitFloatGrayBitmap*>(pInBitmap) != nullptr)
		if (bColor)
			return std::make_shared<CColorMultiBitmapT<float, float>>();
		else
			return std::make_shared<CGrayMultiBitmapT<float, float>>();
	else
		if (bColor)
			return std::make_shared<CColorMultiBitmapT<std::uint16_t, float>>();
		else
			return std::make_shared<CGrayMultiBitmapT<std::uint16_t, float>>();
}


template <class FutureType>
std::pair<bool, FutureType> CStackingEngine::StackLightFrame(
	std::shared_ptr<CMemoryBitmap> pInBitmap, const size_t bitmapIndex, CPixelTransform& PixTransform, double fExposure, bool bComet, FutureType futureForWrite
)
{
	ZFUNCTRACE_RUNTIME();

	const auto ProgressStart2 = [pPrg = m_pProgress](auto&& textGenerator, const int hundredPercent)
	{
		if (pPrg == nullptr)
			return;
		subBar(pPrg)->setProgressRange(0, hundredPercent);
		if (hundredPercent > 1)
			if (const QString text = std::invoke(textGenerator); !text.isEmpty())
				startProgressText(subBar(pPrg), text);
	};

	bool bResult = false;
	QString strText;
	const bool isFirstLightframe{ m_lNrStacked == 0 };
	std::shared_ptr<CMemoryBitmap> pBitmap;

	// Two cases : Bayer Drizzle or not Bayer Drizzle - that is the question
	if (static_cast<bool>(pInBitmap) && pTaskInfo != nullptr)
	{
		C16BitGrayBitmap* pGrayBitmap = dynamic_cast<C16BitGrayBitmap*>(pInBitmap.get());
		if (pGrayBitmap != nullptr && pGrayBitmap->GetCFATransformation() == CFAT_AHD)
		{
			// Start by demosaicing the input bitmap
			ProgressStart2([] { return QCoreApplication::translate("StackingEngine", "Interpolating with Adaptive Homogeneity Directed (AHD)", "IDS_AHDDEMOSAICING"); }, 0);
			AHDDemosaicing<std::uint16_t>(pGrayBitmap, pBitmap, subBar(m_pProgress));
		}
		else
			pBitmap = pInBitmap;

		// -------------------- Background calibration model initialisation ----------------------

		ProgressStart2([] { return QCoreApplication::translate("StackingEngine", "Computing Background Calibration parameters", "IDS_COMPUTINGBACKGROUNDCALIBRATION"); }, 1);

		// In a mosaic the sky backgrounds have been matched already, and backgroundCalib has been set
		// up with the reference frame.
		const bool isSkyMatched = !isMixedStack && bitmapIndex < mosaicSkyOffsets.size();
		if (isFirstLightframe && !isSkyMatched)
		{
			this->backgroundCalib = std::make_shared<BackgroundCalibrator>(makeBackgroundCalibrator(CAllStackingTasks::GetBackgroundCalibrationInterpolation(),
				CAllStackingTasks::GetBackgroundCalibrationMode(), CAllStackingTasks::GetRGBBackgroundCalibrationMethod(), 1.0));
		}
		if (isSkyMatched && mosaicSkyOffsets[bitmapIndex].has_value())
		{
			const auto& offset = *mosaicSkyOffsets[bitmapIndex];
			backgroundCalib->setSkyOffsets(offset[0], offset[1], offset[2]);
		}
		// The background calibration of a mixed stack is done after resampling, by applyBrightness().  If it is
		// enabled that always uses an offset, whatever the settings say: see measureMixedBrightness().
		else if (!isMixedStack)
		{
			const bool isReference = isFirstLightframe && !isSkyMatched;
			backgroundCalib->calculateModelParameters(*pBitmap, isReference, isReference ? currentLightFrame.generic_u8string().c_str() : nullptr);
		}

		CStackTask StackTask{ pBitmap, *backgroundCalib, subBar(m_pProgress) };

		// Create the output bitmap
		const int lHeight = pBitmap->Height();
		const bool bColor = !pBitmap->IsMonochrome() || pBitmap->IsCFA();

		// The bilinear interpolation gives correct colours up to the border, but super pixels
		// leaves the outermost pixels empty, and AHD has less to go by there.
		const bool isBilinear = pGrayBitmap != nullptr && pGrayBitmap->GetCFATransformation() == CFAT_BILINEAR;
		// With channel combination the light has been made grey already, so assume the worst.
		const bool isGreyCFA = isMixedStack && m_bChannelMode && DSS::isColourLight(bitmapsToStack[bitmapIndex]);
		const int margin = (pInBitmap->IsCFA() && !isBilinear) || isGreyCFA ? 1 : 0;

		if (pGrayBitmap != nullptr && pTaskInfo->m_Method == MBP_FASTAVERAGE)
		{
			if (pGrayBitmap->GetCFATransformation() == CFAT_RAWBAYER)
			{
				// A coverage is needed with Bayer Drizzle
				bayerDrizzleFrames.emplace_back(PixTransform, pBitmap->Width(), pBitmap->Height(),
					pGrayBitmap->GetCFAType(), pGrayBitmap->xOffset(), pGrayBitmap->yOffset());
			}
		}
		else if (pTaskInfo->m_Method == MBP_ENTROPYAVERAGE)
		{
			// A coverage is needed with Entropy Average
			if (!static_cast<bool>(m_pEntropyCoverage))
			{
				if (bColor)
					m_pEntropyCoverage = std::make_shared<C96BitFloatColorBitmap>();
				else
					m_pEntropyCoverage = std::make_shared<C32BitFloatGrayBitmap>();

				m_pEntropyCoverage->Init(m_rcResult.width(), m_rcResult.height());
			}
		}

		// Compute entropy window info

		if (pTaskInfo->m_Method == MBP_ENTROPYAVERAGE)
		{
			ProgressStart2([] { return QCoreApplication::translate("StackingEngine", "Computing Entropy", "IDS_COMPUTINGENTROPY"); }, 0);
			StackTask.m_EntropyWindow.Init(pBitmap, 10, subBar(m_pProgress));
		}

		// Create a master light to enable stacking
		if (static_cast<bool>(m_pMasterLight) == false)
		{
			// Create a master light ... but not from the input bitmap
			// -> use Gray scale or Color depending on the bColor parameter
			// In a mixed stack the lights may have different types, so float is used for all of them
			if (isMixedStack && bColor)
				m_pMasterLight = std::make_shared<CColorMultiBitmapT<float, float>>();
			else if (isMixedStack)
				m_pMasterLight = std::make_shared<CGrayMultiBitmapT<float, float>>();
			else
				m_pMasterLight = CreateMasterLightMultiBitmap(pInBitmap.get(), bColor);
			m_pMasterLight->SetProcessingMethod(pTaskInfo->m_Method, pTaskInfo->m_fKappa, pTaskInfo->m_lNrIterations);
			m_pMasterLight->SetNrBitmaps(m_lNrCurrentStackable);

			if (m_bCometStacking && m_bCreateCometImage)
				m_pMasterLight->SetHomogenization(true);
		}

		if (static_cast<bool>(m_pMasterLight))
		{
			std::shared_ptr<CMemoryBitmap> pTmpBitmap = m_pMasterLight->CreateNewMemoryBitmap();
			if (static_cast<bool>(pTmpBitmap))
			{
				pTmpBitmap->Init(m_rcResult.width(), m_rcResult.height());
				pTmpBitmap->SetISOSpeed(pBitmap->GetISOSpeed());
				pTmpBitmap->SetGain(pBitmap->GetGain());
				pTmpBitmap->SetExposure(pBitmap->GetExposure());
				pTmpBitmap->SetNrFrames(pBitmap->GetNrFrames());

				StackTask.m_pTempBitmap = std::move(pTmpBitmap);
			}
		}

		// Create output bitmap only when necessary (full 32 bits float)
		if (pTaskInfo->m_Method == MBP_FASTAVERAGE || pTaskInfo->m_Method == MBP_ENTROPYAVERAGE || pTaskInfo->m_Method == MBP_MAXIMUM)
		{
			if (!static_cast<bool>(m_pOutput))
			{
				// Allocate output bitmap
				if (bColor)
					m_pOutput = std::make_shared<C96BitFloatColorBitmap>();
				else
					m_pOutput = std::make_shared<C32BitFloatGrayBitmap>();

				m_pOutput->Init(m_rcResult.width(), m_rcResult.height());
				if (pTaskInfo->m_Method == MBP_FASTAVERAGE)
					nrCoveringLights.assign(static_cast<size_t>(m_rcResult.width()) * m_rcResult.height(), 0);
			}
		}

		if (static_cast<bool>(StackTask.m_pTempBitmap))
		{
			ProgressStart2([] { return QString{}; }, lHeight);

			AvxEntropy avxEntropy(*pBitmap, StackTask.m_EntropyWindow, m_pEntropyCoverage.get());

			if (isMixedStack)
			{
				const LightFrameInfo& light = bitmapsToStack[bitmapIndex];
				const DSS::SkyResampler resampler{ light.gridCorrection.applyTo(resultGrid), DSS::bestSolution(light), light.IsSuperPixel() ? 2 : 1, margin };
				if (!resampler.resample(*pBitmap, *StackTask.m_pTempBitmap))
					throw std::runtime_error{ "The light frame can't be resampled: " + light.filePath.string() };
				// In a mosaic the sky backgrounds have been matched already.  If that wasn't possible for
				// this light, it gets the same median as the others.
				if (isFirstLightframe && mosaicSkyOffsets.empty())
					mixedReferenceSky.reset();
				const bool isMatched = bitmapIndex < mosaicSkyOffsets.size() && mosaicSkyOffsets[bitmapIndex].has_value();
				DSS::applyBrightness(*StackTask.m_pTempBitmap, light.brightnessFactors, isMatched ? *mosaicSkyOffsets[bitmapIndex] :
					DSS::backgroundOffsets(*StackTask.m_pTempBitmap, light.brightnessFactors, CAllStackingTasks::GetBackgroundCalibrationMode(),
						CAllStackingTasks::GetRGBBackgroundCalibrationMethod(), mixedReferenceSky));
			}
			else
			{
				StackTask.init(PixTransform, pTaskInfo, m_rcResult, m_lPixelSizeMultiplier, m_pOutput, std::addressof(avxEntropy));
				StackTask.process();
			}

			//
			// Some methods don't need this: entropy average takes into account how much of these pixels
			// the frame covers, fast average has its own way to leave them out (see below), and for the
			// maximum a pixel that is too dark does no harm.
			//
			if (!isMixedStack && pTaskInfo->m_Method != MBP_ENTROPYAVERAGE && pTaskInfo->m_Method != MBP_FASTAVERAGE && pTaskInfo->m_Method != MBP_MAXIMUM)
			{
				DSS::clearIncompleteEdges(*StackTask.m_pTempBitmap, PixTransform, pBitmap->Width(), pBitmap->Height(), margin);
			}

			if (m_bCreateCometImage)
			{
				// At this point - remove the stars
				//RemoveStars(StackTask.m_pTempBitmap, PixTransform, vStars);
			}
			else if (static_cast<bool>(m_pComet) && bComet)
			{
				// Subtract the comet from the light frame
				ShiftAndSubtract(StackTask.m_pTempBitmap, m_pComet, subBar(m_pProgress), -PixTransform.m_fXCometShift, -PixTransform.m_fYCometShift);
			}

			//
			// The averages need to know which pixels the light covers, to leave it out for the others.
			// With Bayer drizzle each pixel gets only some of the colours from a light, so these are added as
			// they are.  AdjustBayerDrizzleCoverage() corrects that in the end.
			//
			const auto findCoverage = [&]() -> DSS::FrameCoverage
			{
				if (isMixedStack)
					return DSS::FrameCoverage::ofPixels(*StackTask.m_pTempBitmap);
				if (pGrayBitmap != nullptr && pGrayBitmap->GetCFATransformation() == CFAT_RAWBAYER)
					return DSS::FrameCoverage::everything(m_rcResult.width(), m_rcResult.height());
				return DSS::FrameCoverage::ofFrame(PixTransform, pBitmap->Width(), pBitmap->Height(), margin, m_rcResult.width(), m_rcResult.height());
			};
			const bool isFastAverage = pTaskInfo->m_Method == MBP_FASTAVERAGE;
			const DSS::FrameCoverage coverage = isFastAverage ? findCoverage() : DSS::FrameCoverage::everything(0, 0);

			// First try AVX accelerated code, if not supported -> run conventional code.
			AvxAccumulation avxAccumulation(m_rcResult, *pTaskInfo, *StackTask.m_pTempBitmap, m_pOutput, avxEntropy);
			const int avxResult = avxAccumulation.accumulate(coverage, nrCoveringLights);

			if (this->pTaskInfo->m_Method == MBP_FASTAVERAGE)
			{
				if (avxResult != 0) // AVX code didn't run.
				{
					// Use the result to average
					for (int j = 0; j < m_rcResult.height(); j++)
					{
						for (const auto [begin, end] : coverage.row(j))
						{
							for (int i = begin; i < end; i++)
							{
								std::uint16_t& nrLights = nrCoveringLights[static_cast<size_t>(j) * m_rcResult.width() + i];
								if (bColor)
								{
									double			fOutRed, fOutGreen, fOutBlue;
									double			fNewRed, fNewGreen, fNewBlue;

									m_pOutput->GetPixel(i, j, fOutRed, fOutGreen, fOutBlue);
									StackTask.m_pTempBitmap->GetPixel(i, j, fNewRed, fNewGreen, fNewBlue);
									fOutRed = (fOutRed * nrLights + fNewRed) / (nrLights + 1.0);
									fOutGreen = (fOutGreen * nrLights + fNewGreen) / (nrLights + 1.0);
									fOutBlue = (fOutBlue * nrLights + fNewBlue) / (nrLights + 1.0);
									m_pOutput->SetPixel(i, j, fOutRed, fOutGreen, fOutBlue);
								}
								else
								{
									double			fOutGray;
									double			fNewGray;

									m_pOutput->GetPixel(i, j, fOutGray);
									StackTask.m_pTempBitmap->GetPixel(i, j, fNewGray);
									fOutGray = (fOutGray * nrLights + fNewGray) / (nrLights + 1.0);
									m_pOutput->SetPixel(i, j, fOutGray);
								}
								++nrLights;
							}
						}
					}
				}
			}
			else if (pTaskInfo->m_Method == MBP_MAXIMUM)
			{
				if (avxResult != 0)
				{
					// Use the result to maximize
					for (int j = 0; j < m_rcResult.height(); j++)
					{
						for (int i = 0; i < m_rcResult.width(); i++)
						{
							if (bColor)
							{
								double			fOutRed, fOutGreen, fOutBlue;
								double			fNewRed, fNewGreen, fNewBlue;

								m_pOutput->GetPixel(i, j, fOutRed, fOutGreen, fOutBlue);
								StackTask.m_pTempBitmap->GetPixel(i, j, fNewRed, fNewGreen, fNewBlue);
								fOutRed = max(fOutRed, fNewRed);
								fOutGreen = max(fOutGreen, fNewGreen);
								fOutBlue = max(fOutBlue, fNewBlue);;
								m_pOutput->SetPixel(i, j, fOutRed, fOutGreen, fOutBlue);
							}
							else
							{
								double			fOutGray;
								double			fNewGray;

								m_pOutput->GetPixel(i, j, fOutGray);
								StackTask.m_pTempBitmap->GetPixel(i, j, fNewGray);
								fOutGray = max(fOutGray, fNewGray);
								m_pOutput->SetPixel(i, j, fOutGray);
							}
						}
					}
				}
			}
			else if ((pTaskInfo->m_Method != MBP_ENTROPYAVERAGE) && static_cast<bool>(m_pMasterLight) && static_cast<bool>(StackTask.m_pTempBitmap))
			{
				if (futureForWrite.valid())
					std::ignore = futureForWrite.get();
				const auto writeTask = [masterLight = this->m_pMasterLight](std::shared_ptr<CMemoryBitmap> tempBitmap) -> bool {
					return masterLight->AddBitmap(tempBitmap.get(), nullptr);
				};
//				m_pMasterLight->AddBitmap(StackTask.m_pTempBitmap.get(), subBar(m_pProgress));
				if (pTaskInfo->m_Method == MBP_AUTOADAPTIVE)
					m_pMasterLight->addCoverage(findCoverage());
				futureForWrite = std::async(std::launch::async, writeTask, StackTask.m_pTempBitmap);
			}

			if (m_bSaveIntermediate && !m_bCreateCometImage)
			{
				// Save the pTempBitmap to a TIFF File
				StackTask.m_pTempBitmap->m_ExtraInfo = pInBitmap->m_ExtraInfo;
				StackTask.m_pTempBitmap->m_DateTime  = pInBitmap->m_DateTime;
				SaveCalibratedAndRegisteredLightFrame(StackTask.m_pTempBitmap.get());
			}

			m_fTotalExposure += fExposure;
			bResult = true;
		}
		else
		{
			// Error - not enough memory
			bResult = false;
		}

		if (m_pProgress != nullptr)
			m_pProgress->endSub();
	}

	return std::make_pair(bResult, std::move(futureForWrite));
}

// The rectangle that contains all the lights of a mixed stack, or nullopt if that isn't possible
std::optional<DSSRect> CStackingEngine::computeMixedMosaicRectangle() const
{
	std::vector<DSS::LightArea> lights;
	for (const LightFrameInfo& light : bitmapsToStack)
		if (!light.m_bDisabled)
			lights.emplace_back(DSS::bestSolution(light), light.m_lWidth, light.m_lHeight);
	return DSS::boundingRectangle(makeGrid(m_lPixelSizeMultiplier, DSSRect{}), lights);
}

bool CStackingEngine::computeResultRectangle(CAllStackingTasks& tasks)
{
	bool bContinue = true;
	{
		STACKINGMODE stackingMode = tasks.getStackingMode();

		switch (stackingMode)
		{
		case SM_MOSAIC:
		{
			fs::path strDrive;
			QString strFreeSpace;
			QString strNeededSpace;

			if (isMixedStack)
			{
				//
				// A light with a wide field can be enormous at the scale of a long telescope
				//
				const auto rectangle = computeMixedMosaicRectangle();
				const auto nrPixels = rectangle ? static_cast<std::int64_t>(rectangle->width()) * rectangle->height() : 0;
				if (nrPixels <= 0 || nrPixels > std::numeric_limits<int>::max())
				{
					DSSBase::instance()->reportError(QCoreApplication::translate("StackingEngine",
						"The mosaic would be too large.  Choose a reference frame with a coarser image scale, or reduce the drizzle factor."), "");
					return false;
				}
				m_rcResult = *rectangle;

				// Ask only once if the colour and the mono lights are stacked separately
				constexpr std::int64_t VeryLarge = 500'000'000;
				if (nrPixels > VeryLarge && m_pProgress != nullptr && stackedKind.value_or(true) && !m_pProgress->warning(
					QCoreApplication::translate("StackingEngine", "The mosaic will have %1 x %2 pixels, and needs a lot of memory and time.  "
						"It will be smaller if you choose a reference frame with a coarser image scale.").arg(m_rcResult.width()).arg(m_rcResult.height()) +
					QCoreApplication::translate("StackingEngine", "\nDo you really want to continue?", "IDS_WANTTOCONTINUE")))
					return false;
			}
			else
				m_rcResult = computeLargestRectangle();
			std::uintmax_t neededSpace;
			std::uintmax_t freeSpace;
			DSSRect rcResult;

			rcResult.setCoords(m_rcResult.left / m_lPixelSizeMultiplier, m_rcResult.top / m_lPixelSizeMultiplier,
				m_rcResult.right / m_lPixelSizeMultiplier, m_rcResult.bottom / m_lPixelSizeMultiplier);

			neededSpace = tasks.computeNecessaryDiskSpace(rcResult);
			if (isMixedStack)
				neededSpace *= 2;	// These have 32 bits per channel, and not 16
			freeSpace = tasks.AvailableDiskSpace(strDrive);

			if (m_pProgress != nullptr && (neededSpace > freeSpace))
			{
				SpaceToQString(freeSpace, strFreeSpace);
				SpaceToQString(neededSpace, strNeededSpace);

				const QString strText(QCoreApplication::translate("StackingEngine", "The process needs temporarily %1 of free space on the %2 drive.\nOnly %3 are available on this drive.", "IDS_RECAP_WARNINGDISKSPACE").arg(strNeededSpace).arg(QString::fromWCharArray(strDrive.wstring().c_str())).arg(strFreeSpace) +
									  QCoreApplication::translate("StackingEngine", "\nDo you really want to continue?", "IDS_WANTTOCONTINUE"));
				bContinue = m_pProgress->warning(strText);
			}
		} break;

		case SM_INTERSECTION:
		{
			bool found;
			if (isMixedStack)
			{
				const int width = bitmapsToStack.front().RenderedWidth() * m_lPixelSizeMultiplier;
				const int height = bitmapsToStack.front().RenderedHeight() * m_lPixelSizeMultiplier;
				std::vector<DSS::LightArea> lights;
				for (const LightFrameInfo& light : bitmapsToStack)
					if (!light.m_bDisabled)
						lights.emplace_back(DSS::bestSolution(light), light.m_lWidth, light.m_lHeight);
				const auto common = DSS::commonRectangle(makeGrid(m_lPixelSizeMultiplier, DSSRect{ 0, 0, width, height }), width, height, lights);
				found = common.has_value();
				if (found)
					m_rcResult = *common;
			}
			else
				found = computeSmallestRectangle(m_rcResult);
			if (!found)
			{
				// Fall back to normal rectangle
				// In colour mode the reference frame (always first) sets the size, even if it is not stacked
				// (and in a mixed stack, as its solution is that of the grid)
				const size_t lBitmapIndice = (!m_bChannelMode && !isMixedStack && bitmapsToStack[0].m_bDisabled) ? 1 : 0;
				
				m_rcResult.setCoords(0, 0,
					bitmapsToStack[lBitmapIndice].RenderedWidth() * m_lPixelSizeMultiplier,
					bitmapsToStack[lBitmapIndice].RenderedHeight() * m_lPixelSizeMultiplier);
				//m_rcResult.left = m_rcResult.top = 0;
				//m_rcResult.right = m_vBitmaps[lBitmapIndice].RenderedWidth() * m_lPixelSizeMultiplier;
				//m_rcResult.bottom = m_vBitmaps[lBitmapIndice].RenderedHeight() * m_lPixelSizeMultiplier;
			};
		} break;

		case SM_CUSTOM:
		{
			tasks.getCustomRectangle(m_rcResult);
			m_rcResult.left *= m_lPixelSizeMultiplier;
			m_rcResult.right *= m_lPixelSizeMultiplier;
			m_rcResult.top *= m_lPixelSizeMultiplier;
			m_rcResult.bottom *= m_lPixelSizeMultiplier;
		} break;

		case SM_NORMAL:
		{
			const size_t lBitmapIndex = (!m_bChannelMode && !isMixedStack && bitmapsToStack.cbegin()->m_bDisabled) ? 1 : 0;

			m_rcResult.setCoords(0, 0,
				bitmapsToStack[lBitmapIndex].RenderedWidth() * m_lPixelSizeMultiplier,
				bitmapsToStack[lBitmapIndex].RenderedHeight() * m_lPixelSizeMultiplier);
			//m_rcResult.left = m_rcResult.top = 0;
			//m_rcResult.right = m_vBitmaps[lBitmapIndex].RenderedWidth() * m_lPixelSizeMultiplier;
			//m_rcResult.bottom = m_vBitmaps[lBitmapIndex].RenderedHeight() * m_lPixelSizeMultiplier;
		} break;
		default: break;

		} // switch

		if (isMixedStack)
			resultGrid = makeGrid(m_lPixelSizeMultiplier, m_rcResult);

		ZTRACE_RUNTIME("Computed image rectangle m_rcResult. left = %ld, top = %ld, right = %ld, bottom = %ld",
			m_rcResult.left, m_rcResult.top, m_rcResult.right, m_rcResult.bottom);
	}
	return bContinue;
}

namespace {
	// Applies the brightness and the red and blue scales of the RAW/FITS settings
	void applyImageAdjustment(CMemoryBitmap* const rawPtr)
	{
		ZTRACE_RUNTIME("Apply image adjustment");
		Workspace workspace{};

		auto greenFactor = workspace.value("RawDDP/Brightness", 1.0).toDouble();
		auto redFactor = greenFactor * workspace.value("RawDDP/RedScale", 1.0).toDouble();
		auto blueFactor = greenFactor * workspace.value("RawDDP/BlueScale", 1.0).toDouble();
		ZTRACE_RUNTIME("Image adjustment factors: R=%f, G=%f, B=%f", redFactor, greenFactor, blueFactor);

		if (1.0 != redFactor || 1.0 != greenFactor || 1.0 != blueFactor)
		{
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
	}
}

//
// Works out by how much the sky background of the frames of a mosaic differs, using the areas
// where they overlap, see MosaicSky.h.  The offsets are applied by the background calibration.
//
// As the offset of a frame depends on all the others, the frames need to be read and calibrated
// here once before the stacking starts.  Does nothing if there is no background calibration.
//
// Returns false if it was cancelled.
//
bool CStackingEngine::matchMosaicSky(CAllStackingTasks& tasks)
{
	ZFUNCTRACE_RUNTIME();

	mosaicSkyOffsets.clear();
	// Channel combination scales the frames to the reference frame, and stacks each filter by itself.  In a mixed
	// stack that isn't a problem, as the lights are compared by way of the sky.
	if (tasks.getStackingMode() != SM_MOSAIC || (m_bChannelMode && !isMixedStack) || CAllStackingTasks::GetBackgroundCalibrationMode() == BCM_NONE)
		return true;
	//
	// In a mixed stack the sky of colour and mono lights can't be compared, so this is called for each kind.
	// Then the first light of that kind takes the place of the reference frame.
	//
	int referenceIndex = 0;
	if (isMixedStack)
	{
		const auto first = std::ranges::find_if(bitmapsToStack, [this](const LightFrameInfo& light) { return isStackedNow(light); });
		if (first == bitmapsToStack.end() || m_lNrCurrentStackable < 2)
			return true;
		referenceIndex = static_cast<int>(std::distance(bitmapsToStack.begin(), first));
	}
	else if (m_lNrStackable < 2 || bitmapsToStack[0].m_bDisabled)
		return true;

	const QString strText(QCoreApplication::translate("StackingEngine", "Matching the sky background of the frames"));
	if (m_pProgress != nullptr)
		m_pProgress->beginMain(strText, isMixedStack ? m_lNrCurrentStackable : static_cast<int>(m_lNrStackable), true);

	auto calibrator = std::make_shared<BackgroundCalibrator>(makeBackgroundCalibrator(CAllStackingTasks::GetBackgroundCalibrationInterpolation(),
		CAllStackingTasks::GetBackgroundCalibrationMode(), CAllStackingTasks::GetRGBBackgroundCalibrationMethod(), 1.0));

	const auto readFrame = [this](const int index) -> std::shared_ptr<CMemoryBitmap>
	{
		std::shared_ptr<CMemoryBitmap> bitmap;
		if (!::LoadFrame(bitmapsToStack[index].filePath, PICTURETYPE_LIGHTFRAME, nullptr, bitmap))
			bitmap.reset();
		return bitmap;
	};

	std::vector<DSS::SkyMap> skyMaps(bitmapsToStack.size());
	int cellSize = 0;
	int nrMeasured = 0;
	DSS::WCSInfo grid;
	if (isMixedStack)
	{
		const LightFrameInfo& gridFrame = bitmapsToStack.front();
		grid = makeGrid(1.0, DSSRect{});
		cellSize = DSS::skyCellSize(gridFrame.RenderedWidth(), gridFrame.RenderedHeight());
		// There must be enough pixels in a cell of the light with the coarsest scale too
		constexpr double Smallest = 16.0;
		for (const LightFrameInfo& light : bitmapsToStack)
			if (isStackedNow(light))
				cellSize = std::max(cellSize, static_cast<int>(std::ceil(Smallest * light.solvedPixelScale() * (light.IsSuperPixel() ? 2 : 1) / grid.pixelScale())));
	}

	// The frames whose masters are the same are measured together. Those of the reference frame need to be
	// the first ones, as its size determines the size of the cells.
	const int referenceStack = tasks.FindStackID(bitmapsToStack[referenceIndex].filePath);
	std::vector<const CStackingInfo*> stacks;
	for (const CStackingInfo& stack : tasks.m_vStacks)
	{
		if (stack.m_pLightTask == nullptr || stack.m_pLightTask->m_vBitmaps.empty())
			continue;
		if (stack.m_pLightTask->m_dwTaskID == static_cast<uint>(referenceStack))
			stacks.insert(stacks.begin(), &stack);
		else
			stacks.push_back(&stack);
	}

	const BlackPointSetting blackPoint;
	for (const CStackingInfo* const stack : stacks)
	{
		blackPoint.set(*stack);
		std::vector<int> indexes;
		for (const CFrameInfo& frame : stack->m_pLightTask->m_vBitmaps)
		{
			const int index = findBitmapIndex(frame.filePath);
			if (index >= 0 && isStackedNow(bitmapsToStack[index]) && skyMaps[index].empty())
				indexes.push_back(index);
		}
		if (indexes.empty())
			continue;
		std::ranges::sort(indexes);	// So the reference frame is the first one

		CMasterFrames masterFrames;
		masterFrames.LoadMasters(*stack, subBar(m_pProgress));

		// Read the next frame while the current one is processed
		auto nextFrame = std::async(std::launch::async, readFrame, indexes[0]);
		for (size_t i = 0; i < indexes.size(); ++i)
		{
			std::shared_ptr<CMemoryBitmap> bitmap = nextFrame.get();
			if (i + 1 < indexes.size())
				nextFrame = std::async(std::launch::async, readFrame, indexes[i + 1]);

			if (m_pProgress != nullptr)
			{
				m_pProgress->setMainProgress(++nrMeasured, strText);
				if (m_pProgress->isCanceled())
					return false;
			}

			const int index = indexes[i];
			const LightFrameInfo& lightFrame = bitmapsToStack[index];
			if (bitmap != nullptr)
			{
				masterFrames.ApplyAllMasters(bitmap, std::addressof(lightFrame.m_vStars), subBar(m_pProgress));
				applyImageAdjustment(bitmap.get());
			}
			if (isMixedStack)
			{
				if (bitmap != nullptr && m_bChannelMode)
					bitmap = DSS::makeStackingGrey(bitmap, 0, 0, subBar(m_pProgress));
				if (bitmap != nullptr)
					skyMaps[index] = DSS::measureSky(*bitmap, grid, DSS::bestSolution(lightFrame), lightFrame.IsSuperPixel() ? 2 : 1, lightFrame.brightnessFactors, cellSize);
				continue;
			}
			if (index == 0)
			{
				if (bitmap == nullptr)
					return true;	// Nothing to compare with
				cellSize = DSS::skyCellSize(bitmap->Width(), bitmap->Height());
				calibrator->calculateModelParameters(*bitmap, true, lightFrame.filePath.generic_u8string().c_str());
			}
			if (cellSize == 0)
				return true;	// The reference frame isn't among the frames to be stacked
			if (bitmap != nullptr)
				skyMaps[index] = DSS::measureSky(*bitmap, CPixelTransform{ lightFrame.m_BilinearParameters }, cellSize);
		}
	}

	if (isMixedStack)
	{
		if (skyMaps[referenceIndex].empty())
			return true;	// Nothing to compare with
		// matchSky() expects the reference frame to be the first
		std::swap(skyMaps[0], skyMaps[referenceIndex]);
		mosaicSkyOffsets = DSS::matchSky(skyMaps);
		std::swap(mosaicSkyOffsets[0], mosaicSkyOffsets[referenceIndex]);

		// With the RGB calibration the sky of all the lights is also changed to grey
		const auto sky = DSS::skyLevel(skyMaps[0]);
		mixedReferenceSky = DSS::commonSkyLevel(sky, CAllStackingTasks::GetBackgroundCalibrationMode(), CAllStackingTasks::GetRGBBackgroundCalibrationMethod());
		for (auto& offset : mosaicSkyOffsets)
			for (size_t c = 0; offset && c < sky.size(); ++c)
				(*offset)[c] += (*mixedReferenceSky)[c] - sky[c];
	}
	else
	{
		mosaicSkyOffsets = DSS::matchSky(skyMaps);
		backgroundCalib = std::move(calibrator);
	}

	for (size_t i = 0; i < mosaicSkyOffsets.size(); ++i)
	{
		if (!isStackedNow(bitmapsToStack[i]))
			continue;
		const std::string file = bitmapsToStack[i].filePath.filename().string();
		if (const auto& offset = mosaicSkyOffsets[i])
			ZTRACE_RUNTIME("Sky offsets of %s: red = %.2f, green = %.2f, blue = %.2f", file.c_str(), (*offset)[0], (*offset)[1], (*offset)[2]);
		else
			ZTRACE_RUNTIME("%s doesn't overlap the other frames enough to match its sky background, using its median", file.c_str());
	}
	return true;
}

bool CStackingEngine::StackAll(CAllStackingTasks& tasks, std::shared_ptr<CMemoryBitmap>& rpBitmap)
{
	ZFUNCTRACE_RUNTIME();
	bool bResult = false;
	bool bContinue = true;

	m_lNrStacked = 0;
	GetResultISOSpeed();
	GetResultGain();
	GetResultDateTime();
	GetResultExtraInfo();

	m_vCometShifts.clear();
	try
	{
		if (m_hasFixedRect)
		{
			m_rcResult = m_rcFixed;
			if (isMixedStack)
				resultGrid = makeGrid(m_lPixelSizeMultiplier, m_rcResult);
		}
		else
			bContinue = computeResultRectangle(tasks);

		// With comet + stars this function is called twice, but the offsets stay the same
		if (bContinue && mosaicSkyOffsets.empty())
		{
			bContinue = matchMosaicSky(tasks);
			if (bContinue && !mosaicSkyOffsets.empty() && m_pProgress != nullptr)
				m_pProgress->beginMain(QCoreApplication::translate("StackingEngine", "Stacking", "IDS_STACKING"), m_lNrCurrentStackable + 1, true);
		}

		if (bContinue)
		{
			// Iterate all light tasks until everything is done
			bool bEnd = false;
			bool bStop = false;
			QString strText;

			const BlackPointSetting blackPoint;
			int lFirstTaskID = bitmapsToStack.empty() ? 0 : tasks.FindStackID(bitmapsToStack.cbegin()->filePath);

			while (!bEnd)
			{
				bEnd = true;
				const CStackingInfo* pStackingInfo = nullptr;

				for (size_t i = 0; i < tasks.m_vStacks.size() && bEnd; i++)
				{
					if (tasks.m_vStacks[i].m_pLightTask != nullptr)
					{
						if (lFirstTaskID != 0)
						{
							if (tasks.m_vStacks[i].m_pLightTask->m_dwTaskID == static_cast<uint>(lFirstTaskID))
							{
								bEnd = false;
								lFirstTaskID = 0;
								pStackingInfo = tasks.m_vStacks.data() + i;
							}
						}
						else if (!tasks.m_vStacks[i].m_pLightTask->m_bDone)
						{
							bEnd = false;
							pStackingInfo = tasks.m_vStacks.data() + i;
						}
					}
				}

				// Don't load the master files if none of the lights are wanted this time
				if (stackedKind.has_value() && pStackingInfo != nullptr && std::ranges::none_of(pStackingInfo->m_pLightTask->m_vBitmaps, [this](const CFrameInfo& frame)
					{
						const int index = findBitmapIndex(frame.filePath);
						return index >= 0 && isStackedNow(bitmapsToStack[static_cast<size_t>(index)]);
					}))
				{
					pStackingInfo->m_pLightTask->m_bDone = true;
					continue;
				}

				if (pStackingInfo != nullptr && pStackingInfo->m_pLightTask != nullptr && !pStackingInfo->m_pLightTask->m_vBitmaps.empty())
				{
					// Do stack these
					blackPoint.set(*pStackingInfo);
					CMasterFrames MasterFrames;
					MasterFrames.LoadMasters(*pStackingInfo, subBar(m_pProgress));

					this->pTaskInfo = pStackingInfo->m_pLightTask;

					if (pTaskInfo->m_Method == MBP_AVERAGE && !m_bCreateCometImage && !static_cast<bool>(m_pComet))
					{
						pTaskInfo->m_Method = MBP_FASTAVERAGE;
					}

					// bitmapsToStack:
					// Is a vector<LightFrameInfo>, so it contains the bi-linear alignment parameters, the image quality, etc.
					// It is sorted by quality.
					//
					// pStackingInfo->m_pLightTask->m_vBitmaps:
					// Is a vector<FrameInfo>, so it contains only basic information, like file path, picture type, etc.
					//
					// FYI: LightFrameInfo derives from FrameInfo.

					const auto GetLightframeInfoIndexes = [this](FRAMEINFOVECTOR const& frameInfoVector) -> std::vector<int>
					{
						constexpr bool UseQualityOrder = true;

						std::vector<int> indexes(frameInfoVector.size());
						std::ranges::transform(frameInfoVector, indexes.begin(), [this](CFrameInfo const& frameInfo) { return findBitmapIndex(frameInfo.filePath); });
						// Indexes contains the indexes of the frameInfoVector into the vector bitmapsToStack.
						if constexpr (UseQualityOrder)
							std::ranges::sort(indexes);
						// After sorting, the light frames are sorted by quality, because bitmapsToStack is sorted by quality.
						return indexes;
					};

					const auto ReadTask = [this, lightFrameIndexes = GetLightframeInfoIndexes(pStackingInfo->m_pLightTask->m_vBitmaps)](
						const size_t lightFrameNdx, QPromise<void>* pProgress
					) -> std::pair<std::shared_ptr<CMemoryBitmap>, int>
					{
						if (lightFrameNdx >= lightFrameIndexes.size())
							return { {}, -1 };
						const int bitmapNdx = lightFrameIndexes[lightFrameNdx]; // That's the index into the vector this->bitmapsToStack.
						if (bitmapNdx < 0)
							return { {}, -1 };
						const auto& lightframeInfo = this->bitmapsToStack[bitmapNdx];
						if (!isStackedNow(lightframeInfo))
							return { {}, -1 };

						ZTRACE_RUNTIME("StackingEngine: Reading %s", lightframeInfo.filePath.generic_u8string().c_str());

						std::shared_ptr<CMemoryBitmap> rpBmp;
						if (::LoadFrame(lightframeInfo.filePath, PICTURETYPE_LIGHTFRAME, pProgress, rpBmp))
							return { rpBmp, bitmapNdx };
						else
							return { {}, -1 };
					};

					auto futureForRead = std::async(std::launch::deferred, ReadTask, 0, subBar(m_pProgress)); // Load first lightframe synchronously.
					const auto firstBitmap = bitmapsToStack.cbegin();

					using T = std::future<bool>;
					T futureForWriteTempFile{};

					for (size_t i = 0; i < pStackingInfo->m_pLightTask->m_vBitmaps.size() && !bStop; ++i)
					{
						auto [pBitmap, bitmapNdx] = futureForRead.get();
						futureForRead = std::async(std::launch::async, ReadTask, i + 1, nullptr); // Immediately load next lightframe asynchronously (need to set progress pointer to null).

						if (bitmapNdx < 0)
							continue;

						const auto& lightframeInfo = bitmapsToStack[bitmapNdx];
#if(0)
						if (pBitmap->IsMonochrome())
						{
							auto deb{ qDebug() };
							if (pBitmap->IsCFA())
								deb.nospace() << "CFA light frame: ";
							else
								deb.nospace() << "Mono light frame: ";
							deb << lightframeInfo.filePath.generic_u8string().c_str() << Qt::endl;
							for (size_t ix = 0; ix < 12; ix++)
								deb << " " << pBitmap->getValue(ix, 0);
						}
						else
						{
							auto deb{ qDebug() };
							deb.nospace() << "RGB light frame: " << lightframeInfo.filePath.generic_u8string().c_str() << Qt::endl;
							for (size_t ix = 0; ix < 4; ix++)
							{
								auto [r, g, b] = pBitmap->getValues(ix, 0);
								deb << r << " " << g << " " << b << Qt::endl;
							}
						}
#endif

						CPixelTransform PixTransform{ lightframeInfo.m_BilinearParameters };

						bool doStack = true;
						if (m_bCometStacking || m_bCreateCometImage)
						{
							if (firstBitmap->m_bComet && lightframeInfo.m_bComet)
								PixTransform.ComputeCometShift(firstBitmap->m_fXComet, firstBitmap->m_fYComet,
									lightframeInfo.m_fXComet, lightframeInfo.m_fYComet, false, lightframeInfo.m_bTransformedCometPosition);
							else
								doStack &= (!m_bCreateCometImage);
						}
						else if (static_cast<bool>(m_pComet))
						{
							if (firstBitmap->m_bComet && lightframeInfo.m_bComet)
								PixTransform.ComputeCometShift(firstBitmap->m_fXComet, firstBitmap->m_fYComet,
									lightframeInfo.m_fXComet, lightframeInfo.m_fYComet, true, lightframeInfo.m_bTransformedCometPosition);
						}
						if (!doStack)
							continue;

						PixTransform.SetShift(-m_rcResult.left, -m_rcResult.top);
						PixTransform.SetPixelSizeMultiplier(m_lPixelSizeMultiplier);

						if (m_pProgress != nullptr)
						{
							m_pProgress->setMainProgress(m_lNrStacked + 1, QCoreApplication::translate(
								"StackingEngine", "Stacking %1 of %2 - Offset [%3,%4] - Angle : %5\xc2\xb0 ", "IDS_STACKING_PICTURE")
								.arg(m_lNrStacked + 1).arg(m_lNrCurrentStackable).arg(lightframeInfo.m_fXOffset, 0, 'f', 1).arg(lightframeInfo.m_fYOffset, 0, 'f', 1)
								.arg(lightframeInfo.m_fAngle * 180 / std::numbers::pi, 0, 'f', 1));
						}

						if (lightframeInfo.m_lNrChannels == 3)
							strText = QCoreApplication::translate("StackingEngine", "Stacking %1 bit/ch %2 light frame\n%3", "IDS_STACKRGBLIGHT").arg(lightframeInfo.m_lBitsPerChannel).arg(lightframeInfo.m_strInfos).arg(QString::fromStdU16String(lightframeInfo.filePath.generic_u16string()));
						else
							strText = QCoreApplication::translate("StackingEngine", "Stacking %1 bits gray %2 light frame\n%3", "IDS_STACKGRAYLIGHT").arg(lightframeInfo.m_lBitsPerChannel).arg(lightframeInfo.m_strInfos).arg(QString::fromStdU16String(lightframeInfo.filePath.generic_u16string()));

						ZTRACE_RUNTIME(strText);
						// First apply transformations
						MasterFrames.ApplyAllMasters(pBitmap, std::addressof(lightframeInfo.m_vStars), subBar(m_pProgress));

						applyImageAdjustment(pBitmap.get());

						// Here save the calibrated light frame if needed
						currentLightFrame = lightframeInfo.filePath;

						std::shared_ptr<CMemoryBitmap> pDelta = ApplyCosmetic(pBitmap, m_PostCalibrationSettings, subBar(m_pProgress));
						if (m_bSaveCalibrated)
							SaveCalibratedLightFrame(pBitmap);
						if (static_cast<bool>(pDelta))
							SaveDeltaImage(pDelta.get());

						// Bayer drizzle gives one colour per pixel, which can't be resampled: interpolate instead
						if (auto* const cfa = dynamic_cast<CCFABitmapInfo*>(pBitmap.get());
							isMixedStack && cfa != nullptr && cfa->GetCFATransformation() == CFAT_RAWBAYER)
							cfa->UseBilinear(true);

						// Every light is stacked as a grey image when combining colours,
						// at the pixel scale of the reference frame.  In a mixed stack the size
						// stays as it is, as the resampler takes care of the scale.
						if (m_bChannelMode && isMixedStack)
							pBitmap = DSS::makeStackingGrey(pBitmap, 0, 0, subBar(m_pProgress));
						else if (m_bChannelMode)
							pBitmap = DSS::makeStackingGrey(pBitmap, lightframeInfo.StackedWidth(), lightframeInfo.StackedHeight(), subBar(m_pProgress));

#if (0)
						qDebug() << "Calibrated light:";
						if (pBitmap->IsMonochrome())
						{
							auto deb{ qDebug() };
							deb.nospace();
							for (size_t ix = 0; ix < 12; ix++)
								deb << " " << pBitmap->getValue(ix, 0);
						}
						else
						{
							for (size_t ix = 0; ix < 4; ix++)
							{
								auto [r, g, b] = pBitmap->getValues(ix, 0);
								qDebug().nospace() << r << " " << g << " " << b;
							}
						}
#endif


						// Stack
						auto [stackSuccess, f] = StackLightFrame<T>(pBitmap, static_cast<size_t>(bitmapNdx), PixTransform, lightframeInfo.m_fExposure, lightframeInfo.m_bComet, std::move(futureForWriteTempFile));
						futureForWriteTempFile = std::move(f);
						bStop = !stackSuccess;
						m_lNrStacked++;

						if (m_bCreateCometImage)
							m_vCometShifts.emplace_back(static_cast<int>(m_vCometShifts.size()), PixTransform.m_fXCometShift, PixTransform.m_fYCometShift);

						if (m_pProgress != nullptr)
						{
							m_pProgress->endSub();
							bStop = bStop || m_pProgress->isCanceled();
						}
					}
					if (futureForWriteTempFile.valid())
						std::ignore = futureForWriteTempFile.get(); // Wait for last temp file to be written.
					pStackingInfo->m_pLightTask->m_bDone = true;
					bEnd = bStop;
				}
			}

			bResult = !bStop;

			// Clear the cache
			ClearTaskCache();

			if (bResult)
			{
				if (static_cast<bool>(m_pMasterLight) && m_pMasterLight->GetNrAddedBitmaps() != 0)
					ComputeBitmap();
				AdjustEntropyCoverage();
				AdjustBayerDrizzleCoverage();

				if (static_cast<bool>(m_pOutput))
				{
					m_pOutput->SetExposure(m_fTotalExposure);
					m_pOutput->SetISOSpeed(m_lISOSpeed);
					m_pOutput->SetGain(m_lGain);
					m_pOutput->SetNrFrames(m_lNrStacked);
					m_pOutput->m_DateTime = m_DateTime;
					m_pOutput->m_ExtraInfo = m_ExtraInfo;

					rpBitmap = m_pOutput;
				}
				else
					bResult = false;
			}

			pTaskInfo = nullptr;
		}
	}
	catch (std::exception & e)
	{
		const QString errorMessage(e.what());
		DSSBase::instance()->reportError(errorMessage, "");
	}
	catch (ZException& e)
	{
		QString errorMessage;
		if (e.locationAtIndex(0))
		{
			errorMessage = QCoreApplication::translate("Kernel",
				"Exception %1 thrown from %2 Function : %3() Line : %4\n\n %5")
				.arg(e.name())
				.arg(e.locationAtIndex(0)->fileName())
				.arg(e.locationAtIndex(0)->functionName())
				.arg(e.text(0));
		}
		else
		{
			errorMessage = QCoreApplication::translate("Kernel",
				"Exception %1 thrown from an unknown Function.\n\n%2")
				.arg(e.name())
				.arg(e.text(0));
		}
		DSSBase::instance()->reportError(errorMessage, "", DSSBase::Severity::Critical);
	}
	catch (...)
	{
		const QString errorMessage(QCoreApplication::translate("Kernel", "Unknown exception caught"));
		DSSBase::instance()->reportError(errorMessage, "");
	}

	// Clear everything
	m_pOutput.reset();
	m_pEntropyCoverage.reset();
	nrCoveringLights = {};

	if (!bResult)
		rpBitmap.reset();

	return bResult;
}

/* ------------------------------------------------------------------- */

// Whether the light is one of those that StackAll() is to stack
// With channel combination all the lights are made grey before they are stacked
bool CStackingEngine::isStackedInColour(const LightFrameInfo& light) const
{
	return !m_bChannelMode && DSS::isColourLight(light);
}

bool CStackingEngine::isStackedNow(const LightFrameInfo& light) const
{
	return !light.m_bDisabled && (!stackedKind.has_value() || isStackedInColour(light) == *stackedKind);
}

//
// Finds out what the lights of a mixed stack have to be multiplied by, so that the stars are equally bright
// whatever camera or telescope was used.  Mono lights are compared with each other, and not with
// the colour lights: see DSS::applyMonoLuminance().
//
void CStackingEngine::measureMixedBrightness()
{
	ZFUNCTRACE_RUNTIME();
	// The linear and rational background calibrations change the scale of the values, which would undo this
	if (CAllStackingTasks::GetBackgroundCalibrationMode() != BCM_NONE && CAllStackingTasks::GetBackgroundCalibrationInterpolation() != BCI_OFFSET)
		ZTRACE_RUNTIME("The background calibration uses an offset, as this is a mixed stack");

	const LightFrameInfo& gridFrame = bitmapsToStack.front();
	const DSS::WCSInfo grid = makeGrid(1.0, DSSRect{ 0, 0, gridFrame.RenderedWidth(), gridFrame.RenderedHeight() });
	const auto isSameGroup = [](const LightFrameInfo& left, const LightFrameInfo& right)
	{
		// The flux also depends on the exposure
		return left.IsCompatible(right) && DSS::isSameScale(left.solvedPixelScale(), right.solvedPixelScale()) &&
			left.m_lISOSpeed == right.m_lISOSpeed && left.m_lGain == right.m_lGain &&
			std::abs(left.m_fExposure - right.m_fExposure) <= 0.01 * std::max(left.m_fExposure, right.m_fExposure);
	};

	QStringList unmatched;
	for (const bool colour : { true, false })
	{
		std::vector<LightFrameInfo*> lights;
		std::vector<DSS::LightStars> stars;
		std::list<std::vector<DSS::FluxStar>> greyStars;	// Mustn't move, as stars refers to it
		std::vector<size_t> groupOf;
		std::vector<const LightFrameInfo*> groups;
		for (LightFrameInfo& light : bitmapsToStack)
		{
			if (light.m_bDisabled || isStackedInColour(light) != colour)
				continue;
			const auto group = std::ranges::find_if(groups, [&](const LightFrameInfo* const first) { return isSameGroup(*first, light); });
			groupOf.push_back(static_cast<size_t>(std::distance(groups.begin(), group)));
			if (group == groups.end())
				groups.push_back(&light);
			lights.push_back(&light);
			std::span<const DSS::FluxStar> fluxStars = light.fluxStars;
			if (m_bChannelMode)
			{
				// The light is made grey, see makeStackingGrey()
				auto& grey = greyStars.emplace_back(light.fluxStars);
				for (DSS::FluxStar& star : grey)
					std::ranges::fill(star.flux, (star.flux[0] + star.flux[1] + star.flux[2]) / 3.0);
				fluxStars = grey;
			}
			stars.push_back({ { DSS::bestSolution(light), light.m_lWidth, light.m_lHeight }, fluxStars });
		}
		if (groups.size() < 2)
			continue;

		// The others are adjusted to the reference frame.  If that isn't among these lights, to
		// those with the finest scale.
		size_t reference = 0;
		if (lights.front() != &bitmapsToStack.front())
			reference = static_cast<size_t>(std::distance(groups.begin(),
				std::ranges::min_element(groups, {}, [](const LightFrameInfo* const light) { return light->solvedPixelScale(); })));
		const auto brightness = DSS::measureBrightness(grid, stars, groupOf, reference);
		for (size_t group = 0; group < groups.size(); ++group)
		{
			const auto& [factors, nrStars, spread, measured] = brightness[group];
			ZTRACE_RUNTIME("Brightness of lights such as %s: %s, factors %.4f, %.4f, %.4f from %zu stars, spread %.3f",
				groups[group]->filePath.generic_u8string().c_str(), measured ? "matched" : "not matched", factors[0], factors[1], factors[2], nrStars, spread);
		}
		for (size_t i = 0; i < lights.size(); ++i)
		{
			lights[i]->brightnessFactors = brightness[groupOf[i]].factors;
			if (!brightness[groupOf[i]].measured)
				unmatched << QString::fromStdU16String(lights[i]->filePath.filename().generic_u16string());
		}
	}
	if (!unmatched.isEmpty())
		DSSBase::instance()->reportError(QCoreApplication::translate("StackingEngine",
			"The brightness of these light frames can't be adjusted to that of the others, as they have too few stars in common with them:\n%1")
			.arg(DSS::fileNamesForMessage(unmatched)), "", DSSBase::Severity::Warning);
}

//
// Stacks the lights of a mixed stack.  If there are both colour and mono lights, each kind is stacked by
// itself, so that they are only compared with their own kind (e.g. by kappa-sigma clipping).  Then the
// mono stack is used as luminance.
//
bool CStackingEngine::stackColourAndMono(CAllStackingTasks& tasks, std::shared_ptr<CMemoryBitmap>& rpBitmap)
{
	ZFUNCTRACE_RUNTIME();
	const auto nrColour = static_cast<int>(std::ranges::count_if(bitmapsToStack,
		[this](const LightFrameInfo& light) { return !light.m_bDisabled && isStackedInColour(light); }));
	const auto nrMono = static_cast<int>(std::ranges::count_if(bitmapsToStack,
		[this](const LightFrameInfo& light) { return !light.m_bDisabled && !isStackedInColour(light); }));
	measureMixedBrightness();
	if (nrColour == 0 || nrMono == 0)
	{
		const bool stacked = StackAll(tasks, rpBitmap);
		if (stacked && m_bChannelAlign)
			CChannelAlign::AlignChannels(rpBitmap, m_pProgress);
		if (stacked)
			DSS::limitToFullScale(*rpBitmap);
		return stacked;
	}

	const auto stackKind = [&](const bool colour, const int nrLights, std::shared_ptr<CMemoryBitmap>& result)
	{
		stackedKind = colour;
		m_lNrCurrentStackable = nrLights;
		mosaicSkyOffsets.clear();	// Those of the other kind
		tasks.ResetTasksStatus();
		if (m_pProgress != nullptr)
			m_pProgress->beginMain(colour ? QCoreApplication::translate("StackingEngine", "Stacking the colour light frames")
				: QCoreApplication::translate("StackingEngine", "Stacking the monochrome light frames"), nrLights + 1, true);
		const bool ok = StackAll(tasks, result);
		stackedKind.reset();
		return ok;
	};
	std::shared_ptr<CMemoryBitmap> colour, mono;
	if (!stackKind(true, nrColour, colour) || !stackKind(false, nrMono, mono))
		return false;

	// The mono lights would hide differences between the colours that this looks for
	if (m_bChannelAlign)
		CChannelAlign::AlignChannels(colour, m_pProgress);

	if (!DSS::applyMonoLuminance(*colour, *mono))
		DSSBase::instance()->reportError(QCoreApplication::translate("StackingEngine",
			"The monochrome light frames have too little in common with the colour light frames to compare their brightness, so they haven't been used."),
			"", DSSBase::Severity::Warning);
	DSS::limitToFullScale(*colour);
	// The second total includes the colour lights
	colour->SetExposure(m_fTotalExposure);
	colour->SetNrFrames(nrColour + nrMono);
	rpBitmap = colour;
	return true;
}

/* ------------------------------------------------------------------- */

bool CStackingEngine::StackLightFrames(CAllStackingTasks& tasks, DSS::ProgressBars* const pProgress, std::shared_ptr<CMemoryBitmap>& rpBitmap)
{
	ZFUNCTRACE_RUNTIME();
	// Channel combination stacks each filter by itself, using this function for the stacking
	if (tasks.isChannelCombining() && !m_bChannelMode)
		return stackChannels(tasks, pProgress, rpBitmap);

	bool bResult = false;
	bool bContinue = true;

	bayerDrizzleFrames.clear();
	mosaicSkyOffsets.clear();
	m_pProgress = pProgress;

	if (!prepareMixedStack(tasks))
	{
		m_pProgress = nullptr;
		return false;
	}

	// 1. compute light frames offsets
	// Only for registered light frame
	AddLightFramesToList(tasks);
	ComputeOffsets(tasks.getStackingMode() == SM_MOSAIC);

	// 2. disable non stackable light frames
	RemoveNonStackableLightFrames(tasks);

	if (pProgress != nullptr && (m_lNrStackable == 1) && (tasks.GetNrLightFrames() > 1))
	{
		const QString strText(QCoreApplication::translate("StackingEngine", "Only one frame (out of %1) will be stacked.\n\nYou should check/change the star detection threshold to detect more stars\nand help DeepSkyStacker find a transformation between the reference frame and the others.\n", "IDS_WARNING_ONLYONEFRAME").arg(tasks.GetNrLightFrames()) +
							  QCoreApplication::translate("StackingEngine", "\nDo you really want to continue?", "IDS_WANTTOCONTINUE"));
		bContinue = m_pProgress->warning(strText);
	}

	if (bContinue)
	{
		m_lNrCurrentStackable = m_lNrStackable;
		if (tasks.IsCometAvailable() && tasks.GetCometStackingMode() == CSM_COMETSTAR)
			 m_lNrCurrentStackable = m_lNrCometStackable;

		const QString strText(QCoreApplication::translate("StackingEngine", "Stacking", "IDS_STACKING"));
		if (pProgress != nullptr)
			pProgress->beginMain(strText, m_lNrCurrentStackable, true);

		// 3. do all pre-tasks (the one not already done by the registering process)
		bResult = m_lNrStackable != 0 && tasks.DoAllPreTasks(pProgress);

		// Again - in case pretasks change the progress settings
		if (pProgress != nullptr)
			pProgress->beginMain(strText, m_lNrCurrentStackable+1, true);	// SCS: Add one so we don't sit at 100% whilst processing the last one.

		// 4. Stack everything
		if (bResult)
		{
			if (tasks.IsCometAvailable() && (tasks.GetCometStackingMode() == CSM_COMETONLY || tasks.GetCometStackingMode() == CSM_COMETSTAR))
			{
				ZTRACE_RUNTIME("Doing Comet +/- Star stacking");
				m_bCometStacking = true;
				m_bCreateCometImage = (tasks.GetCometStackingMode()==CSM_COMETSTAR);
			}

			ZTRACE_RUNTIME("CreateCometImage: %s", m_bCreateCometImage ? "true" : "false");
			std::shared_ptr<CMemoryBitmap> pBitmap;
			bResult = isMixedStack ? stackColourAndMono(tasks, pBitmap) : StackAll(tasks, pBitmap);
			ZTRACE_RUNTIME("StackAll returned %s", bResult ? "true" : "false");


			if (bResult && tasks.IsCometAvailable() && tasks.GetCometStackingMode() == CSM_COMETSTAR)
			{
				ZTRACE_RUNTIME("Doing Comet and Star");
				if (m_bApplyFilterToCometImage)
				{
					auto p = GetFilteredImage(pBitmap.get(), 1, subBar(pProgress));
					pBitmap = p;

					CDirectionalImageFilter Filter;
					Filter.SetAngle(m_fStarTrailsAngle + std::numbers::pi / 2.0, 2);
					ZTRACE_RUNTIME("Applying Comet Angle filter");
					m_pComet = Filter.ApplyFilter(pBitmap.get(), subBar(pProgress));
				}
				else
					m_pComet = pBitmap;

				if (m_bSaveIntermediateCometImages)
					SaveCometImage(m_pComet.get());

				m_bCometStacking = false;
				m_bCreateCometImage = false;
				m_lNrCurrentStackable = m_lNrStackable;

				if (pProgress != nullptr)
					pProgress->beginMain(strText, m_lNrCurrentStackable, true);

				// Stack again but remove the comet before stacking
				tasks.ResetTasksStatus();
				bResult = StackAll(tasks, pBitmap);
				ZTRACE_RUNTIME("StackAll returned %s", bResult ? "true" : "false");

				if (m_bSaveIntermediateCometImages)
					SaveCometlessImage(pBitmap.get());

				// Then add the comet to the resulting image (simple addition combination)
				Add(pBitmap, m_pComet);
			}

			// stackColourAndMono() has done this already
			if (bResult && m_bChannelAlign && !isMixedStack)
			{
				CChannelAlign::AlignChannels(pBitmap, m_pProgress);
			}

			if (bResult)
				rpBitmap = pBitmap;
		}

		m_pProgress = nullptr;
		m_pEntropyCoverage.reset();
		m_pComet.reset();
	}
	return bResult;
}

/* ------------------------------------------------------------------- */

void CStackingEngine::ComputeOffsets(CAllStackingTasks& tasks, DSS::ProgressBars* pProgress)
{
	ZFUNCTRACE_RUNTIME();

	m_pProgress = pProgress;

	if (prepareMixedStack(tasks))
		AddLightFramesToList(tasks);
	else
		bitmapsToStack.clear();
	ComputeOffsets(tasks.getStackingMode() == SM_MOSAIC);

	m_pProgress = nullptr;
}


bool CStackingEngine::ComputeRectangle(CAllStackingTasks& tasks, DSS::ProgressBars* pProgress, DSSRect& rc)
{
	ZFUNCTRACE_RUNTIME();

	ComputeOffsets(tasks, pProgress);
	m_pProgress = pProgress;
	const bool ok = !bitmapsToStack.empty() && !bitmapsToStack.front().m_bDisabled && computeResultRectangle(tasks);
	m_pProgress = nullptr;
	rc = m_rcResult;
	return ok;
}


bool CStackingEngine::GetDefaultOutputFileName(fs::path& file, const fs::path& fileList, bool bTIFF) const
{
	ZFUNCTRACE_RUNTIME();

	constexpr const char AutoSave[] = "Autosave";

	// Retrieve the first light frame
	COutputSettings OutputSettings;
	CAllStackingTasks::GetOutputSettings(OutputSettings);
	bool bResult = OutputSettings.m_bOutput;
	fs::path folder = !bitmapsToStack.empty() ? bitmapsToStack[0].filePath : std::filesystem::path{}; // Use the folder of the first light frame.

	if (OutputSettings.m_bOtherFolder && !OutputSettings.m_strFolder.isEmpty())
	{
		folder = OutputSettings.m_strFolder.toStdU16String();
	}

	if (OutputSettings.m_bFileListFolder && !fileList.empty())
	{
		folder = fileList;
	}

	// bugfix for issue reported 2025-04-22, output folder being ignored.
	if (!fs::is_directory(folder))
	{
		// if the path contains a filename, remove it
		folder.remove_filename(); 
	}
	else
	{
		// if the path is just a path then add a terminal / as otherwise 
		// replace_filename() called below will remove the last element of the path by mistake.
		folder += "/"; 
	}

	//ZTRACE_RUNTIME("output folder is %s", folder.string().c_str());
	fs::path name{ file.stem() }; // Filename of the output file WITHOUT EXTENSION.
	bool addHyphen = false;

	if (name.empty())
	{
		if (OutputSettings.m_bAutosave || fileList.empty())
			name = AutoSave;
		else
		{
			name = fileList.stem();
			if (name.empty())
				name = AutoSave;
			else
				addHyphen = true;
		}
	}

	fs::path extension = bTIFF ? ".tif" : ".fits";
	fs::path outputFile{ folder };

	if (OutputSettings.m_bAppend)
	{
		int i = 0;
		bool fileExists = false;
		QString suffix;
		do
		{
			fs::path newName{ name }; // newName does not yet have an extension.
			if (i > 0)
			{
				suffix = QString(addHyphen ? "-%1" : "%1").arg(i, 3, 10, QLatin1Char('0'));
				newName += suffix.toStdU16String();
			}
			outputFile.replace_filename(newName += extension);

			fileExists = exists(outputFile);
			if (!fileExists)
				break;
			++i;
		}
		while (fileExists && (i < 1000));
	}
	else
	{
		outputFile.replace_filename(name.replace_extension(extension));
	}

	file = outputFile;
	//ZTRACE_RUNTIME("file is %s", outputFile.string().c_str());

	return bResult;
}


static void GetISOGainStrings(CTaskInfo* pTask, const QString& strISO, const QString& strGain, QString& strISOGainText, QString& strISOGainValue)
{
	if (pTask->HasISOSpeed())
	{
		ISOToString(pTask->m_lISOSpeed, strISOGainValue);
		strISOGainText = strISO;
	}
	else
	{
		GainToString(pTask->m_lGain, strISOGainValue);
		strISOGainText = strGain;
	}
}

void CStackingEngine::WriteDescription(CAllStackingTasks& tasks, const fs::path& outputFile) const
{
	ZFUNCTRACE_RUNTIME();

	COutputSettings	OutputSettings;
	tasks.GetOutputSettings(OutputSettings);
	if (!OutputSettings.m_bOutputHTML)
		return;

	const QFileInfo fileInfo(outputFile);
	const QString strOutputFile(QDir::toNativeSeparators(QString("%1%2%3.html").arg(fileInfo.path()).arg(QDir::separator()).arg(fileInfo.completeBaseName())));

	QFile file(strOutputFile);
	if (!file.open(QIODevice::Text | QIODevice::WriteOnly | QIODevice::Truncate))
		return;
	QByteArray buffer;
	QTextStream stream(&buffer);

	QString strTempText;

	stream << "<html>" << Qt::endl;
	stream << "<head>" << Qt::endl;
	stream << "<meta name=\"GENERATOR\" content=\"DeepSkyStacker\">";
	stream << "<title>DeepSkyStacker - " << fileInfo.completeBaseName() << "</title>";
	stream << "</head>" << Qt::endl;
	stream << "<body>" << Qt::endl;
	stream << "-> " << fileInfo.completeBaseName() << "<br><br>" << Qt::endl;

	// Stacking Mode
	stream << QCoreApplication::translate("StackRecap", "Stacking mode: ", "IDS_RECAP_STACKINGMODE");
	switch (tasks.getStackingMode())
	{
	case SM_NORMAL :
		stream << QCoreApplication::translate("StackRecap", "Standard", "IDS_RECAP_STACKINGMODE_NORMAL");
		break;
	case SM_MOSAIC :
		stream << QCoreApplication::translate("StackRecap", "Mosaic", "IDS_RECAP_STACKINGMODE_MOSAIC");
		break;
	case SM_INTERSECTION :
		stream << QCoreApplication::translate("StackRecap", "Intersection", "IDS_RECAP_STACKINGMODE_INTERSECTION");
		break;
	case SM_CUSTOM :
		stream << QCoreApplication::translate("StackRecap", "Custom Rectangle", "IDS_RECAP_STACKINGMODE_CUSTOM");
		break;
	default: break;
	};

	stream << "<br>";

	// Alignment method
	stream << QCoreApplication::translate("StackRecap", "Alignment method: ", "IDS_RECAP_ALIGNMENT");

	switch (tasks.GetAlignmentMethod())
	{
	case 0 :
	case 1 :
		stream << QCoreApplication::translate("StackRecap", "Automatic", "IDS_ALIGN_AUTO");
		break;
	case 2 :
		stream << QCoreApplication::translate("StackRecap", "Bilinear", "IDS_ALIGN_BILINEAR");
		break;
	case 3 :
		stream << QCoreApplication::translate("StackRecap", "Bisquared", "IDS_ALIGN_BISQUARED");
		break;
	case 4 :
		stream << QCoreApplication::translate("StackRecap", "Bicubic", "IDS_ALIGN_BICUBIC");
		break;
	case 5 :
		stream << QCoreApplication::translate("StackRecap", "No Alignment", "IDS_ALIGN_NONE");
		break;
	default: break;
	};
	stream << "<br>" << Qt::endl;

	// Drizzle ?
	const int dwDrizzle = tasks.GetPixelSizeMultiplier();
	if (dwDrizzle > 1)
	{
		stream << QCoreApplication::translate("StackRecap", "Drizzle x%1 enabled", "IDS_RECAP_DRIZZLE").arg(dwDrizzle);
		stream << "<br>" << Qt::endl;
	};

	// Comet
	if (tasks.IsCometAvailable())
	{
		COMETSTACKINGMODE	CometStackingMode;

		CometStackingMode = tasks.GetCometStackingMode();
		stream << QCoreApplication::translate("StackRecap", "Comet processing: ", "IDS_RECAP_COMETSTACKING");
		switch (CometStackingMode)
		{
		case CSM_STANDARD :
			stream << QCoreApplication::translate("StackRecap", "Align on stars (no specific processing)", "IDS_RECAP_COMETSTACKING_NONE");
			break;
		case CSM_COMETONLY :
			stream << QCoreApplication::translate("StackRecap", "Align on comet", "IDS_RECAP_COMETSTACKING_COMET");
			break;
		case CSM_COMETSTAR :
			stream << QCoreApplication::translate("StackRecap", "Align on stars and comet", "IDS_RECAP_COMETSTACKING_BOTH");
			break;
		default: break;
		};
		stream << "<br>" << Qt::endl;
	};

	// Post calibration settings
	CPostCalibrationSettings		pcs;

	tasks.GetPostCalibrationSettings(pcs);
	if (pcs.m_bHot)
	{
		stream << QCoreApplication::translate("StackRecap", "Cosmetic applied to hot pixels (Filter = %1 px, Detection Threshold = %L2%)<br>", "IDS_RECAP_COSMETICHOT").arg(pcs.m_lHotFilter).arg(pcs.m_fHotDetection);
		stream << "<br>" << Qt::endl;
	};
	if (pcs.m_bCold)
	{
		stream << QCoreApplication::translate("StackRecap", "Cosmetic applied to cold pixels (Filter = %1 px, Detection Threshold = %L2%)<br>", "IDS_RECAP_COSMETICCOLD").arg(pcs.m_lColdFilter).arg(pcs.m_fColdDetection);
		stream << "<br>" << Qt::endl;
	};

	if (pcs.m_bHot || pcs.m_bCold)
		stream << "<br><br>";

	// Now the list of tasks
	// int lTotalExposure = 0;
	QString				strBackgroundCalibration;
	QString				strPerChannelBackgroundCalibration;
	QString				strExposure;
	QString				strISOGainValue;
	QString				strISOGainText;
	QString				strISOText;
	QString				strGainText;
	QString				strYesNo;
	QString strYes(QCoreApplication::translate("StackingEngine", "Yes", "IDS_YES"));
	QString strNo(QCoreApplication::translate("StackingEngine", "No", "IDS_NO"));
	BACKGROUNDCALIBRATIONMODE	CalibrationMode;

	CalibrationMode = tasks.GetBackgroundCalibrationMode();

	strISOText = QCoreApplication::translate("StackRecap", "ISO", "IDS_ISO");
	strGainText = QCoreApplication::translate("StackRecap", "Gain", "IDS_GAIN");
	strBackgroundCalibration = QCoreApplication::translate("StackRecap", "RGB Channels Background Calibration: %1", "IDS_RECAP_BACKGROUNDCALIBRATION").arg((CalibrationMode == BCM_RGB) ? strYes : strNo);
	strPerChannelBackgroundCalibration = QCoreApplication::translate("StackRecap", "Per Channel Background Calibration: %1", "IDS_RECAP_PERCHANNELBACKGROUNDCALIBRATION").arg((CalibrationMode == BCM_PERCHANNEL) ? strYes : strNo);

	for (size_t i = 0; i < tasks.m_vStacks.size(); i++)
	{
		CStackingInfo& si = tasks.m_vStacks[i];

		if (si.m_pLightTask)
		{
			stream << "<table border='1px' cellspacing=0 cellpadding=5 width=100%%><tr><td>";
			int lTaskExposure = 0;

			for (size_t j = 0; j < si.m_pLightTask->m_vBitmaps.size(); j++)
			{
				lTaskExposure += static_cast<int>(si.m_pLightTask->m_vBitmaps[j].m_fExposure);
			}

			//lTotalExposure += lTaskExposure;

			strExposure = exposureToString(lTaskExposure);
			GetISOGainStrings(si.m_pLightTask, strISOText, strGainText, strISOGainText, strISOGainValue);

			QString strText(QCoreApplication::translate("StackRecap", "Stacking step %1<br>  ->%2 frames (%3: %4) - total exposure: ",
				"IDS_RECAP_STEP")
							.arg(i + 1)
							.arg(si.m_pLightTask->m_vBitmaps.size())
							.arg(strISOGainText)
							.arg(strISOGainValue));

			stream << "<a href=\"#Task" << i << "\">" << strText << "</a>";
			stream << strExposure << "<br>";
			stream << "<ul>" << strBackgroundCalibration << "<br>" << strPerChannelBackgroundCalibration << "</ul>";

			if (si.m_pLightTask->m_vBitmaps.size()>1)
			{
				FormatFromMethod(strTempText, si.m_pLightTask->m_Method, si.m_pLightTask->m_fKappa, si.m_pLightTask->m_lNrIterations);						
				stream << "<ul>" << QCoreApplication::translate("StackRecap", "Method: ", "IDS_RECAP_METHOD") << strTempText << "</ul>";					

				if ((si.m_pLightTask->m_Method != MBP_AVERAGE) &&
					(IsRawBayer() || IsFITSRawBayer()))
				{
					stream << "<br>" << QCoreApplication::translate("StackRecap", "Warning: the Bayer Drizzle option selected in the RAW DDP settings may lead to strange results with a method other than average.", "IDS_RECAP_WARNINGBAYERDRIZZLE");
				}
			}

			stream << "<hr>";
			if (si.m_pDarkTask || si.m_pOffsetTask || si.m_pFlatTask || si.m_pDarkFlatTask)
				stream << "<ul>";

			if (si.m_pOffsetTask)
			{
				strExposure = exposureToString(si.m_pOffsetTask->m_fExposure);
				GetISOGainStrings(si.m_pOffsetTask, strISOText, strGainText, strISOGainText, strISOGainValue);

				stream << QCoreApplication::translate("StackRecap", "-> Offset: %1 frames (%2: %3) exposure: %4", "IDS_RECAP_OFFSET")
							.arg(si.m_pOffsetTask->m_vBitmaps.size())
							.arg(strISOGainText)
							.arg(strISOGainValue)
							.arg(strExposure);

				if (si.m_pOffsetTask->m_vBitmaps.size()>1)
				{
					FormatFromMethod(strTempText, si.m_pOffsetTask->m_Method, si.m_pOffsetTask->m_fKappa, si.m_pOffsetTask->m_lNrIterations);							
					stream << "<ul>" << QCoreApplication::translate("StackRecap", "Method: ", "IDS_RECAP_METHOD") << strTempText << "</ul>";
				}
				else
					stream << "<br>";

				if (si.m_pOffsetTask->HasISOSpeed())
				{
					if (si.m_pOffsetTask->m_lISOSpeed != si.m_pLightTask->m_lISOSpeed)
						stream << QCoreApplication::translate("StackRecap", "Warning: ISO speed does not match that of the light frames", "IDS_RECAP_ISOWARNING");
				}
				else
				{
					if (si.m_pOffsetTask->m_lGain != si.m_pLightTask->m_lGain)
						stream << QCoreApplication::translate("StackRecap", "Warning: Gain does not match that of the light frames", "IDS_RECAP_GAINWARNING");
				}
				stream << "</ul>";
			}
			else
			{
				stream << QCoreApplication::translate("StackRecap", "-> No Offset", "IDS_RECAP_NOOFFSET");
			}

			if (si.m_pDarkTask)
			{
				strExposure = exposureToString(si.m_pDarkTask->m_fExposure);
				GetISOGainStrings(si.m_pDarkTask, strISOText, strGainText, strISOGainText, strISOGainValue);

				stream << QCoreApplication::translate("StackRecap", "-> Dark: %1 frames (%2 : %3) exposure: %4", "IDS_RECAP_DARK")
							.arg(si.m_pDarkTask->m_vBitmaps.size())
							.arg(strISOGainText)
							.arg(strISOGainValue)
							.arg(strExposure);

				if (si.m_pDarkTask->m_vBitmaps.size()>1)
				{
					stream << "<ul>" << QCoreApplication::translate("StackRecap", "Method: ", "IDS_RECAP_METHOD");
					FormatFromMethod(strTempText, si.m_pDarkTask->m_Method, si.m_pDarkTask->m_fKappa, si.m_pDarkTask->m_lNrIterations);
					stream << strTempText << "</ul>";
				}

				stream << "<ul>";
				if (si.m_pDarkTask->HasISOSpeed())
				{
					if (si.m_pDarkTask->m_lISOSpeed != si.m_pLightTask->m_lISOSpeed)
						stream << QCoreApplication::translate("StackRecap", "Warning: ISO speed does not match that of the light frames", "IDS_RECAP_ISOWARNING") << "<br>";
				}
				else
				{
					if (si.m_pDarkTask->m_lGain != si.m_pLightTask->m_lGain)
						stream << QCoreApplication::translate("StackRecap", "Warning: Gain does not match that of the light frames", "IDS_RECAP_GAINWARNING") << "<br>";
				}
				if (!AreExposureEquals(si.m_pDarkTask->m_fExposure, si.m_pLightTask->m_fExposure))
					stream << QCoreApplication::translate("StackRecap", "Warning: Exposure does not match that of the Light frames", "IDS_RECAP_EXPOSUREWARNING") << "<br>";
				stream << "</ul>";
			}
			else
			{
				stream << QCoreApplication::translate("StackRecap", "-> No Dark", "IDS_RECAP_NODARK");
			}

			// The flat and dark flat are calibrated with their own bias if it
			// is not the one used for the lights (different ISO/gain).
			if (si.m_pFlatOffsetTask && si.m_pFlatOffsetTask != si.m_pOffsetTask)
			{
				const CTaskInfo& flatReference = si.m_pFlatTask ? *si.m_pFlatTask : *si.m_pDarkFlatTask;

				strExposure = exposureToString(si.m_pFlatOffsetTask->m_fExposure);
				GetISOGainStrings(si.m_pFlatOffsetTask, strISOText, strGainText, strISOGainText, strISOGainValue);

				stream << QCoreApplication::translate("StackRecap", "-> Flat Offset: %1 frames (%2: %3) exposure: %4", "IDS_RECAP_FLATOFFSET")
							.arg(si.m_pFlatOffsetTask->m_vBitmaps.size())
							.arg(strISOGainText)
							.arg(strISOGainValue)
							.arg(strExposure);

				if (si.m_pFlatOffsetTask->m_vBitmaps.size()>1)
				{
					FormatFromMethod(strTempText, si.m_pFlatOffsetTask->m_Method, si.m_pFlatOffsetTask->m_fKappa, si.m_pFlatOffsetTask->m_lNrIterations);
					stream << "<ul>" << QCoreApplication::translate("StackRecap", "Method: ", "IDS_RECAP_METHOD") << strTempText << "</ul>";
				}
				else
					stream << "<br>";

				if (si.m_pFlatOffsetTask->HasISOSpeed())
				{
					if (si.m_pFlatOffsetTask->m_lISOSpeed != flatReference.m_lISOSpeed)
						stream << QCoreApplication::translate("StackRecap", "Warning: ISO speed does not match that of the flat frames", "IDS_RECAP_ISOWARNINGDARKFLAT");
				}
				else
				{
					if (si.m_pFlatOffsetTask->m_lGain != flatReference.m_lGain)
						stream << QCoreApplication::translate("StackRecap", "Warning: Gain does not match that of the flat frames", "IDS_RECAP_GAINWARNINGDARKFLAT");
				}
			}

			if (si.m_pDarkFlatTask && si.m_pFlatTask)
			{
				strExposure = exposureToString(si.m_pDarkFlatTask->m_fExposure);
				GetISOGainStrings(si.m_pDarkFlatTask, strISOText, strGainText, strISOGainText, strISOGainValue);

				stream << QCoreApplication::translate("StackRecap", "-> Dark Flat: %1 frames (%2 : %3) exposure: %4", "IDS_RECAP_DARKFLAT")
							.arg(si.m_pDarkFlatTask->m_vBitmaps.size())
							.arg(strISOGainText)
							.arg(strISOGainValue)
							.arg(strExposure);

				if (si.m_pDarkFlatTask->m_vBitmaps.size()>1)
				{
					stream << "<ul>" << QCoreApplication::translate("StackRecap", "Method: ", "IDS_RECAP_METHOD") << "<br>";
					FormatFromMethod(strTempText, si.m_pDarkFlatTask->m_Method, si.m_pDarkFlatTask->m_fKappa, si.m_pDarkFlatTask->m_lNrIterations);
					stream << strTempText << "</ul>";
				}
				else
					stream << "<br>";

				if (si.m_pDarkFlatTask->HasISOSpeed())
				{
					if (si.m_pDarkFlatTask->m_lISOSpeed != si.m_pFlatTask->m_lISOSpeed)
						stream << QCoreApplication::translate("StackRecap", "Warning: ISO speed does not match that of the flat frames", "IDS_RECAP_ISOWARNINGDARKFLAT");
				}
				else
				{
					if (si.m_pDarkFlatTask->m_lGain != si.m_pFlatTask->m_lGain)
						stream << QCoreApplication::translate("StackRecap", "Warning: Gain does not match that of the flat frames", "IDS_RECAP_GAINWARNINGDARKFLAT");
				}
				if (!AreExposureEquals(si.m_pDarkFlatTask->m_fExposure, si.m_pFlatTask->m_fExposure))
					stream << QCoreApplication::translate("StackRecap", "Warning: Exposure does not match that of the flat frames", "IDS_RECAP_EXPOSUREWARNINGDARKFLAT");
				stream << "</ul>";
			}

			if (si.m_pFlatTask)
			{
				strExposure = exposureToString(si.m_pFlatTask->m_fExposure);
				GetISOGainStrings(si.m_pFlatTask, strISOText, strGainText, strISOGainText, strISOGainValue);

				// SCS: I think is an error - if nothing else si.m_pDarkFlatTask can be NULL if you have a flat but no dark flat!
				//GetISOGainStrings(si.m_pDarkFlatTask, strISOText, strGainText, strISOGainText, strISOGainValue);

				stream << QCoreApplication::translate("StackRecap", "-> Flat: %1 frames (%2: %3) exposure: %4", "IDS_RECAP_FLAT")
							.arg(si.m_pFlatTask->m_vBitmaps.size())
							.arg(strISOGainText)
							.arg(strISOGainValue)
							.arg(strExposure);

				if (si.m_pFlatTask->m_vBitmaps.size()>1)
				{
					stream << "<ul>" << QCoreApplication::translate("StackRecap", "Method: ", "IDS_RECAP_METHOD") << "<br>";
					FormatFromMethod(strTempText, si.m_pFlatTask->m_Method, si.m_pFlatTask->m_fKappa, si.m_pFlatTask->m_lNrIterations);
					stream << strTempText << "</ul>";
				}

				// No ISO/gain check against the lights: flats (and their
				// bias) may legitimately be taken at a different ISO/gain.
				stream << "</ul>";
			}
			else
			{
				stream << QCoreApplication::translate("StackRecap", "-> No Flat", "IDS_RECAP_NOFLAT");
			}

			if (si.m_pDarkTask || si.m_pOffsetTask || si.m_pFlatTask || si.m_pDarkFlatTask)
				stream << "</ul>";
			stream << "</td></tr></table><br>";
		}
	}

	if (!bitmapsToStack.empty())
	{
		for (size_t i = 0; i < tasks.m_vStacks.size(); i++)
		{
			CStackingInfo& si = tasks.m_vStacks[i];

			if (si.m_pLightTask)
			{
				stream << "<hr><br>" << Qt::endl;
				stream << "<a name=\"Task" << i << "\"></a>";
						
				stream << "<b>" << QCoreApplication::translate("DSS::Group", "Light", "IDS_TYPE_LIGHT")  << "</b><br>\n";
				for (size_t j = 0; j < si.m_pLightTask->m_vBitmaps.size(); j++)
				{
					stream << si.m_pLightTask->m_vBitmaps[j].filePath.string().c_str() << "<br>";
				}

				if (si.m_pOffsetTask && si.m_pOffsetTask->m_vBitmaps.size())
				{
					stream << "<b>" << QCoreApplication::translate("DSS::Group", "Bias/Offset", "IDS_TYPE_OFFSET") << "</b><br>\n";							
					if (si.m_pOffsetTask->m_strOutputFile != si.m_pOffsetTask->m_vBitmaps[0].filePath)
						stream << QCoreApplication::translate("DSS::Group", "Master Offset", "IDS_TYPE_MASTEROFFSET") << " -> " << si.m_pOffsetTask->m_strOutputFile.string().c_str() << "<br>";
					for (size_t j = 0; j < si.m_pOffsetTask->m_vBitmaps.size(); j++)
					{
						stream << si.m_pOffsetTask->m_vBitmaps[j].filePath.string().c_str() << "<br>";
					}
				}

				if (si.m_pDarkTask && si.m_pDarkTask->m_vBitmaps.size())
				{
					stream << "<b>" << QCoreApplication::translate("DSS::Group", "Dark", "IDS_TYPE_DARK") << "</b><br>\n";
					if (si.m_pDarkTask->m_strOutputFile != si.m_pDarkTask->m_vBitmaps[0].filePath)
						stream << QCoreApplication::translate("DSS::Group", "Master Dark", "IDS_TYPE_MASTERDARK") << " -> " << si.m_pDarkTask->m_strOutputFile.string().c_str() << "<br>";
					for (size_t j = 0; j < si.m_pDarkTask->m_vBitmaps.size(); j++)
					{
						stream << si.m_pDarkTask->m_vBitmaps[j].filePath.string().c_str() << "<br>";
					}
				}

				if (si.m_pFlatOffsetTask && si.m_pFlatOffsetTask != si.m_pOffsetTask && si.m_pFlatOffsetTask->m_vBitmaps.size())
				{
					stream << "<b>" << QCoreApplication::translate("DSS::Group", "Flat Bias/Offset", "IDS_TYPE_FLATOFFSET") << "</b><br>\n";
					if (si.m_pFlatOffsetTask->m_strOutputFile != si.m_pFlatOffsetTask->m_vBitmaps[0].filePath)
						stream << QCoreApplication::translate("DSS::Group", "Master Offset", "IDS_TYPE_MASTEROFFSET") << " -> " << si.m_pFlatOffsetTask->m_strOutputFile.string().c_str() << "<br>";
					for (size_t j = 0; j < si.m_pFlatOffsetTask->m_vBitmaps.size(); j++)
					{
						stream << si.m_pFlatOffsetTask->m_vBitmaps[j].filePath.string().c_str() << "<br>";
					}
				}

				if (si.m_pDarkFlatTask && si.m_pDarkFlatTask->m_vBitmaps.size())
				{
					stream << "<b>" << QCoreApplication::translate("DSS::Group", "Dark Flat", "IDS_TYPE_DARKFLAT") << "</b><br>\n";
					if (si.m_pDarkFlatTask->m_strOutputFile != si.m_pDarkFlatTask->m_vBitmaps[0].filePath)
						stream << QCoreApplication::translate("DSS::Group", "Master Dark Flat", "IDS_TYPE_MASTERDARKFLAT") << " -> " << si.m_pDarkFlatTask->m_strOutputFile.string().c_str() << "<br>";
					for (size_t j = 0; j < si.m_pDarkFlatTask->m_vBitmaps.size(); j++)
					{
						stream << si.m_pDarkFlatTask->m_vBitmaps[j].filePath.string().c_str() << "<br>";
					}
				}

				if (si.m_pFlatTask && si.m_pFlatTask->m_vBitmaps.size())
				{
					stream << "<b>" << QCoreApplication::translate("DSS::Group", "Flat", "IDS_TYPE_FLAT") << "</b><br>\n";
					if (si.m_pFlatTask->m_strOutputFile != si.m_pFlatTask->m_vBitmaps[0].filePath)
						stream << QCoreApplication::translate("DSS::Group", "Master Flat", "IDS_TYPE_MASTERFLAT") << " -> " << si.m_pFlatTask->m_strOutputFile.string().c_str() << "<br>";
					for (size_t j = 0; j < si.m_pFlatTask->m_vBitmaps.size(); j++)
					{
						stream << si.m_pFlatTask->m_vBitmaps[j].filePath.string().c_str() << "<br>";
					}
				}
			}
		}
	}

	stream << "<br><a href=\"http://deepskystacker.free.fr\">DeepSkyStacker " << VERSION_DEEPSKYSTACKER << "</a>";
	stream << "</body>" << Qt::endl;
	stream << "</html>" << Qt::endl;

	auto bytesWritten = file.write(buffer);
	ZASSERTSTATE(bytesWritten == buffer.size());
}
