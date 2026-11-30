// glimpse-scroll-test: end-to-end check of scrolling capture on a window it
// owns. Shows a scroll area with a known tall image, runs ScrollCaptureSession
// on its viewport (real wheel input, real screen grabs) and compares the
// stitched result with the image. Moves the mouse for a few seconds.
// --manual checks manual scrolling instead: the test moves the scroll bar
// itself, unevenly and once back up, as a user might. --both checks scrolling
// both ways, on a table wider and taller than the view, left scrolled to the
// middle (the capture goes to the top left first).
//
//   glimpse-scroll-test [--manual | --both] [--save <png>]
//   glimpse-scroll-test --rect x,y,w,h [--click x,y] [--manual [--seconds n] | --both] [--save <png>]

#include "capture/ScrollCaptureSession.h"
#include "capture/ScrollInput.h"

#include <QApplication>
#include <QLabel>
#include <QCursor>
#include <QPainter>
#include <QRandomGenerator>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QVBoxLayout>

#include <cstdio>
#include <cstring>
#include <algorithm>
#include <cstdlib>
#include <iterator>

namespace {

QImage makeContent(QSize size, qreal dpr)
{
    QImage image(size * dpr, QImage::Format_RGB32);
    image.setDevicePixelRatio(dpr);
    image.fill(Qt::white);
    QPainter p(&image);
    QFont font = p.font();
    font.setPixelSize(14);
    p.setFont(font);
    for (int y = 0, n = 1; y < size.height(); y += 24, ++n) {
        p.fillRect(QRect(0, y, 6, 20), QColor::fromHsv((n * 37) % 360, 160, 200));
        p.setPen(Qt::black);
        p.drawText(16, y + 16, QStringLiteral("Line %1  —  the quick brown fox jumps over the lazy dog").arg(n));
    }
    return image;
}

// A table of cells, each different, so that both rows and columns line up
// at one place only.
QImage makeTable(QSize size, qreal dpr)
{
    QImage image(size * dpr, QImage::Format_RGB32);
    image.setDevicePixelRatio(dpr);
    image.fill(Qt::white);
    QPainter p(&image);
    QFont font = p.font();
    font.setPixelSize(13);
    p.setFont(font);
    constexpr int kCellWidth = 110;
    constexpr int kCellHeight = 24;
    for (int y = 0, row = 1; y < size.height(); y += kCellHeight, ++row) {
        for (int x = 0, column = 1; x < size.width(); x += kCellWidth, ++column) {
            p.fillRect(QRect(x + 2, y + 4, 6, kCellHeight - 8), QColor::fromHsv((row * 37 + column * 71) % 360, 160, 200));
            p.setPen(QColor(0xdd, 0xdd, 0xdd));
            p.drawRect(QRect(x, y, kCellWidth - 1, kCellHeight - 1));
            p.setPen(Qt::black);
            p.drawText(x + 14, y + 17, QStringLiteral("R%1 C%2 %3").arg(row).arg(column).arg((row * 7919 + column * 104729) % 1000));
        }
    }
    return image;
}

} // namespace

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    const QStringList args = QApplication::arguments();
    const qsizetype saveAt = args.indexOf(QStringLiteral("--save"));
    const QString savePath = saveAt >= 0 && saveAt + 1 < args.size() ? args.at(saveAt + 1) : QString();
    const bool manual = args.contains(QStringLiteral("--manual"));
    const bool both = !manual && args.contains(QStringLiteral("--both"));

    // --rect x,y,w,h: scroll-capture an arbitrary screen area (logical
    // coordinates), e.g. another application's view, and just save the result.
    // Combine with QT_LOGGING_RULES="glimpse.scroll.debug=true" for diagnostics.
    if (const qsizetype rectAt = args.indexOf(QStringLiteral("--rect")); rectAt >= 0 && rectAt + 1 < args.size()) {
        const QStringList parts = args.at(rectAt + 1).split(QLatin1Char(','));
        if (parts.size() != 4)
            return 2;
        const QRect rect(parts[0].toInt(), parts[1].toInt(), parts[2].toInt(), parts[3].toInt());
        // With --manual, the test scrolls as a user might: bursts of one to
        // three notches at uneven intervals, for --seconds (12 by default).
        auto *session = new ScrollCaptureSession(
            rect, manual ? ScrollCaptureSession::Scrolling::Manual : ScrollCaptureSession::Scrolling::Automatic, &app);
        if (both)
            session->setDirection(ScrollCaptureSession::Direction::BothWays);
        QObject::connect(session, &ScrollCaptureSession::finished, &app, [&](const QImage &image) {
            if (!savePath.isEmpty())
                image.save(savePath);
            std::printf("scrolling capture of %d,%d %dx%d: got %dx%d\n", rect.x(), rect.y(), rect.width(),
                        rect.height(), image.width(), image.height());
            std::fflush(stdout);
            QApplication::quit();
        });
        // --click x,y: where the user would click to begin (logical, global);
        // the middle of the area by default.
        QPoint click = rect.center();
        if (const qsizetype at = args.indexOf(QStringLiteral("--click")); at >= 0 && at + 1 < args.size()) {
            const QStringList xy = args.at(at + 1).split(QLatin1Char(','));
            if (xy.size() == 2)
                click = QPoint(xy[0].toInt(), xy[1].toInt());
        }
        QTimer::singleShot(0, session, [session, click] {
            session->start();
            session->clickAt(click);
        });
        if (manual) {
            int seconds = 12;
            if (const qsizetype at = args.indexOf(QStringLiteral("--seconds")); at >= 0 && at + 1 < args.size())
                seconds = args.at(at + 1).toInt();
            auto *rng = new QRandomGenerator(7);
            auto *wheel = new QTimer(session);
            wheel->setSingleShot(true);
            QObject::connect(wheel, &QTimer::timeout, session, [wheel, rng, click] {
                QCursor::setPos(click);
                ScrollInput::userWheel(-int(1 + rng->bounded(3)));
                wheel->start(80 + int(rng->bounded(220)));
            });
            QTimer::singleShot(1200, wheel, [wheel] { wheel->start(0); });
            QTimer::singleShot(1200 + seconds * 1000, session, [session, wheel] {
                wheel->stop();
                session->stop();
            });
        }
        QApplication::exec();
        return 0;
    }

    const qreal dpr = QGuiApplication::primaryScreen()->devicePixelRatio();
    const QSize contentSize = both ? QSize(1430, 1200) : QSize(560, 2400);
    const QImage content = both ? makeTable(contentSize, dpr) : makeContent(contentSize, dpr);

    auto *label = new QLabel;
    label->setPixmap(QPixmap::fromImage(content));
    label->setFixedSize(contentSize);
    // The scroll area sits inside a margin: Windows 11 rounds window corners,
    // which would otherwise cut into the bottom rows of the viewport.
    QWidget window;
    window.setWindowFlag(Qt::WindowStaysOnTopHint);
    auto *layout = new QVBoxLayout(&window);
    layout->setContentsMargins(24, 24, 24, 24);
    auto *areaPtr = new QScrollArea;
    QScrollArea &area = *areaPtr;
    area.setWidget(label);
    area.setFrameShape(QFrame::NoFrame);
    if (both)
        area.setFixedSize(560 + area.verticalScrollBar()->sizeHint().width(),
                          420 + area.horizontalScrollBar()->sizeHint().height());
    else
        area.setFixedSize(contentSize.width() + area.verticalScrollBar()->sizeHint().width(), 420);
    layout->addWidget(areaPtr);
    window.move(QGuiApplication::primaryScreen()->availableGeometry().center() - QPoint(320, 240));
    window.show();
    window.raise();
    window.activateWindow();

    if (both) {
        // Somewhere in the middle, as a user may have left it.
        area.horizontalScrollBar()->setValue(area.horizontalScrollBar()->maximum() / 2);
        area.verticalScrollBar()->setValue(area.verticalScrollBar()->maximum() / 2);
    }

    int exitCode = 1;
    QTimer::singleShot(800, &window, [&] {
        // Capture the viewport only (not the scroll bar), as a user would pick it.
        const QRect viewport(area.viewport()->mapToGlobal(QPoint(0, 0)), area.viewport()->size());
        auto *session = new ScrollCaptureSession(
            viewport, manual ? ScrollCaptureSession::Scrolling::Manual : ScrollCaptureSession::Scrolling::Automatic,
            &app);
        if (both)
            session->setDirection(ScrollCaptureSession::Direction::BothWays);
        QObject::connect(session, &ScrollCaptureSession::finished, &app, [&](const QImage &image) {
            if (!savePath.isEmpty())
                image.save(savePath);
            // The whole content, top to bottom, at device pixels.
            const QImage expected = content.convertToFormat(QImage::Format_RGB32);
            if (!savePath.isEmpty())
                expected.save(savePath + QStringLiteral(".expected.png"));
            const bool sizeOk = image.size() == expected.size();
            int differing = 0;
            QString ranges; // differing rows as "from-to" spans, for diagnosis
            int spanStart = -1;
            if (sizeOk) {
                for (int y = 0; y <= expected.height(); ++y) {
                    const bool differs = y < expected.height()
                                         && std::memcmp(image.constScanLine(y), expected.constScanLine(y),
                                                        size_t(expected.width()) * 4) != 0;
                    differing += differs;
                    if (differs && spanStart < 0)
                        spanStart = y;
                    if (!differs && spanStart >= 0) {
                        ranges += QStringLiteral(" %1-%2").arg(spanStart).arg(y - 1);
                        spanStart = -1;
                    }
                }
            }
            if (sizeOk && differing > 0) {
                int maxDelta = 0; // largest per-channel difference: tint or real content?
                for (int y = 0; y < expected.height(); ++y) {
                    const auto *a = reinterpret_cast<const QRgb *>(image.constScanLine(y));
                    const auto *b = reinterpret_cast<const QRgb *>(expected.constScanLine(y));
                    for (int x = 0; x < expected.width(); ++x)
                        maxDelta = std::max({maxDelta, std::abs(qRed(a[x]) - qRed(b[x])),
                                             std::abs(qGreen(a[x]) - qGreen(b[x])), std::abs(qBlue(a[x]) - qBlue(b[x]))});
                }
                std::printf("largest channel difference: %d\n", maxDelta);
            }
            if (!ranges.isEmpty())
                std::printf("differing rows:%s\n", qPrintable(ranges));
            std::printf("scrolling capture: got %dx%d, expected %dx%d, rows differing: %d -> %s\n", image.width(),
                        image.height(), expected.width(), expected.height(), sizeOk ? differing : -1,
                        sizeOk && differing == 0 ? "PASS" : "FAIL");
            std::fflush(stdout);
            exitCode = sizeOk && differing == 0 ? 0 : 1;
            QApplication::quit();
        });
        session->start();
        if (!manual) {
            // Automatic scrolling begins with a click: in the view, near its right edge.
            session->clickAt(QPoint(viewport.right() - 24, viewport.center().y()));
            return;
        }
        // Steps no larger than the view minus some overlap, slower than the
        // session grabs, and one back up. Even, so that at 150% scaling they
        // move whole device pixels, as applications scroll.
        auto *scroller = new QTimer(session);
        QObject::connect(scroller, &QTimer::timeout, session, [&area, session, scroller, step = 0]() mutable {
            static constexpr int kSteps[] = {38, 120, 10, 150, 64, -150, 90, 150, 2, 140};
            QScrollBar *bar = area.verticalScrollBar();
            if (bar->value() == bar->maximum()) {
                scroller->stop();
                QTimer::singleShot(600, session, &ScrollCaptureSession::stop);
                return;
            }
            bar->setValue(bar->value() + kSteps[step++ % std::size(kSteps)]);
        });
        QTimer::singleShot(900, scroller, [scroller] { scroller->start(250); });
    });
    QApplication::exec();
    return exitCode;
}
