#include "TesseractEngine.h"

#include "ModelStore.h"
#include "plugins/PluginStore.h"

#include <QCoreApplication>
#include <QDir>
#include <QLibrary>
#include <QMutex>
#include <QPainter>

#include "glimpse_tesseract.h"

namespace {

// Pixels of blank margin around the image; Tesseract misses text touching the edge.
constexpr int kBorder = 12;

QString traineddataName(const QString &language)
{
    if (language == QLatin1String("zh_CN"))
        return QStringLiteral("chi_sim");
    if (language == QLatin1String("zh_TW"))
        return QStringLiteral("chi_tra");
    if (language == QLatin1String("ja"))
        return QStringLiteral("jpn");
    if (language == QLatin1String("fr"))
        return QStringLiteral("fra");
    return QStringLiteral("eng");
}

const QString kEnginePlugin = QStringLiteral("ocr-tesseract");
// tessdata_fast's release.
const QString kModelVersion = QStringLiteral("4.1.0");

// Each language is a plugin of its own: ocr-tesseract-chi_sim, ...
QString modelPlugin(const QString &traineddata)
{
    return kEnginePlugin + QLatin1Char('-') + traineddata;
}

// Tesseract reads <data path><language>.traineddata, for each language of
// "a+b": with the plugins' folder as the data path, a language is named by
// its plugin's folder, "ocr-tesseract-chi_sim/chi_sim".
QString dataDir()
{
    return Plugins::folder();
}

QString languagePath(const QString &traineddata)
{
    return modelPlugin(traineddata) + QLatin1Char('/') + traineddata;
}

// Screen text is small and often light-on-dark. Tesseract does best on dark
// text on a light background at roughly 2x typical screen size.
QImage prepare(const QImage &source, int scale)
{
    QImage gray = source.convertToFormat(QImage::Format_Grayscale8);
    gray.setDevicePixelRatio(1.0);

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

// glimpse-tesseract's C interface, resolved from the engine plugin.
struct TesseractEngine::Api {
    QLibrary library;
    decltype(&gt_api_version) apiVersion = nullptr;
    decltype(&gt_create) create = nullptr;
    decltype(&gt_free) free = nullptr;
    decltype(&gt_recognize) recognize = nullptr;

    static Api *instance(QString *error)
    {
        static QMutex mutex;
        static Api api;
        static QString loadError;
        QMutexLocker lock(&mutex);
        if (!api.create && loadError.isEmpty())
            api.load(&loadError);
        if (!api.create && error)
            *error = loadError.isEmpty() ? TesseractEngine::unavailableReason() : loadError;
        return api.create ? &api : nullptr;
    }

private:
    void load(QString *error)
    {
        const QString path = TesseractEngine::libraryPath();
        if (path.isEmpty())
            return; // the plugin is missing: said by unavailableReason()
        library.setFileName(path);
        if (!library.load()) {
            *error = QCoreApplication::translate("Ocr", "The Tesseract engine could not be loaded: %1").arg(library.errorString());
            return;
        }
        apiVersion = reinterpret_cast<decltype(apiVersion)>(library.resolve("gt_api_version"));
        create = reinterpret_cast<decltype(create)>(library.resolve("gt_create"));
        free = reinterpret_cast<decltype(free)>(library.resolve("gt_free"));
        recognize = reinterpret_cast<decltype(recognize)>(library.resolve("gt_recognize"));
        if (!apiVersion || !create || !free || !recognize || apiVersion() != GT_API_VERSION) {
            create = nullptr;
            *error = QCoreApplication::translate("Ocr", "This Tesseract engine plugin does not fit this Glimpse.");
        }
    }
};

TesseractEngine::TesseractEngine() = default;

TesseractEngine::~TesseractEngine()
{
    if (m_engine)
        m_api->free(m_engine);
}

QString TesseractEngine::engineId()
{
    return kEnginePlugin;
}

QString TesseractEngine::libraryPath()
{
#ifdef Q_OS_WIN
    return Plugins::enginePath(kEnginePlugin, QStringLiteral("glimpse-tesseract.dll"));
#else
    return Plugins::enginePath(kEnginePlugin, QStringLiteral("libglimpse-tesseract.so"));
#endif
}

QString TesseractEngine::unavailableReason()
{
    return libraryPath().isEmpty() ? QCoreApplication::translate("Ocr", "Needs the Tesseract engine plugin.") : QString();
}

QList<ModelFile> TesseractEngine::requiredModels(const QStringList &languages)
{
    QList<ModelFile> files;
    for (const QString &language : languages) {
        const QString traineddata = traineddataName(language);
        const QString name = traineddata + QStringLiteral(".traineddata");
        files << ModelFile{name,
                           QUrl(QStringLiteral("https://raw.githubusercontent.com/tesseract-ocr/tessdata_fast/main/")
                                + name),
                           QDir(Plugins::directory(modelPlugin(traineddata))).filePath(name), {},
                           modelPlugin(traineddata)};
    }
    return files;
}

QList<Plugins::Manifest> TesseractEngine::modelPlugins()
{
    QList<Plugins::Manifest> list;
    const QStringList languages = Ocr::supportedLanguages();
    for (const QString &language : languages) {
        const QString traineddata = traineddataName(language);
        Plugins::Manifest m;
        m.id = modelPlugin(traineddata);
        m.version = kModelVersion;
        m.kind = Plugins::Kind::Model;
        m.engine = kEnginePlugin;
        m.name = QCoreApplication::translate("Ocr", "Tesseract language: %1").arg(Ocr::languageName(language));
        m.files << Plugins::File{traineddata + QStringLiteral(".traineddata")};
        list << m;
    }
    return list;
}

std::unique_ptr<OcrEngine> TesseractEngine::create(const QStringList &languages, QString *error)
{
    QStringList models;
    for (const QString &language : languages)
        models << languagePath(traineddataName(language));
    if (models.isEmpty())
        models << languagePath(QStringLiteral("eng"));

    Api *api = Api::instance(error);
    if (!api)
        return nullptr;
    std::unique_ptr<TesseractEngine> engine(new TesseractEngine);
    engine->m_api = api;
    const QByteArray path = QDir::toNativeSeparators(dataDir() + QLatin1Char('/')).toLocal8Bit();
    const QByteArray language = models.join(QLatin1Char('+')).toLatin1();
    char message[512] = {};
    engine->m_engine = api->create(path.constData(), language.constData(), message, int(sizeof message));
    if (!engine->m_engine) {
        if (error)
            *error = QString::fromUtf8(message);
        return nullptr;
    }
    return engine;
}

OcrResult TesseractEngine::recognize(const QImage &image)
{
    OcrResult result;
    if (image.isNull())
        return result;

    // HiDPI captures already have enough pixels per glyph.
    const int scale = image.devicePixelRatio() >= 1.75 ? 1 : 2;
    const QImage input = prepare(image, scale);

    struct Lines {
        OcrResult *result;
        int scale;
        bool first = true;
    } lines{&result, scale};
    const auto line = [](void *context, const char *utf8, int left, int top, int right, int bottom, int blockStart) {
        auto *l = static_cast<Lines *>(context);
        const QString text = Ocr::tidyCjkSpacing(QString::fromUtf8(utf8).trimmed());
        if (text.isEmpty())
            return;
        // A blank line between blocks keeps paragraphs apart in the copied text.
        if (!l->first && blockStart)
            l->result->lines << OcrLine{};
        l->first = false;
        const QRect box(QPoint((left - kBorder) / l->scale, (top - kBorder) / l->scale),
                        QPoint((right - kBorder) / l->scale, (bottom - kBorder) / l->scale));
        l->result->lines << OcrLine{text, box};
    };
    if (m_api->recognize(m_engine, input.constBits(), input.width(), input.height(), int(input.bytesPerLine()),
                         int(96 * image.devicePixelRatio() * scale), line, &lines)
        != 0)
        result.error = QCoreApplication::translate("Ocr", "Tesseract failed to recognize the image.");
    return result;
}
