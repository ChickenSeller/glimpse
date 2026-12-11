#include "PluginOcrEngine.h"

#include "plugins/Engine.h"

#include <QCoreApplication>
#include <QDir>

#include <algorithm>
#include <vector>

namespace {

struct Region {
    QString text;
    QRect box;
    int flags;
};

QString failed(const QString &message)
{
    return QCoreApplication::translate("Ocr", "Text recognition failed: %1").arg(message);
}

// Segments into lines: rows by vertical overlap, read left to right, but a
// wide gap starts another line (another column: a sidebar, a table cell).
void assembleSegments(QList<Region> regions, const QImage &image, OcrResult &result)
{
    std::sort(regions.begin(), regions.end(),
              [](const Region &a, const Region &b) { return a.box.center().y() < b.box.center().y(); });
    QList<QList<Region>> rows;
    for (const Region &region : std::as_const(regions)) {
        if (!rows.isEmpty()) {
            const QRect &last = rows.last().last().box;
            const int overlap = std::min(last.bottom(), region.box.bottom()) - std::max(last.top(), region.box.top());
            if (overlap > std::min(last.height(), region.box.height()) / 2) {
                rows.last() << region;
                continue;
            }
        }
        rows << QList<Region>{region};
    }

    QImage rgb = image.convertToFormat(QImage::Format_RGB888);
    rgb.setDevicePixelRatio(image.devicePixelRatio());
    for (QList<Region> &row : rows) {
        std::sort(row.begin(), row.end(), [](const Region &a, const Region &b) { return a.box.left() < b.box.left(); });
        QStringList parts;
        QRect lineBox;
        const auto endLine = [&] {
            if (!parts.isEmpty()) {
                OcrLine line{Ocr::tidyCjkSpacing(parts.join(QLatin1Char(' '))), lineBox};
                Ocr::dropLeadingIcon(rgb, line);
                result.lines << line;
            }
            parts.clear();
            lineBox = {};
        };
        for (const Region &region : std::as_const(row)) {
            // Read with the detector's margin; placed by the ink alone.
            const QRect ink = Ocr::inkBox(rgb, region.box);
            if (!lineBox.isNull() && Ocr::isColumnGap(lineBox, ink))
                endLine();
            if (!region.text.isEmpty())
                parts << region.text;
            lineBox |= ink;
        }
        endLine();
    }
}

// Lines as they come; a blank line between blocks keeps paragraphs apart in
// the copied text.
void takeLines(const QList<Region> &regions, OcrResult &result)
{
    bool first = true;
    for (const Region &region : regions) {
        const QString text = Ocr::tidyCjkSpacing(region.text);
        if (text.isEmpty())
            continue;
        if (!first && (region.flags & GP_BLOCK_START))
            result.lines << OcrLine{};
        first = false;
        result.lines << OcrLine{text, region.box};
    }
}

} // namespace

std::unique_ptr<OcrEngine> PluginOcrEngine::create(const QString &engine, const QStringList &modelDirs, QString *error)
{
    QString problem;
    Plugins::Engine *plugin = Plugins::Engine::get(engine, &problem);
    if (plugin && !plugin->can(GP_OCR))
        problem = QCoreApplication::translate("Ocr", "The engine plugin %1 does not recognize text.").arg(engine);
    if (!plugin || !problem.isEmpty()) {
        if (error)
            *error = problem;
        return nullptr;
    }

    std::vector<QByteArray> dirs;
    std::vector<const char *> dirPointers;
    for (const QString &dir : modelDirs)
        dirs.push_back(QDir(dir).absolutePath().toUtf8());
    for (const QByteArray &dir : dirs)
        dirPointers.push_back(dir.constData());
    const QByteArray pluginDir = plugin->directory().toUtf8();
    int code = GP_OK;
    char message[1024] = {};
    gp_ocr *ocr = plugin->ocrOpen(pluginDir.constData(), dirPointers.data(), int(dirPointers.size()), "", &code, message,
                                  int(sizeof message));
    if (!ocr) {
        if (error)
            *error = code == GP_ERROR_MODEL
                         ? QCoreApplication::translate("Ocr", "The recognition models could not be loaded: %1")
                               .arg(QString::fromUtf8(message))
                         : failed(QString::fromUtf8(message));
        return nullptr;
    }
    std::unique_ptr<PluginOcrEngine> self(new PluginOcrEngine);
    self->m_engine = plugin;
    self->m_ocr = ocr;
    return self;
}

PluginOcrEngine::~PluginOcrEngine()
{
    if (m_ocr)
        m_engine->ocrClose(m_ocr);
}

OcrResult PluginOcrEngine::recognize(const QImage &image)
{
    OcrResult result;
    if (image.isNull())
        return result;
    const QImage pixels = image.convertToFormat(QImage::Format_RGB32);
    const gp_image input{pixels.constBits(), pixels.width(), pixels.height(), int(pixels.bytesPerLine()),
                         image.devicePixelRatio()};
    QList<Region> regions;
    const auto collect = [](void *context, const char *text, int x, int y, int width, int height, int flags) {
        static_cast<QList<Region> *>(context)->append(
            Region{QString::fromUtf8(text).trimmed(), QRect(x, y, width, height), flags});
    };
    char message[1024] = {};
    if (m_engine->ocrRecognize(m_ocr, &input, collect, &regions, message, int(sizeof message)) != GP_OK) {
        result.error = failed(QString::fromUtf8(message));
        return result;
    }
    if (m_engine->info().ocrOutput == GP_OCR_SEGMENTS)
        assembleSegments(regions, image, result);
    else
        takeLines(regions, result);
    return result;
}
