#pragma once

#include <QList>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QRegion>
#include <QTransform>

class QGraphicsView;
class QPainter;
class QWidget;

// Rulers along the top and left of the editor's canvas, as in Photoshop:
// they count image pixels, follow zooming and scrolling, and mark where the
// pointer is, also with a crosshair across the image (dashed, half see-through).
// Guides are dragged out of them onto the image: from the top
// ruler a horizontal one, from the left ruler a vertical one. A guide is
// moved by dragging it, and removed by dragging it off the image area (back
// onto a ruler). Guides lie on pixel edges and are never part of the image.
//
// Attached to the editor's QGraphicsView, which makes room for the rulers
// when its "glimpseRulerSize" property is set (see kImageAnnotator's
// AnnotationView).
class CanvasRulers : public QObject
{
    Q_OBJECT

public:
    explicit CanvasRulers(QGraphicsView *view);
    ~CanvasRulers() override;

    void setVisible(bool visible);
    bool isVisible() const { return m_visible; }
    void clearGuides();
    bool hasGuides() const { return !m_guides.isEmpty(); }

signals:
    // "Hide Rulers" from a ruler's context menu.
    void hideRequested();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    friend class RulerBar;
    friend class GuideOverlay;

    // A horizontal guide is a line at an image row (y); a vertical one at a
    // column (x).
    struct Guide {
        Qt::Orientation orientation;
        int position;
    };

    void place();
    // Repaints the rulers and guides when the view scrolled or zoomed.
    void followView();
    // The view's mapping from the image to its viewport.
    QTransform toViewport() const;
    // Viewport pixels per image pixel, along a ruler of this orientation.
    double scale(Qt::Orientation orientation) const;
    // Where image coordinate `position` is along that ruler, in viewport pixels.
    double toView(Qt::Orientation orientation, double position) const;
    double toImage(Qt::Orientation orientation, double viewPosition) const;
    // The guide within reach of the viewport point `pos`, or -1.
    int guideAt(const QPointF &pos) const;
    // Delete or Backspace, which remove the guide under the pointer.
    bool isGuideKey(QEvent *event) const;
    void setHoverCursor(int guide);
    // Follows the pointer, at `pos` in the viewport, or none.
    void movePointer(const QPointF &pos, bool inside);
    // Where the crosshair through `pos` is drawn, to repaint just that.
    QRegion crosshairRegion(const QPointF &pos) const;

    void beginDrag(Qt::Orientation orientation, int guide, const QPoint &globalPos);
    void dragTo(const QPoint &globalPos);
    void endDrag(const QPoint &globalPos);
    void showMenu(const QPoint &globalPos);

    void paintRuler(QPainter &painter, QWidget *ruler, Qt::Orientation orientation) const;
    void paintGuides(QPainter &painter, QWidget *overlay) const;

    QGraphicsView *m_view;
    QPointer<QWidget> m_top;    // ruler along the top: x
    QPointer<QWidget> m_left;   // ruler along the left: y
    QPointer<QWidget> m_corner;
    QPointer<QWidget> m_overlay; // draws the guides over the viewport
    bool m_visible = false;
    QList<Guide> m_guides;

    QTransform m_followed; // the view's mapping last painted
    QPointF m_pointer;     // in the image, while the pointer is over the view
    QPointF m_pointerView; // the same in the viewport, where the crosshair is
    bool m_pointerInside = false;
    bool m_cursorSet = false;
    bool m_keyReleaseKept = false; // the key removed a guide; its release is not the image's

    bool m_dragging = false;
    int m_dragGuide = -1; // the guide moved, or -1 for a new one
    Guide m_drag{Qt::Horizontal, 0};
    bool m_dragOutside = false; // dropping now removes the guide (or adds none)
};
