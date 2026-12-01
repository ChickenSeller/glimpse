/*
 * Copyright (C) 2019 Damir Porobic <damir.porobic@gmx.com>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 */

#include "AnnotationView.h"

namespace kImageAnnotator {

AnnotationView::AnnotationView(QWidget *parent) :
	ScrollAndZoomView(parent)
{

}

bool AnnotationView::event(QEvent *event)
{
	// Glimpse: room at the top and left for its rulers, as many pixels as the
	// "glimpseRulerSize" property says (0 for none).
	if (event->type() == QEvent::DynamicPropertyChange
		&& static_cast<QDynamicPropertyChangeEvent *>(event)->propertyName() == "glimpseRulerSize") {
		const int size = property("glimpseRulerSize").toInt();
		setViewportMargins(size, size, 0, 0);
	}
	return ScrollAndZoomView::event(event);
}

void AnnotationView::drawBackground(QPainter *painter, const QRectF &rect)
{
	auto annotationArea = dynamic_cast<AnnotationArea *>(scene());
	mCanvasPainter.paint(painter, annotationArea->canvasRect(), annotationArea->canvasColor());
}

} // namespace kImageAnnotator
