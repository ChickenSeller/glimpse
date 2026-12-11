// glimpse-ocr-test: renders a few lines in each OCR language the way they
// look on screen, runs each OCR engine on them and prints what it read.
//
//   glimpse-ocr-test [--download] [--save <png>] [--image <file>] [--typeset <png>]
//                    [--languages zh_CN,fr,...] [engine...]
//
// --download fetches missing models (into the same directory Glimpse uses);
// without it, engines whose models are missing are skipped. --image reads
// that image instead of the sample; --typeset <png> saves it with each line
// typeset back (see Typesetter), one file per engine.

#include "ocr/ModelStore.h"
#include "ocr/OcrEngine.h"
#include "ocr/Paragraphs.h"
#include "ocr/Typesetter.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QFont>
#include <QPainter>

#include <cstdio>

namespace {

void print(const QString &text)
{
    const QByteArray utf8 = text.toUtf8();
    std::fwrite(utf8.constData(), 1, size_t(utf8.size()), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

const QStringList kSample = {
    QStringLiteral("Glimpse OCR test 2026, version 0.1"),
    QStringLiteral("截图工具的文字识别测试"),
    QStringLiteral("スクリーンショットの文字認識テスト"),
    QStringLiteral("螢幕截圖的文字辨識測試"),
    QStringLiteral("Test de reconnaissance : élève, garçon, où, cœur"),
};

QImage renderSample()
{
    QFont font = QApplication::font();
    font.setPixelSize(16); // typical UI text at 100% scaling
    const QFontMetrics fm(font);
    int width = 0;
    for (const QString &line : kSample)
        width = std::max(width, fm.horizontalAdvance(line));
    const int lineHeight = fm.height() + 6;

    QImage image(width + 24, int(kSample.size()) * lineHeight + 16, QImage::Format_RGB32);
    image.fill(Qt::white);
    QPainter p(&image);
    p.setFont(font);
    p.setPen(QColor(0x20, 0x20, 0x20));
    for (int i = 0; i < kSample.size(); ++i)
        p.drawText(12, 8 + i * lineHeight + fm.ascent(), kSample.at(i));
    return image;
}

} // namespace

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    // Same names as Glimpse, so models land in (and are read from) its data directory.
    QApplication::setApplicationName(QStringLiteral("Glimpse"));
    QApplication::setOrganizationName(QStringLiteral("Glimpse"));

    QStringList args = QApplication::arguments().mid(1);
    const bool download = args.removeAll(QStringLiteral("--download")) > 0;
    QString savePath;
    if (const qsizetype i = args.indexOf(QStringLiteral("--save")); i >= 0 && i + 1 < args.size()) {
        savePath = args.at(i + 1);
        args.remove(i, 2);
    }
    QStringList languages = Ocr::supportedLanguages();
    if (const qsizetype i = args.indexOf(QStringLiteral("--languages")); i >= 0 && i + 1 < args.size()) {
        languages = args.at(i + 1).split(QLatin1Char(','), Qt::SkipEmptyParts);
        args.remove(i, 2);
    }
    QString imagePath;
    if (const qsizetype i = args.indexOf(QStringLiteral("--image")); i >= 0 && i + 1 < args.size()) {
        imagePath = args.at(i + 1);
        args.remove(i, 2);
    }
    QString typesetPath;
    if (const qsizetype i = args.indexOf(QStringLiteral("--typeset")); i >= 0 && i + 1 < args.size()) {
        typesetPath = args.at(i + 1);
        args.remove(i, 2);
    }
    QStringList engines = args.isEmpty() ? Ocr::engineIds() : args;
    for (QString &engine : engines)
        engine = Ocr::storedEngineId(engine); // "paddle" and "tesseract" still do

    const QImage sample = imagePath.isEmpty() ? renderSample() : QImage(imagePath);
    if (!savePath.isEmpty())
        sample.save(savePath);
    print(QStringLiteral("Sample (%1x%2):").arg(sample.width()).arg(sample.height()));
    for (const QString &line : kSample)
        print(QStringLiteral("  ") + line);

    int failures = 0;
    for (const QString &engine : engines) {
        print(QStringLiteral("\n== %1").arg(Ocr::engineName(engine)));
        const QList<ModelFile> missing = Ocr::missingModels(engine, languages);
        if (!missing.isEmpty()) {
            if (!download) {
                print(QStringLiteral("  skipped: models missing (run with --download)"));
                continue;
            }
            if (!ModelStore::download(missing, nullptr)) {
                print(QStringLiteral("  FAILED: model download"));
                ++failures;
                continue;
            }
        }

        QElapsedTimer timer;
        timer.start();
        QString error;
        std::unique_ptr<OcrEngine> ocr = Ocr::createEngine(engine, languages, &error);
        if (!ocr) {
            print(QStringLiteral("  FAILED to start: ") + error);
            ++failures;
            continue;
        }
        const qint64 loadMs = timer.restart();
        const OcrResult result = ocr->recognize(sample);
        const qint64 runMs = timer.elapsed();
        if (!result.error.isEmpty()) {
            print(QStringLiteral("  FAILED: ") + result.error);
            ++failures;
            continue;
        }
        print(QStringLiteral("  load %1 ms, recognize %2 ms").arg(loadMs).arg(runMs));
        for (const OcrLine &line : result.lines)
            print(QStringLiteral("  [%1,%2 %3x%4] %5")
                      .arg(line.box.x())
                      .arg(line.box.y())
                      .arg(line.box.width())
                      .arg(line.box.height())
                      .arg(line.text));
        // The paragraphs, each typeset back as a stand-in translation, to look at.
        if (!typesetPath.isEmpty()) {
            QList<Typesetter::Paragraph> paragraphs;
            for (const Ocr::Paragraph &p : Ocr::paragraphsOf(result.lines)) {
                print(QStringLiteral("  paragraph [%1,%2 %3x%4] %5 lines: %6")
                          .arg(p.box.x())
                          .arg(p.box.y())
                          .arg(p.box.width())
                          .arg(p.box.height())
                          .arg(p.lines.size())
                          .arg(p.text.left(60)));
                paragraphs.append({p.box, p.lines, QStringLiteral("译") + p.text, p.text});
            }
            const QString file = QString(typesetPath).replace(QLatin1String(".png"), QLatin1Char('-') + engine + QLatin1String(".png"));
            Typesetter::typeset(sample, paragraphs).save(file);
            print(QStringLiteral("  typeset: ") + file);
        }
    }
    return failures == 0 ? 0 : 1;
}
