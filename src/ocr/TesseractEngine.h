#pragma once

#include "OcrEngine.h"
#include "plugins/PluginStore.h"

// Tesseract 5 (LSTM) with the "fast" trained models from tessdata_fast, a
// plugin per language. The engine is the plugin ocr-tesseract
// (plugin-src/tesseract/); recognition runs in PluginOcrEngine.
namespace TesseractEngine {

QString engineId();
// Why the engine plugin cannot be used here; empty if it can.
QString unavailableReason();
QList<ModelFile> requiredModels(const QStringList &languages);
// A plugin per language.
QList<Plugins::Manifest> modelPlugins();
std::unique_ptr<OcrEngine> create(const QStringList &languages, QString *error);

} // namespace TesseractEngine
