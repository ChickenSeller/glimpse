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
    // Engine plugin `engine` reading `languages`, with its models among the
    // plugins. Null with `error` set when it cannot be used.
    static std::unique_ptr<OcrEngine> create(const QString &engine, const QStringList &languages, QString *error);
    ~PluginOcrEngine() override;

    OcrResult recognize(const QImage &image) override;

private:
    PluginOcrEngine() = default;

    Plugins::Engine *m_engine = nullptr;
    gp_ocr *m_ocr = nullptr;
};
