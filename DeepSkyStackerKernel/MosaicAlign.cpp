#include "pch.h"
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
#include <atomic>
#include <cmath>
#include <complex>
#include <initializer_list>
#include <limits>
#include <set>
#include <span>
#include <QRectF>
#include "MosaicAlign.h"
#include "MatchingStars.h"
#include "Multitask.h"
#include "Stars.h"
#include "ztrace.h"

//
// Functions that return either std::nullopt or a local std::optional can't
// construct that variable directly in the caller's return value.  Clang warns
// about it, but moving a few numbers once per frame costs nothing.
//
#if defined(Q_CC_CLANG)
#pragma clang diagnostic ignored "-Wnrvo"
#endif

namespace
{
	using DSS::MosaicFrame;

	// The matching of two frames only uses the brightest 100 stars, because the
	// time it takes rises very steeply with their number.  Pairing stars whose
	// positions are roughly known is cheap, so the refinement can use many more.
	// There is a limit because in very dense fields the wrong star may well be
	// closer to the predicted position than the right one.
	constexpr size_t MaxStarsForRefinement = 1000;

	// The fewest different stars a transformation may be based on.
	constexpr size_t MinimumStars = 10;

	// The number of frames of about the same part of the sky that are used to
	// align others.  A mosaic often has many frames of each panel, and trying
	// all of them would take very long for no benefit.  There are two, not one,
	// in case that the best frame happens to be unsuitable.
	constexpr int MaxAnchorsPerArea = 2;

	// Two frames show about the same part of the sky if their centres are closer
	// than this fraction of the size of the frame, in both directions.
	constexpr double SameAreaFraction = 0.25;

	//
	// The most complex kind of transformation that may be fitted.  A simpler one is
	// used if there are too few stars, or if they aren't in enough of the frame.
	//
	// Projective is only used if there are plate solved frames in the mosaic.  These
	// follow the projection of the sky onto the sensor exactly, and the frames next to
	// them have to do the same, as otherwise there are seams of 2 pixels or more.
	//
	// Without plate solved frames there is no such need: the frames only have to agree
	// with each other, and simulations show that they do that equally well with linear and
	// bilinear transformations.  If the optics have a lot of distortion these are even
	// better, as a projective transformation takes the distortion in a narrow overlap
	// for perspective, and extrapolates that.
	//
	enum class Model
	{
		Linear,
		Bilinear,
		Projective
	};

	// A star in the frame to align, and where that star is in another frame.
	struct StarPair
	{
		size_t star;		// Index of the star in the frame to align
		QPointF from;		// Its position in that frame
		QPointF to;			// The position it has to be transformed to
	};

	//
	// An aligned frame that is used to align others.
	//
	struct Anchor
	{
		size_t frame;		// Index of the frame

		// The stars at their positions in this frame, and in the reference frame.
		// Both are sorted by x, for pairStars().
		std::vector<QPointF> stars;
		std::vector<QPointF> referenceStars;

		QPointF centre;		// Of the frame, in the reference frame
		QRectF area;		// That contains all of referenceStars
	};

	bool lessX(const QPointF& a, const QPointF& b)
	{
		return a.x() < b.x();
	}

	double squaredDistance(const QPointF& a, const QPointF& b)
	{
		const QPointF d = a - b;
		return d.x() * d.x() + d.y() * d.y();
	}

	std::span<const QPointF> starsForRefinement(const MosaicFrame& frame)
	{
		return std::span{ frame.stars }.first(std::min(frame.stars.size(), MaxStarsForRefinement));
	}

	// The smallest rectangle that contains all the points.
	QRectF boundingArea(std::span<const QPointF> points)
	{
		if (points.empty())
			return {};
		const auto [left, right] = std::ranges::minmax(points | std::views::transform([](const QPointF& p) { return p.x(); }));
		const auto [top, bottom] = std::ranges::minmax(points | std::views::transform([](const QPointF& p) { return p.y(); }));
		return QRectF{ QPointF{ left, top }, QPointF{ right, bottom } };
	}

	std::ptrdiff_t countInside(std::span<const QPointF> points, const QRectF& area)
	{
		return std::ranges::count_if(points, [&area](const QPointF& p) { return area.contains(p); });
	}

	Anchor makeAnchor(const std::vector<MosaicFrame>& frames, const size_t index, const int width, const int height)
	{
		const MosaicFrame& frame = frames[index];
		Anchor anchor;
		anchor.frame = index;
		for (const QPointF& star : starsForRefinement(frame))
		{
			anchor.stars.push_back(star);
			anchor.referenceStars.push_back(frame.toReference->transform(star));
		}
		// The two lists are sorted independently, so afterwards the elements with
		// the same index are NOT the same star (the frame may be rotated).
		std::ranges::sort(anchor.stars, lessX);
		std::ranges::sort(anchor.referenceStars, lessX);
		anchor.centre = frame.toReference->transform(QPointF{ width / 2.0, height / 2.0 });
		anchor.area = boundingArea(anchor.referenceStars);
		return anchor;
	}

	//
	// Finds which of the predicted positions and of the candidates belong to the
	// same star: those that are closest to each other, and not further apart than
	// radius.  Being the closest is required in both directions, because
	// otherwise two stars could be paired with the same candidate.
	//
	// candidates has to be sorted by x, so that only the few stars in a narrow
	// strip need to be looked at for each position.
	//
	// Calls add(index of the predicted position, candidate) for each pair.
	//
	template <class Add>
	void pairStars(std::span<const QPointF> predicted, std::span<const QPointF> candidates, const double radius, Add add)
	{
		constexpr size_t None = std::numeric_limits<size_t>::max();
		struct Closest
		{
			size_t index{ None };
			double squaredDistance{ std::numeric_limits<double>::max() };
		};
		std::vector<Closest> candidateOf(predicted.size());
		std::vector<Closest> predictedOf(candidates.size());

		for (size_t i = 0; i < predicted.size(); ++i)
		{
			const QPointF& position = predicted[i];
			const auto first = std::ranges::lower_bound(candidates, QPointF{ position.x() - radius, 0.0 }, lessX);
			for (size_t j = static_cast<size_t>(first - candidates.begin());
				j < candidates.size() && candidates[j].x() <= position.x() + radius; ++j)
			{
				const double d = squaredDistance(position, candidates[j]);
				if (d > radius * radius)
					continue;
				if (d < candidateOf[i].squaredDistance)
					candidateOf[i] = { j, d };
				if (d < predictedOf[j].squaredDistance)
					predictedOf[j] = { i, d };
			}
		}

		for (size_t i = 0; i < predicted.size(); ++i)
		{
			const size_t j = candidateOf[i].index;
			if (j != None && predictedOf[j].index == i)
				add(i, candidates[j]);
		}
	}

	// A star is in several pairs if it is in the overlap with several anchors, so
	// the number of pairs says little about how well a transformation is founded.
	size_t numberOfStars(const std::vector<StarPair>& pairs)
	{
		std::set<size_t> stars;
		for (const StarPair& pair : pairs)
			stars.insert(pair.star);
		return stars.size();
	}

	//
	// Solves the N linear equations in the rows of m by Gaussian elimination.
	// The last two columns are the right hand sides, for x and for y, and are
	// replaced by the solutions.  Returns false if there is no unique solution.
	//
	template <size_t N>
	bool solve(std::array<std::array<double, N + 2>, N>& m)
	{
		for (size_t column = 0; column < N; ++column)
		{
			// Dividing by the largest element available keeps rounding errors small
			size_t pivot = column;
			for (size_t row = column + 1; row < N; ++row)
				if (std::fabs(m[row][column]) > std::fabs(m[pivot][column]))
					pivot = row;
			// The equations are scaled so that their elements are at most 1.  A much
			// smaller pivot means that e.g. all the stars are on one line.
			if (std::fabs(m[pivot][column]) < 1e-9)
				return false;
			std::swap(m[pivot], m[column]);

			for (size_t row = 0; row < N; ++row)
			{
				if (row == column)
					continue;
				const double factor = m[row][column] / m[column][column];
				for (size_t i = column; i < N + 2; ++i)
					m[row][i] -= factor * m[column][i];
			}
		}
		for (size_t row = 0; row < N; ++row)
		{
			m[row][N] /= m[row][row];
			m[row][N + 1] /= m[row][row];
		}
		return true;
	}

	//
	// The least squares fit of a transformation to the pairs:
	//   N = 3 terms: x' = a0 + a1 X + a2 Y            (linear)
	//   N = 4 terms: x' = a0 + a1 X + a2 Y + a3 X Y   (bilinear)
	// and y' likewise with b0...b3.  As everywhere in CBilinearParameters, the
	// coordinates are divided by the width and the height of the frame.
	//
	template <size_t N>
	std::optional<CBilinearParameters> fitTerms(const std::vector<StarPair>& pairs, const double width, const double height)
	{
		if (pairs.size() < N)
			return std::nullopt;

		// The normal equations: the sums of the products of the terms with each
		// other, and with the wanted results.
		std::array<std::array<double, N + 2>, N> m{};
		const double weight = 1.0 / static_cast<double>(pairs.size());
		for (const StarPair& pair : pairs)
		{
			const double X = pair.from.x() / width;
			const double Y = pair.from.y() / height;
			const std::array<double, 4> terms{ 1.0, X, Y, X * Y };
			for (size_t row = 0; row < N; ++row)
			{
				for (size_t column = 0; column < N; ++column)
					m[row][column] += weight * terms[row] * terms[column];
				m[row][N] += weight * terms[row] * pair.to.x() / width;
				m[row][N + 1] += weight * terms[row] * pair.to.y() / height;
			}
		}
		if (!solve<N>(m))
			return std::nullopt;

		CBilinearParameters parameters;		// Constructed as TT_BILINEAR
		parameters.fXWidth = width;
		parameters.fYWidth = height;
		parameters.a0 = m[0][N];
		parameters.a1 = m[1][N];
		parameters.a2 = m[2][N];
		parameters.b0 = m[0][N + 1];
		parameters.b1 = m[1][N + 1];
		parameters.b2 = m[2][N + 1];
		if constexpr (N == 4)
		{
			parameters.a3 = m[3][N];
			parameters.b3 = m[3][N + 1];
		}
		else
			parameters.a3 = parameters.b3 = 0.0;	// A linear transformation is a bilinear one without XY
		return parameters;
	}

	// Whether the stars are spread over at least the given part of the frame, in both
	// directions.
	bool coversMostOfFrame(const std::vector<StarPair>& pairs, const double width, const double height,
		const double minimumSpread)
	{
		std::vector<QPointF> positions;
		positions.reserve(pairs.size());
		for (const StarPair& pair : pairs)
			positions.push_back(pair.from);
		const QRectF area = boundingArea(positions);
		return area.width() >= minimumSpread * width && area.height() >= minimumSpread * height;
	}

	//
	// The least squares fit of a projective transformation:
	//
	//   x' = (a0 + a1 X + a2 Y) / (1 + g X + h Y)
	//   y' = (b0 + b1 X + b2 Y) / (1 + g X + h Y)
	//
	// This is exactly how two images of the sky without distortion are related that
	// were taken in different directions.  The denominator describes that the scale
	// changes from one side of the frame to the other, the more so the further the frame
	// is from the reference frame.
	//
	// It has only two more parameters than a linear transformation, and both appear in
	// the equations for x' and for y'.  A bisquared transformation can describe the same,
	// but has 18 parameters, far too many to find from the stars at one side of the frame.
	//
	// Multiplied by the denominator the equations become linear in the 8 parameters:
	//
	//   a0 + a1 X + a2 Y - g X x' - h Y x' = x'       and the same for y'
	//
	// (Strictly, that weights the errors by the denominator, but it is very close to 1.)
	//
	std::optional<CBilinearParameters> fitProjective(const std::vector<StarPair>& pairs, const double width, const double height)
	{
		constexpr size_t N = 8;		// a0 a1 a2 b0 b1 b2 g h
		std::array<std::array<double, N + 2>, N> m{};
		const double weight = 1.0 / static_cast<double>(pairs.size());

		// x' and y' are divided by the same number, unlike elsewhere, so that errors in
		// both directions count the same.  They are relative to the centre of the stars,
		// which keeps them small however far away the reference frame is.
		QPointF centre;
		for (const StarPair& pair : pairs)
			centre += pair.to * weight;

		const auto addEquation = [&](const std::array<double, N>& terms, const double result)
		{
			for (size_t row = 0; row < N; ++row)
			{
				for (size_t column = 0; column < N; ++column)
					m[row][column] += weight * terms[row] * terms[column];
				m[row][N] += weight * terms[row] * result;
			}
		};
		for (const StarPair& pair : pairs)
		{
			const double X = pair.from.x() / width;
			const double Y = pair.from.y() / height;
			const QPointF to = (pair.to - centre) / width;
			addEquation({ 1.0, X, Y, 0.0, 0.0, 0.0, -X * to.x(), -Y * to.x() }, to.x());
			addEquation({ 0.0, 0.0, 0.0, 1.0, X, Y, -X * to.y(), -Y * to.y() }, to.y());
		}
		if (!solve<N>(m))
			return std::nullopt;

		//
		// DSS has no projective transformations, so turn it into a bisquared one that agrees
		// with it at nine points all over the frame.  In between, the difference is only about
		// a thousandth of a pixel.
		//
		std::array<std::array<QPointF, 3>, 3> points;
		for (size_t i = 0; i < 3; ++i)
		{
			for (size_t j = 0; j < 3; ++j)
			{
				const double X = static_cast<double>(i) / 2.0;
				const double Y = static_cast<double>(j) / 2.0;
				const double denominator = 1.0 + m[6][N] * X + m[7][N] * Y;
				// In a real mosaic it is within a few percent of 1
				if (denominator < 0.5 || denominator > 2.0)
					return std::nullopt;
				points[i][j] = centre + width / denominator * QPointF{
					m[0][N] + m[1][N] * X + m[2][N] * Y, m[3][N] + m[4][N] * X + m[5][N] * Y };
			}
		}
		return bisquaredThroughPoints(points, width, height);
	}

	//
	// Fits the transformation that suits the pairs.
	//
	// Often the overlap is just a strip along one edge of the frame, and the
	// transformation is extrapolated to the rest of it.  The X Y term can't be
	// determined from such a strip, and even a tiny error of it becomes large at
	// the opposite edge.  So it is only used if there are stars in most of the
	// frame, i.e. if there are other frames all around it.
	//
	std::optional<CBilinearParameters> fit(const std::vector<StarPair>& pairs, const double width, const double height,
		const Model model)
	{
		constexpr size_t MinimumStarsForProjective = 40;
		if (model == Model::Projective && numberOfStars(pairs) >= MinimumStarsForProjective)
		{
			if (const auto projective = fitProjective(pairs, width, height))
				return projective;
			// Otherwise the stars don't determine it, so use one of the simpler ones
		}
		constexpr size_t MinimumStarsForBilinear = 25;
		constexpr double MinimumSpreadForBilinear = 0.6;
		if (model != Model::Linear && numberOfStars(pairs) >= MinimumStarsForBilinear
			&& coversMostOfFrame(pairs, width, height, MinimumSpreadForBilinear))
			return fitTerms<4>(pairs, width, height);
		return fitTerms<3>(pairs, width, height);
	}

	//
	// As fit(), but repeats it without the pairs that don't agree with the others
	// (where a star was paired with a different one that is close to it), until
	// all of them agree.  The pairs that were left out are removed from pairs.
	//
	std::optional<CBilinearParameters> fitWithoutOutliers(std::vector<StarPair>& pairs, const double width, const double height,
		const Model model)
	{
		constexpr int MaxRounds = 10;
		std::optional<CBilinearParameters> transformation;
		for (int round = 0; round < MaxRounds; ++round)
		{
			if (numberOfStars(pairs) < MinimumStars)
				return std::nullopt;
			transformation = fit(pairs, width, height, model);
			if (!transformation)
				return std::nullopt;

			const auto squaredError = [&transformation](const StarPair& pair)
			{
				return squaredDistance(transformation->transform(pair.from), pair.to);
			};
			double sum = 0.0;
			for (const StarPair& pair : pairs)
				sum += squaredError(pair);
			// Leave out what is off by more than 2.5 sigma, but never anything within
			// a pixel: that is a good match, however small the average error is.
			const double limit = std::max(1.0, 2.5 * 2.5 * sum / static_cast<double>(pairs.size()));
			if (std::erase_if(pairs, [&](const StarPair& pair) { return squaredError(pair) > limit; }) == 0)
				break;
		}
		return transformation;
	}

	//
	// Matches the frame with the anchor in the same way as frames are matched with
	// the reference frame, without knowing anything about how they are related.
	// Returns the function that transforms positions in the frame to the anchor.
	//
	// That is only a shift, rotation and scale (a similarity transformation),
	// computed from the stars that were matched.  What the matching itself returns
	// may well be a higher order transformation, which is useless outside of the
	// area of those stars.  The result needs only be good enough to find more
	// stars in the overlap, and with just four parameters it can't go far wrong.
	//
	// With complex numbers such a transformation is simply z' = factor * z + shift,
	// where the angle of factor is the rotation and its magnitude is the scale.
	//
	std::optional<std::function<QPointF(const QPointF&)>> matchWithAnchor(const MosaicFrame& frame, const MosaicFrame& anchorFrame,
		const int width, const int height)
	{
		const auto brightest = [](const MosaicFrame& f)
		{
			return std::span{ f.stars }.first(std::min(f.stars.size(), MaxNumberOfConsideredStars));
		};
		const std::span<const QPointF> frameStars = brightest(frame);
		const std::span<const QPointF> anchorStars = brightest(anchorFrame);

		CMatchingStars matchingStars{ width, height };
		for (const QPointF& star : anchorStars)
			matchingStars.AddReferenceStar(star.x(), star.y());
		for (const QPointF& star : frameStars)
			matchingStars.AddTargetedStar(star.x(), star.y());
		CBilinearParameters unused;
		if (!matchingStars.ComputeCoordinateTransformation(unused))
			return std::nullopt;

		using Complex = std::complex<double>;
		std::vector<std::pair<Complex, Complex>> matched;
		Complex fromCentre;
		Complex toCentre;
		for (const VotingPair& pair : matchingStars.GetVotedPairsCopy())
		{
			const QPointF& from = frameStars[static_cast<size_t>(pair.m_TgtStar)];
			const QPointF& to = anchorStars[static_cast<size_t>(pair.m_RefStar)];
			matched.emplace_back(Complex{ from.x(), from.y() }, Complex{ to.x(), to.y() });
			fromCentre += matched.back().first;
			toCentre += matched.back().second;
		}
		if (matched.empty())
			return std::nullopt;
		fromCentre /= static_cast<double>(matched.size());
		toCentre /= static_cast<double>(matched.size());

		// The least squares solution, with the positions relative to their centres
		Complex numerator;
		double denominator = 0.0;
		for (const auto& [from, to] : matched)
		{
			numerator += std::conj(from - fromCentre) * (to - toCentre);
			denominator += std::norm(from - fromCentre);
		}
		if (denominator <= 0.0)
			return std::nullopt;
		const Complex factor = numerator / denominator;

		// The matching compares distances in pixels, so it can't match frames of
		// different scales.  If the scale is not 1 it has found something wrong.
		constexpr double MaxScaleError = 0.05;
		if (std::fabs(std::abs(factor) - 1.0) > MaxScaleError)
			return std::nullopt;

		return [factor, fromCentre, toCentre](const QPointF& p)
		{
			const Complex z = factor * (Complex{ p.x(), p.y() } - fromCentre) + toCentre;
			return QPointF{ z.real(), z.imag() };
		};
	}

	//
	// Improves the transformation of a frame that was matched with the reference frame
	// directly.  Returns nothing if there is no need to, or if it isn't possible.
	//
	// The matching accepts a transformation if about 20 stars agree with it to within
	// 2 pixels.  If these are all in a narrow strip along one edge, it can easily be 20
	// pixels off at the opposite edge.  Using all the stars in the overlap, and only a
	// linear transformation, makes that error much smaller.
	//
	// If the overlap covers most of the frame there is no such problem.  Then the
	// transformation is left as it is, as it may be a bisquared or bicubic one that
	// corrects the distortion of the optics better than what is computed here.
	//
	// "Most" has to be more here than for choosing a bilinear transformation above, as that
	// is computed from all the stars.  Here it is about the result of the matching, which
	// was seen to be 13 pixels off with an overlap of 65 % in both directions.
	//
	std::optional<CBilinearParameters> refineDirectAlignment(const MosaicFrame& frame, const Anchor& reference,
		const int width, const int height)
	{
		constexpr double SufficientSpread = 0.8;
		const std::span<const QPointF> stars = starsForRefinement(frame);
		std::vector<QPointF> predicted(stars.size());
		std::vector<StarPair> pairs;
		std::optional<CBilinearParameters> transformation = frame.toReference;

		// In the overlap the transformation is good to a few pixels.  The second time, with
		// the better one, the smaller radius leaves out most of the wrong pairs.
		for (const double radius : { 6.0, 3.0 })
		{
			std::ranges::transform(stars, predicted.begin(),
				[&transformation](const QPointF& star) { return transformation->transform(star); });
			pairs.clear();
			pairStars(predicted, reference.referenceStars, radius, [&](const size_t star, const QPointF& position)
				{
					pairs.push_back({ star, stars[star], position });
				});
			if (coversMostOfFrame(pairs, width, height, SufficientSpread))
				return std::nullopt;
			transformation = fitWithoutOutliers(pairs, width, height, Model::Linear);
			if (!transformation)
				return std::nullopt;
		}
		return transformation;
	}

	//
	// Improves an approximate transformation of a frame, using the stars in the
	// overlaps with all the anchors around it.  Returns nothing if the frame does
	// not fit in with them.
	//
	// radii: how far from their predicted positions the stars are searched for, one
	// value for each repetition.
	//
	std::optional<CBilinearParameters> refineWithNeighbours(const MosaicFrame& frame, const size_t frameIndex,
		const CBilinearParameters& approximate, const std::vector<Anchor>& anchors, std::initializer_list<double> radii,
		const int width, const int height, const Model model)
	{
		const std::span<const QPointF> stars = starsForRefinement(frame);
		std::vector<QPointF> predicted(stars.size());
		std::vector<StarPair> pairs;
		std::optional<CBilinearParameters> transformation = approximate;

		for (const double radius : radii)
		{
			std::ranges::transform(stars, predicted.begin(),
				[&transformation](const QPointF& star) { return transformation->transform(star); });
			const QRectF frameArea = boundingArea(predicted);

			pairs.clear();
			std::ptrdiff_t expectedPairs = 0;
			for (const Anchor& neighbour : anchors)
			{
				// The frame may be one of the anchors itself
				if (neighbour.frame == frameIndex || !neighbour.area.intersects(frameArea))
					continue;
				pairStars(predicted, neighbour.referenceStars, radius, [&](const size_t star, const QPointF& position)
					{
						pairs.push_back({ star, stars[star], position });
					});
				// If all the stars in the overlap were found in both of the frames
				expectedPairs += std::min(countInside(predicted, neighbour.area), countInside(neighbour.referenceStars, frameArea));
			}

			//
			// If the frame is in the right place, a good part of the stars in the overlaps
			// must be paired.  Not all, as the frames may be of different quality and so
			// have different faint stars, and as the areas are rectangles that are larger
			// than the real overlaps of rotated frames.  In the wrong place only a few
			// stars are paired, by chance.
			//
			constexpr double MinimumPairedFraction = 0.25;
			if (static_cast<double>(pairs.size()) < MinimumPairedFraction * static_cast<double>(expectedPairs))
				return std::nullopt;

			transformation = fitWithoutOutliers(pairs, width, height, model);
			if (!transformation)
				return std::nullopt;
		}
		return transformation;
	}

	//
	// Computes the transformation of the frame to the reference frame, if the frame
	// can be matched with this anchor.
	//
	std::optional<CBilinearParameters> alignWithAnchor(const std::vector<MosaicFrame>& frames, const size_t frameIndex,
		const Anchor& anchor, const std::vector<Anchor>& anchors, const int width, const int height, const Model model)
	{
		const MosaicFrame& frame = frames[frameIndex];
		const MosaicFrame& anchorFrame = frames[anchor.frame];
		const auto toAnchor = matchWithAnchor(frame, anchorFrame, width, height);
		if (!toAnchor)
			return std::nullopt;

		const std::span<const QPointF> stars = starsForRefinement(frame);
		std::vector<QPointF> predicted(stars.size());
		std::vector<StarPair> pairs;

		//
		// Step 1: go from this frame to the anchor, and from there to the reference.
		//
		// The two transformations are not combined into one by calculation.  Instead,
		// find the stars that are in this frame and in the anchor, look up where the
		// anchor's transformation puts them in the reference frame, and fit a new
		// transformation to that.  So the transformation of the anchor is only used
		// for stars that are inside of the anchor, where it is accurate, even if it is
		// e.g. a bicubic one that goes completely wrong a short distance outside.
		//
		constexpr double FirstRadius = 12.0;
		std::ranges::transform(stars, predicted.begin(), *toAnchor);
		pairStars(predicted, anchor.stars, FirstRadius, [&](const size_t star, const QPointF& anchorStar)
			{
				pairs.push_back({ star, stars[star], anchorFrame.toReference->transform(anchorStar) });
			});
		// The overlap is likely to be a narrow strip, so don't try a bilinear one yet
		std::optional<CBilinearParameters> transformation = fitWithoutOutliers(pairs, width, height, Model::Linear);
		if (!transformation)
			return std::nullopt;

		//
		// Step 2: refine it, using the stars in the overlaps with all the anchors.
		//
		// Now that it is known where the frame belongs in the mosaic, the other
		// anchors it overlaps can be used as well.  This makes the frame fit to all of
		// its neighbours, not only to the one it was matched with, and keeps the errors
		// from adding up with every step away from the reference frame.
		//
		// Away from the first anchor the transformation may still be a few pixels off,
		// so search in a larger radius first and then, with the better transformation,
		// in a small one where hardly any wrong stars are found.
		//
		return refineWithNeighbours(frame, frameIndex, *transformation, anchors, { 8.0, 3.0, 3.0 }, width, height, model);
	}
}

namespace DSS
{
	bool alignMosaicFrames(std::vector<MosaicFrame>& frames, const int width, const int height,
		const bool allowBilinear, const MosaicProgress& progress)
	{
		ZFUNCTRACE_RUNTIME();
		if (frames.empty() || width <= 0 || height <= 0)
			return true;
		ZASSERT(frames[0].toReference.has_value());

		// See Model for the reasons
		const bool havePlateSolved = std::ranges::any_of(frames, &MosaicFrame::plateSolved);
		const Model model = !allowBilinear ? Model::Linear : (havePlateSolved ? Model::Projective : Model::Bilinear);

		const auto isMissing = [](const MosaicFrame& frame) { return frame.wanted && !frame.toReference; };
		const int total = static_cast<int>(std::ranges::count_if(frames, isMissing));

		std::vector<Anchor> anchors;
		std::vector<bool> seenAsAnchor(frames.size(), false);	// Is in anchors, or was found not to be needed there
		std::vector<size_t> anchorsTried(frames.size(), 0);		// The first so many of anchors have been tried
		bool useSpareFrames = false;

		// Add the frames that were aligned since the last call to the anchors, unless
		// there are already enough for that part of the sky.
		const auto updateAnchors = [&]()
		{
			for (size_t i = 0; i < frames.size(); ++i)
			{
				if (seenAsAnchor[i] || !frames[i].toReference || frames[i].stars.empty())
					continue;
				seenAsAnchor[i] = true;
				const QPointF centre = frames[i].toReference->transform(QPointF{ width / 2.0, height / 2.0 });
				const auto nearby = std::ranges::count_if(anchors, [&](const Anchor& anchor)
					{
						return std::fabs(anchor.centre.x() - centre.x()) < SameAreaFraction * width
							&& std::fabs(anchor.centre.y() - centre.y()) < SameAreaFraction * height;
					});
				if (nearby < MaxAnchorsPerArea)
					anchors.push_back(makeAnchor(frames, i, width, height));
			}
		};

		//
		// Improve the frames that are aligned already before they are used to align others.
		// This is quick, as it is known where the stars are, so no matching is needed.
		//
		// It is done even if there are no frames to align.  If the reference frame is in
		// the centre, all the others may match it, but only in their corners.  Then their
		// opposite corners would be a few pixels off, and differently for each frame.
		//
		const Anchor reference = makeAnchor(frames, 0, width, height);
		for (MosaicFrame& frame : frames | std::views::drop(1))
		{
			// Leave the plate solved frames as they are: see MosaicFrame::plateSolved
			if (!frame.toReference || frame.plateSolved)
				continue;
			if (const auto refined = refineDirectAlignment(frame, reference, width, height))
			{
				frame.toReference = refined;
				frame.refined = true;
			}
		}

		//
		// Each round tries to match the frames that are still missing with the anchors
		// that were added in the round before, so the mosaic grows by one ring of
		// frames per round, and every frame is reached in as few steps as possible.
		//
		// It ends when there is nothing new to try: each frame is only tried once with
		// each anchor, and there are no new anchors if no frame was aligned.
		//
		while (std::ranges::any_of(frames, isMissing))
		{
			updateAnchors();

			std::vector<size_t> candidates;
			for (size_t i = 1; i < frames.size(); ++i)
			{
				const MosaicFrame& frame = frames[i];
				if (!frame.toReference && !frame.stars.empty() && (frame.wanted || useSpareFrames) && anchorsTried[i] < anchors.size())
					candidates.push_back(i);
			}
			if (candidates.empty())
			{
				// The frames that aren't stacked may still close the gap to those that are
				// missing.  They are only aligned now as it is wasted time otherwise.
				if (useSpareFrames)
					break;
				useSpareFrames = true;
				continue;
			}

			//
			// The threads only read frames and anchors, and each writes to its own element
			// of results.  These are only copied to frames after the loop, so the outcome
			// does not depend on which thread is faster.
			//
			std::vector<std::optional<CBilinearParameters>> results(candidates.size());
			std::atomic_bool stop{ false };
			std::atomic<int> nrFound{ 0 };
			const int alreadyAligned = total - static_cast<int>(std::ranges::count_if(frames, isMissing));
			const int nrCandidates = static_cast<int>(candidates.size());
			const int nrProcessors = Multitask::GetNrProcessors();

#pragma omp parallel for schedule(dynamic) default(shared) if(nrProcessors > 1)
			for (int n = 0; n < nrCandidates; ++n)
			{
				const size_t index = candidates[static_cast<size_t>(n)];
				const MosaicFrame& frame = frames[index];
				for (size_t a = anchorsTried[index]; a < anchors.size(); ++a)
				{
					// It isn't possible to leave an OpenMP loop early, so if cancelled just
					// skip the work.  Only the calling thread may report the progress.
					if (omp_get_thread_num() == 0 && progress && !progress(alreadyAligned + nrFound.load(), total))
						stop = true;
					if (stop.load())
						break;

					// The caller has already tried to match the wanted frames with the reference
					if (anchors[a].frame == 0 && frame.wanted)
						continue;

					results[static_cast<size_t>(n)] = alignWithAnchor(frames, index, anchors[a], anchors, width, height, model);
					if (results[static_cast<size_t>(n)])
					{
						if (frame.wanted)
							++nrFound;
						ZTRACE_RUNTIME("Mosaic: frame %zu was aligned using frame %zu", index, anchors[a].frame);
						break;
					}
				}
			}

			for (size_t n = 0; n < candidates.size(); ++n)
			{
				MosaicFrame& frame = frames[candidates[n]];
				anchorsTried[candidates[n]] = anchors.size();
				if (results[n])
				{
					frame.toReference = results[n];
					frame.alignedIndirectly = true;
				}
			}
			if (stop)
				return false;
		}

		//
		// Finally let the frames settle.
		//
		// So far each frame was only fitted to those that had been aligned before it, but
		// not to those aligned in the same round, or later.  Also, the frames that were
		// matched with the reference frame directly were only fitted to that.  So there
		// may still be seams of a few pixels between such frames.  Now that all of them are
		// in place, fit each one again to everything around it.
		//
		// This moves the neighbours it was fitted to a moment ago in turn, so it has to be
		// repeated.  The changes quickly become smaller, and three times is enough.  The
		// mosaic as a whole can't drift away, as the reference frame and the plate solved
		// frames never move.
		//
		// Frames that were matched directly and have a large overlap with the reference
		// frame are left as they are, for the reason given at refineDirectAlignment().
		//
		if (total > 0 || std::ranges::any_of(frames, &MosaicFrame::refined))
		{
			updateAnchors();	// Include the frames that were aligned in the last round

			const auto settle = [&](const size_t index) -> bool
			{
				MosaicFrame& frame = frames[index];
				if (!frame.toReference || !(frame.alignedIndirectly || frame.refined))
					return false;
				const auto better = refineWithNeighbours(frame, index, *frame.toReference, anchors, { 6.0, 3.0 }, width, height, model);
				if (better)
					frame.toReference = better;
				return better.has_value();
			};

			constexpr int Repetitions = 3;
			for (int repetition = 0; repetition < Repetitions; ++repetition)
			{
				for (Anchor& anchor : anchors)
				{
					// The anchor holds the positions of its stars in the reference frame, which
					// have changed with the transformation, so it has to be made again.
					if (settle(anchor.frame))
						anchor = makeAnchor(frames, anchor.frame, width, height);
				}
			}

			// Nothing is fitted to the frames that are not anchors, so once is enough for them
			for (size_t i = 1; i < frames.size(); ++i)
			{
				if (std::ranges::find(anchors, i, &Anchor::frame) == anchors.end())
					settle(i);
			}
		}

		ZTRACE_RUNTIME("Mosaic: %d of %d frames that don't match the reference frame were aligned using other frames",
			total - static_cast<int>(std::ranges::count_if(frames, isMissing)), total);
		return true;
	}
}
