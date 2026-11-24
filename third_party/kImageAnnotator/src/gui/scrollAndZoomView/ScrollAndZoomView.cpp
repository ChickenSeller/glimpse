/*
 * Copyright (C) 2021 Damir Porobic <damir.porobic@gmx.com>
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

#include "ScrollAndZoomView.h"

namespace kImageAnnotator {

ScrollAndZoomView::ScrollAndZoomView(QWidget *parent) :
	QGraphicsView(parent),
	mIsDragging(false),
	mViewZoomer(new ViewZoomer(this))
{
	setTransformationAnchor(QGraphicsView::NoAnchor);
	disableDragging();
	setViewportUpdateMode(ViewportUpdateMode::FullViewportUpdate);
}

ScrollAndZoomView::~ScrollAndZoomView()
{
	if (mCursorOverridden) {
		QGuiApplication::restoreOverrideCursor();
	}
	delete mViewZoomer;
}

ZoomValueProvider *ScrollAndZoomView::zoomValueProvider() const
{
	return mViewZoomer;
}

void ScrollAndZoomView::matchZoom(double value)
{
	mViewZoomer->setExactZoomValue(value);
}

bool ScrollAndZoomView::event(QEvent *event)
{
	if (event->type() == QEvent::DynamicPropertyChange
		&& static_cast<QDynamicPropertyChangeEvent *>(event)->propertyName() == "glimpseHandTool") {
		mHandTool = property("glimpseHandTool").toBool();
		updateDragCursor();
	}
	return QGraphicsView::event(event);
}

bool ScrollAndZoomView::viewportEvent(QEvent *event)
{
	if (event->type() == QEvent::Enter || event->type() == QEvent::Leave) {
		mPointerInside = event->type() == QEvent::Enter;
		updateDragCursor();
	}
	return QGraphicsView::viewportEvent(event);
}

void ScrollAndZoomView::keyPressEvent(QKeyEvent *event)
{
	mKeyHelper.keyPress(event);
	if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
		mSpaceHeld = true;
		updateDragCursor();
	}
	QGraphicsView::keyPressEvent(event);
}

void ScrollAndZoomView::keyReleaseEvent(QKeyEvent *event)
{
	mKeyHelper.keyRelease(event);
	if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
		mSpaceHeld = false;
		updateDragCursor();
	}
	QGraphicsView::keyReleaseEvent(event);
}

void ScrollAndZoomView::mouseMoveEvent(QMouseEvent *event)
{
	if (mIsDragging) {
		scrollTo(event->pos());
	} else if (!canDrag()) {
		QGraphicsView::mouseMoveEvent(event);
	}
}

void ScrollAndZoomView::mousePressEvent(QMouseEvent *event)
{
	if (event->button() == Qt::MiddleButton || (event->button() == Qt::LeftButton && canDrag())) {
		enableDragging(event->pos(), event->button());
	} else if (!canDrag()) {
		QGraphicsView::mousePressEvent(event);
	}
}

void ScrollAndZoomView::mouseReleaseEvent(QMouseEvent *event)
{
	if (mIsDragging && event->button() == mDragButton) {
		disableDragging();
	} else if (!canDrag()) {
		QGraphicsView::mouseReleaseEvent(event);
	}
}

void ScrollAndZoomView::wheelEvent(QWheelEvent *event)
{
	if (event->modifiers() & Qt::ControlModifier ) {
		mViewZoomer->wheelZoom(event);
	} else {
		QGraphicsView::wheelEvent(event);
	}
}

void ScrollAndZoomView::scrollTo(const QPoint &pos)
{
	auto delta = pos - mLastPosition;
	scrollByDelta(horizontalScrollBar(), delta.x());
	scrollByDelta(verticalScrollBar(), delta.y());
	mLastPosition = pos;
}

void ScrollAndZoomView::scrollByDelta(QScrollBar *scrollBar, int delta) const
{
	scrollBar->setValue(scrollBar->value() - delta);
}

void ScrollAndZoomView::enableDragging(const QPoint &pos, Qt::MouseButton button)
{
	mIsDragging = true;
	mDragButton = button;
	mLastPosition = pos;
	updateDragCursor();
}

void ScrollAndZoomView::disableDragging()
{
	mIsDragging = false;
	mDragButton = Qt::NoButton;
	mLastPosition = {};
	updateDragCursor();
}

bool ScrollAndZoomView::canDrag() const
{
	return mHandTool || mSpaceHeld;
}

void ScrollAndZoomView::updateDragCursor()
{
	// Over items too (whose own cursors would win over the viewport's): an
	// application-wide cursor, while the pointer is over the view or dragging.
	bool wanted = true;
	Qt::CursorShape shape = Qt::ClosedHandCursor;
	if (!mIsDragging) {
		shape = Qt::OpenHandCursor;
		wanted = mPointerInside && canDrag();
	}
	if (!wanted) {
		if (mCursorOverridden) {
			QGuiApplication::restoreOverrideCursor();
			mCursorOverridden = false;
		}
	} else if (!mCursorOverridden) {
		QGuiApplication::setOverrideCursor(shape);
		mCursorOverridden = true;
		mOverrideCursor = shape;
	} else if (mOverrideCursor != shape) {
		QGuiApplication::changeOverrideCursor(shape);
		mOverrideCursor = shape;
	}
}

} // namespace kImageAnnotator
