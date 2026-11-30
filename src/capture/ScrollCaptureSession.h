#pragma once

#include "ScrollInput.h"
#include "ScrollStitcher.h"

#include <QImage>
#include <QObject>
#include <QPointer>
#include <QPoint>
#include <QRect>

#include <memory>

class GlobalHotkeys;
class QButtonGroup;
class QLabel;
class QPushButton;
class QScreen;
class QWidget;

// Scrolling capture of one screen area, FastStone style: the pointer is put
// over the area and the wheel is turned step by step; after each step the area
// is grabbed and stitched. Stops at the end of the content, on Esc or Stop.
// It begins once the user clicks in the area: where, is where the wheel turns
// (a window may hold several scrolling panes). The click is caught, so it
// does not reach the application below.
// The area is marked by a frame drawn just outside it, with a small panel
// showing progress.
//
// Manual scrolling (an area picked with Ctrl held, as in FastStone) leaves the
// scrolling to the user, by wheel, keyboard or scroll bar; the area is grabbed
// every so often and whatever scrolled into view is stitched on. Stops on
// Esc or Stop. Turning the wheel during automatic scrolling switches to
// manual scrolling from there on.
//
// Beside the area, where there is room, a preview shows the stitched image so
// far. Ctrl+Z or Undo takes back the last rows stitched on (and switches to
// manual scrolling: scrolling back up a little picks up from there).
//
// Horizontally (the panel's Horizontal button, until something is stitched
// on), the area scrolls to the right instead, with the horizontal wheel, and
// a wide image comes out; the preview is then above or below the area.
//
// Both ways (the panel's Both Ways button, before the click; automatic
// scrolling only), the whole content comes out: the area is first scrolled
// to the top left, then row by row, back and forth: a row scrolled to the
// right and stitched as horizontally, down, the next one to the left, down,
// and so on until the bottom. The rows are then stitched one under the other.
//
// Over blank content (short lines in an editor, scrolled past their ends),
// the frames show no change to tell how far the view scrolled, or that it
// did. Where the program has standard scroll bars of its own, their position
// tells instead.
class ScrollCaptureSession : public QObject
{
    Q_OBJECT

public:
    enum class Scrolling { Automatic, Manual };
    enum class Direction { Down, Right, BothWays };

    ScrollCaptureSession(const QRect &logicalRect, Scrolling scrolling, QObject *parent = nullptr);
    ~ScrollCaptureSession() override;

    // How opaque the preview beside the area is (0 to 1); 0 shows none.
    // Before start().
    void setPreviewOpacity(qreal opacity) { m_previewOpacity = opacity; }
    // Which way to scroll. Before start(); the user can switch on the panel.
    void setDirection(Direction direction)
    {
        m_horizontal = direction != Direction::Down;
        m_bothWays = direction == Direction::BothWays;
    }
    Direction direction() const
    {
        return m_bothWays ? Direction::BothWays : m_horizontal ? Direction::Right : Direction::Down;
    }
    void start();
    // As if the user clicked at `point` (global, logical) to begin automatic
    // scrolling; for tests, which cannot click.
    void clickAt(const QPoint &point);
    // Ends the capture with what it has, as Stop does.
    void stop() { m_stopRequested = true; }
    // Ends it without a result.
    void abort();
    // After elevationNeeded(): goes on with the user scrolling.
    void continueManually();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

signals:
    // The stitched image; null if nothing could be captured.
    void finished(const QImage &image);
    // Automatic scrolling found the area's window running as administrator,
    // out of reach of the wheel input; the session waits for continueManually()
    // or abort(), with Esc and Ctrl+Z released for the question.
    void elevationNeeded();
    // The user switched the way to scroll on the panel.
    void directionChanged(ScrollCaptureSession::Direction direction);

private:
    // Starts over in another direction, from what the area shows now.
    void switchDirection(Direction direction);
    void updateDirectionButtons();
    QImage grabArea() const;
    // Both ways: scrolls to the top left, until the view stops changing.
    void homeStep();
    // Both ways: a row, from the left or the right end, stitched as
    // horizontally by step().
    void startRow();
    // Where step() found the end of a row (or of the content, one way).
    void endRow();
    // Both ways: scrolls down for the next row, and lines it up (probeStep()).
    void rowDown();
    void probeStep();
    // Both ways: the rows stitched one under the other.
    QImage bothWaysImage() const;
    // Both ways: the still columns at the right, if few enough to be a
    // scroll bar (device pixels); else 0.
    int scrollBarWidth() const;
    // Both ways: the rows so far, and the one being stitched, where they go,
    // to fit `room` (device pixels).
    QImage bothWaysPreview(const QSize &room) const;
    void showClickHint();
    // After the click that picks where to scroll.
    void beginScrolling(const QPoint &scrollPoint);
    // Sideways and both ways: narrows the area to the part of the window
    // that scrolls, where the program's scroll bars tell it (see
    // ScrollInput::scrollView()). What is around it (tabs, the scroll bars
    // themselves) does not move with the content, nor stay put on the side
    // the content leaves, and would be stitched on again and again.
    void fitToScrollView();
    void step();
    void manualStep();
    void finish();
    void createChrome();
    void placePreview(const QRect &panel);
    void updatePanel();
    void updatePreview();
    // From automatic to manual scrolling: the user scrolls from here on.
    void takeOver(int firstGrabDelayMs);
    // Esc and Ctrl+Z, held while capturing so the scrolled program does not
    // get them.
    void holdKeys(bool hold);
    // Over a window running as administrator, Windows lets Glimpse see no
    // keys at all (not even its hotkeys) while that window has the focus: the
    // panel takes the focus instead, so that Esc and Ctrl+Z reach it.
    void focusPanel();
    void undo();
    // Manual: starts holding back the user's wheel, where it can be passed on.
    void startPacing();
    // Manual: passes on as much of the user's wheel as can be followed.
    void passOnWheel(ScrollStitcher::Result result);

    Scrolling m_scrolling;
    bool m_horizontal = false;
    QScreen *m_screen = nullptr;
    QRect m_rect;         // logical, global, within m_screen
    QPoint m_scrollPoint; // where the pointer sits while scrolling
    QPoint m_restoreCursor;
    ScrollStitcher m_stitcher;

    std::vector<std::unique_ptr<QWidget>> m_frame; // four border strips
    std::unique_ptr<QWidget> m_panel;
    QLabel *m_status = nullptr;
    QPushButton *m_undo = nullptr;
    // Down, Right and Both Ways, one of them checked (by id: Direction).
    QButtonGroup *m_directions = nullptr;
    std::unique_ptr<QWidget> m_preview;
    QPointer<QWidget> m_clickCatcher; // over the area until the click
    std::unique_ptr<QWidget> m_clickHint; // says to click, until then
    GlobalHotkeys *m_hotkeys = nullptr;
    bool m_panelOverlaps = false; // no room outside: hidden while grabbing

    int m_notches = 2;
    int m_steps = 0;
    int m_unchanged = 0;
    bool m_retrying = false;
    bool m_moved = false; // Automatic: the content has scrolled at least once
    bool m_lost = false; // Manual: scrolled too far to line up
    bool m_stopRequested = false;
    bool m_done = false;
    bool m_discard = false;
    bool m_reachChecked = false; // Manual: looked whether the area is out of reach
    // Manual: the user's wheel is held back and passed on step by step (see
    // ScrollInput::pace()); how far one notch scrolls, once seen; how much
    // was passed on before the last grab.
    bool m_pacing = false;
    double m_pixelsPerNotch = 0;
    int m_passedOn = 0;
    qreal m_previewOpacity = 0.7;
    bool m_clicked = false; // Automatic: the user clicked where to scroll
    // Automatic: the program's scroll bar before the last scroll, and how
    // many pixels one of its units scrolls, once seen (see ScrollState).
    ScrollInput::ScrollState m_stateBefore;
    double m_unitPixels = 0;

    // Both ways.
    enum class Phase { Home, HomeLeft, Row, Down };
    bool m_bothWays = false;
    Phase m_phase = Phase::Home;
    QImage m_lastView; // homeStep(): the view before the last scroll
    int m_homeSteps = 0;
    std::vector<QImage> m_rows; // each row stitched, left to right
    // Where the vertical scroll bar was for each row, if the program has one.
    std::vector<ScrollInput::ScrollState> m_rowStates;
    qint64 m_rowPixels = 0;
    // For the preview: each row made small, and how far down each starts
    // (device pixels; estimated where the frames could not tell); how far
    // the view went down last; its size.
    std::vector<QImage> m_rowThumbs;
    std::vector<int> m_rowTops;
    int m_downShift = 0;
    int m_viewWidth = 0;
    int m_viewHeight = 0;
    // Odd rows go to the left: their frames are mirrored on the way in, so
    // that they stitch as to the right, and the row on the way out.
    bool m_leftward = false;
    // The columns at the left and right that do not scroll (an editor's line
    // numbers), as the first row that lined up found them; -1 until then.
    int m_stillLeft = -1;
    int m_stillRight = -1;
    // The view where the row ended, lined up with the view after scrolling
    // down to tell how far it went; how many notches a row down.
    QImage m_rowEnd;
    ScrollInput::ScrollState m_downBefore;
    int m_rowNotches = 2;
    int m_downNotchesUsed = 2;
    int m_columnUnchanged = 0;
    bool m_columnRetrying = false;
};
