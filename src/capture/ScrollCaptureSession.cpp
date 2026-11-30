#include "ScrollCaptureSession.h"

#include "Platform.h"
#include "app/TintedIcon.h"
#include "ScrollInput.h"
#include "hotkey/GlobalHotkeys.h"

#include <QButtonGroup>
#include <QCursor>
#include <QDir>
#include <QGuiApplication>
#include <QHash>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLoggingCategory>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QWidget>

#include <functional>

#include <algorithm>
#include <cmath>
#include <cstring>

// Per-step diagnostics; enable with QT_LOGGING_RULES="glimpse.scroll.debug=true".
Q_LOGGING_CATEGORY(lcScroll, "glimpse.scroll", QtWarningMsg)

namespace {

// Time for the scrolled application to repaint (and finish smooth scrolling).
constexpr int kSettleMs = 350;
// First grab: also lets the selection overlay disappear.
constexpr int kStartDelayMs = 400;
// Manual scrolling: how often the area is grabbed.
constexpr int kManualIntervalMs = 100;
constexpr int kMaxHeight = 30000; // pixels
constexpr int kMaxSteps = 400;
constexpr int kMaxNotches = 15;
// Both ways: how far each step to the top or the left goes, and how many
// steps at most; at most this many rows, of this many pixels in all.
constexpr int kHomeNotches = 30;
// The widest a vertical scroll bar at the right of the view is taken to be
// (logical pixels).
constexpr int kMaxScrollBar = 32;
constexpr int kMinScrollBar = 4;
constexpr int kMaxHomeSteps = 200;
constexpr int kMaxRows = 200;
constexpr qint64 kMaxRowPixels = 150'000'000;
constexpr int kBorder = 3;
const QColor kFrameColor(0xe5, 0x39, 0x35);
constexpr int kUndoHotkey = 1000; // apart from the capture hotkeys' ids
constexpr int kStopHotkey = 1001;
// The preview beside the area: at most this size, and not shown in less room.
constexpr int kPreviewMaxWidth = 220;
constexpr int kPreviewMaxHeight = 560;
constexpr int kPreviewMinWidth = 100;
constexpr int kPreviewPad = 4;
const QColor kPreviewBorder(0xff, 0xd4, 0x00);

// The stitched image so far, shrunk to fit; the mouse goes through it.
class PreviewWindow : public QWidget
{
public:
    // `alignment`: where the image sits in the window, the side nearest the area.
    PreviewWindow(qreal opacity, Qt::Alignment alignment)
        : QWidget(nullptr, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool
                               | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus)
        , m_opacity(opacity)
        , m_alignment(alignment)
    {
        setAttribute(Qt::WA_ShowWithoutActivating);
        setAttribute(Qt::WA_TranslucentBackground);
    }

    void setImage(const QImage &image)
    {
        m_image = image;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        if (m_image.isNull())
            return;
        // Only as large as the image; it narrows (or flattens) as it grows longer.
        const QSizeF size = m_image.deviceIndependentSize();
        const qreal x = m_alignment & Qt::AlignHCenter ? (width() - size.width()) / 2
                        : m_alignment & Qt::AlignRight ? width() - kPreviewPad - size.width()
                                                       : kPreviewPad;
        const qreal y = m_alignment & Qt::AlignBottom ? height() - kPreviewPad - size.height() : kPreviewPad;
        const QRectF image(QPointF(x, y), size);
        QPainter p(this);
        // See-through, so it hides less of what is beside the area.
        p.setOpacity(m_opacity);
        p.drawImage(image, m_image);
        // Right around the image, a border of exactly one screen pixel, also
        // at 150% and the like.
        const qreal dpr = devicePixelRatioF();
        p.setWorldTransform(QTransform::fromScale(1.0 / dpr, 1.0 / dpr));
        const QRect edge = QRectF(image.topLeft() * dpr, image.size() * dpr).toAlignedRect();
        p.setPen(QPen(kPreviewBorder, 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(QRectF(edge).adjusted(-0.5, -0.5, 0.5, 0.5));
    }

private:
    QImage m_image;
    qreal m_opacity;
    Qt::Alignment m_alignment;
};

// Over the area until the user clicks where to scroll: catches that click
// (so it opens no link below). Nearly transparent: a fully transparent window
// lets clicks through.
class ClickCatcher : public QWidget
{
public:
    ClickCatcher(const QRect &geometry, std::function<void(const QPoint &)> clicked, std::function<void()> canceled)
        : QWidget(nullptr, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool)
        , m_clicked(std::move(clicked))
        , m_canceled(std::move(canceled))
    {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_DeleteOnClose);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::StrongFocus);
        setGeometry(geometry);
    }

protected:
    void paintEvent(QPaintEvent *) override { QPainter(this).fillRect(rect(), QColor(0, 0, 0, 1)); }
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton)
            return;
        const QPoint at = event->globalPosition().toPoint();
        hide();
        close();
        m_clicked(at);
    }
    void keyPressEvent(QKeyEvent *event) override
    {
        if (event->key() == Qt::Key_Escape) {
            hide();
            close();
            m_canceled();
        }
    }

private:
    std::function<void(const QPoint &)> m_clicked;
    std::function<void()> m_canceled;
};

// Whether two grabs show the view in the same place: all but a few rows (a
// blinking caret, a small animation) are the same.
bool sameView(const QImage &a, const QImage &b)
{
    if (a.size() != b.size() || a.format() != b.format())
        return false;
    const size_t bytes = size_t(a.width()) * size_t(a.depth() / 8);
    int changed = 0;
    for (int y = 0; y < a.height(); ++y) {
        if (std::memcmp(a.constScanLine(y), b.constScanLine(y), bytes) != 0)
            ++changed;
    }
    return changed <= a.height() / 20;
}

// The most common colour in an image (sampled): its background.
QRgb backgroundOf(const QImage &image)
{
    QHash<QRgb, int> counts;
    const int stepX = std::max(1, image.width() / 200);
    const int stepY = std::max(1, image.height() / 200);
    for (int y = 0; y < image.height(); y += stepY) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); x += stepX)
            ++counts[line[x]];
    }
    QRgb most = qRgb(255, 255, 255);
    int mostCount = 0;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
        if (it.value() > mostCount) {
            most = it.key();
            mostCount = it.value();
        }
    }
    return most;
}

// How many columns at the right of a row are a vertical scroll bar: those,
// from the right edge in, that are mostly not the row's background, if
// there are between `fewest` and `most` of them; else 0. (A scroll bar
// picked with the area stands still while a row scrolls sideways, as does
// blank space beside it, but its thumb is elsewhere in each row.)
int scrollBarAtRight(const QImage &row, int fewest, int most)
{
    if (row.width() <= 2 * most || row.height() < 8)
        return 0;
    const QRgb background = backgroundOf(row);
    const int stepY = std::max(1, row.height() / 100);
    int columns = 0;
    for (int x = row.width() - 1; x >= row.width() - most - 1; --x) {
        int same = 0;
        int total = 0;
        for (int y = 0; y < row.height(); y += stepY, ++total)
            same += reinterpret_cast<const QRgb *>(row.constScanLine(y))[x] == background;
        if (2 * same >= total)
            break;
        ++columns;
    }
    return columns >= fewest && columns <= most ? columns : 0;
}

// What to do before the click, in a tooltip's looks, at the area's edge.
QWidget *makeClickHint(bool bothWays)
{
    QString text = ScrollCaptureSession::tr("Click where to scroll to begin\nEsc to cancel");
    // Both ways, what is around the part that scrolls is stitched on again
    // and again where the program does not tell that part (see
    // fitToScrollView()).
    if (bothWays)
        text += QLatin1Char('\n')
                + ScrollCaptureSession::tr("Both ways: pick only the part that scrolls,\n"
                                           "without the horizontal scroll bar");
    auto *hint = new QLabel(text, nullptr,
                            Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint
                                | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus);
    hint->setAttribute(Qt::WA_ShowWithoutActivating);
    hint->setPalette(QToolTip::palette());
    hint->setFont(QToolTip::font());
    hint->setFrameShape(QFrame::Box);
    hint->setMargin(4);
    hint->adjustSize();
    return hint;
}

QWidget *makeStrip(const QRect &geometry)
{
    auto *strip = new QWidget(nullptr, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool
                                           | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus);
    strip->setAttribute(Qt::WA_ShowWithoutActivating);
    strip->setAutoFillBackground(true);
    QPalette palette = strip->palette();
    palette.setColor(QPalette::Window, kFrameColor);
    strip->setPalette(palette);
    strip->setGeometry(geometry);
    return strip;
}

} // namespace

ScrollCaptureSession::ScrollCaptureSession(const QRect &logicalRect, Scrolling scrolling, QObject *parent)
    : QObject(parent)
    , m_scrolling(scrolling)
    , m_stitcher(scrolling == Scrolling::Manual ? ScrollStitcher::Scrolling::Tracking : ScrollStitcher::Scrolling::Down)
{
    m_screen = QGuiApplication::screenAt(logicalRect.center());
    if (!m_screen)
        m_screen = QGuiApplication::primaryScreen();
    // One screen at a time: grabbing is per screen.
    m_rect = logicalRect.intersected(m_screen->geometry());
    // Near the right edge, where hover effects in the content are least likely.
    m_scrollPoint = QPoint(m_rect.right() - std::min(24, m_rect.width() / 4), m_rect.center().y());
}

ScrollCaptureSession::~ScrollCaptureSession() = default;

void ScrollCaptureSession::start()
{
    if (std::min(m_rect.width(), m_rect.height()) < 16 || std::max(m_rect.width(), m_rect.height()) < 48) {
        finish();
        return;
    }
    // Both ways is for automatic scrolling only.
    if (m_bothWays && m_scrolling == Scrolling::Manual) {
        m_bothWays = false;
        m_horizontal = false;
    }
    if (m_horizontal) {
        m_stitcher = ScrollStitcher(m_stitcher.scrolling(), ScrollStitcher::Direction::Horizontal);
        ScrollInput::setHorizontal(true);
    }
    ScrollInput::escapePressed(); // forget an Esc from before (e.g. a canceled selection)
    createChrome();
    // Hotkeys, so the scrolled application does not undo something itself,
    // and Esc works also over a window running as administrator, whose keys
    // Glimpse cannot otherwise see.
    m_hotkeys = GlobalHotkeys::create(this);
    connect(m_hotkeys, &GlobalHotkeys::activated, this, [this](int id) {
        if (m_clickCatcher && id == kStopHotkey)
            abort(); // nothing captured yet
        else if (id == kUndoHotkey)
            undo();
        else if (id == kStopHotkey)
            stop();
    });
    holdKeys(true);
    if (m_scrolling == Scrolling::Manual) {
        startPacing();
        QTimer::singleShot(kStartDelayMs, this, &ScrollCaptureSession::manualStep);
        return;
    }
    // Automatic scrolling begins with a click where to scroll.
    m_clickCatcher = new ClickCatcher(
        m_rect, [this](const QPoint &at) { beginScrolling(at); }, [this] { abort(); });
    Platform::disableWindowAnimations(m_clickCatcher);
    m_clickCatcher->show();
    m_clickCatcher->raise();
    m_clickCatcher->activateWindow();
    m_clickCatcher->setFocus();
    showClickHint();
    updatePanel();
}

// Above the area at its left, else below it, outside the frame and clear of
// the panel; inside its top left corner only where there is no room. Gone
// with the click, before the first grab.
void ScrollCaptureSession::showClickHint()
{
    m_clickHint.reset(makeClickHint(m_bothWays));
    const QSize size = m_clickHint->size();
    const QRect screen = m_screen->geometry();
    const int gap = kBorder + 4;
    const QRect panel = m_panel && m_panel->isVisible() ? m_panel->geometry() : QRect();
    QRect placed(QPoint(m_rect.left() + gap, m_rect.top() + gap), size); // inside, the last resort
    for (const QPoint &at : {QPoint(m_rect.left(), m_rect.top() - gap - size.height()),
                             QPoint(m_rect.left(), m_rect.bottom() + 1 + gap)}) {
        const QRect r(at, size);
        if (screen.contains(r) && !r.intersects(panel)) {
            placed = r;
            break;
        }
    }
    m_clickHint->move(placed.topLeft());
    Platform::disableWindowAnimations(m_clickHint.get());
    m_clickHint->show();
}

void ScrollCaptureSession::clickAt(const QPoint &point)
{
    if (!m_clickCatcher)
        return;
    m_clickCatcher->close();
    beginScrolling(point);
}

void ScrollCaptureSession::beginScrolling(const QPoint &scrollPoint)
{
    if (m_done)
        return;
    m_clickHint.reset();
    m_clicked = true;
    m_scrollPoint = QPoint(std::clamp(scrollPoint.x(), m_rect.left(), m_rect.right()),
                           std::clamp(scrollPoint.y(), m_rect.top(), m_rect.bottom()));
    qCDebug(lcScroll) << "scrolling at" << m_scrollPoint;
    updatePanel();
    m_restoreCursor = QCursor::pos();
    QCursor::setPos(m_screen, m_scrollPoint);
    if (m_horizontal)
        fitToScrollView();
    ScrollInput::escapePressed(); // forget an Esc pressed while waiting
    ScrollInput::watchUser(true);
    // The catcher is gone by the first grab.
    m_phase = Phase::Home;
    QTimer::singleShot(kStartDelayMs, this, m_bothWays ? &ScrollCaptureSession::homeStep : &ScrollCaptureSession::step);
}

void ScrollCaptureSession::fitToScrollView()
{
    const ScrollInput::ScrollView view = ScrollInput::scrollView();
    if (!view.known)
        return;
    // Physical pixels to logical ones, around the pointer, which is at the
    // scroll point in both.
    const qreal dpr = m_screen->devicePixelRatio();
    const auto logical = [&](int x, int y) {
        return QPointF(m_scrollPoint.x() + (x - view.pointerX) / dpr, m_scrollPoint.y() + (y - view.pointerY) / dpr);
    };
    const QRect scrolling = QRectF(logical(view.left, view.top), logical(view.right, view.bottom)).toAlignedRect();
    // Rounding to logical pixels may take in a sliver of what is around.
    const QRect fitted = m_rect.intersected(scrolling.adjusted(1, 1, -1, -1));
    if (fitted == m_rect || fitted.width() < 48 || fitted.height() < 48)
        return;
    qCDebug(lcScroll) << "the area" << m_rect << "fitted to the scrolling view" << fitted;
    m_rect = fitted;
    m_scrollPoint = QPoint(std::clamp(m_scrollPoint.x(), m_rect.left(), m_rect.right()),
                           std::clamp(m_scrollPoint.y(), m_rect.top(), m_rect.bottom()));
    QCursor::setPos(m_screen, m_scrollPoint);
    // The frame follows, outside the new area.
    const QRect outer = m_rect.adjusted(-kBorder, -kBorder, kBorder, kBorder);
    if (m_frame.size() == 4) {
        m_frame[0]->setGeometry(QRect(outer.left(), outer.top(), outer.width(), kBorder));
        m_frame[1]->setGeometry(QRect(outer.left(), m_rect.bottom() + 1, outer.width(), kBorder));
        m_frame[2]->setGeometry(QRect(outer.left(), m_rect.top(), kBorder, m_rect.height()));
        m_frame[3]->setGeometry(QRect(m_rect.right() + 1, m_rect.top(), kBorder, m_rect.height()));
    }
}

void ScrollCaptureSession::holdKeys(bool hold)
{
    m_hotkeys->clear();
    if (!hold)
        return;
    m_hotkeys->add(kUndoHotkey, QKeySequence(Qt::CTRL | Qt::Key_Z), tr("Undo"));
    m_hotkeys->add(kStopHotkey, QKeySequence(Qt::Key_Escape), tr("Stop"));
}

void ScrollCaptureSession::focusPanel()
{
    if (!m_panel || m_panelOverlaps)
        return;
    qCDebug(lcScroll) << "the area's window is out of reach of keys: the panel takes the focus";
    m_panel->setWindowFlag(Qt::WindowDoesNotAcceptFocus, false); // hides it: shown again below
    m_panel->setAttribute(Qt::WA_ShowWithoutActivating, false);
    m_panel->setFocusPolicy(Qt::StrongFocus);
    m_panel->installEventFilter(this);
    Platform::disableWindowAnimations(m_panel.get());
    m_panel->show();
    m_panel->raise();
    m_panel->activateWindow();
    m_panel->setFocus();
}

bool ScrollCaptureSession::eventFilter(QObject *watched, QEvent *event)
{
    if (m_panel && watched == m_panel.get() && event->type() == QEvent::KeyPress) {
        const auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_Escape) {
            stop();
            return true;
        }
        if (key->key() == Qt::Key_Z && key->modifiers().testFlag(Qt::ControlModifier)) {
            undo();
            return true;
        }
    }
    return QObject::eventFilter(watched, event);
}

void ScrollCaptureSession::continueManually()
{
    // The user scrolls one way only.
    if (m_bothWays) {
        m_bothWays = false;
        m_horizontal = false;
        m_stitcher = ScrollStitcher(m_stitcher.scrolling(), ScrollStitcher::Direction::Vertical);
        ScrollInput::setHorizontal(false);
        updatePanel();
    }
    holdKeys(true);
    m_reachChecked = true;
    focusPanel(); // the area's window is out of reach: that is why we are here
    ScrollInput::escapePressed(); // not the Esc that may have answered the question
    // The question's window may still be fading out over the area.
    takeOver(kStartDelayMs);
}

void ScrollCaptureSession::takeOver(int firstGrabDelayMs)
{
    if (m_scrolling == Scrolling::Manual)
        return;
    qCDebug(lcScroll) << "the user took over the scrolling";
    m_scrolling = Scrolling::Manual;
    m_stitcher.setScrolling(ScrollStitcher::Scrolling::Tracking);
    ScrollInput::watchUser(false);
    startPacing();
    m_restoreCursor = {}; // the pointer is the user's now; leave it where they put it
    if (m_panelOverlaps)
        m_panel->hide(); // manual scrolling grabs too often to show it in between
    updatePanel();
    QTimer::singleShot(firstGrabDelayMs, this, &ScrollCaptureSession::manualStep);
}

void ScrollCaptureSession::undo()
{
    if (m_done || !m_stitcher.canUndo() || m_bothWays)
        return;
    // Taking rows back only lines up again when following the view.
    takeOver(kManualIntervalMs);
    m_stitcher.undoLast();
    m_lost = false;
    updatePanel();
    updatePreview();
}

void ScrollCaptureSession::switchDirection(Direction direction)
{
    // Only before anything is stitched on (see updatePanel()): the first
    // frame alone is quickly grabbed again. Both ways, from or to, only
    // before the click: it begins by going to the top left.
    if (m_done || direction == this->direction() || m_stitcher.canUndo()
        || ((direction == Direction::BothWays || m_bothWays) && m_clicked)) {
        updateDirectionButtons();
        return;
    }
    const bool horizontal = direction != Direction::Down;
    m_horizontal = horizontal;
    m_bothWays = direction == Direction::BothWays;
    qCDebug(lcScroll) << "now scrolling" << (m_bothWays ? "both ways" : horizontal ? "to the right" : "down");
    m_stitcher = ScrollStitcher(m_stitcher.scrolling(),
                                horizontal ? ScrollStitcher::Direction::Horizontal : ScrollStitcher::Direction::Vertical);
    ScrollInput::setHorizontal(horizontal);
    m_notches = 2;
    m_steps = 0;
    m_unchanged = 0;
    m_retrying = false;
    m_moved = false;
    m_lost = false;
    m_pixelsPerNotch = 0;
    m_passedOn = 0;
    m_preview.reset();
    placePreview(m_panelOverlaps ? QRect() : m_panel->geometry());
    if (m_clickHint)
        showClickHint(); // with or without the advice for both ways
    updatePanel();
    emit directionChanged(direction);
}

void ScrollCaptureSession::updateDirectionButtons()
{
    if (!m_directions)
        return;
    m_directions->button(int(direction()))->setChecked(true);
    // Switching starts over, so not once there is something to lose; both
    // ways, only before the click (automatic scrolling only).
    const bool oneWay = !m_stitcher.canUndo() && !(m_bothWays && m_clicked);
    m_directions->button(int(Direction::Down))->setEnabled(oneWay);
    m_directions->button(int(Direction::Right))->setEnabled(oneWay);
    m_directions->button(int(Direction::BothWays))->setEnabled(m_scrolling == Scrolling::Automatic && !m_clicked);
}

void ScrollCaptureSession::createChrome()
{
    // The frame sits entirely outside the captured area.
    const QRect outer = m_rect.adjusted(-kBorder, -kBorder, kBorder, kBorder);
    m_frame.emplace_back(makeStrip(QRect(outer.left(), outer.top(), outer.width(), kBorder)));
    m_frame.emplace_back(makeStrip(QRect(outer.left(), m_rect.bottom() + 1, outer.width(), kBorder)));
    m_frame.emplace_back(makeStrip(QRect(outer.left(), m_rect.top(), kBorder, m_rect.height())));
    m_frame.emplace_back(makeStrip(QRect(m_rect.right() + 1, m_rect.top(), kBorder, m_rect.height())));
    for (const auto &strip : m_frame)
        strip->show();

    m_panel = std::make_unique<QWidget>(nullptr, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool
                                                     | Qt::WindowDoesNotAcceptFocus);
    m_panel->setAttribute(Qt::WA_ShowWithoutActivating);
    auto *layout = new QHBoxLayout(m_panel.get());
    layout->setContentsMargins(10, 6, 6, 6);
    m_status = new QLabel;
    m_undo = new QPushButton(tr("Undo"));
    m_undo->setFocusPolicy(Qt::NoFocus);
    m_undo->setToolTip(tr("Take back the last part stitched on (Ctrl+Z)"));
    connect(m_undo, &QPushButton::clicked, this, &ScrollCaptureSession::undo);
    // Which way to scroll: three icon buttons side by side, one checked.
    auto *directions = new QHBoxLayout;
    directions->setSpacing(0);
    m_directions = new QButtonGroup(m_panel.get());
    const QColor iconColor = m_panel->palette().color(QPalette::ButtonText);
    const struct {
        Direction direction;
        const char *icon;
        QString name;
        QString tip;
    } choices[] = {
        {Direction::Down, ":/icons/arrow_downward.svg", tr("Down"),
         tr("Scroll down, for a tall image; only until something is stitched on")},
        {Direction::Right, ":/icons/arrow_forward.svg", tr("Right"),
         tr("Scroll to the right, for a wide image; only until something is stitched on")},
        {Direction::BothWays, ":/icons/scroll_both.svg", tr("Both Ways"),
         tr("Scroll both down and to the right, row by row from the top left, "
            "for the whole content; only before the click")},
    };
    for (const auto &choice : choices) {
        auto *button = new QToolButton;
        button->setCheckable(true);
        button->setAutoRaise(true);
        button->setFocusPolicy(Qt::NoFocus);
        button->setIcon(tintedIcon(QIcon(QString::fromLatin1(choice.icon)), iconColor));
        button->setIconSize(QSize(18, 18));
        button->setAccessibleName(choice.name);
        button->setToolTip(choice.tip);
        m_directions->addButton(button, int(choice.direction));
        directions->addWidget(button);
    }
    connect(m_directions, &QButtonGroup::idClicked, this, [this](int id) { switchDirection(Direction(id)); });
    auto *stop = new QPushButton(tr("Stop"));
    stop->setFocusPolicy(Qt::NoFocus);
    connect(stop, &QPushButton::clicked, this, &ScrollCaptureSession::stop);
    layout->addWidget(m_status);
    layout->addLayout(directions);
    layout->addWidget(m_undo);
    layout->addWidget(stop);
    // Room for the longest status, so the panel never cuts one off.
    int widest = 0;
    for (const QString &text : {tr("Scrolling capture: %1 px  ·  Turn the wheel to scroll yourself  ·  Esc to stop").arg(99999),
                                tr("Click in the area where to scroll  ·  Esc to cancel"),
                                tr("Not lined up: scroll back a little  ·  Esc to stop"),
                                tr("Scroll the area yourself: %1 px  ·  Esc to stop").arg(99999),
                                tr("Scrolling capture: row %1, %2 px  ·  Esc to stop").arg(999).arg(99999),
                                tr("Scrolling to the top left first  ·  Esc to stop")})
        widest = std::max(widest, m_status->fontMetrics().horizontalAdvance(text));
    m_status->setMinimumWidth(widest);
    updatePanel();
    m_panel->adjustSize();
    Platform::disableWindowAnimations(m_panel.get());

    // Below, above, then beside the area; inside it only as a last resort
    // (then it is hidden for every grab). Taskbar space counts as room.
    const QRect screen = m_screen->geometry();
    const QSize size = m_panel->sizeHint().expandedTo(QSize(260, 0));
    const int gap = kBorder + 6;
    const QList<QPoint> candidates = {
        {m_rect.right() - size.width() + 1, m_rect.bottom() + gap},
        {m_rect.right() - size.width() + 1, m_rect.top() - gap - size.height()},
        {m_rect.right() + gap, m_rect.bottom() - size.height() + 1},
        {m_rect.left() - gap - size.width(), m_rect.bottom() - size.height() + 1},
    };
    QRect placed;
    for (const QPoint &pos : candidates) {
        const QRect r(pos, size);
        if (screen.contains(r)) {
            placed = r;
            break;
        }
    }
    if (placed.isNull()) {
        placed = QRect(QPoint(screen.right() - size.width() - 12, screen.top() + 12), size);
        m_panelOverlaps = placed.intersects(m_rect);
    }
    m_panel->setGeometry(placed);
    // Manual scrolling grabs too often to hide it each time: then it stays hidden.
    if (!m_panelOverlaps)
        m_panel->show();
    placePreview(m_panelOverlaps ? QRect() : placed);
}

// Beside the area, its bottom level with the area's, on the side with room
// and clear of the panel; not at all if there is no such room. Horizontally,
// below or above the area, its left edge level with the area's.
void ScrollCaptureSession::placePreview(const QRect &panel)
{
    if (m_previewOpacity <= 0)
        return;
    const QRect screen = m_screen->geometry();
    const int gap = kBorder + 6;
    QList<std::pair<QRect, Qt::Alignment>> candidates;
    if (m_bothWays) {
        // Rows of any shape go on in both directions: wherever is the most
        // room, beside, below or above the area, up to a square.
        const int rightRoom = screen.right() - (m_rect.right() + gap);
        const int leftRoom = (m_rect.left() - gap) - screen.left();
        const int belowRoom = screen.bottom() - (m_rect.bottom() + gap);
        const int aboveRoom = (m_rect.top() - gap) - screen.top();
        const int top = std::max(screen.top(), std::min(m_rect.top(), screen.bottom() + 1 - kPreviewMaxHeight));
        const int left = std::max(screen.left(), std::min(m_rect.left(), screen.right() + 1 - kPreviewMaxHeight));
        const int tall = std::min(kPreviewMaxHeight, screen.bottom() + 1 - top);
        const int wide = std::min(kPreviewMaxHeight, screen.right() + 1 - left);
        candidates = {
            {QRect(m_rect.right() + gap, top, std::min(kPreviewMaxHeight, rightRoom), tall), Qt::AlignLeft | Qt::AlignTop},
            {QRect(m_rect.left() - gap - std::min(kPreviewMaxHeight, leftRoom), top, std::min(kPreviewMaxHeight, leftRoom), tall),
             Qt::AlignRight | Qt::AlignTop},
            {QRect(left, m_rect.bottom() + gap, wide, std::min(kPreviewMaxHeight, belowRoom)), Qt::AlignLeft | Qt::AlignTop},
            {QRect(left, m_rect.top() - gap - std::min(kPreviewMaxHeight, aboveRoom), wide,
                   std::min(kPreviewMaxHeight, aboveRoom)),
             Qt::AlignLeft | Qt::AlignBottom},
        };
        candidates.removeIf([](const auto &candidate) {
            return std::min(candidate.first.width(), candidate.first.height()) < kPreviewMinWidth;
        });
        std::sort(candidates.begin(), candidates.end(), [](const auto &a, const auto &b) {
            return qint64(a.first.width()) * a.first.height() > qint64(b.first.width()) * b.first.height();
        });
    } else if (m_horizontal) {
        // The long side runs along the area, short of the panel if it is there.
        const int width = std::min(kPreviewMaxHeight, std::max(m_rect.width(), 160));
        const int left = std::max(screen.left(), std::min(m_rect.left(), screen.right() + 1 - width));
        const int belowRoom = screen.bottom() - (m_rect.bottom() + gap);
        const int aboveRoom = (m_rect.top() - gap) - screen.top();
        if (belowRoom >= kPreviewMinWidth)
            candidates.append({QRect(left, m_rect.bottom() + gap, width, std::min(kPreviewMaxWidth, belowRoom)),
                               Qt::AlignLeft | Qt::AlignTop});
        if (aboveRoom >= kPreviewMinWidth) {
            const int height = std::min(kPreviewMaxWidth, aboveRoom);
            candidates.append({QRect(left, m_rect.top() - gap - height, width, height), Qt::AlignLeft | Qt::AlignBottom});
        }
        for (auto &[r, alignment] : candidates) {
            if (panel.intersects(r) && panel.left() - gap - r.left() >= kPreviewMinWidth)
                r.setRight(panel.left() - gap - 1);
        }
    } else {
        const int height = std::min(kPreviewMaxHeight, std::max(m_rect.height(), 160));
        const int top = std::max(screen.top(), m_rect.bottom() - height + 1);
        const int rightRoom = screen.right() - (m_rect.right() + gap);
        const int leftRoom = (m_rect.left() - gap) - screen.left();
        if (rightRoom >= kPreviewMinWidth)
            candidates.append({QRect(m_rect.right() + gap, top, std::min(kPreviewMaxWidth, rightRoom), height),
                               Qt::AlignHCenter | Qt::AlignTop});
        if (leftRoom >= kPreviewMinWidth) {
            const int width = std::min(kPreviewMaxWidth, leftRoom);
            candidates.append({QRect(m_rect.left() - gap - width, top, width, height), Qt::AlignHCenter | Qt::AlignTop});
        }
    }
    for (const auto &[r, alignment] : std::as_const(candidates)) {
        if (panel.intersects(r))
            continue;
        m_preview = std::make_unique<PreviewWindow>(m_previewOpacity, alignment);
        m_preview->setGeometry(r);
        Platform::disableWindowAnimations(m_preview.get());
        m_preview->show();
        return;
    }
}

void ScrollCaptureSession::updatePreview()
{
    if (!m_preview)
        return;
    const qreal dpr = m_preview->devicePixelRatioF();
    const QSize room = m_preview->size() - QSize(2 * kPreviewPad, 2 * kPreviewPad);
    QImage image = m_bothWays ? bothWaysPreview(room * dpr) : m_stitcher.preview(room * dpr);
    if (image.isNull())
        return;
    image.setDevicePixelRatio(dpr);
    static_cast<PreviewWindow *>(m_preview.get())->setImage(image);
}

QImage ScrollCaptureSession::bothWaysPreview(const QSize &room) const
{
    // The rows so far where they go, one below the other as far down as the
    // view went, and the row being stitched from the end it started at.
    const bool inRow = m_phase == Phase::Row && !m_stitcher.isEmpty() && m_rowTops.size() > m_rows.size();
    const int partWidth = inRow ? m_stitcher.height() : 0;
    int width = partWidth;
    for (const QImage &row : m_rows)
        width = std::max(width, row.width());
    const int height = (m_rowTops.empty() ? 0 : m_rowTops.back()) + m_viewHeight;
    if (width <= 0 || height <= 0 || room.isEmpty() || m_viewWidth <= 0)
        return {};
    // One scale throughout, set by the view, so that nothing shown changes
    // size as the rows go on: a view takes a third of the room's width (and
    // at most two fifths of its height).
    const double scale = std::min({1.0, room.width() / (3.0 * m_viewWidth), room.height() / (2.5 * m_viewHeight)});
    // Where the stitching is: the growing end of the row being stitched, or
    // the start of the next one. What does not fit follows it, as a camera.
    const int current = int(m_rows.size());
    const int rowWidth = m_rows.empty() ? partWidth : m_rows.back().width();
    const double focusX = (inRow ? (m_leftward ? rowWidth - partWidth : partWidth)
                                 : (current % 2 == 1 ? rowWidth : 0))
                          * scale;
    const double bottom = (current < int(m_rowTops.size()) ? m_rowTops[current] + m_viewHeight : height) * scale;
    const QSize shown(std::min(room.width(), std::max(1, int(width * scale))),
                      std::min(room.height(), std::max(1, int(height * scale))));
    const double offsetX = std::clamp(focusX - shown.width() / 2.0, 0.0, std::max(0.0, width * scale - shown.width()));
    const double offsetY = std::max(0.0, bottom - shown.height());
    QImage canvas(shown, QImage::Format_ARGB32_Premultiplied);
    canvas.fill(Qt::transparent);
    QPainter p(&canvas);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.translate(-offsetX, -offsetY);
    for (size_t i = 0; i < m_rows.size() && i < m_rowThumbs.size() && i < m_rowTops.size(); ++i)
        p.drawImage(QRectF(0, m_rowTops[i] * scale, m_rows[i].width() * scale, m_rows[i].height() * scale),
                    m_rowThumbs[i]);
    if (inRow) {
        const QSizeF size(partWidth * scale, m_viewHeight * scale);
        QImage part = m_stitcher.preview(size.toSize().expandedTo(QSize(1, 1)));
        // To the left, it grows from the right end of the row above.
        double x = 0;
        if (m_leftward) {
            part = part.flipped(Qt::Horizontal);
            x = std::max(0, rowWidth - partWidth) * scale;
        }
        p.drawImage(QRectF(QPointF(x, m_rowTops[current] * scale), size), part);
    }
    return canvas;
}

void ScrollCaptureSession::updatePanel()
{
    if (!m_status)
        return;
    // Both ways, rows cannot be taken back (yet).
    m_undo->setEnabled(m_stitcher.canUndo() && !m_bothWays);
    updateDirectionButtons();
    if (!m_clicked && m_scrolling == Scrolling::Automatic)
        m_status->setText(tr("Click in the area where to scroll  ·  Esc to cancel"));
    else if (m_bothWays && (m_phase == Phase::Home || m_phase == Phase::HomeLeft))
        m_status->setText(tr("Scrolling to the top left first  ·  Esc to stop"));
    else if (m_bothWays)
        m_status->setText(tr("Scrolling capture: row %1, %2 px  ·  Esc to stop")
                              .arg(m_rows.size() + (m_phase == Phase::Row ? 1 : 0))
                              .arg(m_phase == Phase::Row ? m_stitcher.height() : 0));
    else if (m_scrolling == Scrolling::Automatic)
        m_status->setText(tr("Scrolling capture: %1 px  ·  Turn the wheel to scroll yourself  ·  Esc to stop")
                              .arg(m_stitcher.height()));
    else if (m_lost)
        m_status->setText(tr("Not lined up: scroll back a little  ·  Esc to stop"));
    else
        m_status->setText(tr("Scroll the area yourself: %1 px  ·  Esc to stop").arg(m_stitcher.height()));
}

void ScrollCaptureSession::manualStep()
{
    if (m_done)
        return;
    // Once, with the selection gone and the pointer on the area.
    if (!m_reachChecked) {
        m_reachChecked = true;
        if (ScrollInput::targetOutOfReach())
            focusPanel();
    }
    if (m_stopRequested || ScrollInput::escapePressed()) {
        finish();
        return;
    }

    const QRect local = m_rect.translated(-m_screen->geometry().topLeft());
    const QImage frame = m_screen->grabWindow(0, local.x(), local.y(), local.width(), local.height()).toImage();
    if (frame.isNull()) {
        finish();
        return;
    }
    if (lcScroll().isDebugEnabled()) {
        static int frameNumber = 0;
        frame.save(QDir::temp().filePath(QStringLiteral("glimpse-manual-%1.png").arg(frameNumber++, 3, 10, QLatin1Char('0'))));
    }
    // Unchanged frames are simply skipped. One that does not line up was
    // scrolled too far since the last grab: scrolling back to where that one
    // was picks up from there.
    const ScrollStitcher::Result result = m_stitcher.addFrame(frame);
    if (result != ScrollStitcher::Result::NoChange)
        qCDebug(lcScroll) << "manual result" << int(result) << "(0 added, 1 moved, 2 unchanged, 3 no overlap, 4 gap)" << "shift"
                          << m_stitcher.lastShift() << "height" << m_stitcher.height() << "after passing on" << m_passedOn;
    if (result == ScrollStitcher::Result::Added || result == ScrollStitcher::Result::Moved)
        m_lost = false;
    else if (result == ScrollStitcher::Result::NoOverlap || result == ScrollStitcher::Result::Gap)
        m_lost = true;
    updatePanel();
    if (result == ScrollStitcher::Result::Added)
        updatePreview();
    if (m_stitcher.height() >= kMaxHeight) {
        finish();
        return;
    }
    passOnWheel(result);
    QTimer::singleShot(kManualIntervalMs, this, &ScrollCaptureSession::manualStep);
}

void ScrollCaptureSession::startPacing()
{
    // A window running as administrator gets no wheel input from Glimpse:
    // there the user's wheel must go straight through.
    if (ScrollInput::targetOutOfReach())
        return;
    m_pacing = true;
    ScrollInput::pace(true);
}

void ScrollCaptureSession::passOnWheel(ScrollStitcher::Result result)
{
    if (!m_pacing)
        return;
    if (ScrollInput::targetOutOfReach()) {
        // The pointer went over such a window: the wheel is the user's again.
        m_pacing = false;
        ScrollInput::pace(false);
        return;
    }
    // How far a notch scrolls, from what was passed on before this grab.
    if (m_passedOn != 0 && (result == ScrollStitcher::Result::Added || result == ScrollStitcher::Result::Moved)
        && m_stitcher.lastShift() != 0) {
        const double seen = std::abs(m_stitcher.lastShift()) * 120.0 / std::abs(m_passedOn);
        m_pixelsPerNotch = m_pixelsPerNotch > 0 ? (m_pixelsPerNotch + seen) / 2 : seen;
    }
    // At most half the view's height, so the next grab still overlaps this
    // one; parts of a notch where one notch goes further. A third of a notch
    // until it is known.
    int limit = 40;
    if (m_pixelsPerNotch > 0) {
        const double room = 0.5 * m_stitcher.contentHeight();
        limit = std::clamp(int(room / m_pixelsPerNotch * 120), 20, 120 * kMaxNotches);
    }
    m_passedOn = ScrollInput::passOnPending(limit);
    if (m_passedOn != 0)
        qCDebug(lcScroll) << "passed on" << m_passedOn << "of the wheel; a notch scrolls" << m_pixelsPerNotch;
}

void ScrollCaptureSession::step()
{
    // Also a step still on its way after the user took over.
    if (m_done || m_scrolling == Scrolling::Manual)
        return;
    if (m_stopRequested || ScrollInput::escapePressed()) {
        qCDebug(lcScroll) << (m_stopRequested ? "stopped by the Stop button" : "stopped by Esc");
        finish();
        return;
    }
    if (ScrollInput::userScrolled()) {
        if (m_bothWays) {
            qCDebug(lcScroll) << "the user scrolled: stopping";
            finish(); // with the rows so far: the user cannot take over a row
        } else {
            takeOver(kManualIntervalMs);
        }
        return;
    }
    // Before the first scroll, with the pointer on the area: Windows would
    // drop the wheel input to a window running as administrator.
    if (m_steps == 0 && m_stitcher.isEmpty() && ScrollInput::targetOutOfReach()) {
        qCDebug(lcScroll) << "the area's window runs with higher rights";
        holdKeys(false); // the question needs Esc
        emit elevationNeeded();
        return;
    }

    const QImage frame = grabArea();
    if (m_panelOverlaps)
        m_panel->show(); // hidden since before the scroll, see below
    if (frame.isNull()) {
        finish();
        return;
    }

    const int notchesUsed = m_notches;
    m_viewWidth = frame.width();
    m_viewHeight = frame.height();
    if (lcScroll().isDebugEnabled()) {
        // With diagnostics on, keep every frame for inspection.
        static int frameNumber = 0;
        frame.save(QDir::temp().filePath(QStringLiteral("glimpse-scroll-%1.png").arg(frameNumber++, 3, 10, QLatin1Char('0'))));
    }
    // Rows to the left are mirrored, so that they stitch as to the right.
    const bool mirrored = m_bothWays && m_leftward;
    const QImage fed = mirrored ? frame.flipped(Qt::Horizontal) : frame;
    if (m_bothWays)
        m_rowEnd = frame;
    // How far the program's own scroll bar went, where it has one.
    const ScrollInput::ScrollState state = ScrollInput::scrollState(m_horizontal);
    const int units = state.known && m_stateBefore.known
                          ? (state.position - m_stateBefore.position) * (mirrored ? -1 : 1)
                          : 0;
    ScrollStitcher::Result result = m_stitcher.addFrame(fed);
    if (result == ScrollStitcher::Result::Added && units > 0 && m_stitcher.lastShift() > 0) {
        m_unitPixels = double(m_stitcher.lastShift()) / units;
    } else if ((result == ScrollStitcher::Result::NoChange || result == ScrollStitcher::Result::NoOverlap) && units > 0
               && m_unitPixels > 0 && !m_retrying) {
        // Blank content, which looks the same wherever it is: the scroll bar
        // says how far.
        const int shift = int(std::lround(units * m_unitPixels));
        if (shift <= m_stitcher.contentHeight()) {
            qCDebug(lcScroll) << "the frames cannot tell; the scroll bar moved" << units << "units:" << shift << "px";
            result = m_stitcher.addFrameShifted(fed, shift);
        }
    }
    qCDebug(lcScroll) << "step" << m_steps << "result" << int(result) << "(0 added, 2 unchanged, 3 no overlap)"
                      << "shift" << m_stitcher.lastShift() << "notches" << notchesUsed << "height"
                      << m_stitcher.height() << "content" << m_stitcher.contentHeight() << "scroll bar"
                      << (state.known ? state.position : -1);
    if (result == ScrollStitcher::Result::Added)
        updatePreview();
    switch (result) {
    case ScrollStitcher::Result::Added:
    case ScrollStitcher::Result::Moved: // only when Tracking
    case ScrollStitcher::Result::Gap:   // only when Tracking
        m_unchanged = 0;
        m_retrying = false;
        if (m_stitcher.lastShift() > 0) {
            m_moved = true;
            // Aim for scrolling ~60% of the view per step: fast, yet with
            // enough overlap to line frames up.
            const double perNotch = double(m_stitcher.lastShift()) / notchesUsed;
            const double target = 0.6 * m_stitcher.contentHeight();
            m_notches = std::clamp(int(std::floor(target / perNotch)), 1, kMaxNotches);
        }
        break;
    case ScrollStitcher::Result::NoChange:
        if (m_retrying) {
            m_retrying = false; // back where the last good frame was
        } else if (!m_moved && m_horizontal && ScrollInput::nextHorizontalWay()) {
            // Nothing scrolled sideways yet: the program may not take the
            // horizontal wheel. Try the next way before calling it the end.
            qCDebug(lcScroll) << "nothing moved; scrolling sideways another way";
            m_unchanged = 0;
        } else if (++m_unchanged >= 2) {
            endRow(); // the end of the content (or of the row)
            return;
        }
        break;
    case ScrollStitcher::Result::NoOverlap:
        if (m_notches <= 1) {
            endRow(); // even one notch jumps too far; keep what we have
            return;
        }
        // Too far to line up: go back and take smaller steps.
        if (m_panelOverlaps)
            m_panel->hide();
        m_stateBefore = state;
        ScrollInput::wheel(mirrored ? -m_notches : m_notches);
        m_notches = std::max(1, m_notches / 2);
        m_retrying = true;
        QTimer::singleShot(kSettleMs, this, &ScrollCaptureSession::step);
        return;
    }

    updatePanel();
    if (m_stitcher.height() >= kMaxHeight || ++m_steps >= kMaxSteps) {
        endRow();
        return;
    }
    // Keep the pointer on the area in case it was moved meanwhile.
    QCursor::setPos(m_screen, m_scrollPoint);
    // A panel inside the area is hidden now, so it is gone by the next grab.
    if (m_panelOverlaps)
        m_panel->hide();
    m_stateBefore = ScrollInput::scrollState(m_horizontal);
    ScrollInput::wheel(mirrored ? m_notches : -m_notches);
    QTimer::singleShot(kSettleMs, this, &ScrollCaptureSession::step);
}

QImage ScrollCaptureSession::grabArea() const
{
    const QRect local = m_rect.translated(-m_screen->geometry().topLeft());
    return m_screen->grabWindow(0, local.x(), local.y(), local.width(), local.height()).toImage();
}

void ScrollCaptureSession::homeStep()
{
    if (m_done)
        return;
    if (m_stopRequested || ScrollInput::escapePressed() || ScrollInput::userScrolled()) {
        finish();
        return;
    }
    // Before the first scroll, as in step().
    if (m_phase == Phase::Home && m_homeSteps == 0 && m_lastView.isNull() && ScrollInput::targetOutOfReach()) {
        qCDebug(lcScroll) << "the area's window runs with higher rights";
        holdKeys(false); // the question needs Esc
        emit elevationNeeded();
        return;
    }
    const QImage frame = grabArea();
    if (m_panelOverlaps)
        m_panel->show();
    if (frame.isNull()) {
        finish();
        return;
    }
    // Where the program has a scroll bar, it tells: over blank content, the
    // view looks the same before and after scrolling.
    const ScrollInput::ScrollState state = ScrollInput::scrollState(m_phase == Phase::HomeLeft);
    const bool arrived = (state.known ? state.atStart() : !m_lastView.isNull() && sameView(frame, m_lastView))
                         || ++m_homeSteps > kMaxHomeSteps;
    m_lastView = frame;
    if (arrived) {
        m_homeSteps = 0;
        switch (m_phase) {
        case Phase::Home:
            qCDebug(lcScroll) << "at the top; now to the left";
            m_phase = Phase::HomeLeft;
            break; // and on to the left, from this view
        case Phase::HomeLeft:
            qCDebug(lcScroll) << "at the top left";
            m_lastView = {};
            startRow();
            return;
        default:
            return;
        }
    }
    updatePanel();
    QCursor::setPos(m_screen, m_scrollPoint);
    if (m_panelOverlaps)
        m_panel->hide();
    if (m_phase == Phase::Home)
        ScrollInput::verticalWheel(kHomeNotches);
    else
        ScrollInput::wheel(kHomeNotches);
    QTimer::singleShot(kSettleMs, this, &ScrollCaptureSession::homeStep);
}

void ScrollCaptureSession::startRow()
{
    m_phase = Phase::Row;
    m_leftward = m_rows.size() % 2 == 1;
    m_stitcher = ScrollStitcher(ScrollStitcher::Scrolling::Down, ScrollStitcher::Direction::Horizontal);
    // For a row over blank content, which never lines up by its frames
    // (mirrored to the left: left and right swap).
    if (m_stillLeft >= 0)
        m_stitcher.presetEdges(m_leftward ? scrollBarWidth() : m_stillLeft, m_leftward ? m_stillLeft : scrollBarWidth());
    m_steps = 0;
    m_unchanged = 0;
    m_retrying = false;
    m_stateBefore = {};
    m_rowStates.push_back(ScrollInput::scrollState(false));
    // Where it goes in the preview: as far below the row above as the view
    // went down, where that is known; else by as much as last time.
    if (m_rowTops.empty())
        m_rowTops.push_back(0);
    else
        m_rowTops.push_back(m_rowTops.back() + (m_downShift > 0 ? m_downShift : m_viewHeight / 2));
    // m_notches, m_moved and m_unitPixels carry over: rows scroll alike.
    qCDebug(lcScroll) << "row" << m_rows.size() + 1 << (m_leftward ? "to the left" : "to the right");
    updatePanel();
    step();
}

void ScrollCaptureSession::endRow()
{
    if (!m_bothWays) {
        finish();
        return;
    }
    const QImage row = m_leftward ? m_stitcher.image().flipped(Qt::Horizontal) : m_stitcher.image();
    if (m_stillLeft < 0 && m_stitcher.header() >= 0) {
        m_stillLeft = m_leftward ? m_stitcher.footer() : m_stitcher.header();
        m_stillRight = m_leftward ? m_stitcher.header() : m_stitcher.footer();
        qCDebug(lcScroll) << "still columns:" << m_stillLeft << "at the left," << m_stillRight << "at the right";
    }
    m_rowPixels += qint64(row.width()) * row.height();
    m_rows.push_back(row);
    m_rowThumbs.push_back(row.width() > 1600 || row.height() > 1600
                              ? row.scaled(QSize(1600, 1600), Qt::KeepAspectRatio, Qt::SmoothTransformation)
                              : row);
    qCDebug(lcScroll) << "row" << m_rows.size() << "done," << row.width() << "px wide";
    updatePreview();
    if (int(m_rows.size()) >= kMaxRows || m_rowPixels >= kMaxRowPixels) {
        finish();
        return;
    }
    rowDown();
}

void ScrollCaptureSession::rowDown()
{
    m_phase = Phase::Down;
    updatePanel();
    QCursor::setPos(m_screen, m_scrollPoint);
    if (m_panelOverlaps)
        m_panel->hide();
    m_downNotchesUsed = m_rowNotches;
    m_downBefore = ScrollInput::scrollState(false);
    ScrollInput::verticalWheel(-m_rowNotches);
    QTimer::singleShot(kSettleMs, this, &ScrollCaptureSession::probeStep);
}

void ScrollCaptureSession::probeStep()
{
    if (m_done)
        return;
    if (m_stopRequested || ScrollInput::escapePressed() || ScrollInput::userScrolled()) {
        finish();
        return;
    }
    const QImage frame = grabArea();
    if (m_panelOverlaps)
        m_panel->show();
    if (frame.isNull()) {
        finish();
        return;
    }
    // Lined up with where the row above ended, as when scrolling down.
    ScrollStitcher column;
    column.addFrame(m_rowEnd);
    ScrollStitcher::Result result = column.addFrame(frame);
    // Over blank content, the frames cannot tell that it scrolled; the
    // scroll bar can. By as many notches as before, it did not go too far.
    const ScrollInput::ScrollState state = ScrollInput::scrollState(false);
    const int units = state.known && m_downBefore.known ? state.position - m_downBefore.position : 0;
    if ((result == ScrollStitcher::Result::NoChange || result == ScrollStitcher::Result::NoOverlap) && units > 0
        && !m_columnRetrying) {
        qCDebug(lcScroll) << "down: the frames cannot tell; the scroll bar moved" << units << "units";
        m_columnUnchanged = 0;
        startRow();
        return;
    }
    qCDebug(lcScroll) << "down: result" << int(result) << "shift" << column.lastShift() << "notches"
                      << m_downNotchesUsed << "scroll bar" << (state.known ? state.position : -1);
    switch (result) {
    case ScrollStitcher::Result::Added:
    case ScrollStitcher::Result::Moved:
    case ScrollStitcher::Result::Gap:
        m_columnUnchanged = 0;
        m_columnRetrying = false;
        if (column.lastShift() > 0)
            m_downShift = column.lastShift();
        if (column.lastShift() > 0) {
            // As in step(): ~60% of the view a row.
            const double perNotch = double(column.lastShift()) / m_downNotchesUsed;
            m_rowNotches = std::clamp(int(std::floor(0.6 * column.contentHeight() / perNotch)), 1, kMaxNotches);
        }
        startRow();
        return;
    case ScrollStitcher::Result::NoChange:
        if (m_columnRetrying) {
            m_columnRetrying = false; // back at the row above: on down, by less
            rowDown();
        } else if ((state.known && state.atEnd()) || ++m_columnUnchanged >= 2) {
            finish(); // the bottom
        } else {
            rowDown();
        }
        return;
    case ScrollStitcher::Result::NoOverlap:
        if (m_rowNotches <= 1) {
            finish(); // even one notch goes too far; keep the rows so far
            return;
        }
        // Back up to the row above, and down by less.
        if (m_panelOverlaps)
            m_panel->hide();
        m_downBefore = state;
        ScrollInput::verticalWheel(m_downNotchesUsed);
        m_rowNotches = std::max(1, m_rowNotches / 2);
        m_columnRetrying = true;
        QTimer::singleShot(kSettleMs, this, &ScrollCaptureSession::probeStep);
        return;
    }
}

int ScrollCaptureSession::scrollBarWidth() const
{
    // Blank space at the right of the view stays the same too, as long as
    // the content does not reach into it: only what is no wider than a
    // scroll bar is taken for one.
    const int widest = int(std::ceil(kMaxScrollBar * m_screen->devicePixelRatio()));
    return m_stillRight > 0 && m_stillRight <= widest ? m_stillRight : 0;
}

QImage ScrollCaptureSession::bothWaysImage() const
{
    // Stopped during the first row: that row.
    if (m_rows.empty())
        return m_phase == Phase::Row ? m_stitcher.image() : QImage();
    // A row stopped half way is left out. The columns that stand still at
    // the right (a vertical scroll bar, its thumb elsewhere in each row) are
    // cut off. The rows are then made as wide as the widest (one that could
    // not scroll as far, as an editor that measures only the lines in view,
    // is filled out with its background) and stitched as frames scrolled
    // down: rows the same in all (a frozen header) are kept once. Where rows
    // do not line up by their pixels (blank where they overlap), the vertical
    // scroll bar says how far apart they are.
    const qreal dpr = m_screen->devicePixelRatio();
    const auto trimmed = [dpr](const QImage &image) {
        const QImage row = image.convertToFormat(QImage::Format_RGB32);
        const int bar = scrollBarAtRight(row, int(std::lround(kMinScrollBar * dpr)), int(std::lround(kMaxScrollBar * dpr)));
        return bar > 0 ? row.copy(0, 0, row.width() - bar, row.height()) : row;
    };
    int width = 0;
    for (const QImage &row : m_rows)
        width = std::max(width, trimmed(row).width());
    ScrollStitcher column;
    double unitPixels = 0;
    for (size_t i = 0; i < m_rows.size(); ++i) {
        const QImage row = trimmed(m_rows[i]).convertToFormat(QImage::Format_RGB32);
        QImage wide = row;
        if (row.width() < width) {
            wide = QImage(width, row.height(), QImage::Format_RGB32);
            wide.setDevicePixelRatio(row.devicePixelRatio());
            wide.fill(backgroundOf(row));
            QPainter(&wide).drawImage(QPoint(0, 0), row);
        }
        const int units = i > 0 && i < m_rowStates.size() && m_rowStates[i].known && m_rowStates[i - 1].known
                              ? m_rowStates[i].position - m_rowStates[i - 1].position
                              : 0;
        ScrollStitcher::Result result = column.addFrame(wide);
        if (result == ScrollStitcher::Result::Added && units > 0 && column.lastShift() > 0) {
            unitPixels = double(column.lastShift()) / units;
        } else if (result == ScrollStitcher::Result::NoChange || result == ScrollStitcher::Result::NoOverlap) {
            if (units > 0 && unitPixels > 0) {
                qCDebug(lcScroll) << "row" << i + 1 << "placed by the scroll bar";
                result = column.addFrameShifted(wide, int(std::lround(units * unitPixels)));
            }
        }
        if (result == ScrollStitcher::Result::NoOverlap) {
            qCDebug(lcScroll) << "a row did not line up under the one above: stopping there";
            break;
        }
    }
    return column.image();
}

void ScrollCaptureSession::abort()
{
    m_discard = true;
    finish();
}

void ScrollCaptureSession::finish()
{
    if (m_done)
        return;
    qCDebug(lcScroll) << "finished after" << m_steps << "steps, height" << m_stitcher.height();
    m_done = true;
    if (m_pacing) {
        m_pacing = false;
        ScrollInput::pace(false);
    }
    if (m_clickCatcher)
        m_clickCatcher->close();
    m_clickHint.reset();
    ScrollInput::watchUser(false);
    ScrollInput::setHorizontal(false);
    if (m_hotkeys)
        m_hotkeys->clear();
    m_frame.clear();
    m_panel.reset();
    m_preview.reset();
    if (!m_restoreCursor.isNull())
        QCursor::setPos(m_restoreCursor);
    const QImage image = m_discard ? QImage() : m_bothWays ? bothWaysImage() : m_stitcher.image();
    if (lcScroll().isDebugEnabled())
        image.save(QDir::temp().filePath(QStringLiteral("glimpse-scroll-result.png")));
    emit finished(image);
}
