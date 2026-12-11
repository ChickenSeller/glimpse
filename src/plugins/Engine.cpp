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

QMutex s_mutex; // the engines, the language and the probe cache
QString s_language = QStringLiteral("en");
QHash<QString, Plugins::Engine *> s_engines;

Plugins::EngineInfo infoFrom(const gp_info &raw)
{
    const auto text = [](const char *s) { return s ? QString::fromUtf8(s) : QString(); };
    return Plugins::EngineInfo{raw.api,       raw.capabilities, raw.ocr_output,     text(raw.name),
                               text(raw.description), text(raw.details), text(raw.platform), text(raw.qt)};
}

QString loadError(const QLibrary &library)
{
    return tr("The engine plugin could not be loaded: %1").arg(library.errorString());
}

// What a loaded entry says: its info and its models, in the language set.
void describe(QLibrary &library, const QString &engine, std::optional<Plugins::EngineInfo> *info,
              QList<Plugins::ModelInfo> *models, QString *error)
{
    const auto getInfo = reinterpret_cast<decltype(&gp_get_info)>(library.resolve("gp_get_info"));
    if (!getInfo) {
        *error = tr("Not a Glimpse engine plugin (it has no gp_get_info).");
        return;
    }
    if (const auto setLanguage = reinterpret_cast<decltype(&gp_set_language)>(library.resolve("gp_set_language")))
        setLanguage(s_language.toUtf8().constData());
    gp_info raw{};
    getInfo(&raw);
    *info = infoFrom(raw);
    if (!Plugins::engineProblem(**info).isEmpty())
        return; // another interface: its models are not to be read
    const auto listModels = reinterpret_cast<decltype(&gp_list_models)>(library.resolve("gp_list_models"));
    if (!listModels)
        return;
    struct Context {
        QString engine;
        QList<Plugins::ModelInfo> *models;
    } context{engine, models};
    listModels([](void *c, const gp_model *m) {
        auto *context = static_cast<Context *>(c);
        Plugins::ModelInfo model;
        model.id = QString::fromUtf8(m->id);
        model.version = QString::fromUtf8(m->version);
        model.engine = context->engine;
        model.name = QString::fromUtf8(m->name ? m->name : m->id);
        model.description = QString::fromUtf8(m->description ? m->description : "");
        model.flags = m->flags;
        for (int i = 0; i < m->file_count; ++i) {
            const gp_model_file &f = m->files[i];
            model.files << Plugins::ModelInfo::File{QString::fromUtf8(f.path), QUrl(QString::fromUtf8(f.url)),
                                                    QByteArray(f.sha256 ? f.sha256 : "").toLower(), f.size};
        }
        context->models->append(model);
    }, &context);
}

// Probing loads an entry and lets it go again, so that it can still be
// replaced; what it said is kept until its plugin.json or the language
// changes.
struct Probed {
    QString key; // library, plugin.json's time, language
    std::optional<Plugins::EngineInfo> info;
    QList<Plugins::ModelInfo> models;
    QString error;
};

const Probed &probe(const QString &id)
{
    static QHash<QString, Probed> cache;
    const QString path = Plugins::engineLibrary(id);
    const QString key = path.isEmpty() ? QString()
                                       : path + QLatin1Char('|')
                                             + QFileInfo(QFileInfo(path).dir().filePath(QStringLiteral("plugin.json")))
                                                   .lastModified()
                                                   .toString(Qt::ISODateWithMs)
                                             + QLatin1Char('|') + s_language;
    Probed &probed = cache[id];
    if (probed.key == key && (!key.isEmpty() || !probed.error.isEmpty()))
        return probed;
    probed = Probed{key, std::nullopt, {}, QString()};
    if (path.isEmpty()) {
        probed.error = tr("Not installed.");
        return probed;
    }
    QLibrary library(path);
    if (!library.load()) {
        probed.error = loadError(library);
        return probed;
    }
    describe(library, id, &probed.info, &probed.models, &probed.error);
    library.unload(); // still loaded when in use: this only drops one reference
    return probed;
}

} // namespace

namespace Plugins {

QStringList engineIds()
{
    // Firefox's engine needs Visual Studio to build: Windows only so far.
#ifdef Q_OS_WIN
    return {QStringLiteral("ocr-paddle"), QStringLiteral("ocr-tesseract"), QStringLiteral("translate-firefox"),
            QStringLiteral("translate-llama")};
#else
    return {QStringLiteral("ocr-paddle"), QStringLiteral("ocr-tesseract"), QStringLiteral("translate-llama")};
#endif
}

QString engineProductName(const QString &id)
{
    if (id == QLatin1String("ocr-paddle"))
        return QStringLiteral("PaddleOCR");
    if (id == QLatin1String("ocr-tesseract"))
        return QStringLiteral("Tesseract");
    if (id == QLatin1String("translate-firefox"))
        return QStringLiteral("Firefox Translations");
    if (id == QLatin1String("translate-llama"))
        return QStringLiteral("llama.cpp");
    return id;
}

void setLanguage(const QString &language)
{
    QMutexLocker lock(&s_mutex);
    s_language = language.isEmpty() ? QStringLiteral("en") : language;
    const QByteArray code = s_language.toUtf8();
    for (Engine *engine : std::as_const(s_engines)) {
        if (engine->setLanguage)
            engine->setLanguage(code.constData());
        const auto getInfo = reinterpret_cast<decltype(&gp_get_info)>(engine->m_library.resolve("gp_get_info"));
        gp_info raw{};
        getInfo(&raw);
        engine->m_info = infoFrom(raw);
    }
}

QString language()
{
    QMutexLocker lock(&s_mutex);
    return s_language;
}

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
    QMutexLocker lock(&s_mutex);
    const Probed &probed = probe(id);
    if (!probed.info && error)
        *error = probed.error;
    return probed.info;
}

QList<ModelInfo> engineModels(const QString &id)
{
    QMutexLocker lock(&s_mutex);
    return probe(id).models;
}

std::optional<ModelInfo> findModel(const QString &id)
{
    const QStringList engines = engineIds();
    for (const QString &engine : engines) {
        if (!id.startsWith(engine + QLatin1Char('-')))
            continue; // a model's id starts with its engine's
        const QList<ModelInfo> models = engineModels(engine);
        for (const ModelInfo &m : models) {
            if (m.id == id)
                return m;
        }
    }
    return std::nullopt;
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
    QMutexLocker lock(&s_mutex);
    if (Engine *engine = s_engines.value(id))
        return engine;

    const QString path = engineLibrary(id);
    if (path.isEmpty()) {
        if (error)
            *error = tr("The engine plugin %1 is not installed.").arg(engineProductName(id));
        return nullptr;
    }
    std::unique_ptr<Engine> engine(new Engine);
    engine->m_id = id;
    if (!engine->load(path, error))
        return nullptr;
    s_engines.insert(id, engine.get());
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
    std::optional<EngineInfo> info;
    QList<ModelInfo> models;
    QString problem;
    describe(m_library, m_id, &info, &models, &problem);
    if (info && problem.isEmpty())
        problem = engineProblem(*info);
    if (!problem.isEmpty()) {
        *error = problem;
        return false;
    }
    m_info = *info;

    bool ok = true;
    const auto get = [this, &ok](auto &fn, const char *name) {
        fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(m_library.resolve(name));
        ok = ok && fn;
    };
    get(setLanguage, "gp_set_language");
    if (can(GP_OCR)) {
        get(ocrNeedsFn, "gp_ocr_needs");
        get(ocrOpen, "gp_ocr_open");
        get(ocrRecognize, "gp_ocr_recognize");
        get(ocrClose, "gp_ocr_close");
    }
    if (can(GP_TRANSLATE)) {
        get(translateNeedsFn, "gp_translate_needs");
        get(translatorOpen, "gp_translator_open");
        get(translate, "gp_translate");
        get(translatorClose, "gp_translator_close");
    }
    if (!ok) {
        *error = tr("The engine plugin lacks functions of what it says it can do.");
        return false;
    }
    return true;
}

namespace {

void collectId(void *context, const char *id)
{
    static_cast<QStringList *>(context)->append(QString::fromUtf8(id));
}

} // namespace

QStringList Engine::ocrNeeds(const QStringList &languages, int *code, QString *error) const
{
    QStringList ids;
    char message[1024] = {};
    *code = ocrNeedsFn(languages.join(QLatin1Char(',')).toUtf8().constData(), collectId, &ids, message,
                       int(sizeof message));
    if (*code != GP_OK && error)
        *error = QString::fromUtf8(message);
    return ids;
}

QStringList Engine::translateNeeds(const gp_translation &translation, int *code, QString *error) const
{
    QStringList ids;
    char message[1024] = {};
    *code = translateNeedsFn(&translation, collectId, &ids, message, int(sizeof message));
    if (*code != GP_OK && error)
        *error = QString::fromUtf8(message);
    return ids;
}

} // namespace Plugins
