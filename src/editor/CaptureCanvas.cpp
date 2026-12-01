#include "CaptureCanvas.h"

#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QTimer>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace {

const QColor kAccent(0x2d, 0x9c, 0xff);
// How close (logical px) the pointer must come for the frame to show.
constexpr int kReach = 4;
// A notch of the wheel zooms by this factor, within these limits.
constexpr qreal kZoomStep = 1.25;
constexpr qreal kMinZoom = 0.05;
constexpr qreal kMaxZoom = 32.0;

} // namespace

CaptureCanvas::CaptureCanvas(QWidget *parent)
    : QLabel(parent)
{
    setMouseTracking(true);
}

void CaptureCanvas::setPicture(const QPixmap &picture)
{
    m_picture = picture;
    updateGeometry();
    update();
    QTimer::singleShot(0, this, &CaptureCanvas::updateCursor);
}

QSize CaptureCanvas::scaledSize() const
{
    if (m_picture.isNull())
        return {};
    const QSizeF size = m_picture.deviceIndependentSize() * m_zoom;
    return QSize(std::max(1, qRound(size.width())), std::max(1, qRound(size.height())));
}

QSize CaptureCanvas::sizeHint() const
{
    return scaledSize();
}

QSize CaptureCanvas::minimumSizeHint() const
{
    // The scroll area makes room for all of it.
    return scaledSize();
}

// Where the picture is drawn: its zoomed logical size, centered in the canvas.
QRect CaptureCanvas::pictureRect() const
{
    if (m_picture.isNull())
        return {};
    return QStyle::alignedRect(layoutDirection(), alignment(), scaledSize(), contentsRect());
}

void CaptureCanvas::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)
    QPainter p(this);
    // The editor's checkerboard (see kImageAnnotator's CanvasPainter), all
    // over: around a picture smaller than the window, and through its
    // transparent parts. Cells of 8 logical pixels at every zoom.
    const qreal dpr = devicePixelRatioF();
    const int cell = std::max(1, qRound(8 * dpr));
    if (m_checkers.width() != 2 * cell) {
        m_checkers = QImage(2 * cell, 2 * cell, QImage::Format_ARGB32_Premultiplied);
        m_checkers.fill(Qt::white);
        QPainter tile(&m_checkers);
        tile.fillRect(0, 0, cell, cell, QColor(0xcc, 0xcc, 0xcc));
        tile.fillRect(cell, cell, cell, cell, QColor(0xcc, 0xcc, 0xcc));
        tile.end();
        m_checkers.setDevicePixelRatio(dpr);
    }
    p.fillRect(rect(), QBrush(m_checkers));
    if (m_picture.isNull())
        return;
    const QRect picture = pictureRect();
    // Smaller than its pixels, smoothed so thin lines do not drop out;
    // larger, each pixel a sharp square, to look at them.
    p.setRenderHint(QPainter::SmoothPixmapTransform, m_zoom < 1.0);
    p.drawPixmap(picture, m_picture);
    if (!m_framed)
        return;

    // One screen pixel wide, just outside the picture, so it covers none of it.
    const QRectF native(QPointF(picture.topLeft()) * dpr, QSizeF(picture.size()) * dpr);
    p.setWorldTransform(QTransform::fromScale(1.0 / dpr, 1.0 / dpr));
    p.setRenderHint(QPainter::SmoothPixmapTransform, false);
    p.setPen(QPen(kAccent, 1));
    p.setBrush(Qt::NoBrush);
    p.drawRect(native.adjusted(-0.5, -0.5, 0.5, 0.5));
}

QScrollArea *CaptureCanvas::scrollArea() const
{
    for (QWidget *w = parentWidget(); w; w = w->parentWidget()) {
        if (auto *area = qobject_cast<QScrollArea *>(w))
            return area;
    }
    return nullptr;
}

void CaptureCanvas::wheelEvent(QWheelEvent *event)
{
    if (!(event->modifiers() & Qt::ControlModifier) || m_picture.isNull()) {
        event->ignore(); // the scroll area scrolls
        return;
    }
    const int delta = event->angleDelta().y();
    if (delta == 0) {
        event->accept();
        return;
    }
    // Touchpads send parts of a notch: zoom by as much.
    const qreal factor = std::pow(kZoomStep, delta / 120.0);
    QScrollArea *area = scrollArea();
    const QPoint pos = event->position().toPoint();
    setZoom(m_zoom * factor, area ? mapTo(area->viewport(), pos) : pos);
    event->accept();
}

void CaptureCanvas::setZoom(qreal zoom, const QPoint &viewportPos)
{
    zoom = std::clamp(zoom, kMinZoom, kMaxZoom);
    // Back to exactly the picture's own size when passing by it.
    if (std::abs(zoom - 1.0) < 0.02)
        zoom = 1.0;
    if (zoom == m_zoom)
        return;
    if (QScrollArea *area = scrollArea()) {
        const QRect picture = pictureRect();
        const QPoint here = area->viewport()->mapTo(this, viewportPos);
        const QPointF point = QPointF(here - picture.topLeft()) / m_zoom;
        m_anchor = Anchor{point, viewportPos};
    }
    m_zoom = zoom;
    updateGeometry();
    update();
    emit zoomChanged(m_zoom);
    // Usually done as the scroll area resizes the canvas; otherwise (the
    // size did not change) once the layout has settled.
    QTimer::singleShot(0, this, [this] {
        applyAnchor();
        updateCursor();
    });
}

void CaptureCanvas::resizeEvent(QResizeEvent *event)
{
    QLabel::resizeEvent(event);
    applyAnchor();
    updateCursor();
}

void CaptureCanvas::applyAnchor()
{
    if (!m_anchor)
        return;
    QScrollArea *area = scrollArea();
    if (!area || !area->widget()) {
        m_anchor.reset();
        return;
    }
    const QPoint inCanvas = pictureRect().topLeft() + (m_anchor->picturePoint * m_zoom).toPoint();
    const QPoint inContents = mapTo(area->widget(), inCanvas);
    area->horizontalScrollBar()->setValue(inContents.x() - m_anchor->viewportPos.x());
    area->verticalScrollBar()->setValue(inContents.y() - m_anchor->viewportPos.y());
    m_anchor.reset();
}

bool CaptureCanvas::canDrag() const
{
    const QScrollArea *area = scrollArea();
    return area && (area->horizontalScrollBar()->maximum() > 0 || area->verticalScrollBar()->maximum() > 0);
}

void CaptureCanvas::updateCursor()
{
    if (m_dragging)
        setCursor(Qt::ClosedHandCursor);
    else if (canDrag())
        setCursor(Qt::OpenHandCursor);
    else
        unsetCursor();
}

void CaptureCanvas::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && canDrag()) {
        m_dragging = true;
        m_dragFrom = event->globalPosition().toPoint();
        updateCursor();
        event->accept();
        return;
    }
    QLabel::mousePressEvent(event);
}

void CaptureCanvas::mouseMoveEvent(QMouseEvent *event)
{
    if (m_dragging) {
        if (QScrollArea *area = scrollArea()) {
            const QPoint now = event->globalPosition().toPoint();
            const QPoint delta = now - m_dragFrom;
            m_dragFrom = now;
            area->horizontalScrollBar()->setValue(area->horizontalScrollBar()->value() - delta.x());
            area->verticalScrollBar()->setValue(area->verticalScrollBar()->value() - delta.y());
        }
        event->accept();
        return;
    }
    setFramed(pictureRect().adjusted(-kReach, -kReach, kReach, kReach).contains(event->position().toPoint()));
    updateCursor();
    QLabel::mouseMoveEvent(event);
}

void CaptureCanvas::mouseReleaseEvent(QMouseEvent *event)
{
    if (m_dragging && event->button() == Qt::LeftButton) {
        m_dragging = false;
        updateCursor();
        event->accept();
        return;
    }
    QLabel::mouseReleaseEvent(event);
}

void CaptureCanvas::leaveEvent(QEvent *event)
{
    setFramed(false);
    QLabel::leaveEvent(event);
}

void CaptureCanvas::setFramed(bool framed)
{
    if (framed == m_framed)
        return;
    m_framed = framed;
    update();
}
