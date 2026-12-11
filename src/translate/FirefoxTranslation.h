#pragma once

#include "ocr/OcrEngine.h" // ModelFile

#include <QList>
#include <QString>
#include <QStringList>

// Offline translation with Firefox's engine, the plugin translate-firefox
// (bergamot/): its models, which of them a text needs and the translation
// are all the plugin's. See PluginTranslator.
namespace FirefoxTranslation {

QString engineId();
// Why the engine cannot run here (its plugin is missing); empty if it can.
QString unavailableReason();
// Files still to download for translating `texts` into `target`. Sets
// `unsupported` (and returns nothing) when no model can.
QList<ModelFile> missingModels(const QStringList &texts, const QString &target, QString *unsupported);
// Blocking: call off the GUI thread, after the models are downloaded.
QStringList translate(const QStringList &texts, const QString &target, QString *error);
void release();

} // namespace FirefoxTranslation
