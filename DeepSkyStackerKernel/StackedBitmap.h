#pragma once
#include "DSSProgressFwd.h"
#include "DSSCommon.h"
#include "histogram.h"
#include "ColorRef.h"
#include "BitmapInfo.h"
#include "dssrect.h"
#include "wcsinfo.h"


class CMemoryBitmap;
/* ------------------------------------------------------------------- */

#pragma pack(push, HDPIXELINFO, 4)
/*
class CPixelInfo // 4 bytes structure for each pixel/plane
{
public :
	float					m_fSumValue;

private :
	void CopyFrom(const CPixelInfo & cpi)
	{
		m_fSumValue			= cpi.m_fSumValue;
	};

public :
	CPixelInfo()
	{
		m_fSumValue = 0.0;
	};
	virtual ~CPixelInfo() {};

	CPixelInfo(const CPixelInfo & cpi)
	{
		CopyFrom(cpi);
	};

	CPixelInfo & operator = (const CPixelInfo & cpi)
	{
		CopyFrom(cpi);
		return (*this);
	};

	float * operator & ()
	{
		return &m_fSumValue;
	};

	void	Save(FILE * hFile)
	{
		fwrite(&m_fSumValue, sizeof(m_fSumValue), 1, hFile);
	};

	void	Load(FILE * hFile)
	{
		fread(&m_fSumValue, sizeof(m_fSumValue), 1, hFile);
	};

};
*/

#pragma pack(pop, HDPIXELINFO)


class CTIFFReader;
class CTIFFWriter;
class CFITSReader;
class CFITSWriter;

/* ------------------------------------------------------------------- */
namespace DSS
{
	//
	// Define a structure to hold the parameters for the MTF autostretch, which can be used to store the computed
	// shadow (black point), midtone, and highlight (white point) values for each channel (R=0, G=1, B=2).
	// 
	struct MTFStretchParameters
	{
		float clipPoint[3];
		float midtoneBalance[3];
		float whitePoint[3];
	};

	class StackedBitmap final
	{
	private:
		int m_lWidth{ 0 };
		int m_lHeight{ 0 };
		int m_lOutputWidth{ 0 };
		int m_lOutputHeight{ 0 };
		int m_lNrBitmaps{ 0 };
		std::vector<float> m_vRedPlane{};
		std::vector<float> m_vGreenPlane{};
		std::vector<float> m_vBluePlane{};
		int m_lISOSpeed{ 0 };
		int m_lGain{ -1 };
		int m_lTotalTime{ 0 };
		bool m_bMonochrome{ false };
		// False once the image has been stretched, or changed in any other way after which
		// the pixel values aren't proportional to the light received.  As it is copied
		// with the image, undo and redo restore it.
		bool linear_{ true };
		// True if colour gains were applied after the image was stretched.  The stars of the linear
		// image don't show that, so it is needed to avoid applying them twice.
		bool stretchedColourCorrected_{ false };

		BitmapInfo bmpInfo{};
	public:
		StackedBitmap();
		~StackedBitmap() = default;
		StackedBitmap(const StackedBitmap& rhs) = default;
		StackedBitmap(StackedBitmap&& rhs) = default;

		StackedBitmap& operator = (const StackedBitmap& rhs) = default;
		StackedBitmap& operator = (StackedBitmap&& rhs) = default;

	private:
		bool LoadTIFF(const fs::path& file, QPromise<void>* pProgress = nullptr);
		bool LoadFITS(const fs::path& file, QPromise<void>* pProgress = nullptr);
		// Plate solve the part of the image that is about to be saved and give
		// the writer the solution
		void plateSolve(CFITSWriter& fitsWriter, const DSSRect& rect, const fs::path& file, QPromise<void>* pProgress) const;

	//	COLORREF	GetPixel(float fRed, float fGreen, float fBlue, bool bApplySettings);

	public:
		void ReadSpecificTags(CTIFFReader* tiffReader);
		void ReadSpecificTags(CFITSReader* fitsReader);
		void WriteSpecificTags(CTIFFWriter* tiffWriter);
		void WriteSpecificTags(CFITSWriter* fitsWriter);

		void SetOutputSizes(int lWidth, int lHeight);
		bool Allocate(int lWidth, int lHeight, bool bMonochrome);

//		COLORREF	GetPixel(int X, int Y, bool bApplySettings = true);
//		COLORREF16	GetPixel16(int X, int Y, bool bApplySettings = true);
//		COLORREF32	GetPixel32(int X, int Y, bool bApplySettings = true);

		std::tuple<double, double, double> getValues(size_t X, size_t Y) const;
		std::tuple<double, double, double> getValues(size_t offset) const;
		double getValue(size_t X, size_t Y) const;
		double getValue(size_t offset) const;
		void SetPixel(int X, int Y, double fRed, double fGreen, double fBlue);
		void GetPixel(int X, int Y, double& fRed, double& fGreen, double& fBlue) const;

		const auto& getRedPixels() const { return this->m_vRedPlane; }
		const auto& getGreenPixels() const { return this->m_vGreenPlane; }
		const auto& getBluePixels() const { return this->m_vBluePlane; }

		double GetRedValue(int X, int Y) const;
		double GetGreenValue(int X, int Y) const;
		double GetBlueValue(int X, int Y) const;
		void SetISOSpeed(int lISOSpeed);
		std::uint16_t GetISOSpeed() const;
		void SetGain(int lGain);
		int GetGain() const;
		int GetTotalTime() const;
		int	GetNrStackedFrames() const;
		void SetNrStackedFrames(int nrFrames) { m_lNrBitmaps = nrFrames; }

		bool Load(const fs::path& file, QPromise<void>* pProgress = nullptr);
		void SaveTIFF16Bitmap(const fs::path& file, const DSSRect& rect, QPromise<void>* pProgress = nullptr, TIFFCOMPRESSION TiffComp = TC_NONE);
		void SaveTIFF32Bitmap(const fs::path& file, const DSSRect& rect, QPromise<void>* pProgress = nullptr, bool bFloat = false, TIFFCOMPRESSION TiffComp = TC_NONE);
		void SaveFITS16Bitmap(const fs::path& file, const DSSRect& rect, QPromise<void>* pProgress = nullptr, bool bApplySettings = true);
		void SaveFITS32Bitmap(const fs::path& file, const DSSRect& rect, QPromise<void>* pProgress = nullptr, bool bFloat = false);
		std::shared_ptr<CMemoryBitmap> GetBitmap(QPromise<void>* const pProgress = nullptr);

		void updateQImage(uchar* pImageData, qsizetype bytes_per_line, DSSRect& rect) const;

		//
		// Normalise the image data to a range of [0.0, 1.0], which is required for
		// the ASinH stretch and colour balance processing 
		//
		// Source is in asinhstretch.cpp
		//
		void normalise();

		//
		// The asinh, or inverse hyperbolic sine, stretch is a non-linear stretch that can be used to bring out
		// faint details in an image while preserving the overall structure and color balance.
		// 
		// The beta parameter controls the strength of the stretch, with higher values resulting in a more
		// pronounced stretch.
		// 
		// The offset parameter can be used to adjust the point at which the stretch begins (i.e the black point),
		// allowing for further fine-tuning of the final image.
		//
		// Lowering the whitePoint parameter gives the fainter pixels more contrast, and compresses the levels
		// above it.  Nothing is clipped.
		//
		// The neutralSky option removes a colour cast of the sky background before the stretch.
		//
		// The human_luminance option allows the stretch to be applied in a way that preserves the perceived
		// luminance of the image, which can help to maintain a more natural appearance.
		//
		// Source is in asinhstretch.cpp
		//
		void asinhStretch(float beta, float offset, float whitePoint, bool human_luminance, bool neutralSky);

		//
		// The largest stretch and black point, and the smallest white point, that can be set with the controls.
		// If these are changed, the limits of the spin boxes and of the black point slider in
		// ProcessingControls.ui must be too.
		//
		static constexpr float MaxAsinhBeta{ 10000.0f };
		static constexpr float MaxAsinhBlackPoint{ 0.5f };
		static constexpr float MinAsinhWhitePoint{ 0.001f };

		//
		// Compute the ASinH stretch parameters for an autostretch:
		//   - the black point is 2.8 sigma (of the noise) below the sky background,
		//   - the white point is the level that 99.96% of the pixels are below, but no more than 20% of
		//     the way from the black point to full scale, and
		//   - beta is chosen so the sky background maps to 12.5% of full intensity.
		// The results are limited to MaxAsinhBeta, MaxAsinhBlackPoint and MinAsinhWhitePoint.
		//
		// The image data is expected to have been normalised to the range [0.0, 1.0]
		//
		// Source is in asinhstretch.cpp
		//
		void asinhComputeAutoStretchParameters(bool human_luminance, float& beta, float& blackPoint, float& whitePoint) const;

		//
		// Adjust the image colour balance according to the values of:
		//   
		//   redShift
		//   greenShift
		//   blueShift
		// 
		// Whose values have a range of [-1.0, 1.0]
		// 
		// The image data is expected to have been normalised to the range [0, 1.0]
		// 
		// The function does nothing if the image is monochrome, as colour balance
		// adjustments are not applicable to monochrome images.
		// 
		// Source is in colourbalance.cpp
		//
		void adjustColourBalance(float redShift, float greenShift, float blueShift);

		//
		// De-normalise the image data after the ASinH stretch and colour balance processing, to bring it back to the
		// normal range of pixel values.
		//
		// Source is in asinhstretch.cpp
		//
		void deNormalise();

		//
		// Adjust saturation allows adjustment of both overall colour saturation and also vibrance which allows
		// low colour saturation areas of the image to have the colour saturation boosted.
		// As with the other adjustments, the image data is expected to have been normalised to the range [0.0, 1.0]
		//
		// Source is in saturation.cpp
		//
		void adjustSaturation(float saturation, float vibrance);

		// 
		//
		// The MTF (Midtone Transfer Function) autostretch is a non-linear stretch that automatically 
		// evaluates image statistics to determine the optimal black point and midtone balance,
		// making faint detail visible while preserving overall structure.
		//
		// The 'linked' parameter controls whether the stretch is applied identically across all
		// channels to preserve colour balance, or with a black point for each channel, which makes the sky neutral.
		// The amount of stretch is the same for all channels in either case.
		//
		// The image data is expected to have been normalised to the range [0.0, 1.0]
		//
		// Source is in mtfstretch.cpp
		//
		void mtfComputeAutoStretchParameters(bool linked, MTFStretchParameters& parameters, float targetMedian = 0.125f, float shadowClipFactor = 2.8f);


		//
		// Apply a manual MTF stretch using specific shadow (black point), midtone, and highlight (white point)
		// parameters, similar to a Levels adjustment.
		//
		// Stretching the three channels separately makes bright colours paler.  The preserveColour parameter,
		// from 0 to 1, says how much of that to prevent.  It has no effect on monochrome images.
		//
		// Source is in mtfstretch.cpp
		//
		void mtfStretch(const MTFStretchParameters& parameters, float preserveColour);

		//
		// Look for nebulae and large galaxies, which removeGradient() should ignore.  The result is
		// a list of rectangles around them.
		//
		// There has to be enough sky left to measure the gradient.  If the rectangles would cover too much
		// of the image, only those around the strongest are returned, and limited is set to true.
		// Nebulosity that fills the whole image can't be told from a gradient, so it isn't found.
		//
		// Source is in GradientRemoval.cpp
		//
		std::vector<DSSRect> detectNebulae(bool& limited) const;

		//
		// Remove a gradient of the sky background, such as that from light pollution or moonlight.
		//
		// A smooth surface, a polynomial of the given order (1 to MaxGradientOrder), is fitted to the sky and
		// subtracted from the whole image.  The average level of the sky doesn't change.
		//
		// What is inside the excluded rectangles isn't used to measure the sky.  The gradient is still
		// removed there, as otherwise their edges would show.
		//
		// The image data is expected to have been normalised to the range [0.0, 1.0], and must be linear.
		//
		// Returns false, with the image unchanged, if there is too little sky to measure.
		//
		// Source is in GradientRemoval.cpp
		//
		bool removeGradient(const std::vector<DSSRect>& excluded, int order);
		static constexpr int MaxGradientOrder{ 4 };

		//
		// Multiply the light above the sky background by a factor for each channel, and make the sky neutral.
		// See PhotometricColour.h for how to find the factors, none of which should be below 1.
		//
		// This is exact for a linear image, and approximate for one that has been stretched.
		//
		// The image data is expected to have been normalised to the range [0.0, 1.0].  Monochrome images
		// aren't changed.
		//
		// Source is in PhotometricColour.cpp
		//
		void applyColourGains(const std::array<double, 3>& gains);

		//
		// Plate solve the image, which must not have been normalised.  linear.ok is false in the result if that
		// isn't possible.  The name of the file is only used in messages.
		//
		TanSipSolution plateSolve(const fs::path& file) const;

		void Clear();
		inline bool isLinear() const
		{
			return linear_;
		}
		inline bool isStretchedColourCorrected() const
		{
			return stretchedColourCorrected_;
		}
		int	GetWidth() const;
		int	GetHeight() const;
		inline bool isMonochrome() const
		{
			return m_bMonochrome;
		}


	};

} // namespace DSS
