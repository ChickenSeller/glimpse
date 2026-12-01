#include "AnnotatorWindow.h"
#include "ui_AnnotatorWindow.h"

#include "CanvasRulers.h"
#include "ImageActions.h"
#include "app/SettingsStore.h"

#include <kImageAnnotator/KImageAnnotator.h>

#include <QCloseEvent>
#include <QFileInfo>
#include <QMouseEvent>
#include <QGuiApplication>
#include <QMessageBox>
#include <QScreen>
#include <QGraphicsView>
#include <QActionGroup>
#include <QLayout>
#include <QSpinBox>
#include <QTimer>
#include <QToolButton>

namespace {

const QString kGeometryKey = QStringLiteral("editor/geometry");
const QString kRulersKey = QStringLiteral("editor/rulers");

} // namespace

AnnotatorWindow::AnnotatorWindow(const QImage &image, QWidget *parent)
    : AnnotatorWindow(image, QString(), parent)
{
}

AnnotatorWindow::AnnotatorWindow(const QImage &image, const QString &filePath, QWidget *parent)
    : QMainWindow(parent)
    , ui(std::make_unique<Ui::AnnotatorWindow>())
    , m_devicePixelRatio(image.devicePixelRatio())
    , m_filePath(filePath)
{
    ui->setupUi(this);
    setAttribute(Qt::WA_DeleteOnClose);

    // A capture is handed back by Done; a file is saved back to itself, with
    // Ctrl+S as in any editor (Save As moves to Ctrl+Shift+S).
    const bool editingFile = !m_filePath.isEmpty();
    ui->actionDone->setVisible(!editingFile);
    ui->actionSave->setVisible(editingFile);
    ui->actionSave->setEnabled(editingFile);
    if (editingFile) {
        ui->actionSave->setShortcut(QKeySequence::Save);
        ui->actionSaveAs->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S));
        ui->actionSaveAs->setIcon(QIcon(QStringLiteral(":/icons/file_save.svg")));
    }

    m_annotator = new kImageAnnotator::KImageAnnotator;
    m_annotator->setTabBarAutoHide(true);
    m_annotator->setSmoothPathEnabled(true);
    // Persist each tool's color, width, font, shadow, fill, opacity... and the
    // selected tool (kImageAnnotator stores them in our settings file, see SettingsStore).
    m_annotator->setSaveToolSelection(true);
    // Edit in device pixels: every annotation lands on exact image pixels.
    // kImageAnnotator fills its canvas white, on screen and in the result. A
    // transparent canvas keeps transparency and shows the checkerboard
    // instead, for every image: what shows as transparent (the capture's own
    // transparency, or space that annotations add around it) is saved so.
    m_annotator->setCanvasColor(Qt::transparent);
    QImage pixels = image;
    pixels.setDevicePixelRatio(1.0);
    m_annotator->loadImage(QPixmap::fromImage(pixels));
    setCentralWidget(m_annotator);
    connect(m_annotator, &kImageAnnotator::KImageAnnotator::imageChanged, this, [this] { setModified(true); });

    connect(ui->actionDone, &QAction::triggered, this, &AnnotatorWindow::done);
    connect(ui->actionSave, &QAction::triggered, this, &AnnotatorWindow::save);
    // kImageAnnotator's own undo and redo, with their keys window-wide: it
    // handles them itself only while its view has the focus.
    connect(ui->actionUndo, &QAction::triggered, m_annotator->undoAction(), &QAction::trigger);
    connect(ui->actionRedo, &QAction::triggered, m_annotator->redoAction(), &QAction::trigger);
    ui->actionRedo->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_Y), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z)});
    connect(ui->actionSaveAs, &QAction::triggered, this, &AnnotatorWindow::saveAs);
    connect(ui->actionCopy, &QAction::triggered, this, &AnnotatorWindow::copyToClipboard);
    // Image-wide operations are modes of the annotator, not tools in its side bar.
    connect(ui->actionCrop, &QAction::triggered, m_annotator, &kImageAnnotator::KImageAnnotator::showCropper);
    connect(ui->actionCut, &QAction::triggered, m_annotator, &kImageAnnotator::KImageAnnotator::showCutter);
    connect(ui->actionResize, &QAction::triggered, m_annotator, &kImageAnnotator::KImageAnnotator::showScaler);
    connect(ui->actionRotate, &QAction::triggered, m_annotator, &kImageAnnotator::KImageAnnotator::showRotator);
    connect(ui->actionCanvas, &QAction::triggered, m_annotator,
            &kImageAnnotator::KImageAnnotator::showCanvasModifier);

    for (QAction *action : {ui->actionDone, ui->actionSave, ui->actionSaveAs, ui->actionCopy, ui->actionUndo,
                            ui->actionRedo, ui->actionCrop, ui->actionCut, ui->actionResize, ui->actionRotate,
                            ui->actionCanvas, ui->actionRulers})
        m_icons.add(action);
    m_icons.apply(palette().color(QPalette::ButtonText));
    updateToolTips();
    updateTitle();
    if (!restoreGeometry(SettingsStore::open().value(kGeometryKey).toByteArray()))
        fitToScreen();

    // Once shown on its screen, start at one image pixel per device pixel.
    QTimer::singleShot(0, this, &AnnotatorWindow::showPixelExact);

    // The view frames what will be saved while the pointer is over it (see
    // cmake/PatchImageAnnotator.cmake).
    const auto views = m_annotator->findChildren<QGraphicsView *>();
    for (QGraphicsView *view : views) {
        if (qstrcmp(view->metaObject()->className(), "kImageAnnotator::AnnotationView") == 0) {
            view->viewport()->setMouseTracking(true);
            view->viewport()->installEventFilter(this);
            if (!m_view)
                m_view = view;
            if (!m_rulers)
                m_rulers = new CanvasRulers(view);
        }
    }

    // Rulers and guides, as last left. Their button and the hand sit with
    // the drawing tools in the annotator's tool box, as more of its buttons.
    addAction(ui->actionRulers); // Ctrl+R wherever the button is
    ui->actionRulers->setEnabled(m_rulers != nullptr);
    const auto widgets = m_annotator->findChildren<QWidget *>();
    for (QWidget *widget : widgets) {
        if (qstrcmp(widget->metaObject()->className(), "kImageAnnotator::ToolPicker") != 0 || !widget->layout())
            continue;
        const auto *tool = widget->findChild<QToolButton *>();
        const auto addButton = [&](QAction *action) {
            auto *button = new QToolButton(widget);
            button->setDefaultAction(action);
            button->setAutoRaise(true);
            if (tool) {
                button->setIconSize(tool->iconSize());
                button->setMinimumSize(tool->sizeHint());
            }
            widget->layout()->addWidget(button);
        };
        // The hand is one of the tools: picking it (in their group) unpicks
        // the others, and picking another leaves it. To the annotator it is
        // Select, whose clicks the view keeps to itself while dragging.
        auto *group = widget->findChild<QActionGroup *>();
        if (group && m_view) {
            m_handAction = new QAction(QIcon(QStringLiteral(":/icons/pan_hand.svg")), tr("Hand"), this);
            m_handAction->setCheckable(true);
            m_handAction->setToolTip(tr("Hand: drag the image to move it in the window (or hold Space and drag)"));
            group->addAction(m_handAction);
            connect(group, &QActionGroup::triggered, this,
                    [this](QAction *action) { m_view->setProperty("glimpseHandTool", action == m_handAction); });
            connect(m_handAction, &QAction::toggled, this, [this](bool on) {
                if (!on)
                    m_view->setProperty("glimpseHandTool", false);
            });
            m_icons.add(m_handAction);
            addButton(m_handAction);
            // Right after Select (the first button): the other tools that
            // follow it move behind the hand.
            QLayout *layout = widget->layout();
            const int behind = layout->count() - 2; // all but Select and the hand
            for (int i = 0; i < behind; ++i)
                layout->addItem(layout->takeAt(1));
        }
        addButton(ui->actionRulers);
        break;
    }
    m_icons.apply(palette().color(QPalette::ButtonText));
    if (m_rulers) {
        connect(ui->actionRulers, &QAction::toggled, this, [this](bool on) {
            m_rulers->setVisible(on);
            SettingsStore::open().setValue(kRulersKey, on);
        });
        connect(m_rulers, &CanvasRulers::hideRequested, ui->actionRulers, [this] { ui->actionRulers->setChecked(false); });
        ui->actionRulers->setChecked(SettingsStore::open().value(kRulersKey, false).toBool());
    }
}

void AnnotatorWindow::showPixelExact()
{
    // The image is edited in device pixels (so exports keep full resolution),
    // which kImageAnnotator shows at 100% = one image pixel per *logical*
    // pixel; on a scaled display that resamples it (blur, jaggies). Scaling the
    // view by exactly 1 / devicePixelRatio maps it 1:1 to the screen.
    // kImageAnnotator has no public zoom API and rounds zoom to 10% steps, so
    // set its view's transform directly and only mirror the value in its
    // ZoomPicker (signals blocked, or it would re-apply the rounded value).
    const qreal dpr = devicePixelRatioF();
    if (qFuzzyCompare(dpr, 1.0))
        return;

    const auto views = m_annotator->findChildren<QGraphicsView *>();
    for (QGraphicsView *view : views) {
        if (qstrcmp(view->metaObject()->className(), "kImageAnnotator::AnnotationView") == 0 && view->isVisible()) {
            view->resetTransform();
            view->scale(1.0 / dpr, 1.0 / dpr);
            break;
        }
    }

    const auto widgets = m_annotator->findChildren<QWidget *>();
    for (QWidget *widget : widgets) {
        if (qstrcmp(widget->metaObject()->className(), "kImageAnnotator::ZoomPicker") != 0 || !widget->isVisible())
            continue;
        if (auto *box = widget->findChild<QSpinBox *>()) {
            const QSignalBlocker blocker(box);
            box->setValue(qRound(100.0 / dpr));
        }
        break;
    }
}

AnnotatorWindow::~AnnotatorWindow() = default;

bool AnnotatorWindow::eventFilter(QObject *watched, QEvent *event)
{
    // The saved area's frame shows while the pointer is over that area (or
    // within a few pixels of it); the view repaints only when that changes.
    auto *viewport = qobject_cast<QWidget *>(watched);
    if (viewport && (event->type() == QEvent::MouseMove || event->type() == QEvent::Enter
                     || event->type() == QEvent::Leave)) {
        bool framed = false;
        if (event->type() != QEvent::Leave) {
            const QPointF pos = event->type() == QEvent::Enter ? static_cast<QEnterEvent *>(event)->position()
                                                              : static_cast<QMouseEvent *>(event)->position();
            const QRectF canvas = viewport->property("glimpseCanvas").toRectF();
            framed = canvas.adjusted(-4, -4, 4, 4).contains(pos);
        }
        if (framed != viewport->property("glimpseFramed").toBool()) {
            viewport->setProperty("glimpseFramed", framed);
            viewport->update();
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void AnnotatorWindow::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::LanguageChange) {
        ui->retranslateUi(this);
        updateToolTips();
        updateTitle();
    } else if (event->type() == QEvent::PaletteChange) {
        m_icons.apply(palette().color(QPalette::ButtonText));
    }
    QMainWindow::changeEvent(event);
}

void AnnotatorWindow::closeEvent(QCloseEvent *event)
{
    if (m_modified && !m_filePath.isEmpty()) {
        const auto answer = QMessageBox::question(
            this, windowTitle(), tr("Save the changes to %1?").arg(QFileInfo(m_filePath).fileName()),
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
        if (answer == QMessageBox::Cancel || (answer == QMessageBox::Save && !save())) {
            event->ignore();
            return;
        }
    } else if (m_modified && !m_finished) {
        const auto answer = QMessageBox::question(
            this, windowTitle(), tr("Apply your edits to the capture before closing the editor?"),
            QMessageBox::Apply | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Apply);
        if (answer == QMessageBox::Cancel) {
            event->ignore();
            return;
        }
        if (answer == QMessageBox::Apply) {
            m_finished = true;
            emit finished(editedImage());
        }
    }
    SettingsStore::open().setValue(kGeometryKey, saveGeometry());
    event->accept();
}

QImage AnnotatorWindow::editedImage() const
{
    QImage image = m_annotator->image();
    image.setDevicePixelRatio(m_devicePixelRatio);
    return image;
}

void AnnotatorWindow::done()
{
    m_finished = true;
    emit finished(editedImage());
    close();
}

bool AnnotatorWindow::save()
{
    if (m_filePath.isEmpty())
        return saveAs();
    const QImage image = editedImage();
    // A format Qt cannot write (GIF...), or transparency where the format has
    // none (JPEG...): it goes to a new file instead.
    if (!ImageActions::canWrite(image, m_filePath))
        return saveAs();
    if (!ImageActions::write(this, image, m_filePath, ui->actionSave->text()))
        return false;
    setModified(false);
    return true;
}

bool AnnotatorWindow::saveAs()
{
    const QString path = ImageActions::saveAs(this, editedImage(), m_filePath);
    if (path.isEmpty())
        return false;
    if (!m_filePath.isEmpty()) {
        // Editing a file: from now on it is the one saved to.
        m_filePath = path;
        setModified(false);
    }
    return true;
}

void AnnotatorWindow::setModified(bool modified)
{
    m_modified = modified;
    if (!m_filePath.isEmpty())
        updateTitle();
}

void AnnotatorWindow::updateTitle()
{
    if (m_filePath.isEmpty())
        return; // the .ui's title
    setWindowTitle(tr("%1[*] - Glimpse Editor").arg(QFileInfo(m_filePath).fileName()));
    setWindowFilePath(m_filePath);
    setWindowModified(m_modified);
}

bool AnnotatorWindow::openFile(const QString &path)
{
    const QImage image = ImageActions::load(nullptr, path);
    if (image.isNull())
        return false;
    auto *window = new AnnotatorWindow(image, QFileInfo(path).absoluteFilePath());
    window->show();
    window->raise();
    window->activateWindow();
    return true;
}

void AnnotatorWindow::copyToClipboard()
{
    ImageActions::copyToClipboard(editedImage());
}

void AnnotatorWindow::updateToolTips()
{
    for (QAction *action : {ui->actionDone, ui->actionSave, ui->actionSaveAs, ui->actionCopy, ui->actionUndo, ui->actionRedo,
                            ui->actionRulers}) {
        QString text = action->toolTip();
        text.remove(QStringLiteral("..."));
        action->setToolTip(QStringLiteral("%1  (%2)").arg(text, action->shortcut().toString(QKeySequence::NativeText)));
    }
}

void AnnotatorWindow::fitToScreen()
{
    const QScreen *screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    const QRect available = screen->availableGeometry();
    resize(available.size() * 0.85);
    move(available.center() - rect().center());
}
