#include "CanvasRulers.h"

#include <QContextMenuEvent>
#include <QGraphicsView>
#include <QApplication>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>

#include <algorithm>
#include <cmath>

namespace {

constexpr int kRulerSize = 20;  // logical pixels
constexpr double kLabelGap = 50; // at least this far apart, labels
constexpr double kTickGap = 4;   // and ticks
constexpr double kGrab = 3;      // a guide is grabbed this close to it
const QColor kGuideColor(0, 190, 255);

// The guides dragged out of the ruler measuring along `axis` (Qt::Horizontal:
// the top one, x) run along it, as in Photoshop: the top ruler makes
// horizontal guides, the left one vertical ones.
Qt::Orientation guideAcross(Qt::Orientation axis)
{
    return axis;
}

// A guide's position is measured along the other axis than it runs.
Qt::Orientation axisOf(Qt::Orientation guide)
{
    return guide == Qt::Horizontal ? Qt::Vertical : Qt::Horizontal;
}

} // namespace

// One ruler; guides are dragged out of it.
class RulerBar : public QWidget
{
public:
    RulerBar(CanvasRulers *rulers, Qt::Orientation axis, QWidget *parent)
        : QWidget(parent)
        , m_rulers(rulers)
        , m_axis(axis)
    {
        setCursor(axis == Qt::Horizontal ? Qt::SplitVCursor : Qt::SplitHCursor);
        setToolTip(axis == Qt::Horizontal ? CanvasRulers::tr("Drag onto the image for a horizontal guide")
                                          : CanvasRulers::tr("Drag onto the image for a vertical guide"));
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        m_rulers->paintRuler(painter, this, m_axis);
    }
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton)
            m_rulers->beginDrag(guideAcross(m_axis), -1, event->globalPosition().toPoint());
    }
    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (m_rulers->m_dragging)
            m_rulers->dragTo(event->globalPosition().toPoint());
    }
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (m_rulers->m_dragging && event->button() == Qt::LeftButton)
            m_rulers->endDrag(event->globalPosition().toPoint());
    }
    void contextMenuEvent(QContextMenuEvent *event) override { m_rulers->showMenu(event->globalPos()); }

private:
    CanvasRulers *m_rulers;
    Qt::Orientation m_axis;
};

// Over the viewport, letting the mouse through: the guides.
class GuideOverlay : public QWidget
{
public:
    GuideOverlay(CanvasRulers *rulers, QWidget *parent)
        : QWidget(parent)
        , m_rulers(rulers)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        m_rulers->paintGuides(painter, this);
    }

private:
    CanvasRulers *m_rulers;
};

CanvasRulers::CanvasRulers(QGraphicsView *view)
    : QObject(view)
    , m_view(view)
{
    m_top = new RulerBar(this, Qt::Horizontal, view);
    m_left = new RulerBar(this, Qt::Vertical, view);
    m_corner = new QWidget(view);
    m_corner->setAutoFillBackground(true);
    m_corner->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_corner, &QWidget::customContextMenuRequested, this,
            [this](const QPoint &pos) { showMenu(m_corner->mapToGlobal(pos)); });
    m_overlay = new GuideOverlay(this, view);
    for (QWidget *widget : {m_top.data(), m_left.data(), m_corner.data(), m_overlay.data()})
        widget->hide();
    view->viewport()->installEventFilter(this);
    view->viewport()->setMouseTracking(true);
    // Keys, wherever the focus is in the window: Delete over a guide
    // removes it.
    qApp->installEventFilter(this);
}

CanvasRulers::~CanvasRulers()
{
    setHoverCursor(-1);
}

void CanvasRulers::setVisible(bool visible)
{
    if (visible == m_visible)
        return;
    m_visible = visible;
    if (!visible) {
        m_dragging = false;
        setHoverCursor(-1);
    }
    m_view->setProperty("glimpseRulerSize", visible ? kRulerSize : 0);
    for (QWidget *widget : {m_top.data(), m_left.data(), m_corner.data(), m_overlay.data()})
        widget->setVisible(visible);
    place();
}

void CanvasRulers::clearGuides()
{
    m_guides.clear();
    m_overlay->update();
}

void CanvasRulers::place()
{
    const QRect viewport = m_view->viewport()->geometry();
    m_top->setGeometry(viewport.left(), viewport.top() - kRulerSize, viewport.width(), kRulerSize);
    m_left->setGeometry(viewport.left() - kRulerSize, viewport.top(), kRulerSize, viewport.height());
    m_corner->setGeometry(viewport.left() - kRulerSize, viewport.top() - kRulerSize, kRulerSize, kRulerSize);
    m_overlay->setGeometry(viewport);
    m_overlay->raise();
}

void CanvasRulers::followView()
{
    // Only when the mapping changed: repainting the overlay repaints the
    // viewport below it, which would bring us back here.
    const QTransform now = toViewport();
    if (now == m_followed)
        return;
    m_followed = now;
    m_top->update();
    m_left->update();
    m_overlay->update();
}

QTransform CanvasRulers::toViewport() const
{
    return m_view->viewportTransform();
}

double CanvasRulers::scale(Qt::Orientation axis) const
{
    const QTransform t = toViewport();
    return axis == Qt::Horizontal ? t.m11() : t.m22();
}

double CanvasRulers::toView(Qt::Orientation axis, double position) const
{
    const QPointF p = toViewport().map(QPointF(position, position));
    return axis == Qt::Horizontal ? p.x() : p.y();
}

double CanvasRulers::toImage(Qt::Orientation axis, double viewPosition) const
{
    const QPointF p = toViewport().inverted().map(QPointF(viewPosition, viewPosition));
    return axis == Qt::Horizontal ? p.x() : p.y();
}

int CanvasRulers::guideAt(const QPointF &pos) const
{
    int found = -1;
    double nearest = kGrab + 0.5;
    for (int i = 0; i < m_guides.size(); ++i) {
        const Qt::Orientation axis = axisOf(m_guides[i].orientation);
        const double at = toView(axis, m_guides[i].position);
        const double distance = std::abs((axis == Qt::Horizontal ? pos.x() : pos.y()) - at);
        if (distance < nearest) {
            nearest = distance;
            found = i;
        }
    }
    return found;
}

void CanvasRulers::setHoverCursor(int guide)
{
    if (guide < 0) {
        if (m_cursorSet) {
            QGuiApplication::restoreOverrideCursor();
            m_cursorSet = false;
        }
        return;
    }
    const QCursor cursor(m_guides[guide].orientation == Qt::Horizontal ? Qt::SplitVCursor : Qt::SplitHCursor);
    if (m_cursorSet) {
        QGuiApplication::changeOverrideCursor(cursor);
    } else {
        QGuiApplication::setOverrideCursor(cursor);
        m_cursorSet = true;
    }
}

void CanvasRulers::movePointer(const QPointF &pos, bool inside)
{
    QRegion dirty;
    if (m_pointerInside)
        dirty += crosshairRegion(m_pointerView);
    m_pointerView = pos;
    m_pointer = toViewport().inverted().map(pos);
    m_pointerInside = inside;
    if (inside)
        dirty += crosshairRegion(pos);
    m_overlay->update(dirty);
    m_top->update();
    m_left->update();
}

QRegion CanvasRulers::crosshairRegion(const QPointF &pos) const
{
    const int x = int(std::floor(pos.x()));
    const int y = int(std::floor(pos.y()));
    return QRegion(x - 1, 0, 3, m_overlay->height()) + QRegion(0, y - 1, m_overlay->width(), 3);
}

void CanvasRulers::beginDrag(Qt::Orientation orientation, int guide, const QPoint &globalPos)
{
    m_dragging = true;
    m_dragGuide = guide;
    m_drag = {orientation, guide >= 0 ? m_guides[guide].position : 0};
    dragTo(globalPos);
}

void CanvasRulers::dragTo(const QPoint &globalPos)
{
    QWidget *viewport = m_view->viewport();
    const QPoint pos = viewport->mapFromGlobal(globalPos);
    m_dragOutside = !viewport->rect().contains(pos);
    const Qt::Orientation axis = axisOf(m_drag.orientation);
    // On the pixel edge nearest the pointer.
    m_drag.position = qRound(toImage(axis, axis == Qt::Horizontal ? pos.x() : pos.y()));
    movePointer(QPointF(pos), !m_dragOutside);
    m_overlay->update();
}

void CanvasRulers::endDrag(const QPoint &globalPos)
{
    dragTo(globalPos);
    m_dragging = false;
    if (m_dragOutside) {
        if (m_dragGuide >= 0)
            m_guides.removeAt(m_dragGuide);
    } else if (m_dragGuide >= 0) {
        m_guides[m_dragGuide] = m_drag;
    } else {
        m_guides.append(m_drag);
    }
    m_dragGuide = -1;
    setHoverCursor(-1);
    m_overlay->update();
}

void CanvasRulers::showMenu(const QPoint &globalPos)
{
    QMenu menu;
    QAction *clear = menu.addAction(tr("Clear Guides"), this, &CanvasRulers::clearGuides);
    clear->setEnabled(hasGuides());
    menu.addAction(tr("Hide Rulers"), this, &CanvasRulers::hideRequested);
    menu.exec(globalPos);
}

bool CanvasRulers::isGuideKey(QEvent *event) const
{
    const int key = static_cast<QKeyEvent *>(event)->key();
    return key == Qt::Key_Delete || key == Qt::Key_Backspace;
}

bool CanvasRulers::eventFilter(QObject *watched, QEvent *event)
{
    // Delete (or Backspace) with the pointer over a guide removes the guide,
    // and not the annotations selected, which the key removes otherwise (as
    // it is released). The press is kept from shortcuts and from the image,
    // and so is its release.
    const QEvent::Type type = event->type();
    if (type == QEvent::ShortcutOverride || type == QEvent::KeyPress || type == QEvent::KeyRelease) {
        auto *widget = qobject_cast<QWidget *>(watched);
        if (!widget || widget->window() != m_view->window())
            return QObject::eventFilter(watched, event);
        switch (type) {
        case QEvent::ShortcutOverride:
        case QEvent::KeyPress:
            if (m_visible && !m_dragging && m_pointerInside && isGuideKey(event)) {
                const int guide = guideAt(m_pointerView);
                if (guide >= 0) {
                    event->accept();
                    if (event->type() == QEvent::KeyPress) {
                        m_guides.removeAt(guide);
                        m_keyReleaseKept = true;
                        setHoverCursor(guideAt(m_pointerView));
                        m_overlay->update();
                    }
                    return true;
                }
            }
            break;
        case QEvent::KeyRelease:
            if (m_keyReleaseKept && isGuideKey(event)) {
                if (!static_cast<QKeyEvent *>(event)->isAutoRepeat())
                    m_keyReleaseKept = false;
                return true;
            }
            break;
        default:
            break;
        }
        return QObject::eventFilter(watched, event);
    }
    if (!m_visible || watched != m_view->viewport())
        return QObject::eventFilter(watched, event);
    switch (event->type()) {
    case QEvent::Resize:
    case QEvent::Move:
        place();
        break;
    case QEvent::Paint:
        followView();
        break;
    case QEvent::MouseMove: {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        if (m_dragging) {
            dragTo(mouse->globalPosition().toPoint());
            return true;
        }
        movePointer(mouse->position(), true);
        if (mouse->buttons() == Qt::NoButton)
            setHoverCursor(guideAt(mouse->position()));
        break;
    }
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick: {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        const int guide = mouse->button() == Qt::LeftButton ? guideAt(mouse->position()) : -1;
        if (guide >= 0) {
            beginDrag(m_guides[guide].orientation, guide, mouse->globalPosition().toPoint());
            return true; // a guide, not a stroke on the image
        }
        break;
    }
    case QEvent::ToolTip: {
        // Over a guide: where it is, and how to move or remove it.
        const auto *help = static_cast<QHelpEvent *>(event);
        const int guide = m_dragging ? -1 : guideAt(QPointF(help->pos()));
        if (guide < 0)
            break;
        const Guide &g = m_guides[guide];
        const QString where = g.orientation == Qt::Horizontal ? tr("Horizontal guide at y: %1").arg(g.position)
                                                              : tr("Vertical guide at x: %1").arg(g.position);
        QToolTip::showText(help->globalPos(),
                           where + QLatin1Char('\n') + tr("Drag to move it, or onto a ruler (or press Delete) to remove it"),
                           m_view->viewport());
        return true;
    }
    case QEvent::MouseButtonRelease:
        if (m_dragging) {
            endDrag(static_cast<QMouseEvent *>(event)->globalPosition().toPoint());
            return true;
        }
        break;
    case QEvent::Leave:
        movePointer(m_pointerView, false);
        if (!m_dragging)
            setHoverCursor(-1);
        break;
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}

void CanvasRulers::paintRuler(QPainter &painter, QWidget *ruler, Qt::Orientation axis) const
{
    const QPalette palette = ruler->palette();
    painter.fillRect(ruler->rect(), palette.color(QPalette::Window));
    const bool horizontal = axis == Qt::Horizontal;
    const int length = horizontal ? ruler->width() : ruler->height();
    const int depth = horizontal ? ruler->height() : ruler->width();
    QColor ink = palette.color(QPalette::WindowText);

    // The edge next to the image.
    ink.setAlphaF(0.35);
    painter.setPen(ink);
    if (horizontal)
        painter.drawLine(QPointF(0, depth - 0.5), QPointF(length, depth - 0.5));
    else
        painter.drawLine(QPointF(depth - 0.5, 0), QPointF(depth - 0.5, length));

    const double pixels = scale(axis);
    if (pixels <= 0)
        return;
    // Labels every 1, 2 or 5 times a power of ten image pixels, far enough
    // apart; ticks at a tenth, fifth or half of that, where they fit.
    qint64 major = 0;
    for (qint64 base = 1; major == 0 && base <= 1000000000; base *= 10) {
        for (const int m : {1, 2, 5}) {
            if (double(m * base) * pixels >= kLabelGap) {
                major = m * base;
                break;
            }
        }
    }
    if (major == 0)
        return;
    qint64 minor = major;
    for (const int parts : {10, 5, 2}) {
        if (major % parts == 0 && double(major / parts) * pixels >= kTickGap) {
            minor = major / parts;
            break;
        }
    }

    QFont font = ruler->font();
    font.setPixelSize(std::max(8, depth * 9 / 20));
    painter.setFont(font);
    const QFontMetrics metrics(font);
    ink.setAlphaF(0.75);
    painter.setPen(ink);
    const double a = toImage(axis, 0), b = toImage(axis, length);
    const qint64 first = qint64(std::floor(std::min(a, b) / double(minor))) * minor;
    const double last = std::max(a, b);
    for (qint64 v = first; v <= last; v += minor) {
        const double at = std::floor(toView(axis, double(v))) + 0.5;
        const bool labelled = v % major == 0;
        const bool half = !labelled && major % 2 == 0 && v % (major / 2) == 0;
        const double tick = labelled ? depth : half ? depth * 0.45 : depth * 0.25;
        if (horizontal)
            painter.drawLine(QPointF(at, depth - tick), QPointF(at, depth));
        else
            painter.drawLine(QPointF(depth - tick, at), QPointF(depth, at));
        if (!labelled)
            continue;
        const QString text = QString::number(v);
        if (horizontal) {
            painter.drawText(QPointF(at + 3, metrics.ascent()), text);
        } else {
            // Turned to read upwards, just past the tick.
            painter.save();
            painter.translate(metrics.ascent(), at + 3 + metrics.horizontalAdvance(text));
            painter.rotate(-90);
            painter.drawText(QPointF(0, 0), text);
            painter.restore();
        }
    }

    // Where the pointer is.
    if (m_pointerInside) {
        const double at = std::floor(toView(axis, horizontal ? m_pointer.x() : m_pointer.y())) + 0.5;
        painter.setPen(palette.color(QPalette::Highlight));
        if (horizontal)
            painter.drawLine(QPointF(at, 0), QPointF(at, depth));
        else
            painter.drawLine(QPointF(0, at), QPointF(depth, at));
    }
}

void CanvasRulers::paintGuides(QPainter &painter, QWidget *overlay) const
{
    const auto draw = [&](const Guide &guide) {
        const Qt::Orientation axis = axisOf(guide.orientation);
        const double at = std::floor(toView(axis, guide.position)) + 0.5;
        if (guide.orientation == Qt::Horizontal)
            painter.drawLine(QPointF(0, at), QPointF(overlay->width(), at));
        else
            painter.drawLine(QPointF(at, 0), QPointF(at, overlay->height()));
    };
    // The crosshair: fine dots, dark over a fainter light line, one screen
    // pixel wide (also on a scaled display), seen on any image without
    // standing out.
    if (m_pointerInside && !m_dragging) {
        const double x = std::floor(m_pointerView.x()) + 0.5;
        const double y = std::floor(m_pointerView.y()) + 0.5;
        QPen light(QColor(255, 255, 255, 60), 0);
        QPen dark(QColor(0, 0, 0, 110), 0);
        dark.setDashPattern({2, 3});
        for (const QPen &pen : {light, dark}) {
            painter.setPen(pen);
            painter.drawLine(QPointF(x, 0), QPointF(x, overlay->height()));
            painter.drawLine(QPointF(0, y), QPointF(overlay->width(), y));
        }
    }

    painter.setPen(QPen(kGuideColor, 1));
    for (int i = 0; i < m_guides.size(); ++i) {
        if (!(m_dragging && i == m_dragGuide))
            draw(m_guides[i]);
    }
    if (!m_dragging || m_dragOutside)
        return;
    draw(m_drag);
    // Where it is, beside the pointer.
    const QString text = QStringLiteral("%1: %2")
                             .arg(m_drag.orientation == Qt::Horizontal ? QStringLiteral("y") : QStringLiteral("x"))
                             .arg(m_drag.position);
    const QFontMetrics metrics(overlay->font());
    const QPointF pointer = toViewport().map(m_pointer);
    QRectF box(pointer + QPointF(12, 12), QSizeF(metrics.horizontalAdvance(text) + 8, metrics.height() + 4));
    box.moveRight(std::min(box.right(), double(overlay->width() - 2)));
    box.moveBottom(std::min(box.bottom(), double(overlay->height() - 2)));
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0, 0, 0, 170));
    painter.drawRoundedRect(box, 3, 3);
    painter.setPen(Qt::white);
    painter.drawText(box, Qt::AlignCenter, text);
}
