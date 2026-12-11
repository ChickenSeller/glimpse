#pragma once

#include "OcrEngine.h"
#include "plugins/PluginStore.h"

#include <memory>

struct gt_engine; // glimpse_tesseract.h

// Tesseract 5 (LSTM) with the "fast" trained models from tessdata_fast, a
// plugin per language. Tesseract itself is in glimpse-tesseract (its own
// library, the ocr-tesseract plugin), loaded at run time.
class TesseractEngine : public OcrEngine
{
public:
    ~TesseractEngine() override;

    static QString engineId();
    static QString libraryPath(); // empty when the plugin is missing
    static QString unavailableReason();
    static QList<ModelFile> requiredModels(const QStringList &languages);
    // A plugin per language.
    static QList<Plugins::Manifest> modelPlugins();
    static std::unique_ptr<OcrEngine> create(const QStringList &languages, QString *error);

    OcrResult recognize(const QImage &image) override;

private:
    TesseractEngine();

    struct Api;
    Api *m_api = nullptr;
    gt_engine *m_engine = nullptr;
};
