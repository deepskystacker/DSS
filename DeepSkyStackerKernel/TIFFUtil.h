#pragma once
#include "DSSProgressFwd.h"

/* ------------------------------------------------------------------- */
#include "cfa.h"
#include "DSSCommon.h"

//
// The value of TIFFTAG_PHOTOMETRIC that DNG and TIFF/EP files use for linear data, which has not been
// stretched.  We read such files but don't write them, as many other programs can't open them.  The
// files we write use TIFFTAG_DSS_SETTINGSAPPLIED instead to say whether the image is linear.
//
constexpr int PhotometricLinearRaw = 34892;

constexpr int TIFFTAG_DSS_BASE             = 50000;
constexpr int TIFFTAG_DSS_NRFRAMES         = (TIFFTAG_DSS_BASE + 0);
constexpr int TIFFTAG_DSS_TOTALEXPOSUREOLD = (TIFFTAG_DSS_BASE + 1);
constexpr int TIFFTAG_DSS_ISO              = (TIFFTAG_DSS_BASE + 2);
constexpr int TIFFTAG_DSS_SETTINGSAPPLIED  = (TIFFTAG_DSS_BASE + 3);
constexpr int TIFFTAG_DSS_BEZIERSETTINGS   = (TIFFTAG_DSS_BASE + 4);
constexpr int TIFFTAG_DSS_ADJUSTSETTINGS   = (TIFFTAG_DSS_BASE + 5);
constexpr int TIFFTAG_DSS_CFA              = (TIFFTAG_DSS_BASE + 6);
constexpr int TIFFTAG_DSS_MASTER           = (TIFFTAG_DSS_BASE + 7);
constexpr int TIFFTAG_DSS_TOTALEXPOSURE    = (TIFFTAG_DSS_BASE + 8);
constexpr int TIFFTAG_DSS_CFATYPE          = (TIFFTAG_DSS_BASE + 9);
constexpr int TIFFTAG_DSS_APERTURE         = (TIFFTAG_DSS_BASE + 10);
constexpr int TIFFTAG_DSS_GAIN             = (TIFFTAG_DSS_BASE + 11);
// The name of the filter the frames were taken through (an ASCII string).  It is
// what lets a master flat be matched to lights of its filter when channel
// combination is on, as a TIFF has nowhere else to keep it (FITS has FILTER).
constexpr int TIFFTAG_DSS_FILTER           = (TIFFTAG_DSS_BASE + 12);

void DSSTIFFInitialize();

class CTIFFHeader
{
protected:
	uint32_t	w;			// TIFF_LONG
	uint32_t	h;
    uint16_t	spp,		// TIFF_SHORT
				bps,
				photo,
				compression,
				planarconfig,
				sampleformat;
	bool		cfa;
	uint32_t	cfatype;	// TIFF_LONG
	uint32_t	master;		// TIFF_LONG
	QString		strMakeModel;
	double		samplemin;	// TIFF_DOUBLE
	double		samplemax;
	float		exposureTime;	// TIFF_FLOAT
	float		aperture;	// TIFF_FLOAT
	uint32_t	isospeed;	// TIFF_LONG
	int32_t		gain;		// TIFF_LONG
	uint32_t	nrframes;	// TIFF_LONG
	QDateTime	m_DateTime;
	QString		filter;			// TIFF_ASCII, empty if the frames had no filter

public:
	CTIFFHeader();
	virtual ~CTIFFHeader() = default;
	CTIFFHeader(const CTIFFHeader&) = delete;
	CTIFFHeader& operator=(const CTIFFHeader&) = delete;
	CTIFFHeader(CTIFFHeader&&) = delete;

public:
	bool IsCFA() const
	{
		return cfa;
	}

	CFATYPE GetCFAType() const
	{
		return static_cast<CFATYPE>(cfatype);
	}

	bool IsMaster() const
	{
		return master;
	}

	bool IsFloat() const;

	int Height() const
	{
		return h;
	}

	int GetISOSpeed() const
	{
		return isospeed;
	}

	void SetISOSpeed(int lISOSpeed)
	{
		isospeed = lISOSpeed;
	}

	int GetGain() const
	{
		return gain;
	}

	void SetGain(int lGain)
	{
		gain = lGain;
	}

	double GetExposureTime() const
	{
		return static_cast<double>(exposureTime);
	}

	void SetExposureTime(double fExposureTime)
	{
		exposureTime = static_cast<float>(fExposureTime);
	}

	double GetAperture() const
	{
		return static_cast<double>(aperture);
	}

	void SetAperture(double fAperture)
	{
		aperture = static_cast<float>(fAperture);
	}

	void SetNrFrames(int lNrFrames)
	{
		nrframes = lNrFrames;
	}

	int Width() const
	{
		return w;
	}

	bool IsGray() const
	{
		return (spp == 1);
	}

	bool Is8Bits() const
	{
		return (bps == 8);
	}

	bool Is16Bits() const
	{
		return (bps == 16);
	}

	bool Is32Bits() const
	{
		return (bps == 32);
	}

	int BitPerChannels() const
	{
		return bps;
	}

	int NrChannels() const
	{
		return spp == 1 ? 1 : 3;
	}

	QString	getMakeModel() const
	{
		return strMakeModel;
	}

	const QString& filterName() const
	{
		return filter;
	}

	void setFilterName(const QString& name)
	{
		filter = name;
	}

	QDateTime GetDateTime() const
	{
		return m_DateTime;
	}
};

using TIFF = struct tiff;

class CTIFFReader : public CTIFFHeader
{
public:
	TIFF* m_tiff;
protected:
	fs::path file;
	QPromise<void>* m_pProgress;
	double					m_fGreenRatio;
	double					m_fRedRatio;
	double					m_fBlueRatio;
	double					m_fBrightnessRatio;

public:
	CTIFFReader(const fs::path& path, QPromise<void>* pProgress) :
		CTIFFHeader(),
		m_tiff{ nullptr },
		file{ path },
		m_pProgress{ pProgress },
		m_fGreenRatio{ 1.0 },
		m_fRedRatio{ 1.0 },
		m_fBlueRatio{ 1.0 },
		m_fBrightnessRatio{ 1.0 }
	{
	}

	virtual ~CTIFFReader() override
	{
		Close();
	}

	bool Open();
	bool Read();
	bool Close();

private:
	// bool getInfo();

	virtual bool OnOpen() { return true; }
	virtual bool OnRead(int, int, double, double, double) { return true; }
	virtual bool OnClose() { return true; }

private:
	void decodeCfaDimPat(int patternSize, const char* tagName);
};

/* ------------------------------------------------------------------- */

class CTIFFWriter : public CTIFFHeader
{
public:
	TIFF* m_tiff;
protected:
	fs::path file;
	QPromise<void>* m_pProgress;
	QString m_strDescription;
	TIFFFORMAT m_Format;

protected:
	void SetFormat(int lWidth, int lHeight, TIFFFORMAT TiffFormat, CFATYPE CFAType, bool bMaster);
	void SetCompression(TIFFCOMPRESSION tiffcomp);

public:
	CTIFFWriter(const fs::path& szFileName, QPromise<void>* pProgress);
	CTIFFWriter(const CTIFFWriter&) = delete;
	CTIFFWriter& operator=(const CTIFFWriter&) = delete;
	CTIFFWriter(CTIFFWriter&&) = delete;

	virtual ~CTIFFWriter() override
	{
		Close();
	}

	void SetDescription(const QString& szDescription)
	{
		m_strDescription = szDescription;
	}

	void SetFormatAndCompression(TIFFFORMAT TIFFFormat, TIFFCOMPRESSION TIFFCompression);

	bool Open();
	bool Write();

private:
	bool Close();

	virtual bool OnOpen() { return true; }
	virtual bool OnWrite(int lX, int lY, double& fRed, double& fGreen, double& fBlue) = 0;
	virtual bool OnClose() { return true; }
};

/* ------------------------------------------------------------------- */
class BitmapInfo;
class CMemoryBitmap;

bool GetTIFFInfo(const fs::path& szFileName, BitmapInfo & BitmapInfo);
bool ReadTIFF(const fs::path& szFileName, std::shared_ptr<CMemoryBitmap>& rpBitmap, QPromise<void>* pProgress);
bool WriteTIFF(const fs::path& szFileName, CMemoryBitmap* pBitmap, QPromise<void>* pProgress, const QString& szDescription, int lISOSpeed, int lGain, double fExposure, double fAperture);
bool WriteTIFF(const fs::path& szFileName, CMemoryBitmap* pBitmap, QPromise<void>* pProgress);
bool WriteTIFF(const fs::path& szFileName, CMemoryBitmap* pBitmap, QPromise<void>* pProgress, const QString& szDescription);
bool WriteTIFF(const fs::path& szFileName, CMemoryBitmap* pBitmap, QPromise<void>* pProgress, TIFFFORMAT TIFFFormat, TIFFCOMPRESSION TIFFCompression, const QString& szDescription, int lISOSpeed, int lGain, double fExposure, double fAperture);
bool WriteTIFF(const fs::path& szFileName, CMemoryBitmap* pBitmap, QPromise<void>* pProgress, TIFFFORMAT TIFFFormat, TIFFCOMPRESSION TIFFCompression, const QString& szDescription);
bool WriteTIFF(const fs::path& szFileName, CMemoryBitmap* pBitmap, QPromise<void>* pProgress, TIFFFORMAT TIFFFormat, TIFFCOMPRESSION TIFFCompression);

bool IsTIFFPicture(const fs::path& szFileName, BitmapInfo & BitmapInfo);
int LoadTIFFPicture(const fs::path& szFileName, BitmapInfo& BitmapInfo, std::shared_ptr<CMemoryBitmap>& rpBitmap, QPromise<void>* pProgress);

/* ------------------------------------------------------------------- */

