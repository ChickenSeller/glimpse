#pragma once

#include <QImage>
#include <QLabel>
#include <QPixmap>

#include <optional>

class QScrollArea;

// The capture window's picture. While the pointer is over the picture, a thin
// frame just outside it shows exactly what is saved, which is otherwise hard
// to tell where the capture is transparent. Promoted from QLabel in
// EditorWindow.ui, inside a scroll area.
//
// Ctrl+wheel zooms around the pointer. When the picture does not fit the
// window, the pointer is a hand that drags it around.
class CaptureCanvas : public QLabel
{
    Q_OBJECT

public:
    explicit CaptureCanvas(QWidget *parent = nullptr);

    void setPicture(const QPixmap &picture);
    // 1 shows the picture at its logical size (one capture pixel per screen
    // pixel where it was captured).
    qreal zoom() const { return m_zoom; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void zoomChanged(qreal zoom);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    // Keeps the picture point under `viewportPos` there while zooming.
    struct Anchor {
        QPointF picturePoint; // logical, unzoomed
        QPoint viewportPos;
    };

    QSize scaledSize() const;
    QRect pictureRect() const;
    void setFramed(bool framed);
    void setZoom(qreal zoom, const QPoint &viewportPos);
    void applyAnchor();
    QScrollArea *scrollArea() const;
    bool canDrag() const;
    void updateCursor();

    QPixmap m_picture;
    QImage m_checkers; // one tile of the background, for this screen's scale
    qreal m_zoom = 1.0;
    std::optional<Anchor> m_anchor;
    bool m_framed = false;
    bool m_dragging = false;
    QPoint m_dragFrom; // global
};
