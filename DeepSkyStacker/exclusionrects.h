#pragma once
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
#include <vector>
#include <QWidget>
#include "dssrect.h"

namespace DSS
{
	class ImageView;

	//
	// A transparent widget on top of an ImageView, on which the user can draw any number of rectangles.
	// They mark the parts of the image, such as nebulae, that aren't sky.
	//
	// Drag on the image to add a rectangle, and drag its edges or its inside to change it.  To remove it,
	// click on the cross in its corner or select it and press Delete.
	//
	class ExclusionRects : public QWidget
	{
		Q_OBJECT

	public:
		explicit ExclusionRects(ImageView* parent);

		// Show the rectangles and let the user change them, or hide them.  Hiding doesn't remove them.
		void setActive(bool active);

		// Whether the user can change the rectangles at the moment
		void setEditable(bool editable);

		// In image coordinates
		std::vector<DSSRect> rects() const;

		// Replace the automatic rectangles that the user hasn't changed
		void setAutomaticRects(const std::vector<DSSRect>& rects);

		void clear();

	signals:
		// Not emitted while a rectangle is being dragged, only at the end
		void rectsChanged();

	protected:
		bool eventFilter(QObject* watched, QEvent* event) override;
		void paintEvent(QPaintEvent* event) override;

	private slots:
		void mousePressed(QMouseEvent* event);
		void mouseMoved(QMouseEvent* event);
		void mouseReleased(QMouseEvent* event);

	private:
		struct Box
		{
			QRectF rect;		// In image coordinates
			bool automatic;		// Set by the program, and not changed by the user
		};

		// What is at a position on the screen
		struct Target
		{
			int index{ -1 };			// Of the box, -1 if there is none
			Qt::Edges edges{};			// None: the inside
			bool closeButton{ false };
		};

		Target targetAt(const QPointF& position) const;
		QRectF closeButton(const QRectF& screenRect) const;
		QPointF toImage(const QPointF& position) const;		// Limited to the image
		void removeBox(int index);

		ImageView* imageView;
		std::vector<Box> boxes;
		int selected{ -1 };
		bool active_{ false };
		bool editable_{ true };

		bool dragging{ false };
		Qt::Edges dragEdges{};
		QPointF dragStart;		// In image coordinates
		Box original{};			// The box before it was dragged
		bool creating{ false };
	};
}
