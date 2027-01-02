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
#include <cmath>
#include <limits>
#include <numbers>
#include "SkyResampler.h"
#include "CatmullRom.h"
#include "ColorBitmap.h"
#include "GrayBitmap.h"
#include "Multitask.h"
#include "dssrect.h"

namespace DSS
{
	namespace
	{
		struct Point
		{
			double x;
			double y;
		};

		// Converts pixels of the grid to pixels of the light's bitmap
		class Mapping
		{
		public:
			Mapping(const WCSInfo& resultGrid, const WCSInfo& lightSolution, const int pixelBinning, const int width, const int height) :
				grid{ resultGrid },
				solution{ lightSolution },
				linear{ lightSolution.withoutDistortion() },
				binning{ static_cast<double>(pixelBinning) },
				scaleRatio{ resultGrid.pixelScale() / (lightSolution.pixelScale() * pixelBinning) }
			{
				//
				// The distortion terms are only valid within the light.  Far outside it they
				// can give any position, even one inside it.  So find out how far they move
				// the pixels of the light: whatever is further out without them can't be
				// inside with them.
				//
				double largest = 0.0;
				if (solution.hasDistortion())
				{
					constexpr int Steps = 16;
					for (int j = 0; j <= Steps; ++j)
					{
						for (int i = 0; i <= Steps; ++i)
						{
							const double x = binning * width * i / Steps;
							const double y = binning * height * j / Steps;
							const auto [ra, dec] = solution.pixelToWorld(x, y);
							if (const auto moved = linear.worldToPixel(ra, dec))
								largest = std::max(largest, std::hypot(std::get<0>(*moved) - x, std::get<1>(*moved) - y));
						}
					}
				}
				const double reach = 1.2 * largest / binning + scaleRatio + 2.0;
				left = top = -reach;
				right = width + reach;
				bottom = height + reach;
			}

			// Whether a position is inside the light, and at least margin from its edges
			bool covers(const double x, const double y, const int width, const int height, const double margin) const
			{
				if (!mayOverlap(x, y, 0.0))
					return false;
				const auto point = exact(x, y);
				return point && point->x >= margin && point->x <= width - 1 - margin && point->y >= margin && point->y <= height - 1 - margin;
			}

			// The size of a grid pixel in pixels of the light
			double ratio() const
			{
				return scaleRatio;
			}

			std::optional<Point> exact(const double x, const double y) const
			{
				return convert(solution, x, y);
			}

			// False if all of the square is certainly outside of the light
			bool mayOverlap(const double x, const double y, const double size) const
			{
				double minX = std::numeric_limits<double>::max(), maxX = std::numeric_limits<double>::lowest();
				double minY = minX, maxY = maxX;
				int nrFailed = 0;
				for (const auto& corner : { convert(linear, x, y), convert(linear, x + size, y), convert(linear, x, y + size), convert(linear, x + size, y + size) })
				{
					if (!corner)
					{
						++nrFailed;
						continue;
					}
					minX = std::min(minX, corner->x);
					maxX = std::max(maxX, corner->x);
					minY = std::min(minY, corner->y);
					maxY = std::max(maxY, corner->y);
				}
				// A position fails if it is 90 degrees or more away
				if (nrFailed != 0)
					return nrFailed != 4;
				return maxX >= left && minX <= right && maxY >= top && minY <= bottom;
			}

		private:
			std::optional<Point> convert(const WCSInfo& wcs, const double x, const double y) const
			{
				const auto [ra, dec] = grid.pixelToWorld(x, y);
				const auto pixel = wcs.worldToPixel(ra, dec);
				if (!pixel)
					return std::nullopt;
				// Pixel centres have integer coordinates, so that the edge of the image is
				// at -0.5 before and after the binning
				return Point{ (std::get<0>(*pixel) + 0.5) / binning - 0.5, (std::get<1>(*pixel) + 0.5) / binning - 0.5 };
			}

			const WCSInfo& grid;
			const WCSInfo& solution;
			WCSInfo linear;
			double binning;
			double scaleRatio;
			double left, top, right, bottom;	// Limits for positions without distortion
		};

		using Colours = std::array<double, 3>;

		// Reads the pixels of any bitmap, but rather slowly
		class AnyPixels
		{
		public:
			explicit AnyPixels(const CMemoryBitmap& source) :
				bitmap{ source },
				isColour{ !source.IsMonochrome() }
			{}

			Colours operator()(const int x, const int y) const
			{
				Colours value{};
				if (isColour)
					bitmap.GetPixel(static_cast<size_t>(x), static_cast<size_t>(y), value[0], value[1], value[2]);
				else
				{
					bitmap.GetPixel(static_cast<size_t>(x), static_cast<size_t>(y), value[0]);
					value[1] = value[2] = value[0];
				}
				return value;
			}

		private:
			const CMemoryBitmap& bitmap;
			bool isColour;
		};

		// Reads the pixels of a bitmap whose type is known, without virtual calls
		template <typename T>
		class DirectPixels
		{
		public:
			explicit DirectPixels(const CColorBitmapT<T>& bitmap) :
				planes{ bitmap.m_Red.m_vPixels.data(), bitmap.m_Green.m_vPixels.data(), bitmap.m_Blue.m_vPixels.data() },
				width{ static_cast<size_t>(bitmap.Width()) },
				factor{ 1.0 / bitmap.GetMultiplier() }
			{}

			explicit DirectPixels(const CGrayBitmapT<T>& bitmap) :
				planes{ bitmap.m_vPixels.data(), bitmap.m_vPixels.data(), bitmap.m_vPixels.data() },
				width{ static_cast<size_t>(bitmap.Width()) },
				factor{ 1.0 / bitmap.GetMultiplier() }
			{}

			Colours operator()(const int x, const int y) const
			{
				const size_t offset = static_cast<size_t>(y) * width + static_cast<size_t>(x);
				return { planes[0][offset] * factor, planes[1][offset] * factor, planes[2][offset] * factor };
			}

		private:
			std::array<const T*, 3> planes;
			size_t width;
			double factor;
		};

		template <typename Pixels>
		class Renderer
		{
		public:
			Renderer(const Mapping& gridToLight, const Pixels& lightPixels, const CMemoryBitmap& lightBitmap, CMemoryBitmap& targetBitmap, const int edge) :
				mapping{ gridToLight },
				light{ lightPixels },
				target{ targetBitmap },
				width{ targetBitmap.Width() },
				height{ targetBitmap.Height() },
				targetIsColour{ !targetBitmap.IsMonochrome() },
				first{ edge },
				lastX{ lightBitmap.Width() - 1 - edge },
				lastY{ lightBitmap.Height() - 1 - edge }
			{
				//
				// If the pixels of the light are smaller than those of the grid, one sample
				// would use only some of them, which wastes signal and aliases the noise.
				// A few percent don't matter: two lights from the same telescope must not be
				// treated differently because of tiny differences in scale.
				//
				constexpr double Tolerance = 0.1;
				nrSamples = std::max(1, static_cast<int>(std::ceil(mapping.ratio() - Tolerance)));
			}

			//
			// Calculating the exact position for every pixel is slow.  So do that only for
			// the corners of a cell, and interpolate between them.  If that isn't accurate
			// enough the cell is divided into four.
			//
			void renderCell(const int x, const int y, const int size) const
			{
				if (x >= width || y >= height)
					return;
				const int endX = std::min(x + size, width);
				const int endY = std::min(y + size, height);
				if (!mapping.mayOverlap(x, y, size))
				{
					for (int j = y; j < endY; ++j)
						for (int i = x; i < endX; ++i)
							setNoData(i, j);
					return;
				}
				if (size == 1)
				{
					setPixel(x, y, [this](const double px, const double py) { return mapping.exact(px, py); });
					return;
				}

				const auto corner00 = mapping.exact(x, y);
				const auto corner10 = mapping.exact(x + size, y);
				const auto corner01 = mapping.exact(x, y + size);
				const auto corner11 = mapping.exact(x + size, y + size);
				if (corner00 && corner10 && corner01 && corner11)
				{
					const auto interpolate = [&](const double px, const double py) -> std::optional<Point>
					{
						const double u = (px - x) / size;
						const double v = (py - y) / size;
						const double w00 = (1.0 - u) * (1.0 - v), w10 = u * (1.0 - v), w01 = (1.0 - u) * v, w11 = u * v;
						return Point{ w00 * corner00->x + w10 * corner10->x + w01 * corner01->x + w11 * corner11->x,
							w00 * corner00->y + w10 * corner10->y + w01 * corner01->y + w11 * corner11->y };
					};
					const auto isAccurate = [&](const double px, const double py)
					{
						constexpr double Accuracy = 0.02;	// Pixels of the light
						const auto exact = mapping.exact(px, py);
						const auto approximate = interpolate(px, py);
						return exact && std::hypot(exact->x - approximate->x, exact->y - approximate->y) <= Accuracy;
					};
					// At the centre the errors along x and y can cancel out, so check two of the
					// sides as well
					const double half = 0.5 * size;
					if (isAccurate(x + half, y + half) && isAccurate(x + half, y) && isAccurate(x, y + half))
					{
						for (int j = y; j < endY; ++j)
							for (int i = x; i < endX; ++i)
								setPixel(i, j, interpolate);
						return;
					}
				}

				const int half = size / 2;
				renderCell(x, y, half);
				renderCell(x + half, y, half);
				renderCell(x, y + half, half);
				renderCell(x + half, y + half, half);
			}

		private:
			void setNoData(const int x, const int y) const
			{
				if (targetIsColour)
					target.SetPixel(static_cast<size_t>(x), static_cast<size_t>(y), 0.0, 0.0, 0.0);
				else
					target.SetPixel(static_cast<size_t>(x), static_cast<size_t>(y), 0.0);
			}

			template <typename Position>
			void setPixel(const int x, const int y, const Position& position) const
			{
				Colours sum{};
				for (int j = 0; j < nrSamples; ++j)
				{
					for (int i = 0; i < nrSamples; ++i)
					{
						const auto point = position(x + (i + 0.5) / nrSamples - 0.5, y + (j + 0.5) / nrSamples - 0.5);
						if (!point || !addSample(*point, sum))
						{
							// An incomplete pixel would be a wrong value, not a darker one
							setNoData(x, y);
							return;
						}
					}
				}

				// 0 means "no data", so a pixel that does have data needs another value
				constexpr double Smallest = 1e-5;
				const double factor = 1.0 / (nrSamples * nrSamples);
				for (double& value : sum)
				{
					value *= factor;
					if (!(value > Smallest))	// Also if it is NaN
						value = Smallest;
				}
				if (targetIsColour)
					target.SetPixel(static_cast<size_t>(x), static_cast<size_t>(y), sum[0], sum[1], sum[2]);
				else
					target.SetPixel(static_cast<size_t>(x), static_cast<size_t>(y), sum[0]);
			}

			// Catmull-Rom interpolation.  Returns false if the point is outside of the light.
			bool addSample(const Point& point, Colours& sum) const
			{
				// The positions aren't exact, and that must not cost a row at the edge
				constexpr double Tolerance = 0.05;
				if (!(point.x >= first - Tolerance && point.x <= lastX + Tolerance && point.y >= first - Tolerance && point.y <= lastY + Tolerance))
					return false;

				const double px = std::clamp(point.x, static_cast<double>(first), static_cast<double>(lastX));
				const double py = std::clamp(point.y, static_cast<double>(first), static_cast<double>(lastY));
				const int x1 = static_cast<int>(px);
				const int y1 = static_cast<int>(py);
				const auto wx = catmullRom(px - x1);
				const auto wy = catmullRom(py - y1);

				Colours value{};
				Colours lowest, highest;
				lowest.fill(std::numeric_limits<double>::max());
				highest.fill(std::numeric_limits<double>::lowest());
				for (int j = 0; j < 4; ++j)
				{
					for (int i = 0; i < 4; ++i)
					{
						// At the edges the outermost pixel is repeated
						const Colours pixel = light(std::clamp(x1 - 1 + i, first, lastX), std::clamp(y1 - 1 + j, first, lastY));
						const double weight = wx[i] * wy[j];
						const bool isNearest = (i == 1 || i == 2) && (j == 1 || j == 2);
						for (size_t c = 0; c < pixel.size(); ++c)
						{
							value[c] += weight * pixel[c];
							if (isNearest)
							{
								lowest[c] = std::min(lowest[c], pixel[c]);
								highest[c] = std::max(highest[c], pixel[c]);
							}
						}
					}
				}
				// Without this limit there would be dark rings around the stars
				for (size_t c = 0; c < value.size(); ++c)
					sum[c] += std::min(std::max(value[c], lowest[c]), highest[c]);
				return true;
			}

			const Mapping& mapping;
			const Pixels& light;
			CMemoryBitmap& target;
			int width;
			int height;
			bool targetIsColour;
			int first;		// Of the usable pixels, along both axes
			int lastX;
			int lastY;
			int nrSamples;	// Per pixel of the target, along each axis
		};

		template <typename Pixels>
		void render(const Mapping& mapping, const Pixels& pixels, const CMemoryBitmap& light, CMemoryBitmap& target, const int margin)
		{
			constexpr int CellSize = 32;	// Must be a power of 2
			const Renderer<Pixels> renderer{ mapping, pixels, light, target, margin };
			const int width = target.Width();
			const int height = target.Height();
			const int nrProcessors = Multitask::GetNrProcessors();
			// Rows outside of the light take far less time than the others
#pragma omp parallel for schedule(dynamic) default(shared) if(nrProcessors > 1)
			for (int y = 0; y < height; y += CellSize)
				for (int x = 0; x < width; x += CellSize)
					renderer.renderCell(x, y, CellSize);
		}

		// Returns false if the values of the light aren't of type T
		template <typename T>
		bool renderDirectly(const Mapping& mapping, const CMemoryBitmap& light, CMemoryBitmap& target, const int margin)
		{
			if (const auto* const colour = dynamic_cast<const CColorBitmapT<T>*>(&light))
				render(mapping, DirectPixels<T>{ *colour }, light, target, margin);
			else if (const auto* const grey = dynamic_cast<const CGrayBitmapT<T>*>(&light))
				render(mapping, DirectPixels<T>{ *grey }, light, target, margin);
			else
				return false;
			return true;
		}
	}

	WCSInfo makeResultGrid(const WCSInfo& reference, const int width, const int height, const double drizzle, const DSSRect& result)
	{
		if (!reference.ok || width <= 0 || height <= 0 || !(drizzle > 0.0))
			return {};

		const double centreX = 0.5 * (width - 1);
		const double centreY = 0.5 * (height - 1);

		//
		// The matrix for the centre of the reference frame.  It can't be copied, as its
		// reference pixel may be elsewhere, where north has another direction.  So measure
		// it: with this WCS worldToPixel() gives tangent plane coordinates in degrees.
		//
		WCSInfo tangentPlane;
		std::tie(tangentPlane.crval1, tangentPlane.crval2) = reference.pixelToWorld(centreX, centreY);
		tangentPlane.cd11 = tangentPlane.cd22 = 1.0;
		tangentPlane.ok = true;
		const auto project = [&](const double x, const double y)
		{
			const auto [ra, dec] = reference.pixelToWorld(x, y);
			return tangentPlane.worldToPixel(ra, dec);
		};
		constexpr double Step = 10.0;	// pixels
		const auto left = project(centreX - Step, centreY);
		const auto right = project(centreX + Step, centreY);
		const auto top = project(centreX, centreY - Step);
		const auto bottom = project(centreX, centreY + Step);
		if (!left || !right || !top || !bottom)
			return {};
		const double m11 = (std::get<0>(*right) - std::get<0>(*left)) / (2.0 * Step);
		const double m21 = (std::get<1>(*right) - std::get<1>(*left)) / (2.0 * Step);
		const double m12 = (std::get<0>(*bottom) - std::get<0>(*top)) / (2.0 * Step);
		const double m22 = (std::get<1>(*bottom) - std::get<1>(*top)) / (2.0 * Step);

		//
		// Square pixels at right angles have a matrix of the form (p, -q; q, p), or
		// (p, q; q, -p) if it is mirrored, which is when the determinant is negative.
		// These are the p and q that are closest to the measured matrix.
		//
		const double determinant = m11 * m22 - m12 * m21;
		const double parity = determinant < 0.0 ? -1.0 : 1.0;
		const double p = m11 + parity * m22;
		const double q = m21 - parity * m12;
		const double length = std::hypot(p, q);
		if (!(std::fabs(determinant) > 0.0) || !(length > 0.0))
			return {};
		const double factor = std::sqrt(std::fabs(determinant)) / (length * drizzle);

		WCSInfo grid;
		grid.crval1 = tangentPlane.crval1;
		grid.crval2 = tangentPlane.crval2;
		grid.cd11 = p * factor;
		grid.cd21 = q * factor;
		grid.cd12 = -parity * grid.cd21;
		grid.cd22 = parity * grid.cd11;

		// Pixel centres have integer coordinates, so the edge of the image is at -0.5
		grid.crpix1 = (centreX + 0.5) * drizzle - 0.5 - result.left;
		grid.crpix2 = (centreY + 0.5) * drizzle - 0.5 - result.top;
		grid.matrixSource = WCSInfo::MatrixSource::CD;
		grid.ok = true;
		return grid;
	}

	bool overlapsGrid(const WCSInfo& grid, const int width, const int height, const LightArea& light)
	{
		if (!grid.ok || !light.solution.ok)
			return false;
		constexpr int Steps = 50;
		const Mapping mapping{ grid, light.solution, 1, light.width, light.height };
		for (int j = 0; j <= Steps; ++j)
			for (int i = 0; i <= Steps; ++i)
				if (mapping.covers((width - 1.0) * i / Steps, (height - 1.0) * j / Steps, light.width, light.height, 0.0))
					return true;
		return false;
	}

	std::optional<DSSRect> boundingRectangle(const WCSInfo& grid, const std::span<const LightArea> lights)
	{
		if (!grid.ok || lights.empty())
			return std::nullopt;

		constexpr double Radians = std::numbers::pi / 180.0;
		const double smallestCosine = std::cos(80.0 * Radians);
		double left = std::numeric_limits<double>::max(), right = std::numeric_limits<double>::lowest();
		double top = left, bottom = right;
		for (const auto& [solution, width, height] : lights)
		{
			if (!solution.ok)
				return std::nullopt;
			const auto add = [&](const double x, const double y)
			{
				const auto [ra, dec] = solution.pixelToWorld(x, y);
				const double cosine = std::sin(dec * Radians) * std::sin(grid.crval2 * Radians)
					+ std::cos(dec * Radians) * std::cos(grid.crval2 * Radians) * std::cos((ra - grid.crval1) * Radians);
				const auto pixel = grid.worldToPixel(ra, dec);
				if (!(cosine >= smallestCosine) || !pixel)
					return false;
				left = std::min(left, std::get<0>(*pixel));
				right = std::max(right, std::get<0>(*pixel));
				top = std::min(top, std::get<1>(*pixel));
				bottom = std::max(bottom, std::get<1>(*pixel));
				return true;
			};
			// The edges are curved on the grid, so the corners aren't enough
			constexpr int Steps = 64;
			for (int i = 0; i <= Steps; ++i)
			{
				const double x = (width - 1.0) * i / Steps;
				const double y = (height - 1.0) * i / Steps;
				if (!add(x, 0.0) || !add(x, height - 1.0) || !add(0.0, y) || !add(width - 1.0, y))
					return std::nullopt;
			}
		}

		constexpr double Largest = 1e9;
		if (std::max({ -left, right, -top, bottom }) > Largest)
			return std::nullopt;
		// Only pixels whose centres are inside a light have data.  The positions aren't exact, and that must
		// not cost a row at the edge.
		constexpr double Tolerance = 0.05;
		return DSSRect{ static_cast<int>(std::ceil(left - Tolerance)), static_cast<int>(std::ceil(top - Tolerance)),
			static_cast<int>(std::floor(right + Tolerance)) + 1, static_cast<int>(std::floor(bottom + Tolerance)) + 1 };
	}

	std::optional<DSSRect> commonRectangle(const WCSInfo& grid, const int width, const int height, const std::span<const LightArea> lights)
	{
		constexpr int Smallest = 50;	// Pixels, along each side
		if (!grid.ok || lights.empty() || width < Smallest || height < Smallest
			|| std::ranges::any_of(lights, [](const LightArea& light) { return !light.solution.ok; }))
			return std::nullopt;

		std::vector<Mapping> mappings;
		mappings.reserve(lights.size());
		for (const LightArea& light : lights)
			mappings.emplace_back(grid, light.solution, 1, light.width, light.height);
		const auto isCovered = [&](const int x, const int y)
		{
			// The outermost pixels of some debayering methods can't be used.  It is a bit less than
			// 2, so that rounding can't cost a row.
			constexpr double Margin = 1.99;
			for (size_t n = 0; n < lights.size(); ++n)
				if (!mappings[n].covers(x, y, lights[n].width, lights[n].height, Margin))
					return false;
			return true;
		};

		// The lights can have any angle, so there is no formula.  Look for the largest
		// rectangle between the points of a mesh that are covered by all of them.
		const int step = std::max(1, std::max(width, height) / 300);
		const auto makePositions = [step](const int size)
		{
			std::vector<int> positions;
			for (int position = 0; position < size - 1; position += step)
				positions.push_back(position);
			positions.push_back(size - 1);
			return positions;
		};
		const std::vector<int> xs = makePositions(width);
		const std::vector<int> ys = makePositions(height);

		// For each column, the number of the row where the covered points that end at the
		// current row begin.  Every rectangle that can't be made larger ends at some row, and is
		// as high as the lowest of its columns.
		std::vector<size_t> begins(xs.size(), 0);
		DSSRect best;
		double bestArea = 0.0;
		for (size_t row = 0; row < ys.size(); ++row)
		{
			for (size_t column = 0; column < xs.size(); ++column)
				if (!isCovered(xs[column], ys[row]))
					begins[column] = row + 1;
			for (size_t first = 0; first < xs.size(); ++first)
			{
				size_t begin = 0;
				for (size_t last = first; last < xs.size(); ++last)
				{
					begin = std::max(begin, begins[last]);
					if (begin >= row)
						break;
					const double area = static_cast<double>(xs[last] - xs[first] + 1) * (ys[row] - ys[begin] + 1);
					if (area > bestArea)
					{
						bestArea = area;
						best = DSSRect{ xs[first], ys[begin], xs[last], ys[row] };
					}
				}
			}
		}
		if (bestArea <= 0.0)
			return std::nullopt;

		// Now move each side outwards by less than a step, as far as it is still covered.  The
		// sides of a light are nearly straight, so a few points of a side are enough.
		const auto sideIsCovered = [&](const int x1, const int y1, const int x2, const int y2)
		{
			constexpr int Parts = 32;
			for (int i = 0; i <= Parts; ++i)
				if (!isCovered(x1 + (x2 - x1) * i / Parts, y1 + (y2 - y1) * i / Parts))
					return false;
			return true;
		};
		for (int i = 1; i < step && best.left > 0 && sideIsCovered(best.left - 1, best.top, best.left - 1, best.bottom); ++i)
			--best.left;
		for (int i = 1; i < step && best.right < width - 1 && sideIsCovered(best.right + 1, best.top, best.right + 1, best.bottom); ++i)
			++best.right;
		for (int i = 1; i < step && best.top > 0 && sideIsCovered(best.left, best.top - 1, best.right, best.top - 1); ++i)
			--best.top;
		for (int i = 1; i < step && best.bottom < height - 1 && sideIsCovered(best.left, best.bottom + 1, best.right, best.bottom + 1); ++i)
			++best.bottom;

		// Until now right and bottom were the last pixels, but they are the ones after them
		++best.right;
		++best.bottom;
		if (best.width() < Smallest || best.height() < Smallest)
			return std::nullopt;
		return best;
	}

	SkyResampler::SkyResampler(const WCSInfo& resultGrid, const WCSInfo& lightSolution, const int pixelBinning, const int edge) :
		grid{ resultGrid },
		solution{ lightSolution },
		binning{ pixelBinning },
		margin{ edge }
	{}

	bool SkyResampler::resample(const CMemoryBitmap& light, CMemoryBitmap& target) const
	{
		ZFUNCTRACE_RUNTIME();
		if (!grid.ok || !solution.ok || binning <= 0 || margin < 0 || !light.IsOk() || !target.IsOk() || ((!light.IsMonochrome() || light.IsCFA()) && target.IsMonochrome()))
			return false;

		const Mapping mapping{ grid, solution, binning, light.Width(), light.Height() };
		if (light.IsCFA())
		{
			// GetPixel() debayers such a light, which is far too slow to do for all the pixels that
			// each result pixel is made from
			C96BitFloatColorBitmap debayered;
			debayered.Init(light.Width(), light.Height());
			const int nrProcessors = Multitask::GetNrProcessors();
#pragma omp parallel for schedule(static) default(shared) if(nrProcessors > 1)
			for (int y = 0; y < debayered.Height(); ++y)
			{
				for (int x = 0; x < debayered.Width(); ++x)
				{
					double red, green, blue;
					light.GetPixel(static_cast<size_t>(x), static_cast<size_t>(y), red, green, blue);
					debayered.SetPixel(static_cast<size_t>(x), static_cast<size_t>(y), red, green, blue);
				}
			}
			render(mapping, DirectPixels<float>{ debayered }, light, target, margin);
		}
		else if (!(renderDirectly<std::uint16_t>(mapping, light, target, margin) || renderDirectly<float>(mapping, light, target, margin)))
			render(mapping, AnyPixels{ light }, light, target, margin);
		return true;
	}
}
