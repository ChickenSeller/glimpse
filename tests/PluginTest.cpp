// glimpse-plugin-test: a plugin's round trip through a zip. Makes a test
// plugin in the plugins folder, exports it, removes it, finds the zip by
// scanning its folder, installs it from there, checks every file, and
// removes it again; also checks that damaged and foreign zips are refused.
// Then the engines of the build: their categories, their languages, their
// settings.
//
//   glimpse-plugin-test
//
// Uses the plugins folder of a tool (the system's data folder, see
// SettingsStore::dataFolder()); only its own plugin, glimpse-test-plugin.

#include "glimpse_plugin_settings.h"
#include "plugins/Engine.h"
#include "plugins/EngineSettings.h"
#include "plugins/PluginStore.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QTemporaryDir>

#include <cstdio>

namespace {

int failures = 0;

void check(bool ok, const char *what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        ++failures;
}

QByteArray randomBytes(qsizetype size)
{
    QByteArray bytes(size, Qt::Uninitialized);
    QRandomGenerator generator(42);
    for (qsizetype i = 0; i < size; ++i)
        bytes[i] = char(generator.bounded(256));
    return bytes;
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("Glimpse"));
    QCoreApplication::setApplicationName(QStringLiteral("Glimpse"));

    const QString id = QStringLiteral("glimpse-test-plugin");
    Plugins::remove(id);

    // A model plugin with a big incompressible file, a small one, and one in a subfolder.
    const QByteArray big = randomBytes(40 * 1024 * 1024 + 7);
    const QByteArray small = QByteArray("hello plugin\n").repeated(1000);
    const QDir dir(Plugins::directory(id));
    QDir().mkpath(dir.filePath(QStringLiteral("sub")));
    const QList<QPair<QString, QByteArray>> files = {
        {QStringLiteral("big.bin"), big},
        {QStringLiteral("small.txt"), small},
        {QStringLiteral("sub/nested.txt"), QByteArray("nested")},
    };
    Plugins::Manifest m;
    m.id = id;
    m.version = QStringLiteral("1.2.3");
    m.kind = Plugins::Kind::Model;
    m.engine = QStringLiteral("glimpse-test-engine");
    m.name = QStringLiteral("Glimpse test plugin");
    for (const auto &[path, bytes] : files) {
        QFile f(dir.filePath(path));
        if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size())
            check(false, "writing a test file");
        m.files << Plugins::File{path, QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex(), bytes.size()};
    }
    check(Plugins::markInstalled(m, nullptr), "the test plugin is installed");
    check(Plugins::installed(id).has_value(), "it reads back as installed");

    QTemporaryDir out;
    const QString zip = QDir(out.path()).filePath(QStringLiteral("nested/glimpse-plugin-test.zip"));
    QDir().mkpath(QFileInfo(zip).absolutePath());
    check(Plugins::exportZip(id, zip).isEmpty(), "exported to a zip");
    check(Plugins::remove(id).isEmpty() && !Plugins::installed(id), "removed");

    // A damaged copy and a zip that is no plugin, next to it.
    {
        QFile good(zip);
        check(good.open(QIODevice::ReadOnly), "the zip can be read");
        QByteArray bytes = good.readAll();
        bytes[bytes.size() / 2] = char(bytes[bytes.size() / 2] ^ 0x55); // in the big file's data
        QFile bad(QDir(out.path()).filePath(QStringLiteral("damaged.zip")));
        if (!bad.open(QIODevice::WriteOnly) || bad.write(bytes) != bytes.size())
            check(false, "writing the damaged zip");
        QFile junk(QDir(out.path()).filePath(QStringLiteral("junk.zip")));
        if (!junk.open(QIODevice::WriteOnly) || junk.write("not a zip") < 0)
            check(false, "writing the junk zip");
    }

    const QList<Plugins::Package> found = Plugins::scan({out.path()});
    check(found.size() == 2, "a folder scan finds the two plugin zips (and skips the junk)");
    const Plugins::Package *good = nullptr;
    const Plugins::Package *damaged = nullptr;
    for (const Plugins::Package &p : found) {
        if (p.zip.endsWith(QLatin1String("glimpse-plugin-test.zip")))
            good = &p;
        else
            damaged = &p;
    }
    check(good && good->error.isEmpty() && good->manifest.id == id && good->manifest.version == m.version,
          "the zip holds the plugin, version and all");
    check(good && good->root == id + QLatin1Char('/'), "its files are in a folder named after it");

    if (damaged) {
        const Plugins::InstallResult result = Plugins::install(*damaged);
        check(!result.error.isEmpty() && !Plugins::installed(id), "a damaged zip is refused");
        std::printf("     (%s)\n", qPrintable(result.error));
    }
    if (good) {
        qint64 last = 0;
        bool monotonic = true;
        const Plugins::InstallResult result = Plugins::install(*good, [&](qint64 done, qint64) {
            monotonic = monotonic && done >= last;
            last = done;
            return true;
        });
        check(result.error.isEmpty() && !result.atRestart, "installed from the zip");
        check(monotonic && last > big.size(), "with progress");
        bool same = true;
        for (const auto &[path, bytes] : files) {
            QFile f(dir.filePath(path));
            same = same && f.open(QIODevice::ReadOnly) && f.readAll() == bytes;
        }
        check(same, "every file is as it was");
        check(Plugins::installed(id) && Plugins::installed(id)->version == m.version, "it is installed again");
    }

    // Canceling leaves nothing behind.
    Plugins::remove(id);
    if (good) {
        const Plugins::InstallResult result = Plugins::install(*good, [](qint64, qint64) { return false; });
        check(result.canceled && !Plugins::installed(id) && !QFileInfo::exists(dir.path()), "a canceled install leaves nothing");
    }

    Plugins::remove(id);
    check(!QFileInfo::exists(dir.path()), "cleaned up");

    // The engines of the build speak the language they are told, with their
    // own translations (when the build has them).
    if (Plugins::probeEngine(QStringLiteral("ocr-tesseract"), nullptr)) {
        const auto modelName = [](const QString &model) {
            const QList<Plugins::ModelInfo> models = Plugins::engineModels(QStringLiteral("ocr-tesseract"));
            for (const Plugins::ModelInfo &m : models) {
                if (m.id == model)
                    return m.name;
            }
            return QString();
        };
        Plugins::setLanguage(QStringLiteral("zh_CN"));
        const QString chinese = modelName(QStringLiteral("ocr-tesseract-jpn"));
        Plugins::setLanguage(QStringLiteral("ja"));
        const QString japanese = modelName(QStringLiteral("ocr-tesseract-jpn"));
        Plugins::setLanguage(QStringLiteral("en"));
        const QString english = modelName(QStringLiteral("ocr-tesseract-jpn"));
        std::printf("     (%s / %s / %s)\n", qPrintable(chinese), qPrintable(japanese), qPrintable(english));
        check(chinese == QStringLiteral("Tesseract 语言：日本語") && japanese == QStringLiteral("Tesseract 言語：日本語")
                  && english == QStringLiteral("Tesseract language: 日本語"),
              "a plugin names its models in the language set");
        Plugins::setLanguage(QStringLiteral("zh_CN"));
        const std::optional<Plugins::EngineInfo> info = Plugins::probeEngine(QStringLiteral("ocr-tesseract"), nullptr);
        check(info && info->description.startsWith(QStringLiteral("经典的开源引擎")), "and describes itself in it");
    }

    // Settings travel as key=value lines, the same both ways.
    {
        const Plugins::SettingValues values{{QStringLiteral("prompt"), QStringLiteral("Line one\nC:\\models\\a=b")},
                                            {QStringLiteral("gpu_layers"), QStringLiteral("0")}};
        const QString text = Plugins::formatSettings(values);
        const gp::Settings read = gp::Settings::parse(text.toUtf8().constData());
        check(Plugins::parseSettings(text) == values
                  && QString::fromStdString(read.text("prompt")) == values.value(QStringLiteral("prompt"))
                  && read.number("gpu_layers", 999) == 0,
              "settings read back as they were written, by Glimpse and by a plugin");
        gp::Settings written;
        written.set("keep_spaces", true);
        written.set("layout", "sparse\nx");
        const Plugins::SettingValues back = Plugins::parseSettings(QString::fromStdString(written.format()));
        check(back.value(QStringLiteral("keep_spaces")) == QLatin1String("true")
                  && back.value(QStringLiteral("layout")) == QLatin1String("sparse\nx"),
              "and what a plugin writes, Glimpse reads");
    }

    // The engines appear in their categories; their settings are their own.
    if (Plugins::probeEngine(QStringLiteral("translate-llama"), nullptr)) {
        const QStringList ocr = Plugins::enginesFor(GP_OCR);
        const QStringList translation = Plugins::enginesFor(GP_TRANSLATE);
        check(ocr.contains(QStringLiteral("ocr-paddle")) && ocr.contains(QStringLiteral("ocr-tesseract"))
                  && !ocr.contains(QStringLiteral("translate-llama")) && translation.contains(QStringLiteral("translate-llama")),
              "the engines are listed by the category they declare");
        Plugins::setLanguage(QStringLiteral("zh_CN"));
        const std::optional<Plugins::EngineInfo> llama = Plugins::probeEngine(QStringLiteral("translate-llama"), nullptr);
        const QJsonArray items =
            QJsonDocument::fromJson(llama ? llama->settingsForm.toUtf8() : QByteArray()).object().value(QStringLiteral("items")).toArray();
        check(!items.isEmpty() && items.first().toObject().value(QStringLiteral("label")).toString() == QStringLiteral("提示词："),
              "the local model describes its settings, in the language set");
        const Plugins::SettingValues defaults = Plugins::settingDefaults(QStringLiteral("translate-llama"));
        check(defaults.value(QStringLiteral("gpu_layers")) == QLatin1String("999")
                  && defaults.value(QStringLiteral("context")) == QLatin1String("4096")
                  && defaults.value(QStringLiteral("prompt")).contains(QLatin1String("{language}"))
                  && Plugins::hasSetting(QStringLiteral("translate-llama"), QStringLiteral("prompt")),
              "with defaults, groups and a prompt");
        const std::optional<Plugins::EngineInfo> tesseract = Plugins::probeEngine(QStringLiteral("ocr-tesseract"), nullptr);
        const std::optional<Plugins::EngineInfo> paddle = Plugins::probeEngine(QStringLiteral("ocr-paddle"), nullptr);
        check(tesseract && tesseract->settingsWidget && tesseract->settingsForm.isEmpty() && paddle && !paddle->hasSettings(),
              "Tesseract makes its settings window itself; PaddleOCR has none");
        int choices = 0;
        bool fileModel = false;
        const QList<Plugins::ModelInfo> models = Plugins::engineModels(QStringLiteral("translate-llama"));
        for (const Plugins::ModelInfo &m : models) {
            choices += (m.flags & GP_MODEL_CHOICE) ? 1 : 0;
            fileModel = fileModel || (m.id == QLatin1String("translate-llama-file") && m.files.isEmpty());
        }
        check(choices == models.size() && fileModel, "its models are a choice, a file of the user's among them");
        Plugins::setLanguage(QStringLiteral("en"));
    }
    std::printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
