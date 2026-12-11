// glimpse-tesseract: Tesseract 5 (LSTM) as a Glimpse engine plugin
// (plugin-api/glimpse_plugin.h). Each language is a model plugin of its own,
// a folder with <language>.traineddata. Uses Glimpse's Qt (images).

#include "glimpse_plugin.h"

#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QPainter>
#include <QStringList>

#include <tesseract/baseapi.h>
#include <tesseract/resultiterator.h>

#include <cstring>
#include <memory>

namespace {

// Pixels of blank margin around the image; Tesseract misses text touching the edge.
constexpr int kBorder = 12;

void setError(char *err, int size, const QString &message)
{
    if (!err || size <= 0)
        return;
    const QByteArray utf8 = message.toUtf8();
    std::strncpy(err, utf8.constData(), size_t(size) - 1);
    err[size - 1] = '\0';
}

// Screen text is small and often light-on-dark. Tesseract does best on dark
// text on a light background at roughly 2x typical screen size.
QImage prepare(const QImage &source, int scale)
{
    QImage gray = source.convertToFormat(QImage::Format_Grayscale8);

    qint64 sum = 0;
    for (int y = 0; y < gray.height(); ++y) {
        const uchar *row = gray.constScanLine(y);
        for (int x = 0; x < gray.width(); ++x)
            sum += row[x];
    }
    if (gray.width() * gray.height() > 0 && sum / (qint64(gray.width()) * gray.height()) < 128)
        gray.invertPixels();

    if (scale > 1)
        gray = gray.scaled(gray.size() * scale, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);

    QImage padded(gray.width() + 2 * kBorder, gray.height() + 2 * kBorder, QImage::Format_Grayscale8);
    padded.fill(255);
    QPainter(&padded).drawImage(kBorder, kBorder, gray);
    return padded;
}

} // namespace

struct gp_ocr {
    tesseract::TessBaseAPI api;
};

extern "C" {

GP_EXPORT void gp_get_info(gp_info *info)
{
    info->api = GP_API_VERSION;
    info->capabilities = GP_OCR;
    info->ocr_output = GP_OCR_LINES;
    info->name = "Tesseract engine";
    info->details = "Tesseract " GLIMPSE_TESSERACT_VERSION;
    info->platform = GLIMPSE_PLUGIN_PLATFORM;
    info->qt = QT_VERSION_STR;
}

GP_EXPORT gp_ocr *gp_ocr_open(const char *, const char *const *model_dirs, int model_count, const char *, int *code,
                              char *err, int err_size)
{
    // Tesseract reads <data path><language>.traineddata for each language of
    // "a+b". The language plugins lie side by side, so their common folder is
    // the data path and each language is named through its own folder:
    // "ocr-tesseract-chi_sim/chi_sim".
    QString datapath;
    QStringList languages;
    for (int i = 0; i < model_count; ++i) {
        const QDir dir(QString::fromUtf8(model_dirs[i]));
        const QFileInfoList data = dir.entryInfoList({QStringLiteral("*.traineddata")}, QDir::Files);
        const QString parent = QFileInfo(dir.absolutePath()).absolutePath();
        if (data.isEmpty() || (!datapath.isEmpty() && parent != datapath)) {
            *code = GP_ERROR_MODEL;
            setError(err, err_size, QStringLiteral("No usable language data in %1.").arg(QDir::toNativeSeparators(dir.path())));
            return nullptr;
        }
        datapath = parent;
        languages << dir.dirName() + QLatin1Char('/') + data.first().completeBaseName();
    }
    if (languages.isEmpty()) {
        *code = GP_ERROR_MODEL;
        setError(err, err_size, QStringLiteral("No language given."));
        return nullptr;
    }

    auto ocr = std::make_unique<gp_ocr>();
    const QByteArray path = QDir::toNativeSeparators(datapath + QLatin1Char('/')).toLocal8Bit();
    const QByteArray language = languages.join(QLatin1Char('+')).toLocal8Bit();
    if (ocr->api.Init(path.constData(), language.constData(), tesseract::OEM_LSTM_ONLY) != 0) {
        *code = GP_ERROR_MODEL;
        setError(err, err_size, QStringLiteral("Tesseract could not load its language data (%1).").arg(QString::fromLocal8Bit(language)));
        return nullptr;
    }
    ocr->api.SetPageSegMode(tesseract::PSM_AUTO);
    *code = GP_OK;
    return ocr.release();
}

GP_EXPORT int gp_ocr_recognize(gp_ocr *ocr, const gp_image *image, gp_region_fn region, void *context, char *err,
                               int err_size)
{
    const QImage source(image->pixels, image->width, image->height, image->stride, QImage::Format_RGB32);
    // HiDPI captures already have enough pixels per glyph.
    const int scale = image->scale >= 1.75 ? 1 : 2;
    const QImage input = prepare(source, scale);

    ocr->api.SetImage(input.constBits(), input.width(), input.height(), 1, int(input.bytesPerLine()));
    ocr->api.SetSourceResolution(int(96 * image->scale * scale));
    if (ocr->api.Recognize(nullptr) != 0) {
        setError(err, err_size, QStringLiteral("Tesseract failed to recognize the image."));
        return GP_ERROR;
    }
    std::unique_ptr<tesseract::ResultIterator> it(ocr->api.GetIterator());
    if (!it)
        return GP_OK;
    const auto level = tesseract::RIL_TEXTLINE;
    do {
        const std::unique_ptr<char[]> text(it->GetUTF8Text(level));
        if (!text)
            continue;
        int left = 0, top = 0, right = 0, bottom = 0;
        it->BoundingBox(level, &left, &top, &right, &bottom);
        // Back to the image's pixels: without the margin, at its scale.
        const QRect box(QPoint((left - kBorder) / scale, (top - kBorder) / scale),
                        QPoint((right - kBorder) / scale, (bottom - kBorder) / scale));
        region(context, text.get(), box.x(), box.y(), box.width(), box.height(),
               it->IsAtBeginningOf(tesseract::RIL_BLOCK) ? GP_BLOCK_START : 0);
    } while (it->Next(level));
    return GP_OK;
}

GP_EXPORT void gp_ocr_close(gp_ocr *ocr)
{
    if (ocr) {
        ocr->api.End();
        delete ocr;
    }
}

} // extern "C"
