#pragma once

#include "CaptureMode.h"

#include <QByteArray>
#include <QColor>
#include <QKeySequence>
#include <QList>
#include <QString>
#include <QStringList>

// Typed access to the persisted settings (kept where SettingsStore says).
namespace AppSettings {

QKeySequence defaultHotkey(CaptureMode mode);
// The configured global hotkey; empty when the user disabled it.
QKeySequence hotkey(CaptureMode mode);
void setHotkey(CaptureMode mode, const QKeySequence &key);

// The toolbar's buttons in order, by id (toolbarItemId(), "delay" for the
// delay button, "open" for opening images), and whether each is shown. Every button is listed: ones
// added by a newer Glimpse join the end, shown.
struct ToolbarItem {
    QString id;
    bool visible = true;
};
inline const QString kDelayItemId = QStringLiteral("delay");
inline const QString kOpenItemId = QStringLiteral("open");
QString toolbarItemId(CaptureMode mode);
QList<ToolbarItem> defaultToolbarItems();
QList<ToolbarItem> toolbarItems();
void setToolbarItems(const QList<ToolbarItem> &items);
// The toolbar's size in percent (kToolbarScaleMin..Max, 100 = 24 px icons),
// and the icon size that makes.
inline constexpr int kToolbarScaleMin = 50;
inline constexpr int kToolbarScaleMax = 200;
int toolbarScale();
void setToolbarScale(int percent);
int toolbarIconSize();

// UI language code (see Language); empty follows the system language.
QString language();
void setLanguage(const QString &code);

// Whether captures show Glimpse's own toolbar and the mouse pointer.
bool captureIncludesToolbar();
void setCaptureIncludesToolbar(bool include);
bool captureIncludesCursor();
void setCaptureIncludesCursor(bool include);
// Whether each capture also goes to the clipboard right away.
bool copyCapturesToClipboard();
void setCopyCapturesToClipboard(bool copy);
// Whether a region or window, once picked, waits to be adjusted (handles,
// arrow keys) and confirmed with Enter or a double-click, or Ctrl+C to copy.
bool adjustSelection();
void setAdjustSelection(bool adjust);
// Scrolling capture's preview of the stitched image beside the area, and how
// opaque it is (percent).
bool scrollPreview();
void setScrollPreview(bool show);
int scrollPreviewOpacity();
void setScrollPreviewOpacity(int percent);
// Whether scrolling capture last scrolled to the right rather than down (the
// panel's Horizontal button); the next one starts that way.
bool scrollHorizontal();
void setScrollHorizontal(bool horizontal);
// Whether it last scrolled both ways (the panel's Both Ways button), which
// goes before scrollHorizontal().
bool scrollBothWays();
void setScrollBothWays(bool bothWays);
// What fills a freehand capture outside the drawn outline: transparent by
// default, or a solid color (kept while transparency is switched on).
bool freehandTransparent();
void setFreehandTransparent(bool transparent);
QColor freehandColor();
void setFreehandColor(const QColor &color);
// The fill actually used: Qt::transparent or the color.
QColor freehandFill();

// Screen recording: what is painted into the video, its frame rate (one of
// recordFrameRates()) and where videos are saved.
bool recordHighlightCursor();
void setRecordHighlightCursor(bool on);
bool recordShowClicks();
void setRecordShowClicks(bool on);
bool recordShowKeys();
void setRecordShowKeys(bool on);
// 0: key labels, 1: full keyboard, 2: both (ScreenRecorder::KeyStyle order).
int recordKeyStyle();
void setRecordKeyStyle(int style);
// ScreenRecorder::KeyPosition, as a number.
int recordKeyPosition();
void setRecordKeyPosition(int position);
QList<int> recordFrameRates();
int recordFrameRate();
void setRecordFrameRate(int rate);
// Linux: videos twice the size with every pixel's own color (see
// ScreenRecorder::Options::fullColor).
bool recordFullColor();
void setRecordFullColor(bool on);
// Sound in recordings: a microphone (its QAudioDevice id; empty for the
// system's default input) and what the computer plays. Both off by default.
bool recordMicrophone();
void setRecordMicrophone(bool on);
QByteArray recordMicrophoneDevice();
void setRecordMicrophoneDevice(const QByteArray &id);
bool recordSystemAudio();
void setRecordSystemAudio(bool on);

// The one folder Glimpse saves into ("output" next to the program by default);
// each kind of file has its own subfolder in it: "Save As..." for captures
// starts in Screenshots, recordings go to Recordings.
QString defaultSaveFolder();
QString saveFolder();
void setSaveFolder(const QString &folder);
QString screenshotFolder(const QString &base = saveFolder());
QString recordFolder(const QString &base = saveFolder());

// Screenshot translation: engine (see Translate::engineIds()), target
// language, and the user's API key per engine (stored in plain text in the
// user's settings).
QString translateEngine();
void setTranslateEngine(const QString &engine);
QString translateTarget();
void setTranslateTarget(const QString &target);
QString translateKey(const QString &engine);
void setTranslateKey(const QString &engine, const QString &key);
// The model chosen for an engine plugin that offers a choice (see
// PluginTranslator::choices); its default when none is.
QString translateModel(const QString &engine);
void setTranslateModel(const QString &engine, const QString &model);
QString microsoftTranslatorRegion();
void setMicrosoftTranslatorRegion(const QString &region);
// The OpenAI-compatible engine: the API's base address ("https://.../v1")
// and the model to ask for.
QString openAiUrl();
void setOpenAiUrl(const QString &url);
QString openAiModel();
void setOpenAiModel(const QString &model);
// The user's own prompt for a language-model engine; empty: the default
// (see Translate::defaultPrompt()).
QString translatePrompt(const QString &engine);
void setTranslatePrompt(const QString &engine, const QString &prompt);

// Seconds to wait before every capture (0 = none), set from the toolbar.
int captureDelay();
void setCaptureDelay(int seconds);

// Text recognition: engine id (see Ocr::engineIds()) and language codes.
QString ocrEngine();
void setOcrEngine(const QString &engine);
QStringList ocrLanguages();
void setOcrLanguages(const QStringList &languages);

} // namespace AppSettings
