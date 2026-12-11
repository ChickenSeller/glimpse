#include "glimpse_tesseract.h"

#include <tesseract/baseapi.h>
#include <tesseract/resultiterator.h>

#include <cstdio>
#include <memory>

struct gt_engine {
    tesseract::TessBaseAPI api;
};

int gt_api_version(void)
{
    return GT_API_VERSION;
}

gt_engine *gt_create(const char *datapath, const char *languages, char *err, int err_size)
{
    auto engine = std::make_unique<gt_engine>();
    if (engine->api.Init(datapath, languages, tesseract::OEM_LSTM_ONLY) != 0) {
        if (err && err_size > 0)
            std::snprintf(err, size_t(err_size), "Tesseract could not load its language data (%s).", languages);
        return nullptr;
    }
    engine->api.SetPageSegMode(tesseract::PSM_AUTO);
    return engine.release();
}

void gt_free(gt_engine *engine)
{
    if (engine) {
        engine->api.End();
        delete engine;
    }
}

int gt_recognize(gt_engine *engine, const unsigned char *pixels, int width, int height, int bytes_per_line, int dpi,
                 gt_line_callback callback, void *context)
{
    if (!engine || !pixels)
        return -1;
    engine->api.SetImage(pixels, width, height, 1, bytes_per_line);
    engine->api.SetSourceResolution(dpi);
    if (engine->api.Recognize(nullptr) != 0)
        return -1;

    std::unique_ptr<tesseract::ResultIterator> it(engine->api.GetIterator());
    if (!it)
        return 0;
    const auto level = tesseract::RIL_TEXTLINE;
    do {
        const std::unique_ptr<char[]> text(it->GetUTF8Text(level));
        if (!text)
            continue;
        int left = 0, top = 0, right = 0, bottom = 0;
        it->BoundingBox(level, &left, &top, &right, &bottom);
        callback(context, text.get(), left, top, right, bottom, it->IsAtBeginningOf(tesseract::RIL_BLOCK) ? 1 : 0);
    } while (it->Next(level));
    return 0;
}
