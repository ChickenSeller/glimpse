#pragma once

#include "OcrEngine.h"

namespace Plugins {
class Engine;
}
struct gp_ocr;

// Text recognition by an engine plugin (plugin-api/glimpse_plugin.h). What
// it finds becomes lines here: as they are when it gives lines, ordered into
// rows and joined (but not across columns) when it gives segments.
class PluginOcrEngine : public OcrEngine
{
public:
    // Engine plugin `engine` with the model plugins in `modelDirs`. Null with
    // `error` set when it cannot be used.
    static std::unique_ptr<OcrEngine> create(const QString &engine, const QStringList &modelDirs, QString *error);
    ~PluginOcrEngine() override;

    OcrResult recognize(const QImage &image) override;

private:
    PluginOcrEngine() = default;

    Plugins::Engine *m_engine = nullptr;
    gp_ocr *m_ocr = nullptr;
};
