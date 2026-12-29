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
#include "exclusionrects.h"
#include "imageview.h"

namespace
{
	// In screen pixels
	constexpr qreal GrabDistance{ 5.0 };
	constexpr qreal CloseButtonSize{ 14.0 };
	constexpr qreal MinimumSize{ 6.0 };		// Smaller ones are taken to be accidental clicks
}

namespace DSS
{
	ExclusionRects::ExclusionRects(ImageView* parent) :
		QWidget{ parent },
		imageView{ parent }
	{
		// The ImageView gets the mouse events, and passes them on by its signals
		setAttribute(Qt::WA_TransparentForMouseEvents);
		setAttribute(Qt::WA_NoSystemBackground);
		hide();
	}

	void ExclusionRects::setActive(const bool active)
	{
		if (active == active_)
			return;
		active_ = active;
		dragging = false;
		if (active)
		{
			connect(imageView, &ImageView::Image_mousePressEvent, this, &ExclusionRects::mousePressed);
			connect(imageView, &ImageView::Image_mouseMoveEvent, this, &ExclusionRects::mouseMoved);
			connect(imageView, &ImageView::Image_mouseReleaseEvent, this, &ExclusionRects::mouseReleased);
			imageView->installEventFilter(this);	// For the Delete key, and changes of size
			resize(imageView->size());
			show();
			raise();
		}
		else
		{
			imageView->disconnect(this);
			imageView->removeEventFilter(this);
			imageView->unsetCursor();
			hide();
		}
	}

	void ExclusionRects::setEditable(const bool editable)
	{
		editable_ = editable;
		if (!editable)
		{
			dragging = false;
			imageView->unsetCursor();
		}
		update();
	}

	std::vector<DSSRect> ExclusionRects::rects() const
	{
		std::vector<DSSRect> result;
		result.reserve(boxes.size());
		for (const Box& box : boxes)
		{
			const QRect rect = box.rect.toAlignedRect();
			result.emplace_back(rect.x(), rect.y(), rect.x() + rect.width(), rect.y() + rect.height());
		}
		return result;
	}

	void ExclusionRects::setAutomaticRects(const std::vector<DSSRect>& rects)
	{
		std::erase_if(boxes, [](const Box& box) { return box.automatic; });
		const size_t nrUserBoxes = boxes.size();
		for (const DSSRect& rect : rects)
		{
			const QRectF newRect(rect.left, rect.top, rect.width(), rect.height());
			// If most of it is already marked, that is probably an automatic one that the user has adjusted
			const bool marked = std::any_of(boxes.cbegin(), boxes.cbegin() + static_cast<std::ptrdiff_t>(nrUserBoxes),
				[&newRect](const Box& box)
				{
					const QRectF common = box.rect.intersected(newRect);
					return common.width() * common.height() > 0.5 * newRect.width() * newRect.height();
				});
			if (!marked)
				boxes.push_back({ newRect, true });
		}
		selected = -1;
		update();
		emit rectsChanged();
	}

	void ExclusionRects::clear()
	{
		dragging = false;
		selected = -1;
		if (boxes.empty())
			return;
		boxes.clear();
		update();
		emit rectsChanged();
	}

	void ExclusionRects::removeBox(const int index)
	{
		boxes.erase(boxes.begin() + index);
		selected = -1;
		update();
		emit rectsChanged();
	}

	QRectF ExclusionRects::closeButton(const QRectF& screenRect) const
	{
		return QRectF(screenRect.right() - CloseButtonSize - 3.0, screenRect.top() + 3.0, CloseButtonSize, CloseButtonSize);
	}

	QPointF ExclusionRects::toImage(const QPointF& position) const
	{
		const QPointF point = imageView->screenToImage(position);
		return QPointF(std::clamp(point.x(), 0.0, imageView->imageWidth()), std::clamp(point.y(), 0.0, imageView->imageHeight()));
	}

	ExclusionRects::Target ExclusionRects::targetAt(const QPointF& position) const
	{
		// The last one is on top, except that the selected one comes first
		std::vector<int> order;
		if (selected >= 0)
			order.push_back(selected);
		for (int index = static_cast<int>(boxes.size()); index-- > 0;)
			order.push_back(index);

		for (const int index : order)
		{
			const QRectF rect = imageView->imageToScreen(boxes[static_cast<size_t>(index)].rect);
			if (!rect.adjusted(-GrabDistance, -GrabDistance, GrabDistance, GrabDistance).contains(position))
				continue;
			if (closeButton(rect).contains(position))
				return { index, {}, true };
			Qt::Edges edges;
			if (std::abs(position.x() - rect.left()) <= GrabDistance)
				edges |= Qt::LeftEdge;
			else if (std::abs(position.x() - rect.right()) <= GrabDistance)
				edges |= Qt::RightEdge;
			if (std::abs(position.y() - rect.top()) <= GrabDistance)
				edges |= Qt::TopEdge;
			else if (std::abs(position.y() - rect.bottom()) <= GrabDistance)
				edges |= Qt::BottomEdge;
			return { index, edges, false };
		}
		return {};
	}

	void ExclusionRects::mousePressed(QMouseEvent* event)
	{
		if (event->button() != Qt::LeftButton || !editable_ || imageView->imageWidth() <= 0.0)
			return;

		const Target target = targetAt(event->position());
		if (target.closeButton)
		{
			removeBox(target.index);
			return;
		}

		dragStart = toImage(event->position());
		creating = target.index < 0;
		if (creating)
		{
			// Only start inside the image, not on the empty space around it
			const QPointF point = imageView->screenToImage(event->position());
			if (!QRectF(0.0, 0.0, imageView->imageWidth(), imageView->imageHeight()).contains(point))
			{
				selected = -1;
				update();
				return;
			}
			boxes.push_back({ QRectF(dragStart, QSizeF(0.0, 0.0)), false });
			selected = static_cast<int>(boxes.size()) - 1;
			dragEdges = {};
		}
		else
		{
			selected = target.index;
			dragEdges = target.edges;
		}
		original = boxes[static_cast<size_t>(selected)];
		dragging = true;
		update();
	}

	void ExclusionRects::mouseMoved(QMouseEvent* event)
	{
		if (!editable_)
			return;

		if (!dragging)
		{
			const Target target = targetAt(event->position());
			if (target.index < 0)
				imageView->setCursor(Qt::CrossCursor);
			else if (target.closeButton)
				imageView->setCursor(Qt::PointingHandCursor);
			else if (!target.edges)
				imageView->setCursor(Qt::SizeAllCursor);
			else if (target.edges == Qt::LeftEdge || target.edges == Qt::RightEdge)
				imageView->setCursor(Qt::SizeHorCursor);
			else if (target.edges == Qt::TopEdge || target.edges == Qt::BottomEdge)
				imageView->setCursor(Qt::SizeVerCursor);
			else if (target.edges == (Qt::TopEdge | Qt::LeftEdge) || target.edges == (Qt::BottomEdge | Qt::RightEdge))
				imageView->setCursor(Qt::SizeFDiagCursor);
			else
				imageView->setCursor(Qt::SizeBDiagCursor);
			return;
		}

		const QPointF point = toImage(event->position());
		QRectF rect = original.rect;
		if (creating)
			rect = QRectF(dragStart, point).normalized();
		else if (!dragEdges)
		{
			// Move it, but not beyond the edges of the image
			const QPointF distance = point - dragStart;
			rect.translate(std::clamp(distance.x(), -rect.left(), imageView->imageWidth() - rect.right()),
				std::clamp(distance.y(), -rect.top(), imageView->imageHeight() - rect.bottom()));
		}
		else
		{
			if (dragEdges & Qt::LeftEdge)
				rect.setLeft(point.x());
			if (dragEdges & Qt::RightEdge)
				rect.setRight(point.x());
			if (dragEdges & Qt::TopEdge)
				rect.setTop(point.y());
			if (dragEdges & Qt::BottomEdge)
				rect.setBottom(point.y());
			rect = rect.normalized();	// If an edge was dragged past the opposite one
		}
		boxes[static_cast<size_t>(selected)].rect = rect;
		update();
	}

	void ExclusionRects::mouseReleased(QMouseEvent* event)
	{
		if (event->button() != Qt::LeftButton || !dragging)
			return;
		dragging = false;

		Box& box = boxes[static_cast<size_t>(selected)];
		const QRectF screenRect = imageView->imageToScreen(box.rect);
		if (screenRect.width() < MinimumSize || screenRect.height() < MinimumSize)
		{
			if (creating)
			{
				// Just a click, so nobody needs to know
				boxes.pop_back();
				selected = -1;
			}
			else
				box = original;
		}
		else if (box.rect != original.rect)
		{
			box.automatic = false;
			emit rectsChanged();
		}
		update();
	}

	bool ExclusionRects::eventFilter(QObject* watched, QEvent* event)
	{
		if (event->type() == QEvent::Resize)
			resize(imageView->size());
		else if (event->type() == QEvent::KeyPress && editable_ && !dragging && selected >= 0)
		{
			const int key = static_cast<const QKeyEvent*>(event)->key();
			if (key == Qt::Key_Delete || key == Qt::Key_Backspace)
			{
				removeBox(selected);
				return true;
			}
		}
		return QWidget::eventFilter(watched, event);
	}

	void ExclusionRects::paintEvent(QPaintEvent*)
	{
		QPainter painter(this);
		for (size_t i = 0; i < boxes.size(); ++i)
		{
			const bool isSelected = static_cast<int>(i) == selected;
			const QColor colour{ boxes[i].automatic ? QColorConstants::Svg::orange : QColorConstants::Svg::deepskyblue };
			QColor fill{ colour };
			fill.setAlpha(isSelected ? 50 : 25);
			const QRectF rect = imageView->imageToScreen(boxes[i].rect);
			painter.setPen(QPen(colour, isSelected ? 2.0 : 1.0));
			painter.setBrush(fill);
			painter.drawRect(rect);

			if (!editable_ || (dragging && isSelected))
				continue;
			const QRectF button = closeButton(rect);
			painter.fillRect(button, QColor(0, 0, 0, 160));
			const QRectF cross = button.adjusted(3.0, 3.0, -3.0, -3.0);
			painter.setPen(QPen(Qt::white, 1.5));
			painter.drawLine(cross.topLeft(), cross.bottomRight());
			painter.drawLine(cross.topRight(), cross.bottomLeft());
		}
	}
}
