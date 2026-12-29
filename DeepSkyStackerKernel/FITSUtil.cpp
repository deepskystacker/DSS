#include "pch.h"
//#include "resource.h"
#include "Workspace.h"
#include "ztrace.h"
#include "DSSProgress.h"
#include "zexcbase.h"
#include "Multitask.h"
#include "GrayBitmap.h"
#include "ColorBitmap.h"
#include "RAWUtils.h"
#include "BitmapInfo.h"
#include "ColorHelpers.h"
#include "dssbase.h"
#include "FITSUtil.h"
#include "RegisterEngine.h"
#include <fitsio.h>


using namespace DSS;

/* ------------------------------------------------------------------- */

static	std::mutex mutex;

CFITSHeader::CFITSHeader()
{
	m_bFloat = false;
	m_fExposureTime = 0;
	m_lISOSpeed     = 0;
	m_lGain         = -1;
	m_CFAType		= CFATYPE_NONE;
	m_Format		= FF_UNKNOWN;
	m_bSigned		= false;
	mutex.lock();
    m_lWidth = 0;
    m_lHeight = 0;
	m_lBitsPerPixel = 0;
    m_lNrChannels = 0;
	m_xBayerOffset = 0;
	m_yBayerOffset = 0;
	m_bitPix = 0;
	m_nrframes = 0;	
};

/* ------------------------------------------------------------------- */

CFITSHeader::~CFITSHeader()
{
	mutex.unlock();
};

/* ------------------------------------------------------------------- */

inline double AdjustColor(const double fColor)
{
	//
	// Clamping is now done by the bitmap classes
	// 
	if (std::isfinite(fColor))
		return fColor;	// Was return std::clamp(fColor, 0.0, 255.0);
	else
		return 0.0;
};

/* ------------------------------------------------------------------- */

static bool IsFITSRaw()
{
	return Workspace{}.value("FitsDDP/FITSisRAW", false).toBool();
}

CFATYPE GetFITSCFATYPE()
{
	Workspace workspace{};

	const bool isFitsRaw = workspace.value("FitsDDP/FITSisRAW", false).toBool();
	const CFATYPE pattern = static_cast<CFATYPE>(workspace.value("FitsDDP/BayerPattern", static_cast<uint>(CFATYPE_NONE)).toUInt());
	return isFitsRaw ? pattern : CFATYPE_NONE;
}

bool IsFITSRawBayer()
{
	return Workspace{}.value("RawDDP/RawBayer", false).toBool();
}

bool IsFITSSuperPixels()
{
	return Workspace{}.value("RawDDP/SuperPixels", false).toBool();
}

bool IsFITSBilinear()
{
	const QString interpolation = Workspace{}.value("RawDDP/Interpolation").toString();
	return (0 == interpolation.compare("Bilinear", Qt::CaseInsensitive));
}

bool IsFITSAHD()
{
	const QString interpolation = Workspace{}.value("RawDDP/Interpolation").toString();
	return (0 == interpolation.compare("AHD", Qt::CaseInsensitive));
}

bool CFITSReader::ReadKey(const char * szKey, double& fValue, QString& strComment)
{
	bool				bResult = false;
	int					nStatus = 0;

	if (m_fits)
	{
		char szComment[500];

		fits_read_key(m_fits, TDOUBLE, szKey, &fValue, szComment, &nStatus);
		if (!nStatus)
		{
			bResult = true;
			strComment = QString::fromLatin1(szComment);
		};
	};

	return bResult;
};

bool CFITSReader::ReadKey(const char * szKey, double & fValue)
{
	bool				bResult = false;
	int					nStatus = 0;

	if (m_fits)
	{
		fits_read_key(m_fits, TDOUBLE, szKey, &fValue, nullptr, &nStatus);
		if (!nStatus)
			bResult = true;
	};

	return bResult;
};

bool CFITSReader::ReadKey(const char * szKey, int& lValue)
{
	bool				bResult = false;
	int					nStatus = 0;

	if (m_fits)
	{
		fits_read_key(m_fits, TINT, szKey, &lValue, nullptr, &nStatus);
		if (!nStatus)
			bResult = true;
	};

	return bResult;
};

bool CFITSReader::ReadKey(const char * szKey, QString & strValue)
{
	bool				bResult = false;
	char				szValue[2000];
	int					nStatus = 0;

	if (m_fits)
	{
		fits_read_key(m_fits, TSTRING, szKey, szValue, nullptr, &nStatus);
		if (!nStatus)
		{
			strValue = QString::fromLatin1(szValue);
			bResult = true;
		};
	};

	return bResult;
};

/* ------------------------------------------------------------------- */

void CFITSReader::ReadAllKeys()
{
	if (m_fits)
	{
		int nKeywords;
		int nStatus = 0;
		QSettings settings;
		QString strPropagated(settings.value("FitsDDP/Propagated", "").toString());

		if (strPropagated.isEmpty())
			strPropagated = "[DATE-OBS][CRPIX1][CRPIX2][CRVAL1][CRVAL2][CTYPE1][CTYPE2][CDELT1][CDELT2]"
				"[CD1_1][CD2_1][CD1_2][CD2_2][DEC][RA][OBJCTDEC][OBJCTRA][OBJCTALT][OBJCTAZ][OBJCTHA]"
				"[SITELAT][SITELONG][TELESCOP][INSTRUME][OBSERVER][RADECSYS]";

		fits_get_hdrspace(m_fits, &nKeywords, nullptr, &nStatus);
		for (int i = 1;i<=nKeywords;i++)
		{
			char szKeyName[FLEN_CARD];
			char szValue[FLEN_VALUE];
			char szComment[FLEN_COMMENT];
			int				nKeyClass;

			fits_read_keyn(m_fits, i, szKeyName, szValue, szComment, &nStatus);
			nKeyClass = fits_get_keyclass(szKeyName);
			if ((nKeyClass == TYP_USER_KEY) || (nKeyClass == TYP_REFSYS_KEY))
			{
				bool bPropagate = false;
				QString strKeyName;
				strKeyName = QString("[%1]").arg(szKeyName);

				if (strPropagated.indexOf(strKeyName) != -1)
					bPropagate = true;
				m_ExtraInfo.AddInfo(
					szKeyName,
					szValue,
					szComment, bPropagate);
			};
		};
	};
};

/* ------------------------------------------------------------------- */

bool CFITSReader::Open()
{
	ZFUNCTRACE_RUNTIME();
	bool				bResult = false;
	int					status = 0;
	char error_text[31] = "";			// Error text for FITS errors.

	// Open filename as ascii - won't work with international characters but we are limited to char with fits library.
	fits_open_diskfile(&m_fits, reinterpret_cast<const char*>(file.generic_u8string().c_str()), READONLY, &status);
	if (0 != status)
	{
		fits_get_errstatus(status, error_text);
		QString errorMessage(QCoreApplication::translate("FITSUtil",
														  "fits_open_diskfile %1\nreturned a status of %2, error text is:\n\"%3\"")
															.arg(file.generic_u16string().c_str())
															.arg(status)
															.arg(error_text));
		ZTRACE_RUNTIME(errorMessage);
		DSSBase::instance()->reportError(errorMessage, "", DSSBase::Severity::Warning);

	}

	if (m_fits)
	{
		ZTRACE_RUNTIME("Opened %s", file.generic_u8string().c_str());

		// File ok - move to the first image HDU
		QString		strSimple;
		int			lNrAxis = 0;
		int			lWidth  = 0,
					lHeight = 0,
					lNrChannels = 1;
		double		fExposureTime = 0;
		QString		strMake;
		QString		strISOSpeed;
		QString		CFAPattern("");
		QString		filterName("");
		int			lISOSpeed = 0;
		int			lGain = -1;
		double		xBayerOffset = 0.0, yBayerOffset = 0.0;
		QString		rowOrder;


		m_bDSI = false;

		ReadKey("SIMPLE", strSimple);
		ReadKey("NAXIS", lNrAxis);

		//
		// Check if this HDU is an empty one, if so, move to the next one
		// and check if it is a compressed image
		//
		if ((0 == lNrAxis) && ("T" == strSimple))
		{
			fits_movrel_hdu(m_fits, 1, nullptr, &status);
			// Check if this is a compressed image
			if (fits_is_compressed_image(m_fits, &status))
			{
				ZTRACE_RUNTIME("Compressed FITS image");
				isCompressed = true;
				bResult = ReadKey("ZSIMPLE", strSimple);
				bResult = ReadKey("ZNAXIS", lNrAxis);

			}
			else
			{
				QString errorMessage(QCoreApplication::translate("FITSUtil",
					"The second HDU of file %1 does not contain a compressed image.")
					.arg(file.generic_u16string().c_str()));

				ZTRACE_RUNTIME(errorMessage);
				DSSBase::instance()->reportError(errorMessage, "", DSSBase::Severity::Warning);
				if (m_fits)
				{
					fits_close_file(m_fits, &status);
					m_fits = nullptr;
					return false;
				}
			}
		}

		// 
		// Compressed images have critical information held in different keywords
		// than non-compressed images.
		//		
		if (!isCompressed)
		{
			bResult = ReadKey("NAXIS1", lWidth);
			bResult = ReadKey("NAXIS2", lHeight);
			if (lNrAxis >= 3)
				bResult = ReadKey("NAXIS3", lNrChannels);
		}
		else
		{
			bResult = ReadKey("ZNAXIS1", lWidth);
			bResult = ReadKey("ZNAXIS2", lHeight);
			if (lNrAxis >= 3)
				bResult = ReadKey("ZNAXIS3", lNrChannels);
		}

		//
		// Get the "equivalent" image type rather than the value of BITPIX.
		//
		// FITS has no unsigned integer types: unsigned 16 bit data is stored
		// as signed 16 bit (BITPIX = 16) with BZERO = 32768, and similarly for
		// the other sizes.  cfitsio applies BSCALE and BZERO when we read the
		// pixels, so what we get for such a file is already in the range
		// [0, 65535], and it must NOT be shifted again as truly signed data
		// (BITPIX = 16, BZERO = 0) needs to be.
		//
		// fits_get_img_equivtype() takes BSCALE and BZERO into account and so
		// reports USHORT_IMG for that case and SHORT_IMG only for data that
		// really is signed.  It also handles compressed images (ZBITPIX).
		//
		{
			int typeStatus = 0;
			fits_get_img_equivtype(m_fits, &m_bitPix, &typeStatus);
			bResult = (0 == typeStatus);
		}



		if ((strSimple == "T") && (lNrAxis >= 2 && lNrAxis <= 3))
		{
			QString				strComment;
			ReadAllKeys();

			ReadKey("INSTRUME", strMake);

			//
			// Attempt to get the exposure time
			//
			if (!ReadKey("EXPTIME", fExposureTime, strComment))
				ReadKey("EXPOSURE", fExposureTime, strComment);

			if (!strComment.isEmpty())
			{
				if ((strComment.indexOf("in seconds") < 0) &&
					((strComment.indexOf("ms") > 0) || (fExposureTime > 3600)))
				{
					// Exposure time is most certainly in ms
					fExposureTime /= 1000.0;
				};
			};
			// 
			// Just to be awkward, some software (e.g. ZWO ASICAP) supplies the exposure
			// time in microseconds!
			//
			if (ReadKey("EXPOINUS", fExposureTime))
			{
				fExposureTime /= 1000000.0;
			}

			//
			// Number of frames in stack
			//
			ReadKey("NCOMBINE", m_nrframes);

			//
			// Written by DSS if the image was stretched before it was saved
			//
			int stretchedValue = 0;
			stretched = ReadKey("DSSSTRCH", stretchedValue) && stretchedValue != 0;

			if (ReadKey("ISOSPEED", strISOSpeed))
			{

				if (strISOSpeed.startsWith("ISO"))
				{
					strISOSpeed.remove("ISO"); strISOSpeed = strISOSpeed.trimmed();
					lISOSpeed = strISOSpeed.toInt();
				};
			};

			ReadKey("GAIN", lGain);

			// Attempt to get the row order if present, set whether top-down or bottom-up.
			// DeepSkyStacker assumes a default of top-down (true) as most astro cameras
			// write their FITS files in that order.
			if (ReadKey("ROWORDER", rowOrder))
			{
				bottomUp = (rowOrder == "BOTTOM-UP");
			}

			if (!bottomUp)
				ZTRACE_RUNTIME("FITS file is top-down");
			else
				ZTRACE_RUNTIME("FITS file is bottom-up");

			ReadKey("FILTER", filterName);

			//
			// One time action to create a mapping between the character name of the CFA
			// pattern and our internal CFA type 
			// 
			static std::map<QString, CFATYPE> bayerMap{
				{ "BGGR", CFATYPE_BGGR },
				{ "GRBG", CFATYPE_GRBG },
				{ "GBRG", CFATYPE_GBRG },
				{ "RGGB", CFATYPE_RGGB },

				{ "CGMY", CFATYPE_CGMY },
				{ "CGYM", CFATYPE_CGYM },
				{ "CMGY", CFATYPE_CMGY },
				{ "CMYG", CFATYPE_CMYG },
				{ "CYMG", CFATYPE_CYMG },
				{ "CYGM", CFATYPE_CYGM },

				{ "GCMY", CFATYPE_GCMY },
				{ "GCYM", CFATYPE_GCYM },
				{ "GMCY", CFATYPE_GMCY },
				{ "GMYC", CFATYPE_GMYC },
				{ "GYCM", CFATYPE_GYCM },
				{ "GYMC", CFATYPE_GYMC },

				{ "MCGY", CFATYPE_MCGY },
				{ "MCYG", CFATYPE_MCYG },
				{ "MGYC", CFATYPE_MGYC },
				{ "MGCY", CFATYPE_MGCY },
				{ "MYGC", CFATYPE_MYGC },
				{ "MYCG", CFATYPE_MYCG },

				{ "YCGM", CFATYPE_YCGM },
				{ "YCMG", CFATYPE_YCMG },
				{ "YGMC", CFATYPE_YGMC },
				{ "YGCM", CFATYPE_YGCM },
				{ "YMCG", CFATYPE_YMCG },
				{ "YMGC", CFATYPE_YMGC },

				{ "CYGMCYMG", CFATYPE_CYGMCYMG },
				{ "GMCYMGCY", CFATYPE_GMCYMGCY },
				{ "CYMGCYGM", CFATYPE_CYMGCYGM },
				{ "MGCYGMCY", CFATYPE_MGCYGMCY },
				{ "GMYCGMCY", CFATYPE_GMYCGMCY },
				{ "YCGMCYGM", CFATYPE_YCGMCYGM },
				{ "GMCYGMYC", CFATYPE_GMCYGMYC },
				{ "CYGMYCGM", CFATYPE_CYGMYCGM },
				{ "YCGMYCMG", CFATYPE_YCGMYCMG },
				{ "GMYCMGYC", CFATYPE_GMYCMGYC },
				{ "YCMGYCGM", CFATYPE_YCMGYCGM },
				{ "MGYCGMYC", CFATYPE_MGYCGMYC },
				{ "MGYCMGCY", CFATYPE_MGYCMGCY },
				{ "YCMGCYMG", CFATYPE_YCMGCYMG },
				{ "MGCYMGYC", CFATYPE_MGCYMGYC },
				{ "CYMGYCMG", CFATYPE_CYMGYCMG }
			};

			//
			// Attempt to determine the correct CFA (aka Bayer matrix) from keywords in the FITS header.
			// 
			// Some Meade DSI cameras used the keyword MOSAIC with a value of "CMYG", when in fact the actual
			// matrix used was CYGMCYMG. so that is special cased.
			// 
			if (ReadKey("MOSAIC", CFAPattern) && strMake.startsWith("DSI"))
			{
				ZTRACE_RUNTIME("CFA Pattern read from FITS keyword MOSAIC is %s", CFAPattern.toUtf8().constData());

				m_bDSI = true;
				// Special case of DSI FITS files
				CFAPattern = CFAPattern.trimmed();
				if (CFAPattern == "CMYG")
					m_CFAType = CFATYPE_CYGMCYMG;
			}
			//
			// For everything else we attempt to use the BAYERPAT or COLORTYP keywords to establish
			// the correct CFA (Bayer) pattern.
			//
			else
			{
				//
				// If BAYERPAT keyword not found try to read COLORTYP, but only if BAYERPAT isn't found
				// as BAYERPAT has precedence.
				//
				if (ReadKey("BAYERPAT", CFAPattern) || ReadKey("COLORTYP", CFAPattern))
				{
					ZTRACE_RUNTIME("CFA Pattern read from FITS keyword BAYERPAT or COLORTYP is %s", CFAPattern.toUtf8().constData());
				}

				CFAPattern = CFAPattern.trimmed();

				if (!CFAPattern.isEmpty())
				{
					auto it = bayerMap.find(CFAPattern);
					if (bayerMap.end() != it) m_CFAType = it->second;
				}
			}

			//
			// Now extract the "Bayer" matrix offset values:
			// XBAYROFF (BAYOFFX) and 
			// YBAYROFF (BAYOFFY) values 
			//
			// The non-bracketed keywords have precedence if both are present
			// Both are zero unless set ...
			//
			if (ReadKey("XBAYROFF", xBayerOffset) || ReadKey("BAYOFFX", xBayerOffset))
			{
				ZTRACE_RUNTIME("CFA pattern X offset read from keyword XBAYROFF or BAYOFFX is %lf", xBayerOffset);
			}
			if (ReadKey("YBAYROFF", yBayerOffset) || ReadKey("BAYOFFY", yBayerOffset))
			{
				ZTRACE_RUNTIME("CFA pattern Y offset read from keyword YBAYROFF or BAYOFFY is %lf", yBayerOffset);
			}
			m_xBayerOffset = static_cast<int>(std::lround(xBayerOffset));
			m_yBayerOffset = static_cast<int>(std::lround(yBayerOffset));

			QString			strDateTime;

			if (ReadKey("DATE-OBS", strDateTime))
			{
				// Decode 2007-11-02T22:07:03.890
				//        01234567890123456789012
				QString				strTime;
				qsizetype length{ strDateTime.length() };

				if (19 == length)	// No trailing milli-seconds
				{
					m_DateTime = QDateTime::fromString(strDateTime, "yyyy-MM-ddThh:mm:ss");
				}
				else if (length > 19)	// Probably has trailing milli-seconds
				{
					m_DateTime = QDateTime::fromString(strDateTime, "yyyy-MM-ddThh:mm:ss.z");
				}
				else if ((strDateTime.length() == 8) && ReadKey("TIME-OBS", strTime))
				{
					// Decode dd/mm/yy
					//        01234567
					QDate date = QDate::fromString(strDateTime, "dd/MM/yy");
					if (date.year() < 70)
						date = date.addYears(2000);
					else
						date = date.addYears(1900);

					length = strTime.length();
					if (length >= 8)
					{
						QTime time;
						if (8 == length)
						{
							// Decode hh:mm:ss
							//        01234567
							time = QTime::fromString(strTime, "hh:mm:ss");
						}
						else
						{
							// Decode hh:mm:ss.xxx
							//        01234567
							time = QTime::fromString(strTime, "hh:mm:ss.z");
						}
						if (time.isValid())
						{
							m_DateTime = QDateTime(date, time);
						}
					};
				};
			};

			//
			// Read the name of the software that wrote for file for later use.
			// 
			if (ReadKey("SOFTWARE", software_) ||
				ReadKey("PROGRAM", software_) ||
				ReadKey("CREATOR", software_) ||
				ReadKey("SWCREATE", software_))
			{
				wcsInfo.creator = software_;
			}

			//
			// Populate the WCSInfo structure with the WCS information from the FITS header, if present.
			//
			// Every keyword is read independently (no short-circuiting) and
			// absent ones are left unset, because the defaults the FITS
			// standard defines for them depend on which others are present.
			// WCSInfo::setFromKeywords() applies those rules and derives the
			// CD matrix from CDELT + PC or CDELT + CROTA2 if necessary.
			//
			const auto readDouble = [this](const char* key) -> std::optional<double>
				{
					double value = 0.0;
					if (ReadKey(key, value))
						return value;
					return std::nullopt;
				};

			WCSKeywords wcsKeys;
			wcsKeys.crpix1 = readDouble("CRPIX1");
			wcsKeys.crpix2 = readDouble("CRPIX2");
			wcsKeys.crval1 = readDouble("CRVAL1");
			wcsKeys.crval2 = readDouble("CRVAL2");
			wcsKeys.cd11 = readDouble("CD1_1");
			wcsKeys.cd12 = readDouble("CD1_2");
			wcsKeys.cd21 = readDouble("CD2_1");
			wcsKeys.cd22 = readDouble("CD2_2");
			wcsKeys.cdelt1 = readDouble("CDELT1");
			wcsKeys.cdelt2 = readDouble("CDELT2");
			wcsKeys.pc11 = readDouble("PC1_1");
			wcsKeys.pc12 = readDouble("PC1_2");
			wcsKeys.pc21 = readDouble("PC2_1");
			wcsKeys.pc22 = readDouble("PC2_2");
			wcsKeys.crota2 = readDouble("CROTA2");
			ReadKey("CTYPE1", wcsKeys.ctype1);
			ReadKey("CTYPE2", wcsKeys.ctype2);
			ReadKey("CUNIT1", wcsKeys.cunit1);
			ReadKey("CUNIT2", wcsKeys.cunit2);

			if (wcsInfo.setFromKeywords(wcsKeys))
			{
				switch (wcsInfo.matrixSource)
				{
				case WCSInfo::MatrixSource::CD:
					ZTRACE_RUNTIME("CD matrix found in FITS header, using that to populate WCS information.");
					break;
				case WCSInfo::MatrixSource::CdeltPC:
					ZTRACE_RUNTIME("CD matrix not found in FITS header, calculated it from CDELT and PC matrix elements.");
					break;
				case WCSInfo::MatrixSource::CdeltCrota:
					ZTRACE_RUNTIME("CD matrix not found in FITS header, calculated it from CDELT and CROTA2.");
					break;
				default:
					break;
				}
				// %.10g because the CD values are of the order of 1e-4.
				ZTRACE_RUNTIME("WCS information found in FITS header:\n"
					"CRPIX1=%.10g, CRPIX2=%.10g, CRVAL1=%.10g, CRVAL2=%.10g\n"
					"CD11=%.10g, CD12=%.10g, CD21=%.10g, CD22=%.10g",
					wcsInfo.crpix1, wcsInfo.crpix2, wcsInfo.crval1, wcsInfo.crval2,
					wcsInfo.cd11, wcsInfo.cd12, wcsInfo.cd21, wcsInfo.cd22);

				// From here on the WCS information must refer to the pixels of
				// the bitmap as we load it, not as they are stored in the file.
				wcsInfo.toBitmapCoordinates(lHeight, bottomUp);
			}
			else
			{
				ZTRACE_RUNTIME("WCS information in FITS header was not found, incomplete, or not an RA/Dec TAN projection.");
			}

			if (bResult)
			{
				m_lWidth	= lWidth;
				m_lHeight	= lHeight;
				m_lNrChannels = lNrChannels;
				m_fExposureTime = fExposureTime;
				m_strMake	= strMake;
				m_lISOSpeed = lISOSpeed;
				m_lGain     = lGain;
				m_bSigned = false;
				switch (m_bitPix)
				{
				case SBYTE_IMG :
					m_bSigned = true;  // Fall through intentional
					[[fallthrough]];
				case BYTE_IMG :
					m_lBitsPerPixel = 8;
					m_bFloat = false;
					break;
				case SHORT_IMG :
					m_bSigned = true;  // Fall through intentional
					[[fallthrough]];
				case USHORT_IMG :
					m_lBitsPerPixel = 16;
					m_bFloat = false;
					break;
				case LONG_IMG :
					m_bSigned = true; // Fall through intentional
					[[fallthrough]];
				case ULONG_IMG :
					m_lBitsPerPixel = 32;
					m_bFloat = false;
					break;
				case FLOAT_IMG :
					m_lBitsPerPixel = 32;
					m_bFloat = true;
					break;
				case DOUBLE_IMG :
					m_lBitsPerPixel = 64;
					m_bFloat = true;
					break;
				case LONGLONG_IMG :
					m_bSigned = true; // Fall through intentional
					[[fallthrough]];
				case ULONGLONG_IMG :
					m_lBitsPerPixel = 64;
					m_bFloat = false;
					break;
				default :
					// Format not recognized
					bResult = false;
					break;
				};
				m_filterName = filterName;
			};
			
			//
			// If the user has explicitly set that this FITS file is a Bayer format RAW file,
			// then the user will also have explicitly set the Bayer pattern that's to be used.
			// In this case we use that and set the Bayer offsets (if any) to zero.
			// We do this only for 16 bits per pixel data.
			//
			if (m_lNrChannels == 1 && m_lBitsPerPixel == 16 && IsFITSRaw())
			{
				ZTRACE_RUNTIME("Using user supplied override for Bayer pattern.");
				m_CFAType = GetFITSCFATYPE();
				m_xBayerOffset = 0;
				m_yBayerOffset = 0;
				//
				// If user hasn't said it's a FITS format RAW, then use the CFA we've already
				// retrieved from the FITS header if set.
				//				
			}
		}
		else
			bResult = false;

		if (bResult)
			bResult = OnOpen();
		if (!bResult)
		{
			if (m_fits)
			{
				fits_close_file(m_fits, &status);
				m_fits = nullptr;
			};
		};
	};

	return bResult;
};

/* ------------------------------------------------------------------- */

bool CFITSReader::Read()
{
	//
	// The shift values are used to convert the signed values read from the FITS file into an unsigned value
	//
	constexpr double ShiftValueInt8 = -static_cast<double>(std::numeric_limits<std::int8_t>::min());
	constexpr double ShiftValueInt16 = -static_cast<double>(std::numeric_limits<std::int16_t>::min());
	constexpr double ShiftValueInt32 = -static_cast<double>(std::numeric_limits<std::int32_t>::min());
	constexpr double ShiftValueInt64 = -static_cast<double>(std::numeric_limits<std::int64_t>::min());
	//
	// The scale factors are used to convert the values read from the FITS file into a number in the
	// range of [0.0, 255.0].   The previous values gave incorrect results.
	//
	constexpr double ScaleFactorInt16 = static_cast<double>(std::numeric_limits<std::uint16_t>::max()) / 255.0;
	constexpr double ScaleFactorInt32 = static_cast<double>(std::numeric_limits<std::uint32_t>::max()) / 255.0;
	constexpr double ScaleFactorInt64 = static_cast<double>(std::numeric_limits<std::uint64_t>::max()) / 255.0;
	//
	// Amount by which it is allowable to for ADU values to be greater than DATAMAX or less than DATAMIN.
	// This is to allow for the fact that the quantization of the data by RICE compression can result in values
	// that are slightly outside the range of [DATAMIN, DATAMAX].
	//
	constexpr double allowedEpsilon = 1.0e-3;

	ZFUNCTRACE_RUNTIME();
	bool result = true;
	char error_text[31] = "";			// Error text for FITS errors.

	const int colours = (m_lNrChannels >= 3) ? 3 : 1;		// 3 ==> RGB, 1 ==> Mono

	if (m_lNrChannels > 3)
		ZTRACE_RUNTIME("Number of colour channels is %d, only 3 will be used.", m_lNrChannels);

	if (m_fits != nullptr)
	{
		if (m_pProgress != nullptr)
			m_pProgress->setProgressRange(0, m_lHeight);

		ZTRACE_RUNTIME("FITS colours=%d, bps=%d, w=%d, h=%d", colours, m_lBitsPerPixel, m_lWidth, m_lHeight);

		//
		// Add a static assert to check that the LONGLONG type is the same as long long
		// which is what the fitsio library uses (defined in fitsio.h
		//
		static_assert(std::is_same<LONGLONG, long long>::value);

		LONGLONG fPixel[3] = { 1, 1, 1 }; // Want to start reading at column 1, row 1, plane 1.
		double dNULL = 0;
		const LONGLONG nElements = static_cast<LONGLONG>(m_lWidth) * m_lHeight * colours;
		auto buff = std::make_unique<double[]>(nElements);
		double* const doubleBuff = buff.get();
		int status = 0;			// used for result of fits_read_pixll call

		//
		// Inhale the entire image (either single colour or RGB) as an array of doubles
		//
		// When reading numerical data values in the primary array, the values
		// will be scaled AUTOMATICALLY by the BSCALE and BZERO header values
		// if they are present in the header. 
		// 
		// The scaled data that is returned to the reading program will have
		// the following relationship to the data in the FITS file:
		//
		//     output value = (FITS value) * BSCALE + BZERO
		//
		// It is possible to call fits_set_bscale() and fits_set_bzero() to override
		// the values of BSCALE and BZERO that are read from the header.
		//	
		// This is not normally done but can used to the allow the program to read
		// the raw data values in the FITS file without any scaling.   DeepSkyStacker
		// does not do this.
		//
		fits_read_pixll(m_fits, TDOUBLE, fPixel, nElements, &dNULL, doubleBuff, nullptr, &status);
		if (0 != status)
		{
			fits_get_errstatus(status, error_text);
			DSSBase::instance()->reportError(
				QCoreApplication::translate("FITSUtil",
					"fits_read_pixll returned a status of %1, error text is \"%2\"\n"
					"reading file %3.\n"
					"The file will not be processed.")
					.arg(status)
					.arg(error_text)
					.arg(file.generic_u16string().c_str()),
				"",
				DSSBase::Severity::Warning,
				DSSBase::Method::QMessageBox);
			return false;
		}

		//
		// Set default values for the data range for DeepSkyStacker FITS files.
		//
		double dataMin = 0.0;
		double dataMax = 1.0;

		//
		// Was this FITS file written by DeepSkyStacker?
		// 
		const bool isDSSFITS { software_.startsWith("DeepSkyStacker") };

		//
		// Special case the Meade DSI files:
		// If the image is a DSI file, then the default data range is 0.0 to 65535.0
		//
		if (m_bDSI)			// DSI files are 16 bit, and the maximum data value is 65535.0	
		{
			dataMax = 65535.0;
		}
		//
		// If this is neither a DSI nor a DSS FITS file, read the default data range from the workspace
		//
		else if (!isDSSFITS)
		{
			//
			// Read the default values for the data range from the workspace
			// 
			dataMin = Workspace{}.value("FitsDDP/DataMin", 0.0).toDouble();
			dataMax = Workspace{}.value("FitsDDP/DataMax", 1.0).toDouble();
		}

		//
		// Check for the presence of the DATAMIN and DATAMAX keywords in the FITS header
		// and read them if they're present.
		// 
		// DSS has always written floating point FITS files with a range of [0.0, 1.0],
		// so if the header doesn't contain the DATAMIN and DATAMAX keywords, we use these
		// values as the default data range.
		// 
		// If we don't do that then files written by release 5.1.8
		// and earlier will be handled incorrectly.
		// 
		// If the keywords are present, then we'll use the values in the header.
		//
		bool minMaxRead = ReadKey("DATAMIN", dataMin) && ReadKey("DATAMAX", dataMax);
		//
		// If this is a floating point FITS file, and we failed to read the DATAMIN and DATAMAX
		// keywords, then we have a problem unless the file was written by DSS or is a DSI file.
		// 
		// If we don't know the data range, then inform the user of the default values we will
		// use to scale the data, and carry on.
		// 
		if (m_bFloat && !minMaxRead && !(isDSSFITS || m_bDSI))
		{
			DSSBase::instance()->reportError(
				QCoreApplication::translate("FITSUtil",
					"Failed to read DATAMIN and DATAMAX keywords from the FITS header.\n"
					"Default values of DATAMIN = %L1 and DATAMAX = %L2 from the FITS/DDP\n"
					"settings will be used.")
				.arg(dataMin, 0, 'f', QLocale::FloatingPointShortest)
				.arg(dataMax, 0, 'f', QLocale::FloatingPointShortest),
				"DATAMINMAX",
				DSSBase::Severity::Information,
				DSSBase::Method::QErrorMessage);
		}

		//
		// Lambda to normalize the data values to the range [0, 255] for floating point images.
		//
		const auto normalizeFloatValue = [dataMin, dataMax](const double value) -> double
			{
				// Same full-scale value (255.0) as the integer cases.
				constexpr double scaleFactor = 255.0;
				const double normalizationFactor = scaleFactor / (dataMax - dataMin);
				return (value - dataMin) * normalizationFactor;
			};


		const int nrProcessors = Multitask::GetNrProcessors(); // Returns 1, if the user de-selected multi-threading, # CPUs else.
		std::atomic_bool stop = false;
		const ptrdiff_t greenOffset = ptrdiff_t{ m_lWidth } * m_lHeight;
		const ptrdiff_t blueOffset = 2 * greenOffset;
		int	rowProgress = 0;

		// 
		// Process the data we loaded from the FITS file
		//
		//
		// Track the range of the floating point values read.  OpenMP min/max reductions
		// aren't available with /openmp:experimental, so each row accumulates its own
		// range in locals and merges it into these atomics once, when the row is done.
		//
		std::atomic<double> atomicRedMin, atomicRedMax;
		std::atomic<double> atomicGreenMin, atomicGreenMax;
		std::atomic<double> atomicBlueMin, atomicBlueMax;
		if (1 == colours)
		{
			atomicRedMin = atomicRedMax = atomicGreenMin = atomicGreenMax = atomicBlueMin = atomicBlueMax = doubleBuff[0];
		}
		else
		{
			atomicRedMin = atomicRedMax = doubleBuff[0];
			atomicGreenMin = atomicGreenMax = doubleBuff[greenOffset];
			atomicBlueMin = atomicBlueMax = doubleBuff[blueOffset];
		}

		//
		// Lower (raise) the atomic to value if value is smaller (larger).
		// std::atomic<double> has no fetch_min/fetch_max, so use a CAS loop;
		// compare_exchange_weak reloads current on failure.
		//
		const auto atomicMin = [](std::atomic<double>& target, const double value)
			{
				double current = target.load();
				while (value < current && !target.compare_exchange_weak(current, value))
					;
			};
		const auto atomicMax = [](std::atomic<double>& target, const double value)
			{
				double current = target.load();
				while (value > current && !target.compare_exchange_weak(current, value))
					;
			};

#pragma omp parallel for default(shared) schedule(guided, 50) if(nrProcessors > 1)
		for (int row = 0; row < m_lHeight; ++row)
		{
			if (stop.load()) continue; // This is the only way we can "escape" from OPENMP loops. An early break is impossible.

			// Infinities are the identity for min/max, so an unused row merges nothing.
			constexpr double infinity = std::numeric_limits<double>::infinity();
			double rowRedMin = infinity, rowGreenMin = infinity, rowBlueMin = infinity;
			double rowRedMax = -infinity, rowGreenMax = -infinity, rowBlueMax = -infinity;

			for (int col = 0; col < m_lWidth; ++col)
			{
				if (stop.load()) break;	// OK to break from inner loop

				double red = 0.0, green = 0.0, blue = 0.0;
				const int index = col + (row * m_lWidth);	// index into the image for this plane

				if (1 == colours)
				{
					//
					// This is a monochrome image 
					//
					red = green = blue = doubleBuff[index];
				}
				else
				{
					//
					// We assume this is a 3 colour image with each colour in a separate image plane
					//
					red = doubleBuff[index];
					green = doubleBuff[greenOffset + index];
					blue = doubleBuff[blueOffset + index];
				}

				switch (m_bitPix)
				{
				case SBYTE_IMG:
					//
					// Data values in the FITS file are signed 8 bit integers.
					// Shift them by 128 so that the range is [0, 255] instead
					// of [-128, 127].
					//
					red += ShiftValueInt8;
					green += ShiftValueInt8;
					blue += ShiftValueInt8;
					[[fallthrough]];
				case BYTE_IMG:
					break;
				case SHORT_IMG:
					//
					// Data values in the FITS file are signed 16 bit integers.
					// Prior to scaling the values, shift them by 32768 so that
					// the range is [0, 65535] instead of [-32768, 32767].
					//
					red += ShiftValueInt16;
					green += ShiftValueInt16;
					blue += ShiftValueInt16;
					[[fallthrough]];
				case USHORT_IMG:
					//
					// Scale the values to the range [0, 255]
					//
					red /= ScaleFactorInt16;
					green /= ScaleFactorInt16;
					blue /= ScaleFactorInt16;
					break;
				case LONG_IMG:
					//
					// Data values in the FITS file are signed 32 bit integers.
					// Prior to scaling the values, shift them by 2147483648 so that
					// the range is [0, 4294967295] instead of [-2147483648, 2147483647].
					//
					red += ShiftValueInt32;
					green += ShiftValueInt32;
					blue += ShiftValueInt32;
					[[fallthrough]];
				case ULONG_IMG:
					//
					// Scale the values to the range [0, 255]
					//
					red /= ScaleFactorInt32;
					green /= ScaleFactorInt32;
					blue /= ScaleFactorInt32;
					break;
				case LONGLONG_IMG:
					//
					// Data values in the FITS file are signed 64 bit integers.
					// Prior to scaling the values, shift them by 9223372036854775808 so that
					// the range is [0, 18446744073709551615] instead of [-9223372036854775808, 9223372036854775807].
					//
					red += ShiftValueInt64;
					green += ShiftValueInt64;
					blue += ShiftValueInt64;
					[[fallthrough]];
				case ULONGLONG_IMG:
					//
					// Scale the values to the range [0, 255]
					//
					red /= ScaleFactorInt64;
					green /= ScaleFactorInt64;
					blue /= ScaleFactorInt64;
					break;
				case FLOAT_IMG:
				case DOUBLE_IMG:
					rowRedMin = std::min(rowRedMin, red);
					rowRedMax = std::max(rowRedMax, red);
					rowGreenMin = std::min(rowGreenMin, green);
					rowGreenMax = std::max(rowGreenMax, green);
					rowBlueMin = std::min(rowBlueMin, blue);
					rowBlueMax = std::max(rowBlueMax, blue);

					red = normalizeFloatValue(red);
					green = normalizeFloatValue(green);
					blue = normalizeFloatValue(blue);
					break;
				default:
					break;
				}

				if (!OnRead(col, row, AdjustColor(red), AdjustColor(green), AdjustColor(blue)))
				{
					stop = true;
					result = false;
				}
			}

			atomicMin(atomicRedMin, rowRedMin);
			atomicMax(atomicRedMax, rowRedMax);
			atomicMin(atomicGreenMin, rowGreenMin);
			atomicMax(atomicGreenMax, rowGreenMax);
			atomicMin(atomicBlueMin, rowBlueMin);
			atomicMax(atomicBlueMax, rowBlueMax);

			if (m_pProgress != nullptr && 0 == omp_get_thread_num() && (rowProgress++ % 25) == 0)	// Are we on the master thread?
				m_pProgress->setProgressValue(row);
		}
		const double redMin = atomicRedMin.load(), redMax = atomicRedMax.load();
		const double greenMin = atomicGreenMin.load(), greenMax = atomicGreenMax.load();
		const double blueMin = atomicBlueMin.load(), blueMax = atomicBlueMax.load();
		if (m_bitPix == FLOAT_IMG || m_bitPix == DOUBLE_IMG)
		{
			//
			// If any of the values are outside the range [dataMin, dataMax], then we have a problem with the data range.
			// Allow for a small epsilon because RICE compression can result in values that are slightly outside the range of [DATAMIN, DATAMAX].
			//
#if (0)
			qDebug() << "FITS file data range: redMin=" << redMin << ", redMax=" << redMax
				<< ", greenMin=" << greenMin << ", greenMax=" << greenMax
				<< ", blueMin=" << blueMin << ", blueMax=" << blueMax;
			qDebug() << "FITS file DATAMIN=" << dataMin << ", DATAMAX=" << dataMax;
			qDebug() << "FITS file allowedEpsilon=" << allowedEpsilon;
			qDebug() << "std::fabs(dataMin - redMin)=" << std::fabs(dataMin - redMin) <<
				" std::fabs(redMax - dataMax)=" << std::fabs(redMax - dataMax);
			qDebug() << "std::fabs(dataMin - greenMin)=" << std::fabs(dataMin - greenMin) <<
				" std::fabs(greenMax - dataMax)=" << std::fabs(greenMax - dataMax);
			qDebug() << "std::fabs(dataMin - blueMin)=" << std::fabs(dataMin - blueMin) <<
				" std::fabs(blueMax - dataMax)=" << std::fabs(blueMax - dataMax);
#endif

			if (((redMin   < dataMin) && (std::fabs(dataMin - redMin)   > allowedEpsilon)) || ((redMax   > dataMax) && (std::fabs(redMax - dataMax)   > allowedEpsilon)) ||
				((greenMin < dataMin) && (std::fabs(dataMin - greenMin) > allowedEpsilon)) || ((greenMax > dataMax) && (std::fabs(greenMax - dataMax) > allowedEpsilon)) ||
				((blueMin  < dataMin) && (std::fabs(dataMin - blueMin)  > allowedEpsilon)) || ((blueMax  > dataMax) && (std::fabs(blueMax - dataMax)  > allowedEpsilon)) )
			{
				QString errorMessage = QCoreApplication::translate("FITSUtil",
					"A pixel value in the FITS file:\n\n"
					"%1\n\n"
					"is outside the range [DATAMIN, DATAMAX],\n"
					"where DATAMIN = %L2 and DATAMAX = %L3.\n"

				);
				if (1 == colours)
				{
					errorMessage += QCoreApplication::translate("FITSUtil",
						"Minimum pixel value = %L4.\n"
						"Maximum pixel value = %L5.\n"
					);
				}
				else
				{
					errorMessage += QCoreApplication::translate("FITSUtil",
						"Minimum pixel values = (%L4, %L5, %L6).\n"
						"Maximum pixel values = (%L7, %L8, %L9).\n"
					);

				}
				if (minMaxRead)
				{
					errorMessage += QCoreApplication::translate("FITSUtil",
						"\n"
						"DATAMIN and DATAMAX were read from the FITS headers, so\n"
						"the file is not valid and cannot be processed."
					);
				}
				else
				{
					errorMessage += QCoreApplication::translate("FITSUtil",
						"\n"
						"DATAMIN and DATAMAX were taken from the DDP settings, and\n"
						"the file cannot be processed with the current settings.\n\n"
						"You can change the DATAMIN and DATAMAX settings in the FITS tab of the DDP settings, and try again."
					);
				}

				if (1 == colours)
				{
					DSSBase::instance()->reportError(
						errorMessage
						.arg(file.generic_u16string().c_str())
						.arg(dataMin, 0, 'f', QLocale::FloatingPointShortest)
						.arg(dataMax, 0, 'f', QLocale::FloatingPointShortest)
						.arg(redMin, 0, 'f', QLocale::FloatingPointShortest)
						.arg(redMax, 0, 'f', QLocale::FloatingPointShortest),
						"FITSDataRange",
						DSSBase::Severity::Warning,
						DSSBase::Method::QMessageBox);
				}
				else
				{
					DSSBase::instance()->reportError(
						errorMessage
						.arg(file.generic_u16string().c_str())
						.arg(dataMin, 0, 'f', QLocale::FloatingPointShortest)
						.arg(dataMax, 0, 'f', QLocale::FloatingPointShortest)
						.arg(redMin, 0, 'f', QLocale::FloatingPointShortest)
						.arg(greenMin, 0, 'f', QLocale::FloatingPointShortest)
						.arg(blueMin, 0, 'f', QLocale::FloatingPointShortest)
						.arg(redMax, 0, 'f', QLocale::FloatingPointShortest)
						.arg(greenMax, 0, 'f', QLocale::FloatingPointShortest)
						.arg(blueMax, 0, 'f', QLocale::FloatingPointShortest),
						"FITSDataRange",
						DSSBase::Severity::Warning,
						DSSBase::Method::QMessageBox);
				}

				result = false;
			}
		}
	}

	return result;
}

/* ------------------------------------------------------------------- */

void CFITSReader::Close()
{
	ZFUNCTRACE_RUNTIME();
	int					nStatus = 0;

	if (m_fits)
	{
		OnClose();
		fits_close_file(m_fits, &nStatus);
		m_fits = nullptr;
	};
}


class CFITSReadInMemoryBitmap : public CFITSReader
{
	using Inherited = CFITSReader;
private :
	std::shared_ptr<CMemoryBitmap>& m_outBitmap;
	std::shared_ptr<CMemoryBitmap> m_pBitmap;

public :
	CFITSReadInMemoryBitmap(const fs::path& szFileName, std::shared_ptr<CMemoryBitmap>& rpBitmap, QPromise<void>* pProgress) :
		CFITSReader{ szFileName, pProgress },
		m_outBitmap{ rpBitmap }
	{}

	virtual ~CFITSReadInMemoryBitmap() override { Close(); }

	virtual void Close() override
	{
		OnClose();
	}

	virtual bool OnOpen() override;
	virtual bool OnRead(int lX, int lY, double fRed, double fGreen, double fBlue) override;
	virtual void OnClose() override;
};

/* ------------------------------------------------------------------- */

bool CFITSReadInMemoryBitmap::OnOpen()
{
	ZFUNCTRACE_RUNTIME();
	bool bResult = false;

	if (m_lNrChannels == 1)
	{
		if (m_lBitsPerPixel == 8)
		{
			m_pBitmap = std::make_shared<C8BitGrayBitmap>();
			ZTRACE_RUNTIME("Creating 8 Gray bit memory bitmap %p", m_pBitmap.get());
		}
		else if (m_lBitsPerPixel == 16)
		{
			m_pBitmap = std::make_shared<C16BitGrayBitmap>();
			ZTRACE_RUNTIME("Creating 16 Gray bit memory bitmap %p", m_pBitmap.get());
		}
		else if (m_lBitsPerPixel == 32 || m_lBitsPerPixel == 64)
		{
			if (m_bFloat)
			{
				m_pBitmap = std::make_shared<C32BitFloatGrayBitmap>();
				ZTRACE_RUNTIME("Creating 32 float Gray bit memory bitmap %p", m_pBitmap.get());
			}
			else
			{
				m_pBitmap = std::make_shared<C32BitGrayBitmap>();
				ZTRACE_RUNTIME("Creating 32 Gray bit memory bitmap %p", m_pBitmap.get());
			};
		};
	}
	else if (m_lNrChannels==3)
	{
		if (m_lBitsPerPixel == 8)
		{
			m_pBitmap = std::make_shared<C24BitColorBitmap>();
			ZTRACE_RUNTIME("Creating 8 RGB bit memory bitmap %p", m_pBitmap.get());
		}
		else if (m_lBitsPerPixel == 16)
		{
			m_pBitmap = std::make_shared<C48BitColorBitmap>();
			ZTRACE_RUNTIME("Creating 16 RGB bit memory bitmap %p", m_pBitmap.get());
		}
		else if (m_lBitsPerPixel == 32 || m_lBitsPerPixel == 64)
		{
			if (m_bFloat)
			{
				m_pBitmap = std::make_shared<C96BitFloatColorBitmap>();
				ZTRACE_RUNTIME("Creating 32 float RGB bit memory bitmap %p", m_pBitmap.get());
			}
			else
			{
				m_pBitmap = std::make_shared<C96BitColorBitmap>();
				ZTRACE_RUNTIME("Creating 32 RGB bit memory bitmap %p", m_pBitmap.get());
			};
		};
	};

	if (static_cast<bool>(m_pBitmap))
	{
		bResult = m_pBitmap->Init(m_lWidth, m_lHeight);

		if ((m_CFAType != CFATYPE_NONE) && (m_lNrChannels != 1))// || (m_lBitsPerPixel != 16)))
			m_CFAType = CFATYPE_NONE;

		//
		// If this file is an eight bit FITS, and purports to have a Bayer pattern (or the user has
		// explicitly specifed one), inform the the user that we aren't going to play
		//
		if ((1 == m_lNrChannels) &&
			(8 == m_lBitsPerPixel) &&
			(CFATYPE_NONE != m_CFAType))
		{
			// 
			// Set CFA type to none even if the FITS header specified a value
			//
			m_CFAType = CFATYPE_NONE;
			const QString errorMessage{ QCoreApplication::translate("FITSUtil",
									"DeepSkyStacker will not de-Bayer 8 bit images",
									"IDS_8BIT_FITS_NODEBAYER") };
			DSSBase::instance()->reportError(
				errorMessage,
				"Will not de-Bayer 8 bit images",
				DSSBase::Severity::Warning,
				DSSBase::Method::QErrorMessage);
		}

		m_pBitmap->SetMaster(false);
		if (0. != m_fExposureTime)
			m_pBitmap->SetExposure(m_fExposureTime);
		if (m_lISOSpeed)
			m_pBitmap->SetISOSpeed(m_lISOSpeed);
		if (m_lGain >= 0)
			m_pBitmap->SetGain(m_lGain);
		m_pBitmap->setFilterName(m_filterName);
		m_pBitmap->m_DateTime = m_DateTime;

		QString strDescription;
		if (!m_strMake.isEmpty())
			strDescription = QString("FITS (%1)").arg(m_strMake);
		else
			strDescription = "FITS";

		m_pBitmap->SetDescription(strDescription);
	}

	return bResult;
}

/* ------------------------------------------------------------------- */

bool CFITSReadInMemoryBitmap::OnRead(int lX, int lY, double fRed, double fGreen, double fBlue)
{
	bool result = true;

	try
	{
		if (static_cast<bool>(m_pBitmap))
		{	
			//
			// If the FITS file is bottom up, then we need to invert the Y coordinate when writing to the bitmap.
			//
			if (bottomUp) lY = m_lHeight - 1 - lY;

			m_pBitmap->SetPixel(lX, lY, fRed, fGreen, fBlue);
		}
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
		result = false;
	}
	return result;
};

/* ------------------------------------------------------------------- */

void CFITSReadInMemoryBitmap::OnClose()
{
	ZFUNCTRACE_RUNTIME();
	if (static_cast<bool>(m_pBitmap))
	{
		if (m_CFAType != CFATYPE_NONE)
		{
			if (CCFABitmapInfo* pCFABitmapInfo = dynamic_cast<CCFABitmapInfo*>(m_pBitmap.get()))
			{
				m_pBitmap->SetCFA(true);
				pCFABitmapInfo->SetCFAType(m_CFAType);
				//
				// Set the CFA/Bayer offset information into the CFABitmapInfo
				//
				pCFABitmapInfo->setXoffset(m_xBayerOffset);
				pCFABitmapInfo->setYoffset(m_yBayerOffset);
				if (::IsCYMGType(m_CFAType))
					pCFABitmapInfo->UseBilinear(true);
				else if (IsFITSRawBayer())
					pCFABitmapInfo->UseRawBayer(true);
				else if (IsSuperPixels())			// Was IsFITSSuperPixels()
					pCFABitmapInfo->UseSuperPixels(true);
				else if (IsFITSBilinear())
					pCFABitmapInfo->UseBilinear(true);
				else if (IsFITSAHD())
					pCFABitmapInfo->UseAHD(true);
			}
		}

		m_pBitmap->m_ExtraInfo = m_ExtraInfo;
		m_outBitmap = m_pBitmap;
		return;
	}
}


bool ReadFITS(const fs::path& szFileName, std::shared_ptr<CMemoryBitmap>& rpBitmap, QPromise<void>* pProgress)
{
	ZFUNCTRACE_RUNTIME();
	CFITSReadInMemoryBitmap	fitsReader{ szFileName, rpBitmap, pProgress };
	return fitsReader.Open() && fitsReader.Read();
}


bool GetFITSInfo(const fs::path& path, BitmapInfo& BitmapInfo)
{
	ZFUNCTRACE_RUNTIME();
	bool					bResult = false;
	bool					bContinue = true;
	CFITSReader				fits(path, nullptr);

	// Require a fits file extension
	{
		//TCHAR szExt[1+_MAX_EXT];
		const QString strFilename(QString::fromStdU16String(path.generic_u16string().c_str()));
		const QString strExt = QFileInfo(strFilename).suffix();

		if (!(0 == strExt.compare("FIT", Qt::CaseInsensitive) ||
			  0 == strExt.compare("FITS", Qt::CaseInsensitive) ||
			  0 == strExt.compare("FTS", Qt::CaseInsensitive)))
		{
			bContinue = false;
		}
	}
	if (bContinue && fits.Open())
	{
		if (fits.m_strMake.length() != 0) 
			BitmapInfo.m_strFileType = QString("FITS (%1)").arg(fits.m_strMake);
		else 
			BitmapInfo.m_strFileType = "FITS";

		BitmapInfo.m_strFileName = path;
		BitmapInfo.m_lWidth			= fits.Width();
		BitmapInfo.m_lHeight		= fits.Height();
		BitmapInfo.m_lBitsPerChannel = fits.BitPerChannels();
		BitmapInfo.m_lNrChannels	= fits.NrChannels();
		BitmapInfo.m_bFloat			= fits.IsFloat();
		BitmapInfo.m_CFAType		= fits.GetCFAType();
		BitmapInfo.m_bMaster		= fits.IsMaster();
		BitmapInfo.m_lISOSpeed		= fits.GetISOSpeed();
		BitmapInfo.m_lGain			= fits.GetGain();
		BitmapInfo.m_bCanLoad		= true;
		BitmapInfo.m_fExposure		= fits.GetExposureTime();
		BitmapInfo.m_bFITS16bit	    = (fits.NrChannels() == 1) &&
									  ((fits.BitPerChannels() == 16) || (fits.BitPerChannels() == 32));
		BitmapInfo.m_DateTime		= fits.GetDateTime();
		BitmapInfo.m_ExtraInfo		= fits.m_ExtraInfo;
		BitmapInfo.m_xBayerOffset	= fits.getXOffset();
		BitmapInfo.m_yBayerOffset	= fits.getYOffset();
		BitmapInfo.m_filterName		= fits.m_filterName;
		BitmapInfo.wcsInfo			= fits.wcsInfo;
		bResult = true;
	}

	return bResult;
}


bool CFITSWriter::WriteKey(const char * szKey, double fValue, const char * szComment)
{
	bool				bResult = false;
	int					nStatus = 0;

	if (m_fits)
	{
		fits_write_key(m_fits, TDOUBLE, szKey, &fValue, szComment, &nStatus);
		if (!nStatus)
			bResult = true;
	};

	return bResult;
};

/* ------------------------------------------------------------------- */

bool	CFITSWriter::WriteKey(const char * szKey, int lValue, const char * szComment)
{
	bool				bResult = false;
	int					nStatus = 0;

	if (m_fits)
	{
		fits_write_key(m_fits, TINT, szKey, &lValue, szComment, &nStatus);
		if (!nStatus)
			bResult = true;
	};

	return bResult;
};

/* ------------------------------------------------------------------- */

bool	CFITSWriter::WriteKey(const char * szKey, const QString& szValue, const char * szComment)
{
	bool				bResult = false;
	int					nStatus = 0;

	if (m_fits)
	{
		fits_write_key(m_fits, TSTRING, szKey, static_cast<void*>(const_cast<char*>(szValue.toUtf8().constData())), szComment, &nStatus);
		if (!nStatus)
			bResult = true;
	};

	return bResult;
};

/* ------------------------------------------------------------------- */

bool CFITSWriter::WritePlateSolution(const TanSipSolution& solution)
{
	const WCSKeywords keys{ solution.linear.toKeywords() };
	const bool distorted = solution.order != 0;
	const QString suffix{ distorted ? "-SIP" : "" };

	bool result = WriteKey("WCSAXES", 2);
	result = result && WriteKey("CTYPE1", keys.ctype1 + suffix);
	result = result && WriteKey("CTYPE2", keys.ctype2 + suffix);
	result = result && WriteKey("CUNIT1", keys.cunit1);
	result = result && WriteKey("CUNIT2", keys.cunit2);
	result = result && WriteKey("CRVAL1", *keys.crval1, "RA at the reference pixel");
	result = result && WriteKey("CRVAL2", *keys.crval2, "Dec at the reference pixel");
	result = result && WriteKey("CRPIX1", *keys.crpix1, "Reference pixel X");
	result = result && WriteKey("CRPIX2", *keys.crpix2, "Reference pixel Y");
	result = result && WriteKey("CD1_1", *keys.cd11);
	result = result && WriteKey("CD1_2", *keys.cd12);
	result = result && WriteKey("CD2_1", *keys.cd21);
	result = result && WriteKey("CD2_2", *keys.cd22);
	result = result && WriteKey("RADESYS", QStringLiteral("ICRS"), "Celestial reference system");

	if (!distorted)
		return result;

	const auto writePolynomials = [this](const char* first, const char* second, const int order, const std::vector<SipTerm>& terms) -> bool
	{
		bool written = WriteKey(QString("%1_ORDER").arg(first).toLatin1().constData(), order, "SIP polynomial order");
		written = written && WriteKey(QString("%1_ORDER").arg(second).toLatin1().constData(), order, "SIP polynomial order");
		for (const SipTerm& term : terms)
		{
			written = written && WriteKey(QString("%1_%2_%3").arg(first).arg(term.p).arg(term.q).toLatin1().constData(), term.a);
			written = written && WriteKey(QString("%1_%2_%3").arg(second).arg(term.p).arg(term.q).toLatin1().constData(), term.b);
		}
		return written;
	};

	result = result && writePolynomials("A", "B", solution.order, solution.forward);
	result = result && writePolynomials("AP", "BP", solution.inverseOrder, solution.inverse);
	return result;
}

/* ------------------------------------------------------------------- */

void	CFITSWriter::WriteAllKeys()
{
	bool bFound = false;

	// Check if DATE-OBS is already in the list of Extra Info
	for (const ExtraInfo& extraInfo : m_ExtraInfo.m_vExtras)
	{
		if (extraInfo.m_strName.compare("DATE-OBS", Qt::CaseInsensitive) == 0)
		{
			bFound = true;
			break;
		}
	};

	if (!bFound && m_DateTime.isValid())
	{
		// Add DATE-OBS to the list
		QString	strDateTime{ m_DateTime.toString("yyyy-MM-ddThh:mm:ss") };


		m_ExtraInfo.AddInfo("DATE-OBS", strDateTime, "");
	};

	if (m_fits && m_ExtraInfo.m_vExtras.size())
	{
		int				nStatus = 0;


		for (size_t i = 0; i < m_ExtraInfo.m_vExtras.size(); i++)
		{
			const ExtraInfo &ei = m_ExtraInfo.m_vExtras[i];
			char szValue[FLEN_VALUE];

			// check that the keyword is not already used
			fits_read_key(m_fits, TSTRING, ei.m_strName.toUtf8().constData(), szValue, nullptr, &nStatus);
			if (nStatus)
			{
				nStatus = 0;
				char		szCard[FLEN_CARD];
				int			nType;
				QString		strTemplate;

				if (!ei.m_strComment.isEmpty())
					strTemplate = QString("%1 = %2 / %3")
						.arg(ei.m_strName)
						.arg(ei.m_strValue)
						.arg(ei.m_strComment);
				else
					strTemplate = QString("%1 = %2")
					.arg(ei.m_strName)
					.arg(ei.m_strValue);

				fits_parse_template(strTemplate.toUtf8().data(), szCard, &nType, &nStatus);
				fits_write_record(m_fits, szCard, &nStatus);
			};
		};
	};
};

/* ------------------------------------------------------------------- */

void CFITSWriter::SetFormat(int lWidth, int lHeight, FITSFORMAT FITSFormat, CFATYPE CFAType)
{
	ZFUNCTRACE_RUNTIME();
	m_CFAType	= CFAType;

	m_lWidth	= lWidth;
	m_lHeight	= lHeight;
	m_bFloat	= false;
	switch (FITSFormat)
	{
	case FF_8BITRGB	:
		m_lNrChannels = 3;
		m_lBitsPerPixel = 8;
		break;
	case FF_16BITRGB :
		m_lNrChannels = 3;
		m_lBitsPerPixel = 16;
		break;
	case FF_32BITRGB :
		m_lNrChannels = 3;
		m_lBitsPerPixel = 32;
		break;
	case FF_32BITRGBFLOAT :
		m_lNrChannels = 3;
		m_lBitsPerPixel = 32;
		m_bFloat = true;
		break;
	case FF_8BITGRAY :
		m_lNrChannels = 1;
		m_lBitsPerPixel = 8;
		break;
	case FF_16BITGRAY :
		m_lNrChannels = 1;
		m_lBitsPerPixel = 16;
		break;
	case FF_32BITGRAY :
		m_lNrChannels = 1;
		m_lBitsPerPixel = 32;
		break;
	case FF_32BITGRAYFLOAT :
		m_lNrChannels = 1;
		m_lBitsPerPixel = 32;
		m_bFloat = true;
		break;
	default:
		ZInvalidParameter invParm("Invalid format",
			7,
			ZException::recoverable);
		invParm.setErrorCodeGroup(ZException::other);
		invParm.addLocation(ZEXCEPTION_LOCATION());
		invParm.logExceptionData();
		throw invParm;
	};
};

/* ------------------------------------------------------------------- */

bool CFITSWriter::Open()
{
	ZFUNCTRACE_RUNTIME();
	bool			bResult = false;
	Workspace	workspace;
	char error_text[31] = "";			// Error text for FITS errors.

	bool compressFITSFile{ workspace.value("Stacking/CompressFITS", false).toBool() };

	// Create a new fits file
	int				status = 0;

	fs::remove(file);

	fits_create_diskfile(&m_fits, reinterpret_cast<const char*>(file.generic_u8string().c_str()), &status);
	if (0 != status)
	{
		fits_get_errstatus(status, error_text);
		QString errorMessage(QCoreApplication::translate("FITSUtil",
			"fits_create_diskfile %1\nreturned a status of %2, error text is:\n\"%3\"")
			.arg(file.generic_u16string().c_str())
			.arg(status)
			.arg(error_text));
		ZTRACE_RUNTIME(errorMessage);
		DSSBase::instance()->reportError(errorMessage, "", DSSBase::Severity::Warning);
	}

	if (m_fits && status == 0)
	{
		//
		// Is the output file to be compressed?
		//
		if (compressFITSFile)
		{
			// Yes, so turn on Rice compression
			fits_set_compression_type(m_fits, RICE_1, &status);
			ZASSERT(0 == status);
		}

		bResult = OnOpen();
		if (bResult)
		{
			// Create the image
			long nAxes[3];
			int	 nAxis;
			int	 nBitPixels;

			nAxes[0] = m_lWidth;
			nAxes[1] = m_lHeight;
			nAxes[2] = 3;

			if (m_lNrChannels==1)
				nAxis = 2;
			else
				nAxis = 3;

			nBitPixels = m_lBitsPerPixel;
			if (nBitPixels == 16)
				nBitPixels = USHORT_IMG;
			else if (nBitPixels == 32)
			{
				if (m_bFloat)
					nBitPixels = -nBitPixels;	// Negative value when float values
				else
					nBitPixels = ULONG_IMG;
			};

			fits_create_img(m_fits, nBitPixels, nAxis, nAxes, &status);
			if (status == 0)
			{
				bResult = WriteKey("ROWORDER", "TOP-DOWN", "Row order of the image data");
				if (m_lISOSpeed)
					bResult = bResult && WriteKey("ISOSPEED", m_lISOSpeed);
				if (m_lGain >= 0)
					bResult = bResult && WriteKey("GAIN", m_lGain);
				if (m_filterName != "")
					bResult = bResult && WriteKey("FILTER", m_filterName);
				if (0 != m_fExposureTime)
				{
					bResult = bResult && WriteKey("EXPTIME", m_fExposureTime, "Exposure time (in seconds)");
					bResult = bResult && WriteKey("EXPOSURE", m_fExposureTime, "Exposure time (in seconds)");
				};
				if (m_nrframes)
				{
					bResult = bResult && WriteKey("NCOMBINE", m_nrframes, "Number of stacked frames");
				}
				if (stretched)
					bResult = bResult && WriteKey("DSSSTRCH", 1, "Image has been stretched, so is not linear");
				if ((m_lNrChannels == 1) && (m_CFAType != CFATYPE_NONE))
					bResult = bResult && WriteKey("DSSCFATYPE", static_cast<int>(m_CFAType));

				WriteKey("SOFTWARE", QString("DeepSkyStacker %1").arg(VERSION_DEEPSKYSTACKER).toUtf8());

				//
				// WCS keywords propagated from the reference frame don't describe
				// a final image, so must not be copied to it
				//
				if (plateSolution)
				{
					std::erase_if(m_ExtraInfo.m_vExtras,
						[](const ExtraInfo& extra) { return WCSInfo::isWcsKeyword(extra.m_strName); });
					if (plateSolution->linear.ok)
						bResult = bResult && WritePlateSolution(*plateSolution);
				}

				WriteAllKeys();
			};

		};
		if (!bResult)
		{
			fits_close_file(m_fits, &status);
			m_fits = nullptr;
		};
	};

	return bResult;
};

/* ------------------------------------------------------------------- */

bool CFITSWriter::Write()
{
	bool bResult = false;

	if (m_fits != nullptr)
	{
		int lScanLineSize;
		std::unique_ptr<std::uint8_t[]> redBuffer;
		std::unique_ptr<std::uint8_t[]> greenBuffer;
		std::unique_ptr<std::uint8_t[]> blueBuffer;

		lScanLineSize = m_lWidth * (m_lBitsPerPixel / 8);
		if (m_lNrChannels == 1)
		{
			redBuffer = std::make_unique<std::uint8_t[]>(lScanLineSize);
		}
		else
		{
			redBuffer = std::make_unique<std::uint8_t[]>(lScanLineSize);
			greenBuffer = std::make_unique<std::uint8_t[]>(lScanLineSize);
			blueBuffer = std::make_unique<std::uint8_t[]>(lScanLineSize);
		};
		// If we ran out of memory here, an exception was thrown, just let it crash.

		constexpr double scalingFactor16Bit = 1.0 + std::numeric_limits<std::uint8_t>::max();
		constexpr double scalingFactor32Bit = (1.0 + std::numeric_limits<std::uint8_t>::max()) * (1.0 + std::numeric_limits<std::uint16_t>::max()); // identical to (1 << 24).
		constexpr double scalingFactorFloat = static_cast<double>(std::numeric_limits<std::uint16_t>::max()) / 256.0;
		// This was 1.0 + std::numeric_limits<std::uint8_t>::max().
		// Change from 256.0 to 255.996, so that writing an image to a FITS file and then read back in again
		// results in identical values. The scaling in function CFITSReader::Read() is done with 255.996 to
		// avoid overflow issues which could result in values that were 0 instead of 65535.

		{
			bResult = true;
			int			datatype = 0;
			int			nStatus = 0;

			switch (m_lBitsPerPixel)
			{
			case 8 :
				datatype = TBYTE;
				break;
			case 16 :
				datatype = TUSHORT;
				break;
			case 32 :
				if (m_bFloat)
					datatype = TFLOAT;
				else
					datatype = TUINT;
				break;
			case 64 :
				datatype = TFLOAT;
				break;
			default:
				break;
			};

			//
			// If we are writing a float image, the pixel values will be scaled to the range [0.0, 1.0],
			// so write the DATAMIN and DATAMAX keywords to the FITS header indicating this.
			//
			if (m_bFloat)
			{
				WriteKey("DATAMIN", 0.0);
				WriteKey("DATAMAX", 1.0);
			};

			//
			// Start the progress bar
			//
			if (m_pProgress)
				m_pProgress->setProgressRange(0, m_lHeight);

			for (int j = 0; j < m_lHeight; j++)
			{
				long pfPixel[3];

				if (m_lNrChannels == 1)
				{
					std::uint8_t* pBYTELine = redBuffer.get();
					std::uint16_t* pWORDLine = reinterpret_cast<std::uint16_t*>(redBuffer.get());
					std::uint32_t* pDWORDLine = reinterpret_cast<std::uint32_t*>(redBuffer.get());
					float* pFLOATLine = reinterpret_cast<float*>(redBuffer.get());

					for (int i = 0; i < m_lWidth; i++)
					{
						double fRed, fGreen, fBlue;
						if (false == OnWrite(i, j, fRed, fGreen, fBlue))
							return false;

						double fGray;
						if (m_CFAType != CFATYPE_NONE)
						{
							fGray = std::max(fRed, std::max(fGreen, fBlue));
							// 2 out of 3 should be 0
						}
						else
						{
							constexpr double scalingFactor { 1.0 + std::numeric_limits<std::uint8_t>::max() };
							// Convert to gray scale
							double H, S, L;
							ToHSL(fRed, fGreen, fBlue, H, S, L);
							fGray = L * scalingFactor;
						};

						// fGray should be in the range [0.0, 256.0), 256 exclusive, so the maximum value is 255.996.

						if (m_lBitsPerPixel == 8)
						{
							*pBYTELine++ = static_cast<std::uint8_t>(fGray); // 0..255
						}
						else if (m_lBitsPerPixel == 16)
						{
							*pWORDLine++ = static_cast<std::uint16_t>(fGray * scalingFactor16Bit); // 0..65535
						}
						else if (m_lBitsPerPixel == 32)
						{
							if (m_bFloat)
							{
								*pFLOATLine++ = static_cast<float>(fGray / scalingFactorFloat); // [0.0, 1.0]
							}
							else
							{
								*pDWORDLine++ = static_cast<std::uint32_t>(fGray * scalingFactor32Bit); // 0..255, shifted left by 24 bits
							}
						}
					}

					pfPixel[0] = 1;
					pfPixel[1] = j + 1;
					pfPixel[2] = 1;

					fits_write_pix(m_fits, datatype, pfPixel, m_lWidth, redBuffer.get(), &nStatus);
				}
				else
				{
					std::uint8_t* pBYTELineRed = redBuffer.get();
					std::uint16_t* pWORDLineRed = reinterpret_cast<std::uint16_t*>(redBuffer.get());
					std::uint32_t* pDWORDLineRed = reinterpret_cast<std::uint32_t*>(redBuffer.get());
					float* pFLOATLineRed = reinterpret_cast<float*>(redBuffer.get());

					std::uint8_t* pBYTELineGreen = greenBuffer.get();
					std::uint16_t* pWORDLineGreen = reinterpret_cast<std::uint16_t*>(greenBuffer.get());
					std::uint32_t* pDWORDLineGreen = reinterpret_cast<std::uint32_t*>(greenBuffer.get());
					float* pFLOATLineGreen = reinterpret_cast<float*>(greenBuffer.get());

					std::uint8_t* pBYTELineBlue = blueBuffer.get();
					std::uint16_t* pWORDLineBlue = reinterpret_cast<std::uint16_t*>(blueBuffer.get());
					std::uint32_t* pDWORDLineBlue = reinterpret_cast<std::uint32_t*>(blueBuffer.get());
					float* pFLOATLineBlue = reinterpret_cast<float*>(blueBuffer.get());

					for (int i = 0; i < m_lWidth; i++)
					{
						double fRed, fGreen, fBlue;

						if (false == OnWrite(i, j, fRed, fGreen, fBlue))
							return false;

						// fRed, fGreen, fBlue should be in the range [0.0, 256.0), 256 exclusive, so the maximum value is 255.996.

						if (m_lBitsPerPixel == 8)
						{
							*pBYTELineRed++ = static_cast<std::uint8_t>(fRed); // 0..255
							*pBYTELineGreen++ = static_cast<std::uint8_t>(fGreen);
							*pBYTELineBlue++ = static_cast<std::uint8_t>(fBlue);
						}
						else if (m_lBitsPerPixel == 16)
						{
							*pWORDLineRed++ = static_cast<std::uint16_t>(fRed * scalingFactor16Bit); // 0..65535
							*pWORDLineGreen++ = static_cast<std::uint16_t>(fGreen * scalingFactor16Bit);
							*pWORDLineBlue++ = static_cast<std::uint16_t>(fBlue * scalingFactor16Bit);
						}
						else if (m_lBitsPerPixel == 32)
						{
							if (m_bFloat)
							{
								*pFLOATLineRed++ = static_cast<float>(fRed / scalingFactorFloat); // [0.0, 1.0], 1.0 inclusive
								*pFLOATLineGreen++ = static_cast<float>(fGreen / scalingFactorFloat);
								*pFLOATLineBlue++ = static_cast<float>(fBlue / scalingFactorFloat);
							}
							else
							{
								*pDWORDLineRed++ = static_cast<std::uint32_t>(fRed * scalingFactor32Bit); // 0..255, shifted left by 24 bits
								*pDWORDLineGreen++ = static_cast<std::uint32_t>(fGreen * scalingFactor32Bit);
								*pDWORDLineBlue++ = static_cast<std::uint32_t>(fBlue * scalingFactor32Bit);
							}
						}
					}

					pfPixel[0] = 1;
					pfPixel[1] = j + 1;
					pfPixel[2] = 1;
					fits_write_pix(m_fits, datatype, pfPixel, m_lWidth, redBuffer.get(), &nStatus);
					pfPixel[2] = 2;
					fits_write_pix(m_fits, datatype, pfPixel, m_lWidth, greenBuffer.get(), &nStatus);
					pfPixel[2] = 3;
					fits_write_pix(m_fits, datatype, pfPixel, m_lWidth, blueBuffer.get(), &nStatus);
				}

				if (m_pProgress)
					m_pProgress->setProgressValue(j + 1);
			}

		}
	}

	return bResult;
}

/* ------------------------------------------------------------------- */

bool CFITSWriter::Close()
{
	bool			bResult = true;
	int				nStatus = 0;

	if (m_fits)
	{
		bResult = OnClose();
		if (bResult)
		{
			fits_close_file(m_fits, &nStatus);
			m_fits = nullptr;
		};
	};

	return bResult;
};

/* ------------------------------------------------------------------- */
/* ------------------------------------------------------------------- */

class CFITSWriteFromMemoryBitmap : public CFITSWriter
{
private :
	CMemoryBitmap* m_pMemoryBitmap;

private :
	FITSFORMAT GetBestFITSFormat(const CMemoryBitmap* pBitmap);

public :
	CFITSWriteFromMemoryBitmap(const fs::path& szFileName, CMemoryBitmap* pBitmap, QPromise<void>* pProgress) :
		CFITSWriter(szFileName, pProgress),
		m_pMemoryBitmap{ pBitmap }
	{}

	virtual bool Close()
	{
		return OnClose();
	}

	virtual ~CFITSWriteFromMemoryBitmap() override
	{
		Close();
	}

	virtual bool OnOpen() override;
	virtual bool OnWrite(int lX, int lY, double & fRed, double & fGreen, double & fBlue) override;
	virtual bool OnClose() override;
};

/* ------------------------------------------------------------------- */

FITSFORMAT CFITSWriteFromMemoryBitmap::GetBestFITSFormat(const CMemoryBitmap* pBitmap)
{
	ZFUNCTRACE_RUNTIME();

	if (dynamic_cast<const C24BitColorBitmap*>(pBitmap) != nullptr)
		return FF_8BITRGB;
	if (dynamic_cast<const C48BitColorBitmap*>(pBitmap) != nullptr)
		return FF_16BITRGB;
	if (dynamic_cast<const C96BitColorBitmap*>(pBitmap) != nullptr)
		return FF_32BITRGB;
	if (dynamic_cast<const C96BitFloatColorBitmap*>(pBitmap) != nullptr)
		return FF_32BITRGBFLOAT;
	if (dynamic_cast<const C8BitGrayBitmap*>(pBitmap) != nullptr)
		return FF_8BITGRAY;
	if (dynamic_cast<const C16BitGrayBitmap*>(pBitmap) != nullptr)
		return FF_16BITGRAY;
	if (dynamic_cast<const C32BitGrayBitmap*>(pBitmap) != nullptr)
		return FF_32BITGRAY;
	if (dynamic_cast<const C32BitFloatGrayBitmap*>(pBitmap) != nullptr)
		return FF_32BITGRAYFLOAT;

	return FF_UNKNOWN;
};

/* ------------------------------------------------------------------- */

bool CFITSWriteFromMemoryBitmap::OnOpen()
{
	ZFUNCTRACE_RUNTIME();

	const int lWidth  = m_pMemoryBitmap->Width();
	const int lHeight = m_pMemoryBitmap->Height();

	m_DateTime		= m_pMemoryBitmap->m_DateTime;
	m_lBitsPerPixel = m_pMemoryBitmap->BitPerSample();
	m_lNrChannels   = m_pMemoryBitmap->IsMonochrome() ? 1 : 3;
	m_bFloat		= m_pMemoryBitmap->IsFloat();
	m_CFAType = CFATYPE_NONE;
	if (m_pMemoryBitmap && m_pMemoryBitmap->IsCFA())
		m_CFAType = m_pMemoryBitmap->GetCFAType();

	if (m_Format == FF_UNKNOWN)
		m_Format = GetBestFITSFormat(m_pMemoryBitmap);

	if (m_Format != FF_UNKNOWN)
	{
		SetFormat(lWidth, lHeight, m_Format, m_CFAType);
		if (!m_lISOSpeed)
			m_lISOSpeed = m_pMemoryBitmap->GetISOSpeed();
		if (m_lGain < 0)
			m_lGain = m_pMemoryBitmap->GetGain();
		if ((m_pMemoryBitmap->filterName() != "") && (m_filterName == ""))
			m_filterName = m_pMemoryBitmap->filterName();
		if (0 == m_fExposureTime)
			m_fExposureTime = m_pMemoryBitmap->GetExposure();
		if (!m_nrframes)
			m_nrframes = m_pMemoryBitmap->GetNrFrames();
	};

	return true;
};

/* ------------------------------------------------------------------- */

bool CFITSWriteFromMemoryBitmap::OnWrite(int lX, int lY, double& fRed, double& fGreen, double& fBlue)
{
	bool result { true };
	try
	{
		if (m_pMemoryBitmap)
		{
			if (m_lNrChannels == 1)
			{
				m_pMemoryBitmap->GetPixel(lX, lY, fRed);
				fGreen = fRed;
				fBlue = fRed;
			}
			else
				m_pMemoryBitmap->GetPixel(lX, lY, fRed, fGreen, fBlue);
		};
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
		exit(1);
	}
	return result;
};

/* ------------------------------------------------------------------- */

bool CFITSWriteFromMemoryBitmap::OnClose()
{
	return true;
};

/* ------------------------------------------------------------------- */

bool WriteFinalFITS(const fs::path& szFileName, CMemoryBitmap* pBitmap, QPromise<void>* pProgress, FITSFORMAT FITSFormat)
{
	ZFUNCTRACE_RUNTIME();

	if (pBitmap == nullptr)
		return false;

	const bool monochrome = pBitmap->IsMonochrome();
	const auto luminance = [pBitmap, monochrome](const int x, const int y) -> double
	{
		if (monochrome)
		{
			double gray = 0;
			pBitmap->GetPixel(x, y, gray);
			return gray;
		}
		double red = 0, green = 0, blue = 0;
		pBitmap->GetPixel(x, y, red, green, blue);
		return (red + green + blue) / 3.0;
	};

	CFITSWriteFromMemoryBitmap fits{ szFileName, pBitmap, pProgress };
	fits.m_ExtraInfo = pBitmap->m_ExtraInfo;
	fits.m_DateTime = pBitmap->m_DateTime;
	fits.SetFormat(FITSFormat);
	fits.plateSolution = DSS::plateSolveImage(pBitmap->Width(), pBitmap->Height(), luminance,
		pBitmap->m_ExtraInfo, szFileName, pProgress);

	return fits.Open() && fits.Write();
}

/* ------------------------------------------------------------------- */

bool WriteFITS(const fs::path& szFileName, CMemoryBitmap* pBitmap, QPromise<void>* pProgress, FITSFORMAT FITSFormat, const QString& szDescription, int lISOSpeed, int lGain, double fExposure)
{
	ZFUNCTRACE_RUNTIME();
	bool bResult = false;

	if (pBitmap)
	{
		CFITSWriteFromMemoryBitmap fits(szFileName, pBitmap, pProgress);

		fits.m_ExtraInfo = pBitmap->m_ExtraInfo;
		fits.m_DateTime  = pBitmap->m_DateTime;
		fits.SetDescription(szDescription);
		if (lISOSpeed)
			fits.m_lISOSpeed = lISOSpeed;
		if (lGain >= 0)
			fits.m_lGain = lGain;
		if (0. != fExposure)
			fits.m_fExposureTime = fExposure;
		fits.SetFormat(FITSFormat);
		if (fits.Open())
		{
			bResult = fits.Write();
			// fits.Close();
		};
	};

	return bResult;
}


/* ------------------------------------------------------------------- */

bool WriteFITS(const fs::path& szFileName, CMemoryBitmap* pBitmap, QPromise<void>* pProgress, FITSFORMAT FITSFormat)
{
	return WriteFITS(szFileName, pBitmap, pProgress, FITSFormat, /*szDescription*/"", /*lISOSpeed*/ 0, /*lGain*/ -1, /*fExposure*/ 0.0);
}

bool WriteFITS(const fs::path& szFileName, CMemoryBitmap* pBitmap, QPromise<void>* pProgress, FITSFORMAT FITSFormat, const QString& szDescription)
{
	return WriteFITS(szFileName, pBitmap, pProgress, FITSFormat, szDescription, /*lISOSpeed*/ 0, /*lGain*/ -1, /*fExposure*/ 0.0);
}

/* ------------------------------------------------------------------- */

bool WriteFITS(const fs::path& szFileName, CMemoryBitmap* pBitmap, QPromise<void>* pProgress, const QString& szDescription, int lISOSpeed, int lGain, double fExposure)
{
	ZFUNCTRACE_RUNTIME();
	bool bResult = false;

	if (pBitmap)
	{
		CFITSWriteFromMemoryBitmap fits{ szFileName, pBitmap, pProgress };

		fits.m_ExtraInfo = pBitmap->m_ExtraInfo;
		fits.m_DateTime  = pBitmap->m_DateTime;
		fits.SetDescription(szDescription);
		if (lISOSpeed)
			fits.m_lISOSpeed = lISOSpeed;
		if (lGain >= 0)
			fits.m_lGain = lGain;
		if (0. != fExposure)
			fits.m_fExposureTime = fExposure;
		if (fits.Open())
		{
			bResult = fits.Write();
			// fits.Close();
		};
	};

	return bResult;
};

/* ------------------------------------------------------------------- */
bool WriteFITS(const fs::path& szFileName, CMemoryBitmap* pBitmap, QPromise<void>* pProgress)
{
	return WriteFITS(szFileName, pBitmap, pProgress, /*szDestription*/"", /*lISOSpeed*/ 0, /*lGain*/ -1, /*fExposure*/ 0.0);
}

bool WriteFITS(const fs::path& szFileName, CMemoryBitmap* pBitmap, QPromise<void>* pProgress, const QString& szDescription)
{
	return WriteFITS(szFileName, pBitmap, pProgress, szDescription, /*lISOSpeed*/ 0, /*lGain*/ -1, /*fExposure*/ 0.0);
}


bool IsFITSPicture(const fs::path& szFileName, BitmapInfo& BitmapInfo)
{
	ZFUNCTRACE_RUNTIME();
	return GetFITSInfo(szFileName, BitmapInfo);
};


int	LoadFITSPicture(const fs::path& szFileName, BitmapInfo& BitmapInfo, std::shared_ptr<CMemoryBitmap>& rpBitmap, QPromise<void>* pProgress)
{
	ZFUNCTRACE_RUNTIME();
	int result = -1; // -1 means not a FITS file.

	if (GetFITSInfo(szFileName, BitmapInfo) && BitmapInfo.CanLoad())
	{
		if (ReadFITS(szFileName, rpBitmap, pProgress))
		{
			if (BitmapInfo.IsCFA() && (IsSuperPixels() || IsRawBayer() || IsRawBilinear()))
			{
				if (C16BitGrayBitmap* pGrayBitmap = dynamic_cast<C16BitGrayBitmap*>(rpBitmap.get()))
				{
					if (IsSuperPixels())
						pGrayBitmap->UseSuperPixels(true);
					else if (IsRawBayer())
						pGrayBitmap->UseRawBayer(true);
					else if (IsRawBilinear())
						pGrayBitmap->UseBilinear(true);
				}
			}
			result = 0;
		}
		else
			result = 1; // Failed to read file
	}
	return result;
}
