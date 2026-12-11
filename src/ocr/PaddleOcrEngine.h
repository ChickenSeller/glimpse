#pragma once

#include "OcrEngine.h"
#include "plugins/PluginStore.h"

// PaddleOCR (PP-OCRv6 small, official ONNX export): one recognition model
// covers Chinese (Simplified and Traditional), Japanese, English and French.
// The engine is the plugin ocr-paddle (plugin-src/paddle/, ONNX Runtime);
// the model is a plugin of its own. Recognition runs in PluginOcrEngine.
namespace PaddleOcrEngine {

QString engineId();
// Why the engine plugin cannot be used here; empty if it can.
QString unavailableReason();
// The model's files, and its plugin.
QList<ModelFile> requiredModels();
Plugins::Manifest modelPlugin();
std::unique_ptr<OcrEngine> create(QString *error);

} // namespace PaddleOcrEngine
