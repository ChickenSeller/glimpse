#pragma once

#include "ocr/OcrEngine.h" // ModelFile
#include "plugins/Engine.h"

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
    QString model;      // a model id of the engine, or empty: the engine's choice
    QString prompt;     // instructions for models that take them; empty: the engine's own
};

// The engine plugins that translate, installed or Glimpse's own to install.
QStringList engines();
bool isEngine(const QString &engine);

// The models of `engine` the user chooses from (GP_MODEL_CHOICE), the
// default first; none while its plugin is missing.
QList<Plugins::ModelInfo> choices(const QString &engine);
QString defaultChoice(const QString &engine);
// The model's name, or its id when unknown.
QString choiceName(const QString &engine, const QString &model);
// Whether `engine` takes instructions (its setting "prompt") with `model`
// (empty: its default): not a model made for translation.
bool takesPrompt(const QString &engine, const QString &model);

// Why engine `engine` cannot translate here (its plugin is missing or
// unusable); empty if it can.
QString unavailableReason(const QString &engine);

// The files still to download for `request`. Empty with `unsupported` set
// when the engine has no model for it.
QList<ModelFile> missingModels(const QString &engine, const Request &request, QString *unsupported);

// Blocking: call off the GUI thread, once the models are there. Calls for an
// engine are serialized; what it loaded is kept until release(), or until
// its settings change.
QStringList translate(const QString &engine, const Request &request, QString *error);

// Lets the engine free what it loaded, unless it is translating.
void release(const QString &engine);

} // namespace PluginTranslator
