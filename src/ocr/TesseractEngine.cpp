#include "TesseractEngine.h"

#include "PluginOcrEngine.h"
#include "plugins/Engine.h"

#include <QCoreApplication>
#include <QDir>

namespace {

const QString kEnginePlugin = QStringLiteral("ocr-tesseract");
// tessdata_fast's release.
const QString kModelVersion = QStringLiteral("4.1.0");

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

// Each language is a plugin of its own: ocr-tesseract-chi_sim, ...
QString modelPlugin(const QString &traineddata)
{
    return kEnginePlugin + QLatin1Char('-') + traineddata;
}

} // namespace

namespace TesseractEngine {

QString engineId()
{
    return kEnginePlugin;
}

QString unavailableReason()
{
    if (Plugins::engineLibrary(kEnginePlugin).isEmpty())
        return QCoreApplication::translate("Ocr", "Needs the Tesseract engine plugin.");
    return Plugins::engineUnusableReason(kEnginePlugin);
}

QList<ModelFile> requiredModels(const QStringList &languages)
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

QList<Plugins::Manifest> modelPlugins()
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

std::unique_ptr<OcrEngine> create(const QStringList &languages, QString *error)
{
    QStringList dirs;
    for (const QString &language : languages)
        dirs << Plugins::directory(modelPlugin(traineddataName(language)));
    if (dirs.isEmpty())
        dirs << Plugins::directory(modelPlugin(QStringLiteral("eng")));
    return PluginOcrEngine::create(kEnginePlugin, dirs, error);
}

} // namespace TesseractEngine
