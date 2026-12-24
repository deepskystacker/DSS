#include "pch.h"
#include "ChannelCombine.h"
#include "MemoryBitmap.h"
#include "GrayBitmap.h"
#include "ColorBitmap.h"
#include "AHDDemosaicing.h"
#include "ztrace.h"

namespace DSS
{
	namespace
	{
		// Statistics (medians and fits) are estimated from about this many
		// pixels: 2^20 is plenty for a robust median, and a full size stack
		// can have 100 million.  The pixels are taken at an even spacing, which
		// is fine as pixels beside each other aren't correlated in the sky.
		constexpr size_t MaxSamples = 1'048'576u;

		// The brightest value a picture can have (65535 in 16 bits), in the units of GetPixel()
		// and SetPixel().  It is what is saved as 1.0 (DATAMAX) in a floating point FITS file.
		constexpr double FullScale = 65535.0 / 256.0;

		// Every step'th pixel, so there are at most about MaxSamples (a copy, as
		// the median then reorders it)
		std::vector<float> sample(std::span<const float> plane)
		{
			const size_t step = std::max<size_t>(1, plane.size() / MaxSamples);
			std::vector<float> result;
			result.reserve(plane.size() / step + 1);
			for (size_t i = 0; i < plane.size(); i += step)
				result.push_back(plane[i]);
			return result;
		}

		// Reorders the values.  nth_element is linear, where a sort is not.  For an
		// even count this is the upper of the middle two, which is good enough.
		double median(std::vector<float>& values)
		{
			if (values.empty())
				return 0.0;
			const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
			std::nth_element(values.begin(), middle, values.end());
			return *middle;
		}

		// Catmull-Rom weights for the four pixels around a position that is t
		// after the second one (so t is 0..1, and the weights add up to 1).  It is
		// a cubic through the pixel values, which keeps stars sharper than
		// bilinear interpolation does.
		std::array<double, 4> catmullRom(const double t)
		{
			const double t2 = t * t;
			const double t3 = t2 * t;
			return {
				-0.5 * t3 + t2 - 0.5 * t,
				1.5 * t3 - 2.5 * t2 + 1.0,
				-1.5 * t3 + 2.0 * t2 + 0.5 * t,
				0.5 * t3 - 0.5 * t2
			};
		}

		// The pixel values as floats in rows of Width(), for the grey bitmaps
		// of the stacks.  Values are in the range of the bitmap's GetPixel
		// (so for a 16 bit bitmap 0..256).
		std::vector<float> readPlane(const CMemoryBitmap& bitmap)
		{
			const int width = bitmap.Width();
			const int height = bitmap.Height();
			std::vector<float> plane(static_cast<size_t>(width) * height);

#pragma omp parallel for schedule(static) default(shared)
			for (int y = 0; y < height; ++y)
			{
				for (int x = 0; x < width; ++x)
				{
					double value = 0.0;
					bitmap.GetPixel(x, y, value);
					plane[static_cast<size_t>(y) * width + x] = static_cast<float>(value);
				}
			}
			return plane;
		}
	}

	std::vector<float> resamplePlane(const std::span<const float> source, const int width, const int height, const int newWidth, const int newHeight)
	{
		std::vector<float> result(static_cast<size_t>(newWidth) * newHeight);
		if (width <= 0 || height <= 0 || newWidth <= 0 || newHeight <= 0)
			return result;

		const double xScale = static_cast<double>(width) / newWidth;
		const double yScale = static_cast<double>(height) / newHeight;
		const auto at = [&](const int x, const int y) -> double
		{
			return source[static_cast<size_t>(std::clamp(y, 0, height - 1)) * width + std::clamp(x, 0, width - 1)];
		};

#pragma omp parallel for schedule(static) default(shared)
		for (int y = 0; y < newHeight; ++y)
		{
			// Centre of the new pixel in the coordinates of the source pixels (whose centres are at integers).
			// The +/-0.5 puts the edges of the picture in the same place, whatever the scale.
			const double sy = (y + 0.5) * yScale - 0.5;
			const int y1 = static_cast<int>(std::floor(sy));
			const auto wy = catmullRom(sy - y1);

			for (int x = 0; x < newWidth; ++x)
			{
				const double sx = (x + 0.5) * xScale - 0.5;
				const int x1 = static_cast<int>(std::floor(sx));
				const auto wx = catmullRom(sx - x1);

				double sum = 0.0;
				for (int j = 0; j < 4; ++j)
					for (int i = 0; i < 4; ++i)
						sum += wx[i] * wy[j] * at(x1 - 1 + i, y1 - 1 + j);

				// The clamp is what stops the ringing.  The four pixels are the ones either
				// side of the position, as the sum is a cubic through them.
				const double nearest[4]{ at(x1, y1), at(x1 + 1, y1), at(x1, y1 + 1), at(x1 + 1, y1 + 1) };
				const auto [lowest, highest] = std::minmax_element(std::begin(nearest), std::end(nearest));
				result[static_cast<size_t>(y) * newWidth + x] = static_cast<float>(std::clamp(sum, *lowest, *highest));
			}
		}
		return result;
	}

	std::shared_ptr<CMemoryBitmap> makeStackingGrey(const std::shared_ptr<CMemoryBitmap>& light, const int newWidth, const int newHeight, QPromise<void>* progress)
	{
		// The calibrated light is mono or CFA (Bayer).  Each pixel becomes
		// (R + G + B) / 3.  Equal weights are deliberate: luminance weights such
		// as 0.2126/0.7152/0.0722 would cut the signal from a blue filter (which
		// only the blue pixels see) to about 7%.  A mono frame has R = G = B.
		std::shared_ptr<CMemoryBitmap> demosaiced;
		const CMemoryBitmap* source = light.get();

		if (light->IsCFA())
		{
			// Bayer drizzle gives one colour per pixel, which can't be made grey: interpolate instead.
			if (auto* const cfa = dynamic_cast<CCFABitmapInfo*>(light.get()); cfa != nullptr && cfa->GetCFATransformation() == CFAT_RAWBAYER)
				cfa->UseBilinear(true);

			// AHD can't be done pixel by pixel as the others are by GetPixel, so is done here
			if (auto* const gray16 = dynamic_cast<C16BitGrayBitmap*>(light.get());
				gray16 != nullptr && gray16->GetCFATransformation() == CFAT_AHD)
			{
				if (AHDDemosaicing<std::uint16_t>(gray16, demosaiced, progress) && demosaiced)
					source = demosaiced.get();
			}
		}

		const int width = source->Width();
		const int height = source->Height();
		std::vector<float> plane(static_cast<size_t>(width) * height);

#pragma omp parallel for schedule(static) default(shared)
		for (int y = 0; y < height; ++y)
		{
			for (int x = 0; x < width; ++x)
			{
				double red = 0.0, green = 0.0, blue = 0.0;
				source->GetPixel(x, y, red, green, blue);
				plane[static_cast<size_t>(y) * width + x] = static_cast<float>((red + green + blue) / 3.0);
			}
		}

		// Super-pixel demosaicing halves the size, so the size of the result can
		// differ from the frame's, and the caller says what size is wanted.
		int outWidth = width;
		int outHeight = height;
		if (newWidth > 0 && newHeight > 0 && (newWidth != width || newHeight != height))
		{
			plane = resamplePlane(plane, width, height, newWidth, newHeight);
			outWidth = newWidth;
			outHeight = newHeight;
		}

		auto result = std::make_shared<C32BitFloatGrayBitmap>();
		result->Init(outWidth, outHeight);
		for (int y = 0; y < outHeight; ++y)
			for (int x = 0; x < outWidth; ++x)
				result->SetPixel(x, y, static_cast<double>(plane[static_cast<size_t>(y) * outWidth + x]));

		// The stacker uses these for the description and for matching calibration
		result->SetISOSpeed(light->GetISOSpeed());
		result->SetGain(light->GetGain());
		result->SetExposure(light->GetExposure());
		result->SetNrFrames(light->GetNrFrames());
		result->setFilterName(light->filterName());
		result->m_ExtraInfo = light->m_ExtraInfo;
		result->m_DateTime = light->m_DateTime;
		return result;
	}

	double skyLevel(const std::span<const float> plane)
	{
		auto values = sample(plane);
		return median(values);
	}

	double skyNoise(const std::span<const float> plane, const double level)
	{
		auto deviations = sample(plane);
		for (float& value : deviations)
			value = std::fabs(value - static_cast<float>(level));
		return 1.4826 * median(deviations);
	}

	std::vector<float> syntheticLuminance(const std::vector<std::vector<float>>& planes)
	{
		if (planes.empty())
			return {};

		// The first plane is the reference: it sets the signal level, the others
		// are scaled to it
		const size_t count = planes.front().size();
		const double referenceNoise = skyNoise(planes.front(), 0.0);

		// Scale each plane to the signal level of the first by least squares over the pixels
		// that are clearly above the noise in both, and weight it by 1 / noise^2 (after scaling).
		std::vector<double> factors(planes.size(), 0.0);
		std::vector<double> weights(planes.size(), 0.0);
		for (size_t p = 0; p < planes.size(); ++p)
		{
			const auto& plane = planes[p];
			if (plane.size() != count)
				continue;

			// The sky has been subtracted already, so the level is 0 and only the noise is measured
			double factor = 1.0;
			const double noise = skyNoise(plane, 0.0);
			if (p > 0)
			{
				const size_t step = std::max<size_t>(1, count / MaxSamples);
				double numerator = 0.0, denominator = 0.0;
				for (size_t i = 0; i < count; i += step)
				{
					if (planes.front()[i] > 2 * referenceNoise && plane[i] > 2 * noise)
					{
						numerator += static_cast<double>(planes.front()[i]) * plane[i];
						denominator += static_cast<double>(plane[i]) * plane[i];
					}
				}
				// Least squares through the origin: minimises sum((first - factor * plane)^2).
				// Only pixels well above the noise in both are used, as the noise would bias it
				factor = denominator > 0.0 ? numerator / denominator : 0.0;
			}
			// A plane with no signal in common with the first, or no noise (it is empty), is left out.
			// Scaling the plane by factor scales its noise by the same, hence factor^2 * noise^2.
			if (factor > 0.0 && noise > 0.0)
			{
				factors[p] = factor;
				weights[p] = 1.0 / (factor * factor * noise * noise);
			}
		}

		// The weights add up to 1, so that the luminance is at the level of the first
		const double totalWeight = std::accumulate(weights.begin(), weights.end(), 0.0);
		std::vector<float> result(count, 0.0f);
		if (totalWeight <= 0.0)
			return result;

		for (size_t p = 0; p < planes.size(); ++p)
		{
			if (weights[p] <= 0.0)
				continue;
			const double scale = factors[p] * weights[p] / totalWeight;
			for (size_t i = 0; i < count; ++i)
				result[i] += static_cast<float>(scale * planes[p][i]);
		}
		return result;
	}

	std::shared_ptr<CMemoryBitmap> combineChannels(const ChannelCombinationSettings& settings, const std::vector<FilterStack>& filterStacks,
		std::shared_ptr<CMemoryBitmap>& builtLuminance, QPromise<void>*)
	{
		// The first stack sets the size of the result (all must be the same, as
		// they were stacked onto the one reference frame)
		builtLuminance.reset();
		if (filterStacks.empty() || !filterStacks.front().bitmap)
			return {};

		const int width = filterStacks.front().bitmap->Width();
		const int height = filterStacks.front().bitmap->Height();
		const size_t count = static_cast<size_t>(width) * height;

		const bool wantLuminance = settings.useLuminance;
		const bool haveLuminance = std::ranges::any_of(filterStacks, [&](const FilterStack& s) { return settings.isLuminance(s.filter); });
		const bool needSynthetic = wantLuminance && !haveLuminance;

		// Luminance is only available if one of the stacks is of a luminance filter
		std::array<std::vector<float>, 3> colour;
		for (auto& plane : colour)
			plane.assign(count, 0.0f);
		std::vector<float> luminance;
		int luminanceStacks = 0;
		std::vector<std::vector<float>> syntheticSources;

		for (const auto& filterStack : filterStacks)
		{
			if (!filterStack.bitmap || filterStack.bitmap->Width() != width || filterStack.bitmap->Height() != height)
			{
				ZTRACE_RUNTIME("Stack for filter %s has the wrong size, ignored", filterStack.filter.toUtf8().constData());
				continue;
			}

			// Take the sky out of every stack first.  The sky is different for each
			// filter, and a weighted sum of the skies would give a coloured background.
			// A common pedestal is added back at the end.
			auto plane = readPlane(*filterStack.bitmap);
			const double sky = skyLevel(plane);
			for (float& value : plane)
				value -= static_cast<float>(sky);

			if (wantLuminance && settings.isLuminance(filterStack.filter))
			{
				// Several luminance filters contribute equally, as each is a stack of its own
				if (luminance.empty())
					luminance.assign(count, 0.0f);
				for (size_t i = 0; i < count; ++i)
					luminance[i] += plane[i];
				++luminanceStacks;
			}

			// A plain weighted sum, not divided by the total weight, so a multiplier of
			// 1.5 for SII really does give 1.5 times as much red.  Luminance filters have
			// no mapping (it is an error for them to have one), so aren't added in here.
			if (const auto* const mapping = settings.mappingFor(filterStack.filter); mapping != nullptr)
			{
				const std::array<double, 3> multipliers{ mapping->red, mapping->green, mapping->blue };
				for (size_t c = 0; c < 3; ++c)
				{
					if (multipliers[c] == 0.0)
						continue;
					const auto multiplier = static_cast<float>(multipliers[c]);
					for (size_t i = 0; i < count; ++i)
						colour[c][i] += multiplier * plane[i];
				}
				// Only filters that go into the picture can be part of a synthetic luminance
				if (needSynthetic && (multipliers[0] != 0.0 || multipliers[1] != 0.0 || multipliers[2] != 0.0))
					syntheticSources.push_back(std::move(plane));
			}
		}

		// The luminance filters are averaged, whatever the number of frames in each
		if (luminanceStacks > 1)
			for (float& value : luminance)
				value /= static_cast<float>(luminanceStacks);

		if (needSynthetic && !syntheticSources.empty())
		{
			luminance = syntheticLuminance(syntheticSources);

			// A copy to be saved.  The sky level is 0, so as for the result below, 3 sigma is
			// added to keep the half of the noise that is negative.
			const double luminancePedestal = 3.0 * skyNoise(luminance, 0.0);
			auto bitmap = std::make_shared<C32BitFloatGrayBitmap>();
			bitmap->Init(width, height);
			for (int y = 0; y < height; ++y)
				for (int x = 0; x < width; ++x)
					bitmap->SetPixel(x, y, std::min(luminance[static_cast<size_t>(y) * width + x] + luminancePedestal, FullScale));
			builtLuminance = bitmap;
		}
		syntheticSources.clear();

		// With the sky subtracted half of the background is negative, which would be
		// clipped to zero by the output formats.  Adding 3 sigma (the mean of the three
		// channels, so that the background stays neutral) keeps nearly all of it.
		const double pedestal = 3.0 * (skyNoise(colour[0], 0.0) + skyNoise(colour[1], 0.0) + skyNoise(colour[2], 0.0)) / 3.0;

		if (wantLuminance && luminance.size() == count)
		{
			// LRGB: keep the colour (the ratios between R, G and B) of the colour image, but
			// take the brightness from the luminance, which usually has more signal as it is
			// taken without a filter, and often at a better resolution.
			const auto& [cr, cg, cb] = settings.luminanceCoefficients;

			const auto brightness = [&](const size_t i) { return cr * colour[0][i] + cg * colour[1][i] + cb * colour[2][i]; };

			// Fit the luminance to the brightness of the colours (y = a * l + b), so the two have the same scale.
			// The L filter passes much more light than R, G or B, so is nowhere near the same level.
			const size_t step = std::max<size_t>(1, count / MaxSamples);
			double sumL = 0, sumY = 0, sumLL = 0, sumLY = 0, n = 0;
			for (size_t i = 0; i < count; i += step)
			{
				const double l = luminance[i];
				const double y = brightness(i);
				sumL += l; sumY += y; sumLL += l * l; sumLY += l * y; n += 1;
			}
			const double variance = sumLL - sumL * sumL / n;
			const double slope = variance > 0.0 ? (sumLY - sumL * sumY / n) / variance : 1.0;
			const double offset = (sumY - slope * sumL) / n;

			std::vector<float> yPlane(count);
			for (size_t i = 0; i < count; ++i)
				yPlane[i] = static_cast<float>(brightness(i));
			// Below the floor the brightness is just noise, and the ratio of two noisy numbers is
			// meaningless (or infinite when the brightness is 0).  The 1e-3 is for an empty picture.
			const double floorValue = std::max(skyNoise(yPlane, 0.0), 1e-3);
			const double blend = settings.luminanceBlend;

			for (size_t i = 0; i < count; ++i)
			{
				const double y = yPlane[i];
				// New brightness, and the factor that takes the colour from the old one to it
				const double newY = (1.0 - blend) * y + blend * (slope * luminance[i] + offset);
				// The cap stops a star that is bright in L but nearly black in the colour from
				// being scaled up into a bright, noisy dot
				const double ratio = std::clamp(newY / std::max(y, floorValue), 0.0, 20.0);
				// Leave the faint background alone, as the ratio of two noisy numbers is just noise
				const double t = std::clamp((y - floorValue) / (2.0 * floorValue), 0.0, 1.0);
				const double factor = 1.0 + t * (ratio - 1.0);
				for (auto& plane : colour)
					plane[i] = static_cast<float>(plane[i] * factor);
			}
		}

		// The luminance, or multipliers that add up to more than 1, can take a bright star over
		// full scale.  A float bitmap would hold that, but not a valid file: the FITS writer says
		// the maximum is 1.0, so we'd refuse to read our own picture.  All three channels are
		// scaled down by the same amount, as cutting off just the brightest changes the colour.
		auto result = std::make_shared<C96BitFloatColorBitmap>();
		result->Init(width, height);
		for (int y = 0; y < height; ++y)
		{
			for (int x = 0; x < width; ++x)
			{
				const size_t i = static_cast<size_t>(y) * width + x;
				const double red = colour[0][i] + pedestal;
				const double green = colour[1][i] + pedestal;
				const double blue = colour[2][i] + pedestal;
				const double brightest = std::max({ red, green, blue });
				const double scale = brightest > FullScale ? FullScale / brightest : 1.0;
				result->SetPixel(x, y, scale * red, scale * green, scale * blue);
			}
		}

		// The properties of the picture are those of the first stack
		const auto& first = *filterStacks.front().bitmap;
		result->SetISOSpeed(first.GetISOSpeed());
		result->SetGain(first.GetGain());
		result->m_ExtraInfo = first.m_ExtraInfo;
		result->m_DateTime = first.m_DateTime;
		return result;
	}
}
