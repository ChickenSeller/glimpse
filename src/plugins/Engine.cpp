#include "Engine.h"

#include "PluginStore.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMutex>

#include <memory>

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("Plugins", text);
}

Plugins::EngineInfo infoFrom(const gp_info &raw)
{
    const auto text = [](const char *s) { return s ? QString::fromUtf8(s) : QString(); };
    return Plugins::EngineInfo{raw.api, raw.capabilities, raw.ocr_output, text(raw.name), text(raw.details),
                               text(raw.platform), text(raw.qt)};
}

QString loadError(const QLibrary &library)
{
    return tr("The engine plugin could not be loaded: %1").arg(library.errorString());
}

// Probing loads an entry and lets it go again, so that it can still be
// replaced; what it said is kept until its plugin.json changes.
struct Probed {
    QString library;
    QDateTime modified;
    std::optional<Plugins::EngineInfo> info;
    QString error;
};

} // namespace

namespace Plugins {

QString engineLibrary(const QString &id)
{
    const auto entry = [&id](const QString &dir) -> QString {
        QFile file(QDir(dir).filePath(QStringLiteral("plugin.json")));
        if (!file.open(QIODevice::ReadOnly))
            return {};
        const std::optional<Manifest> m = Manifest::fromJson(file.readAll(), nullptr);
        if (!m || m->id != id || m->kind != Kind::Engine || m->library.isEmpty())
            return {};
        const QString path = QDir(dir).filePath(m->library);
        return QFileInfo::exists(path) ? path : QString();
    };
    const QString installed = entry(directory(id));
    if (!installed.isEmpty())
        return installed;
    return entry(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("plugins/") + id));
}

std::optional<EngineInfo> probeEngine(const QString &id, QString *error)
{
    static QMutex mutex;
    static QHash<QString, Probed> cache;
    QMutexLocker lock(&mutex);

    const QString path = engineLibrary(id);
    if (path.isEmpty()) {
        if (error)
            *error = tr("Not installed.");
        return std::nullopt;
    }
    const QDateTime modified = QFileInfo(QFileInfo(path).dir().filePath(QStringLiteral("plugin.json"))).lastModified();
    Probed &probed = cache[id];
    if (probed.library != path || probed.modified != modified) {
        probed = Probed{path, modified, std::nullopt, QString()};
        QLibrary library(path);
        if (!library.load()) {
            probed.error = loadError(library);
        } else {
            const auto getInfo = reinterpret_cast<decltype(&gp_get_info)>(library.resolve("gp_get_info"));
            if (getInfo) {
                gp_info raw{};
                getInfo(&raw);
                probed.info = infoFrom(raw);
            } else {
                probed.error = tr("Not a Glimpse engine plugin (it has no gp_get_info).");
            }
            library.unload(); // still loaded when in use: unloading only drops this reference
        }
    }
    if (!probed.info && error)
        *error = probed.error;
    return probed.info;
}

QString engineProblem(const EngineInfo &info)
{
    if (info.api != GP_API_VERSION)
        return info.api < GP_API_VERSION ? tr("Too old for this Glimpse: it needs an update.")
                                         : tr("Made for a newer Glimpse: update Glimpse first.");
    if (!info.platform.isEmpty() && info.platform != platform())
        return tr("Made for another system (%1).").arg(info.platform);
    if (!info.qt.isEmpty() && compareVersions(info.qt, QString::fromLatin1(qVersion())) > 0)
        return tr("Made for Qt %1, newer than this Glimpse's (%2): update Glimpse first.")
            .arg(info.qt, QString::fromLatin1(qVersion()));
    return {};
}

QString engineUnusableReason(const QString &id)
{
    QString error;
    const std::optional<EngineInfo> info = probeEngine(id, &error);
    return info ? engineProblem(*info) : error;
}

Engine *Engine::get(const QString &id, QString *error)
{
    static QMutex mutex;
    static QHash<QString, Engine *> engines;
    QMutexLocker lock(&mutex);
    if (Engine *engine = engines.value(id))
        return engine;

    const QString path = engineLibrary(id);
    if (path.isEmpty()) {
        if (error)
            *error = tr("The engine plugin %1 is not installed.").arg(id);
        return nullptr;
    }
    std::unique_ptr<Engine> engine(new Engine);
    if (!engine->load(path, error))
        return nullptr;
    engines.insert(id, engine.get());
    return engine.release();
}

bool Engine::load(const QString &path, QString *error)
{
    m_directory = QFileInfo(path).absolutePath();
    m_library.setFileName(path);
    if (!m_library.load()) {
        *error = loadError(m_library);
        return false;
    }
    const auto getInfo = reinterpret_cast<decltype(&gp_get_info)>(m_library.resolve("gp_get_info"));
    if (!getInfo) {
        *error = tr("Not a Glimpse engine plugin (it has no gp_get_info).");
        return false;
    }
    gp_info raw{};
    getInfo(&raw);
    m_info = infoFrom(raw);
    if (const QString problem = engineProblem(m_info); !problem.isEmpty()) {
        *error = problem;
        return false;
    }

    bool ok = true;
    const auto get = [this, &ok](auto &fn, const char *name) {
        fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(m_library.resolve(name));
        ok = ok && fn;
    };
    if (can(GP_OCR)) {
        get(ocrOpen, "gp_ocr_open");
        get(ocrRecognize, "gp_ocr_recognize");
        get(ocrClose, "gp_ocr_close");
    }
    if (can(GP_TRANSLATE)) {
        get(translatorOpen, "gp_translator_open");
        get(translate, "gp_translate");
        get(translatorClose, "gp_translator_close");
    }
    if (can(GP_CHAT)) {
        get(chatOpen, "gp_chat_open");
        get(chatComplete, "gp_chat_complete");
        get(chatClose, "gp_chat_close");
    }
    if (!ok) {
        *error = tr("The engine plugin lacks functions of what it says it can do.");
        return false;
    }
    return true;
}

} // namespace Plugins
