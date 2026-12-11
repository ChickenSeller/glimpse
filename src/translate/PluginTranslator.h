#pragma once

#include "ocr/OcrEngine.h" // ModelFile

#include <QString>
#include <QStringList>

// Translation by an engine plugin (plugin-api/glimpse_plugin.h): which
// models a translation needs, and the translation itself. The engine
// decides everything about it; Glimpse passes the request on.
namespace PluginTranslator {

struct Request {
    QStringList texts;
    QString target;     // "zh-Hans", "ja", ...
    QString targetName; // "简体中文"
    QString model;      // a model id of the engine, a model file, or empty: the engine's choice
    QString prompt;     // instructions for models that take them
};

// Why engine `engine` cannot translate here (its plugin is missing or
// unusable); empty if it can.
QString unavailableReason(const QString &engine);

// The files still to download for `request`. Empty with `unsupported` set
// when the engine has no model for it.
QList<ModelFile> missingModels(const QString &engine, const Request &request, QString *unsupported);

// Blocking: call off the GUI thread, once the models are there. Calls for an
// engine are serialized; what it loaded is kept until release().
// `options`: key=value lines for the engine.
QStringList translate(const QString &engine, const Request &request, QString *error, const QString &options = {});

// Lets the engine free what it loaded, unless it is translating.
void release(const QString &engine);

} // namespace PluginTranslator
