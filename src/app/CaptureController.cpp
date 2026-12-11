#include "CaptureController.h"

#include "AboutDialog.h"
#include "AppIcon.h"
#include "AppSettings.h"
#include "CaptureToolbar.h"
#include "DelayCountdown.h"
#include "capture/Platform.h"
#include "color/ColorResultDialog.h"
#include "capture/ScrollCaptureSession.h"
#include "capture/ScreenGrabber.h"
#include "editor/AnnotatorWindow.h"
#include "editor/EditorWindow.h"
#include "editor/ImageActions.h"
#include "editor/ImageActions.h"
#include "hotkey/GlobalHotkeys.h"
#include "overlay/RegionSelector.h"
#include "pin/PinWindow.h"
#include "ruler/RulerWindow.h"
#include "whiteboard/WhiteboardCanvas.h"
#include "qr/BarcodeScanner.h"
#include "record/RecordingDoneDialog.h"
#include "record/RecordingSession.h"
#include "record/SystemAudioCapture.h"
#include "qr/QrResultDialog.h"
#include "ocr/ModelStore.h"
#include "ocr/OcrResultDialog.h"
#include "settings/SettingsDialog.h"
#include "translate/FirefoxTranslation.h"
#include "translate/LocalModel.h"
#include "translate/Translator.h"
#include "plugins/PluginCatalog.h"
#include "update/Updater.h"
#include "update/UsageStats.h"

#include <QApplication>
#include <QCursor>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScreen>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QVBoxLayout>

namespace {

// Time for our own windows (toolbar, tray menu) to disappear before grabbing;
// compositors animate window hiding. Where the toolbar's animation is turned
// off (Platform::hidesWindowsInstantly), it is gone with the next frame
// instead; menus and dialogs still fade out.
constexpr int kHideDelayMs = 300;
constexpr int kShortDelayMs = 150;
// Recordings smaller than this (logical pixels, either side) are refused.
constexpr int kMinRecordSize = 16;


} // namespace

CaptureController::CaptureController(QObject *parent)
    : QObject(parent)
    , m_grabber(ScreenGrabber::create(this))
    , m_hotkeys(GlobalHotkeys::create(this))
    , m_toolbar(std::make_unique<CaptureToolbar>())
{
    connect(m_grabber, &ScreenGrabber::captured, this, &CaptureController::onSnapshot);
    connect(m_grabber, &ScreenGrabber::failed, this, &CaptureController::onGrabFailed);
    connect(m_grabber, &ScreenGrabber::canceled, this, [this] {
        // Dismissing GNOME's permission dialog is a refusal too.
        if (m_permissionDialog)
            onPermissionNeeded();
        else
            endCapture();
    });
    connect(m_grabber, &ScreenGrabber::permissionNeeded, this, &CaptureController::onPermissionNeeded);

    connect(m_toolbar.get(), &CaptureToolbar::captureRequested, this, &CaptureController::beginCapture);
    connect(m_toolbar.get(), &CaptureToolbar::settingsRequested, this, &CaptureController::showSettings);
    connect(m_toolbar.get(), &CaptureToolbar::openRequested, this, &CaptureController::chooseImages);
    connect(m_toolbar.get(), &CaptureToolbar::filesDropped, this, &CaptureController::openImages);
    connect(m_toolbar.get(), &CaptureToolbar::closed, this, [this] {
        // Without a tray icon there would be no way back, so closing the bar quits.
        if (!m_tray)
            QApplication::quit();
    });
    connect(m_toolbar.get(), &CaptureToolbar::minimizeRequested, this, [this] {
        // To the tray, like FastStone; the tray icon or a hotkey brings it back.
        // A tool window has no taskbar button, so without a tray it can only shrink.
        if (m_tray)
            m_toolbar->hide();
        else
            m_toolbar->showMinimized();
    });

    connect(m_hotkeys, &GlobalHotkeys::activated, this, [this](int id) {
        beginCapture(static_cast<Mode>(id));
    });

    // Every capture window can recognize and translate its text.
    EditorWindow::setRecognizer([this](const QImage &image) { showOcrResult(image); });

    setupTray();
    // QApplication itself receives LanguageChange when a translator is (un)installed.
    qApp->installEventFilter(this);

#ifdef GLIMPSE_FORUM_BUILD
    // Off unless the user chose otherwise, also in the regular build a manual
    // update installs, which reads the same settings.
    Updater::setDefaultMode(Updater::Mode::Never);
    UsageStats::setDefaultEnabled(false);
#endif
    // Checked a little after start, once the toolbar is up.
    m_updater = new Updater(this);
    m_updater->setCanRestart([this] { return !m_busy && !m_recording; });
    connect(m_updater, &Updater::notify, this, [this](const QString &title, const QString &message) {
        if (m_tray)
            m_tray->showMessage(title, message);
    });
    QTimer::singleShot(5000, m_updater, &Updater::checkAtStartup);
    QTimer::singleShot(3000, this, [] {
        QString mode = QStringLiteral("Unsupported");
        if (Updater::isSupported()) {
            static const char *const names[] = {"Automatic", "Required only", "Ask", "Never"};
            mode = QString::fromLatin1(names[int(Updater::mode())]);
        }
        UsageStats::reportStart(mode);
    });

    const QStringList taken = registerHotkeys();
    if (!taken.isEmpty() && m_tray) {
        m_tray->showMessage(tr("Hotkeys unavailable"),
                            tr("Already in use by another program: %1").arg(taken.join(QStringLiteral(", "))),
                            QSystemTrayIcon::Warning);
    }
}

CaptureController::~CaptureController()
{
    EditorWindow::setRecognizer({});
}

void CaptureController::showToolbar()
{
    m_toolbar->showNormal(); // also undoes a minimize
    m_toolbar->raise();
    m_toolbar->activateWindow();
    m_toolbar->reveal();
}

void CaptureController::captureNow(int id)
{
    for (CaptureMode mode : kAllCaptureModes) {
        if (int(mode) == id && captureModeSupported(mode))
            beginCapture(mode);
    }
}

void CaptureController::activateHotkey(int id)
{
    // Only hotkeys registered now, not a shortcut left behind by an older
    // setup. (Paused for the settings, they are not in GNOME at all.)
    const auto mode = static_cast<Mode>(id);
    if (m_hotkeyRegistered.value(mode))
        beginCapture(mode);
}

void CaptureController::showSettings()
{
    if (m_settings) {
        m_settings->raise();
        m_settings->activateWindow();
        return;
    }

    // Paused so the hotkey fields can record combinations we currently own.
    m_hotkeys->clear();

    m_settings = new SettingsDialog;
    m_settings->setAttribute(Qt::WA_DeleteOnClose);
    connect(m_settings, &SettingsDialog::applied, this, [this] {
        m_toolbar->applyLayoutSettings();
        // Register right away to report conflicts while the user can still fix
        // them, then pause again until the dialog closes.
        const QStringList taken = registerHotkeys();
        m_hotkeys->clear();
        m_settings->setHotkeyStatus(m_hotkeyRegistered);
        if (!taken.isEmpty()) {
            QMessageBox::warning(m_settings, tr("Hotkeys unavailable"),
                                 tr("These hotkeys are already in use by another program and will not work:\n%1")
                                     .arg(taken.join(QStringLiteral(", "))));
        }
    });
    connect(m_settings, &QDialog::finished, this, [this] { registerHotkeys(); });
    connect(m_settings, &SettingsDialog::updateNowRequested, m_updater, &Updater::checkNow);
    // As registered before the hotkeys were paused for the dialog.
    m_settings->setHotkeyStatus(m_hotkeyRegistered);
    m_settings->show();
    m_settings->raise();
    m_settings->activateWindow();
}

void CaptureController::showAbout()
{
    if (!m_about)
        m_about = new AboutDialog;
    m_about->show();
    m_about->raise();
    m_about->activateWindow();
}

void CaptureController::setupTray()
{
    if (!QSystemTrayIcon::isSystemTrayAvailable())
        return;

    m_trayMenu = std::make_unique<QMenu>();
    for (CaptureMode mode : kAllCaptureModes) {
        QAction *item = m_trayMenu->addAction(QString(), this, [this, mode] { beginCaptureAfterFade(mode); });
        // The shortcut is only a hint (set in registerHotkeys); the global hotkey does the work.
        item->setShortcutVisibleInContextMenu(true);
        item->setEnabled(captureModeSupported(mode));
        m_trayCaptureActions.insert(mode, item);
    }
    m_trayMenu->addSeparator();
    m_trayOpen = m_trayMenu->addAction(QString(), this, &CaptureController::chooseImages);
    m_trayClosePins = m_trayMenu->addAction(QString(), this, [] { PinWindow::closeAll(); });
    connect(m_trayMenu.get(), &QMenu::aboutToShow, this, [this] { m_trayClosePins->setEnabled(PinWindow::count() > 0); });
    m_trayShowToolbar = m_trayMenu->addAction(QString(), this, &CaptureController::showToolbar);
    m_traySettings = m_trayMenu->addAction(QString(), this, &CaptureController::showSettings);
    m_trayAbout = m_trayMenu->addAction(QString(), this, &CaptureController::showAbout);
    m_trayMenu->addSeparator();
    m_trayExit = m_trayMenu->addAction(QString(), qApp, &QApplication::quit);

    m_tray = new QSystemTrayIcon(appIcon(), this);
    m_tray->setToolTip(QStringLiteral("Glimpse"));
    m_tray->setContextMenu(m_trayMenu.get());
    connect(m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger)
            showToolbar();
    });
    m_tray->show();
    retranslate();
}

void CaptureController::retranslate()
{
    for (auto it = m_trayCaptureActions.cbegin(); it != m_trayCaptureActions.cend(); ++it)
        it.value()->setText(tr(captureModeLabel(it.key())));
    if (m_trayShowToolbar) {
        m_trayOpen->setText(tr("Open Images..."));
        m_trayClosePins->setText(tr("Close All Pins"));
        m_trayShowToolbar->setText(tr("Show Toolbar"));
        m_traySettings->setText(tr("Settings..."));
        m_trayAbout->setText(tr("About Glimpse..."));
        m_trayExit->setText(tr("Exit"));
    }
}

bool CaptureController::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == qApp && event->type() == QEvent::LanguageChange)
        retranslate();
    return QObject::eventFilter(watched, event);
}

QStringList CaptureController::registerHotkeys()
{
    m_hotkeys->clear();

    QStringList taken;
    QHash<Mode, QKeySequence> active;
    m_hotkeyRegistered.clear();
    for (CaptureMode mode : kAllCaptureModes) {
        const QKeySequence key = AppSettings::hotkey(mode);
        if (key.isEmpty())
            continue;
        const bool registered = m_hotkeys->add(int(mode), key, tr(captureModeLabel(mode)));
        m_hotkeyRegistered.insert(mode, registered);
        if (registered)
            active.insert(mode, key);
        else
            taken << key.toString(QKeySequence::NativeText);
    }

    // Hints show only hotkeys that actually work.
    m_toolbar->setHotkeyHints(active);
    if (m_whiteboard)
        m_whiteboard->setPassThroughHotkey(active.value(Mode::Whiteboard));
    for (auto it = m_trayCaptureActions.cbegin(); it != m_trayCaptureActions.cend(); ++it)
        it.value()->setShortcut(active.value(it.key()));

    // Without a backend nothing registers; that is not a conflict worth reporting.
    return m_hotkeys->isSupported() ? taken : QStringList();
}

void CaptureController::beginCapture(Mode mode)
{
    startCapture(mode, false);
}

void CaptureController::beginCaptureAfterFade(Mode mode)
{
    startCapture(mode, true);
}

void CaptureController::startCapture(Mode mode, bool afterFade)
{
    // The record button / hotkey / tray entry also stops a running recording.
    if (mode == Mode::Recording && m_recording) {
        m_recording->stop();
        return;
    }
    if (m_busy || !captureModeSupported(mode))
        return;
    // Nothing to grab: the ruler measures the live screen.
    if (mode == Mode::Ruler) {
        auto *ruler = new RulerWindow;
        ruler->show();
        ruler->raise();
        ruler->activateWindow();
        return;
    }
    if (mode == Mode::Whiteboard) {
        // Again while one is open: from drawing to working the programs
        // below it, and back.
        if (m_whiteboard) {
            m_whiteboard->setPassThrough(!m_whiteboard->passThrough());
            return;
        }
        QScreen *screen = QGuiApplication::screenAt(QCursor::pos());
        if (!screen)
            screen = QGuiApplication::primaryScreen();
        m_whiteboard = new WhiteboardCanvas(screen);
        if (m_hotkeyRegistered.value(Mode::Whiteboard))
            m_whiteboard->setPassThroughHotkey(AppSettings::hotkey(Mode::Whiteboard));
        m_whiteboard->show();
        m_whiteboard->raise();
        m_whiteboard->activateWindow();
        return;
    }
    m_busy = true;
    m_mode = mode;

    // Hidden unless the user wants it in the picture.
    m_restoreToolbar = m_toolbar->isVisible() && !AppSettings::captureIncludesToolbar();
    if (m_restoreToolbar)
        m_toolbar->hide();
    // The pointer would sit right on top of the pixel being picked.
    m_grabber->setIncludeCursor(AppSettings::captureIncludesCursor() && Platform::supportsCursorCapture()
                                && mode != Mode::Crosshair);

    // The delay comes first, then the screen is frozen for choosing the
    // area, so menus or tooltips opened meanwhile end up in the capture.
    // Picking a color or measuring has nothing to wait for; a recording
    // counts down once its area is chosen (see onSnapshot).
    m_probing = false;
    if (AppSettings::captureDelay() > 0 && mode != Mode::Recording && mode != Mode::Crosshair) {
        // Asking for permission (Wayland) comes before the countdown, not
        // after it: one grab first settles it, and its picture is dropped.
        if (m_grabber->needsPermission() && !m_grabbedOnce) {
            m_probing = true;
            m_grabber->grab();
            return;
        }
        grabAfterDelay();
        return;
    }
    int delay = m_restoreToolbar ? kHideDelayMs : kShortDelayMs;
    if (Platform::hidesWindowsInstantly())
        delay = afterFade ? kShortDelayMs : 0;
    QTimer::singleShot(delay, this, [this] {
        Platform::flushCompositor();
        m_grabber->grab();
    });
}

void CaptureController::grabAfterDelay()
{
    afterDelay([this] {
        Platform::flushCompositor();
        m_grabber->grab();
    });
}

void CaptureController::afterDelay(std::function<void()> then)
{
    const int delay = AppSettings::captureDelay();
    if (delay <= 0) {
        then();
        return;
    }
    // The countdown hides itself before finishing; the short pause lets it
    // vanish from the screen before the grab.
    auto *countdown = new DelayCountdown(delay);
    connect(countdown, &DelayCountdown::finished, this, [this, countdown, then] {
        countdown->deleteLater();
        QTimer::singleShot(kShortDelayMs, this, then);
    });
    connect(countdown, &DelayCountdown::canceled, this, [this, countdown] {
        countdown->deleteLater();
        endCapture();
    });
    countdown->start();
}

void CaptureController::deliver(const QImage &image)
{
    endCapture();
    if (m_mode == Mode::QrCode)
        showQrResult(image);
    else if (m_mode == Mode::Ocr)
        showOcrResult(image);
    else if (m_mode == Mode::Pin) {
        if (AppSettings::copyCapturesToClipboard())
            ImageActions::copyToClipboard(image);
        pinToScreen(image, m_pinRect);
    } else {
        showCapture(image);
    }
}

void CaptureController::onSnapshot(const DesktopSnapshot &snapshot)
{
    // A late answer to a request the user canceled meanwhile.
    if (!m_busy)
        return;
    m_grabbedOnce = true;
    // Only the permission request; this snapshot shows our dialog. Capture for real.
    if (m_permissionDialog) {
        closePermissionDialog();
        startCapture(m_mode, true);
        return;
    }
    if (m_probing) {
        m_probing = false;
        grabAfterDelay();
        return;
    }
    if (m_mode == Mode::FullScreen) {
        deliver(snapshot.crop(snapshot.virtualGeometry()));
        return;
    }

    // Scrolling capture picks its area like Window / Region: hover a
    // scrollable control and click, or drag a rectangle. Where windows cannot
    // be picked, these only drag a rectangle. With Ctrl held, the user then
    // scrolls it by hand.
    const bool picksWindows = (m_mode == Mode::Window || m_mode == Mode::Scrolling || m_mode == Mode::Recording)
                              && Platform::supportsWindowPicking();
    const auto selectorMode = picksWindows                                      ? RegionSelector::Mode::Window
                              : m_mode == Mode::Freehand                          ? RegionSelector::Mode::Freehand
                              : m_mode == Mode::Crosshair                         ? RegionSelector::Mode::Crosshair
                                                                                  : RegionSelector::Mode::Region;
    auto *selector = new RegionSelector(snapshot, selectorMode, this);
    // Areas that become a picture; scrolling and recording go on to the live screen.
    selector->setAdjustable(AppSettings::adjustSelection()
                            && (m_mode == Mode::Window || m_mode == Mode::Pin || m_mode == Mode::Ocr
                                || m_mode == Mode::QrCode));
    connect(selector, &RegionSelector::selected, this, [this, selector](const QRect &rect) {
        if (selector->copyRequested()) {
            // Ctrl+C: copied, and that is all.
            selector->deleteLater();
            ImageActions::copyToClipboard(selector->snapshot().crop(rect));
            endCapture();
            return;
        }
        if (m_mode == Mode::Scrolling) {
            selector->deleteLater();
            startScrollingCapture(rect, selector->controlHeld());
            return;
        }
        if (m_mode == Mode::Recording) {
            // Area first, then the countdown (if any), then recording.
            selector->deleteLater();
            // A sliver (a separator or border picked as a window, a slip of
            // the mouse) would make a video of a few lines of pixels.
            if (rect.width() < kMinRecordSize || rect.height() < kMinRecordSize) {
                onGrabFailed(tr("The area is too small to record (%1 × %2): it must be at least %3 pixels "
                                "wide and high. Drag an area, or click a larger window.")
                                 .arg(rect.width())
                                 .arg(rect.height())
                                 .arg(kMinRecordSize));
                return;
            }
            afterDelay([this, rect] { QTimer::singleShot(kShortDelayMs, this, [this, rect] { startRecording(rect); }); });
            return;
        }
        selector->deleteLater();
        const QPainterPath shape = selector->shape();
        m_pinRect = rect;
        if (m_mode == Mode::Pin && shape.isEmpty()) {
            // Exactly the pixels its window will cover, so it seems to stay put.
            deliver(selector->snapshot().cropAsWindow(rect));
            return;
        }
        deliver(shape.isEmpty() ? selector->snapshot().crop(rect)
                                : selector->snapshot().crop(shape, AppSettings::freehandFill()));
    });
    connect(selector, &RegionSelector::colorPicked, this, [this, selector](const QColor &color) {
        selector->deleteLater();
        endCapture();
        showColorResult(color);
    });
    connect(selector, &RegionSelector::canceled, this, [this, selector] {
        selector->deleteLater();
        endCapture();
    });
    selector->start();
}

void CaptureController::startScrollingCapture(const QRect &rect, bool manual)
{
    // Still "busy": the toolbar stays hidden while the live screen is grabbed.
    auto *session = new ScrollCaptureSession(
        rect, manual ? ScrollCaptureSession::Scrolling::Manual : ScrollCaptureSession::Scrolling::Automatic, this);
    session->setPreviewOpacity(AppSettings::scrollPreview() ? AppSettings::scrollPreviewOpacity() / 100.0 : 0.0);
    using Direction = ScrollCaptureSession::Direction;
    session->setDirection(AppSettings::scrollBothWays()      ? Direction::BothWays
                          : AppSettings::scrollHorizontal() ? Direction::Right
                                                            : Direction::Down);
    connect(session, &ScrollCaptureSession::directionChanged, this, [](Direction direction) {
        AppSettings::setScrollHorizontal(direction == Direction::Right);
        AppSettings::setScrollBothWays(direction == Direction::BothWays);
    });
    connect(session, &ScrollCaptureSession::finished, this, [this, session](const QImage &image) {
        session->deleteLater();
        endCapture();
        showCapture(image);
    });
    connect(session, &ScrollCaptureSession::elevationNeeded, this, [session] {
        QMessageBox box(QMessageBox::Information, tr("Scrolling Capture"),
                        tr("The window under the area runs as administrator, and Windows does not let Glimpse "
                           "scroll it. Restart Glimpse as administrator to scroll it automatically, or scroll it "
                           "yourself: Glimpse stitches whatever scrolls into view."));
        QPushButton *restart = box.addButton(tr("&Restart as Administrator"), QMessageBox::AcceptRole);
        QPushButton *manual = box.addButton(tr("&Scroll Myself"), QMessageBox::ActionRole);
        box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(manual);
        box.setWindowFlag(Qt::WindowStaysOnTopHint);
        // It may sit over the area: never in a grabbed frame, not even fading out.
        Platform::disableWindowAnimations(&box);
        Platform::excludeFromCapture(&box);
        box.exec();
        if (box.clickedButton() == manual) {
            session->continueManually();
            return;
        }
        session->abort();
        // The new Glimpse waits for this one to quit, then picks the area again.
        if (box.clickedButton() == restart
            && Platform::restartElevated({QStringLiteral("--replace"), QString::number(QCoreApplication::applicationPid()),
                                          QStringLiteral("--capture"), QString::number(int(Mode::Scrolling))}))
            QCoreApplication::quit();
    });
    session->start();
}

void CaptureController::startRecording(const QRect &rect)
{
    // The record button, hotkey or the panel's Stop end it. Meanwhile other
    // captures work as usual; the toolbar stays hidden (it would be in the
    // video) until the recording ends.
    const QString folder = AppSettings::recordFolder();
    QDir().mkpath(folder);
    ScreenRecorder::Options options;
    options.filePath = QDir(folder).filePath(
        QStringLiteral("Glimpse_%1.mp4").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"))));
    options.frameRate = AppSettings::recordFrameRate();
    options.highlightCursor = AppSettings::recordHighlightCursor() && Platform::supportsPointerHighlight();
    options.showClicks = AppSettings::recordShowClicks() && Platform::supportsInputOverlay();
    options.showKeys = AppSettings::recordShowKeys() && Platform::supportsInputOverlay();
    options.keyStyle = static_cast<ScreenRecorder::KeyStyle>(AppSettings::recordKeyStyle());
    options.keyPosition = static_cast<ScreenRecorder::KeyPosition>(AppSettings::recordKeyPosition());
#ifndef Q_OS_WIN
    options.fullColor = AppSettings::recordFullColor();
#endif
    options.microphone = AppSettings::recordMicrophone();
    options.microphoneDevice = AppSettings::recordMicrophoneDevice();
    options.systemAudio = AppSettings::recordSystemAudio() && SystemAudioCapture::isSupported();

    auto *session = new RecordingSession(rect, options, this);
    m_recording = session;
    connect(session, &RecordingSession::finished, this, [this, session](const QString &path, qint64 durationMs) {
        session->deleteLater();
        endRecording();
        auto *dialog = new RecordingDoneDialog(path, durationMs);
        dialog->show();
        dialog->raise();
        dialog->activateWindow();
    });
    connect(session, &RecordingSession::failed, this, [this, session](const QString &message) {
        session->deleteLater();
        endRecording();
        showFailure(tr("Recording failed: %1").arg(message));
    });
    // Picking the area is over: no longer "busy", so screenshots, scrolling
    // captures and the rest can be taken while it records.
    m_restoreToolbarAfterRecording = m_restoreToolbar;
    m_restoreToolbar = false;
    endCapture();
    session->start();
}

void CaptureController::endRecording()
{
    m_recording.clear();
    if (m_restoreToolbarAfterRecording) {
        m_restoreToolbarAfterRecording = false;
        // Not in the middle of another capture, which hides it too.
        if (m_busy)
            m_restoreToolbar = true;
        else
            m_toolbar->show();
    }
}

void CaptureController::onGrabFailed(const QString &message)
{
    closePermissionDialog();
    endCapture();
    showFailure(message);
}

void CaptureController::showFailure(const QString &message)
{
    if (m_tray)
        m_tray->showMessage(tr("Capture failed"), message, QSystemTrayIcon::Warning);
    else
        QMessageBox::warning(nullptr, tr("Capture failed"), message);
}

void CaptureController::onPermissionNeeded()
{
    // Refused again while asking: denied now or earlier (GNOME remembers that).
    if (m_permissionDialog) {
        m_permissionDialog->findChild<QLabel *>()->setText(
            tr("Glimpse is still not allowed to take screenshots. If you refused it, now or earlier, "
               "the system remembers that answer.\n\nClick \"Ask Again\" to be asked once more."));
        auto *button = m_permissionDialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
        button->setText(tr("Ask Again"));
        button->setEnabled(true);
        button->setProperty("resetFirst", true);
        m_permissionDialog->raise();
        m_permissionDialog->activateWindow();
        return;
    }

    // Still "busy" while asking, so no other capture starts meanwhile.
    auto *dialog = new QDialog;
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Screenshot Permission"));
    auto *label = new QLabel(
        tr("The system has not allowed Glimpse to take screenshots yet.\n\n"
           "Click \"Allow Screenshots\" and confirm in the system dialog that appears. "
           "You only need to do this once."),
        dialog);
    label->setWordWrap(true);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Allow Screenshots"));
    auto *layout = new QVBoxLayout(dialog);
    layout->addWidget(label);
    layout->addWidget(buttons);
    dialog->setMinimumWidth(420);

    // Not accept(): the dialog has to stay open, and focused, while the system asks.
    connect(buttons, &QDialogButtonBox::accepted, this, [this, buttons] {
        QPushButton *button = buttons->button(QDialogButtonBox::Ok);
        requestPermission(button->property("resetFirst").toBool());
    });
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, &CaptureController::endCapture);

    m_permissionDialog = dialog;
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

void CaptureController::closePermissionDialog()
{
    // Cleared first: the dialog is only deleted later, and it ends the capture as it closes.
    if (QDialog *dialog = m_permissionDialog.data()) {
        m_permissionDialog.clear();
        dialog->close();
    }
}

void CaptureController::requestPermission(bool resetFirst)
{
    if (!m_permissionDialog)
        return;
    if (resetFirst)
        m_grabber->resetPermission();
    m_permissionDialog->findChild<QLabel *>()->setText(tr("Waiting for the system dialog..."));
    m_permissionDialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->setEnabled(false);
    // From here, with our dialog focused, GNOME can show its own. The answer
    // comes back as a snapshot (allowed) or permissionNeeded() (refused).
    m_grabber->grab();
}

void CaptureController::endCapture()
{
    m_busy = false;
    m_probing = false;
    if (m_restoreToolbar) {
        m_restoreToolbar = false;
        m_toolbar->show();
    }
}

void CaptureController::showQrResult(const QImage &image)
{
    if (image.isNull())
        return;
    auto *dialog = new QrResultDialog(image, scanBarcodes(image));
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

void CaptureController::showColorResult(const QColor &color)
{
    auto *dialog = new ColorResultDialog(color);
    connect(dialog, &ColorResultDialog::pickAgainRequested, this, [this] { beginCaptureAfterFade(Mode::Crosshair); });
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

bool CaptureController::prepareOcr(const QString &title, QString *engine, QStringList *languages)
{
    *engine = AppSettings::ocrEngine();
    if (engine->isEmpty()) {
        QMessageBox::warning(nullptr, title, tr("No text recognition engine is available in this build."));
        return false;
    }

    *languages = AppSettings::ocrLanguages();
    return PluginCatalog::obtain(Ocr::missingPlugins(*engine, *languages), title,
                                 tr("%1 needs its plugins first.").arg(Ocr::engineName(*engine)), nullptr);
}

void CaptureController::showOcrResult(const QImage &image)
{
    QString engine;
    QStringList languages;
    if (image.isNull() || !prepareOcr(tr("Recognize Text"), &engine, &languages))
        return;
    auto *dialog = new OcrResultDialog(image, engine, languages);
    connect(dialog, &OcrResultDialog::translateRequested, this, [this, dialog] {
        if (prepareTranslation(dialog->translator(), dialog->localModel()))
            dialog->translate();
    });
    connect(dialog, &OcrResultDialog::recognizeRequested, this, [dialog](const QString &engine) {
        const QStringList languages = AppSettings::ocrLanguages();
        if (PluginCatalog::obtain(Ocr::missingPlugins(engine, languages), tr("Recognize Text"),
                                  tr("%1 needs its plugins first.").arg(Ocr::engineName(engine)), dialog))
            dialog->recognize(engine);
        else
            dialog->showOcrEngine(dialog->ocrEngine()); // back to the one in use
    });
    connect(dialog, &OcrResultDialog::translatedImageReady, this, &CaptureController::openEditor);
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

bool CaptureController::prepareTranslation(const QString &translator, const QString &localModel)
{
    const QString title = tr("Translate");
    // Without a key every engine fails; offer the settings instead.
    if (translator == QLatin1String("firefox")) {
        // Language files are fetched when the text is known (see Translate::translate).
        if (!FirefoxTranslation::unavailableReason().isEmpty()
            && !PluginCatalog::obtain({FirefoxTranslation::engineId()}, title,
                                      tr("Firefox translation needs its engine plugin first."), nullptr))
            return false;
    } else if (translator == QLatin1String("local")) {
        // The local model: the runtime must be there, and the model downloaded or chosen.
        if (!LocalModel::unavailableReason().isEmpty()
            && !PluginCatalog::obtain({LocalModel::engineId()}, title,
                                      tr("Local translation needs its engine plugin first (llama.cpp)."), nullptr))
            return false;
        if (const std::optional<LocalModel::Preset> missing = LocalModel::missingPreset(localModel)) {
            if (!PluginCatalog::obtain({missing->file.plugin}, title,
                                    tr("Local translation needs its model first: %1. It is stored on this computer "
                                       "and used offline from then on.")
                                        .arg(missing->name),
                                    nullptr))
                return false;
        } else if (!QFileInfo::exists(LocalModel::modelPath(localModel))) {
            const auto answer = QMessageBox::question(
                nullptr, title, tr("The chosen GGUF model file does not exist. Open Settings > Translation to choose one?"));
            if (answer == QMessageBox::Yes)
                showSettings();
            return false;
        }
    } else if (!Translate::isConfigured(translator)) {
        const auto answer = QMessageBox::question(
            nullptr, title,
            translator == QLatin1String("openai")
                ? tr("The OpenAI-compatible API needs its address and model. Open Settings > Translation to enter them?")
                : tr("%1 needs an API key. Open Settings > Translation to enter one?").arg(Translate::engineName(translator)));
        if (answer == QMessageBox::Yes)
            showSettings();
        return false;
    }
    return true;
}

void CaptureController::pinToScreen(const QImage &image, const QRect &where)
{
    if (image.isNull())
        return;
    // Right where it was captured, so it seems to stay put while the rest moves on.
    auto *pin = new PinWindow(image, where);
    pin->show();
    pin->raise();
    pin->activateWindow();
}

void CaptureController::showCapture(const QImage &image)
{
    if (image.isNull())
        return;
    auto *editor = new EditorWindow(image);
    if (AppSettings::copyCapturesToClipboard())
        editor->copyToClipboard();
    editor->show();
    editor->raise();
    editor->activateWindow();
}

void CaptureController::chooseImages()
{
    // Not on top of a capture in progress, which hides every window of ours.
    if (m_busy)
        return;
    openImages(ImageActions::chooseImages(nullptr));
}

void CaptureController::openImages(const QStringList &paths)
{
    for (const QString &path : paths)
        AnnotatorWindow::openFile(path);
}

void CaptureController::openEditor(const QImage &image)
{
    if (image.isNull())
        return;
    auto *editor = new EditorWindow(image);
    editor->show();
    editor->raise();
    editor->activateWindow();
}
