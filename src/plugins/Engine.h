#pragma once

#include "glimpse_plugin.h"

#include <QByteArray>
#include <QLibrary>
#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <optional>

// Engine plugins as Glimpse loads them: their entry library, through the
// interface of plugin-api/glimpse_plugin.h. Everything about an engine
// (names, texts, models) comes from the plugin; Glimpse knows its id only.
namespace Plugins {

// What an engine plugin says of itself (gp_get_info()).
struct EngineInfo {
    int api = 0;
    int capabilities = 0;
    int ocrOutput = GP_OCR_LINES;
    QString name;
    QString description;
    QString details;
    QString platform;
    QString qt;
    QString settingsForm;        // gp_settings_form(): JSON; empty without
    bool settingsWidget = false; // gp_settings_widget() and gp_settings_values()
    bool hasSettings() const { return !settingsForm.isEmpty() || settingsWidget; }
};

// A model an engine plugin offers (gp_list_models()).
struct ModelInfo {
    QString id;
    QString version;
    QString engine;
    QString name;
    QString description;
    int flags = 0;
    struct File {
        QString path;
        QUrl url;
        QByteArray sha256;
        qint64 size = -1;
    };
    QList<File> files;
};

// The engines Glimpse knows, by id: Glimpse's own (offered for download
// before they are installed), then any other engine plugin installed (or
// in a build's plugins/). Their plugins say everything else.
QStringList engineIds();
// The engines of a category (GP_OCR, GP_TRANSLATE): what their plugins say
// they can do, or for one of Glimpse's own not installed, what it will.
QStringList enginesFor(int capability);
// What an engine is called before its plugin is installed: the engine's
// own name ("PaddleOCR"), which needs no translation.
QString engineProductName(const QString &id);
// The engine's name as its plugin gives it (in the interface's language),
// else its product name.
QString engineName(const QString &id);
// The engine's description as its plugin gives it, else a note that it
// comes as a plugin.
QString engineDescription(const QString &id);

// The language the plugins speak (Glimpse's interface language: "en",
// "zh_CN", "ja"); told to every engine loaded, now and later.
void setLanguage(const QString &language);
QString language();

// The entry library of engine plugin `id`: the installed plugin's, else a
// build's (plugins/ next to the executable, for its tools too). Empty when
// there is none.
QString engineLibrary(const QString &id);

// What engine `id` says of itself, loading its entry only for this. Null
// with `error` set when it is missing or cannot be loaded.
std::optional<EngineInfo> probeEngine(const QString &id, QString *error);
// The models engine `id` offers (none when it is not installed).
QList<ModelInfo> engineModels(const QString &id);
// The model `id` of any installed engine.
std::optional<ModelInfo> findModel(const QString &id);

// Why `info` cannot be used by this Glimpse (another interface, system or a
// newer Qt); empty if it can.
QString engineProblem(const EngineInfo &info);
// Why engine `id` cannot be used here; empty if it can.
QString engineUnusableReason(const QString &id);

// A loaded engine plugin, kept for the rest of the run. Thread-safe to get;
// its handles follow the interface's rules.
class Engine
{
public:
    // Loads engine `id` (once), checks it and resolves the functions of its
    // capabilities. Null with `error` set when it cannot be used.
    static Engine *get(const QString &id, QString *error);

    QString id() const { return m_id; }
    QString directory() const { return m_directory; }
    const EngineInfo &info() const { return m_info; }
    bool can(int capability) const { return (m_info.capabilities & capability) != 0; }

    // The model ids a task needs, by the plugin's needs function; `code`
    // and `error` tell why not.
    QStringList ocrNeeds(const QStringList &languages, int *code, QString *error) const;
    QStringList translateNeeds(const gp_translation &translation, int *code, QString *error) const;

    decltype(&gp_set_language) setLanguage = nullptr;
    decltype(&gp_ocr_needs) ocrNeedsFn = nullptr;
    decltype(&gp_ocr_open) ocrOpen = nullptr;
    decltype(&gp_ocr_recognize) ocrRecognize = nullptr;
    decltype(&gp_ocr_close) ocrClose = nullptr;
    decltype(&gp_translate_needs) translateNeedsFn = nullptr;
    decltype(&gp_translator_open) translatorOpen = nullptr;
    decltype(&gp_translate) translate = nullptr;
    decltype(&gp_translator_close) translatorClose = nullptr;
    decltype(&gp_settings_widget) settingsWidget = nullptr; // optional
    decltype(&gp_settings_values) settingsValues = nullptr;

private:
    friend void Plugins::setLanguage(const QString &language);
    Engine() = default;
    bool load(const QString &path, QString *error);

    QLibrary m_library;
    QString m_id;
    QString m_directory;
    EngineInfo m_info;
};

} // namespace Plugins
