#pragma once

#include "glimpse_plugin.h"

#include <QLibrary>
#include <QString>

#include <optional>

// Engine plugins as Glimpse loads them: their entry library, through the
// interface of plugin-api/glimpse_plugin.h.
namespace Plugins {

// What an engine plugin says of itself (gp_get_info()).
struct EngineInfo {
    int api = 0;
    int capabilities = 0;
    int ocrOutput = GP_OCR_LINES;
    QString name;
    QString details;
    QString platform;
    QString qt;
};

// The folder and entry library of engine plugin `id`: the installed
// plugin's, else a build's (plugins/ next to the executable, for its tools
// too). Empty when there is none.
QString engineLibrary(const QString &id);

// What engine `id` says of itself, loading its entry only for this. Null
// with `error` set when it is missing or cannot be loaded.
std::optional<EngineInfo> probeEngine(const QString &id, QString *error);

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

    QString directory() const { return m_directory; }
    const EngineInfo &info() const { return m_info; }
    bool can(int capability) const { return (m_info.capabilities & capability) != 0; }

    decltype(&gp_ocr_open) ocrOpen = nullptr;
    decltype(&gp_ocr_recognize) ocrRecognize = nullptr;
    decltype(&gp_ocr_close) ocrClose = nullptr;
    decltype(&gp_translator_open) translatorOpen = nullptr;
    decltype(&gp_translate) translate = nullptr;
    decltype(&gp_translator_close) translatorClose = nullptr;
    decltype(&gp_chat_open) chatOpen = nullptr;
    decltype(&gp_chat_complete) chatComplete = nullptr;
    decltype(&gp_chat_close) chatClose = nullptr;

private:
    Engine() = default;
    bool load(const QString &path, QString *error);

    QLibrary m_library;
    QString m_directory;
    EngineInfo m_info;
};

} // namespace Plugins
