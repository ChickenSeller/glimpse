#include "PaddleOcrEngine.h"

#include "PluginOcrEngine.h"
#include "plugins/Engine.h"

#include <QCoreApplication>
#include <QDir>

namespace {

// The engine plugin (ONNX Runtime) and the model plugin.
const QString kEnginePlugin = QStringLiteral("ocr-paddle");
const QString kModelPlugin = QStringLiteral("ocr-paddle-ppocrv6-small");
const QString kModelVersion = QStringLiteral("1.0.0");

const QString kDetFile = QStringLiteral("PP-OCRv6_small_det.onnx");
const QString kRecFile = QStringLiteral("PP-OCRv6_small_rec.onnx");
const QString kDictFile = QStringLiteral("PP-OCRv6_small_rec.yml");

QString modelPath(const QString &file)
{
    return QDir(Plugins::directory(kModelPlugin)).filePath(file);
}

} // namespace

namespace PaddleOcrEngine {

QString engineId()
{
    return kEnginePlugin;
}

QString unavailableReason()
{
    if (Plugins::engineLibrary(kEnginePlugin).isEmpty())
        return QCoreApplication::translate("Ocr", "Needs the PaddleOCR engine plugin.");
    return Plugins::engineUnusableReason(kEnginePlugin);
}

QList<ModelFile> requiredModels()
{
    const QString base = QStringLiteral("https://huggingface.co/PaddlePaddle/%1/resolve/main/%2");
    return {
        {kDetFile, QUrl(base.arg(QStringLiteral("PP-OCRv6_small_det_onnx"), QStringLiteral("inference.onnx"))),
         modelPath(kDetFile), {}, kModelPlugin},
        {kRecFile, QUrl(base.arg(QStringLiteral("PP-OCRv6_small_rec_onnx"), QStringLiteral("inference.onnx"))),
         modelPath(kRecFile), {}, kModelPlugin},
        {kDictFile, QUrl(base.arg(QStringLiteral("PP-OCRv6_small_rec_onnx"), QStringLiteral("inference.yml"))),
         modelPath(kDictFile), {}, kModelPlugin},
    };
}

Plugins::Manifest modelPlugin()
{
    Plugins::Manifest m;
    m.id = kModelPlugin;
    m.version = kModelVersion;
    m.kind = Plugins::Kind::Model;
    m.engine = kEnginePlugin;
    m.name = QCoreApplication::translate("Ocr", "PaddleOCR model (PP-OCRv6 small): Chinese, Japanese, English, French");
    for (const QString &file : {kDetFile, kRecFile, kDictFile})
        m.files << Plugins::File{file};
    return m;
}

std::unique_ptr<OcrEngine> create(QString *error)
{
    return PluginOcrEngine::create(kEnginePlugin, {Plugins::directory(kModelPlugin)}, error);
}

} // namespace PaddleOcrEngine
