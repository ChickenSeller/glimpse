#include "PluginTranslator.h"

#include "ocr/ModelStore.h"
#include "plugins/Engine.h"
#include "plugins/EngineSettings.h"
#include "plugins/PluginStore.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QSet>

#include <memory>
#include <mutex>
#include <vector>

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("PluginTranslator", text);
}

struct State {
    std::mutex mutex; // one translation at a time; guards the translator
    gp_translator *translator = nullptr;
    QString options;
};

State &stateOf(const QString &engine)
{
    static std::mutex mutex;
    static QHash<QString, std::shared_ptr<State>> states;
    std::lock_guard lock(mutex);
    std::shared_ptr<State> &state = states[engine];
    if (!state)
        state = std::make_shared<State>();
    return *state;
}

// A request as the interface takes it; the strings live as long as this.
struct Translation {
    explicit Translation(const PluginTranslator::Request &request)
    {
        for (const QString &text : request.texts)
            texts.push_back(text.toUtf8());
        for (const QByteArray &text : texts)
            pointers.push_back(text.constData());
        target = request.target.toUtf8();
        targetName = request.targetName.toUtf8();
        model = request.model.toUtf8();
        prompt = request.prompt.toUtf8();
        raw = gp_translation{pointers.data(), int(pointers.size()), target.constData(), targetName.constData(),
                             model.constData(), prompt.constData()};
    }
    std::vector<QByteArray> texts;
    std::vector<const char *> pointers;
    QByteArray target, targetName, model, prompt;
    gp_translation raw;
};

Plugins::Engine *engineFor(const QString &engine, QString *error)
{
    Plugins::Engine *e = Plugins::Engine::get(engine, error);
    if (e && !e->can(GP_TRANSLATE)) {
        if (error)
            *error = tr("The engine plugin %1 does not translate.").arg(e->info().name);
        return nullptr;
    }
    return e;
}

// Checks the files of the models `ids` against their checksums once per
// run (the small ones: hashing gigabytes would hold every translation up);
// a damaged file is deleted, to be downloaded again.
bool verify(const QStringList &ids, QString *error)
{
    static QSet<QString> verified;
    for (const QString &id : ids) {
        const QList<ModelFile> files = ModelStore::filesOf(id);
        for (const ModelFile &f : files) {
            if (f.sha256.isEmpty() || verified.contains(f.path))
                continue;
            QFile file(f.path);
            if (file.size() > 256LL * 1024 * 1024) {
                verified.insert(f.path);
                continue;
            }
            QCryptographicHash hash(QCryptographicHash::Sha256);
            if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file) || hash.result().toHex() != f.sha256) {
                file.close();
                QFile::remove(f.path);
                Plugins::recordModels({id});
                *error = tr("A model file was damaged and has been removed; translate again to download it anew.");
                return false;
            }
            verified.insert(f.path);
        }
    }
    return true;
}

} // namespace

namespace PluginTranslator {

QStringList engines()
{
    return Plugins::enginesFor(GP_TRANSLATE);
}

bool isEngine(const QString &engine)
{
    return engine.contains(QLatin1Char('-')) && engines().contains(engine); // plugin ids have one
}

QList<Plugins::ModelInfo> choices(const QString &engine)
{
    QList<Plugins::ModelInfo> list;
    const QList<Plugins::ModelInfo> models = Plugins::engineModels(engine);
    for (const Plugins::ModelInfo &m : models) {
        if (!(m.flags & GP_MODEL_CHOICE))
            continue;
        if (m.flags & GP_MODEL_DEFAULT)
            list.prepend(m);
        else
            list << m;
    }
    return list;
}

QString defaultChoice(const QString &engine)
{
    const QList<Plugins::ModelInfo> all = choices(engine);
    return all.isEmpty() ? QString() : all.first().id;
}

QString choiceName(const QString &engine, const QString &model)
{
    const QList<Plugins::ModelInfo> all = choices(engine);
    for (const Plugins::ModelInfo &m : all) {
        if (m.id == model)
            return m.name;
    }
    return model;
}

bool takesPrompt(const QString &engine, const QString &model)
{
    if (!Plugins::hasSetting(engine, QStringLiteral("prompt")))
        return false;
    const QString chosen = model.isEmpty() ? defaultChoice(engine) : model;
    const QList<Plugins::ModelInfo> models = Plugins::engineModels(engine);
    for (const Plugins::ModelInfo &m : models) {
        if (m.id == chosen)
            return !(m.flags & GP_MODEL_OWN_PROMPT);
    }
    return true;
}

QString unavailableReason(const QString &engine)
{
    if (Plugins::engineLibrary(engine).isEmpty())
        return tr("Needs the %1 plugin.").arg(Plugins::engineProductName(engine));
    return Plugins::engineUnusableReason(engine);
}

QList<ModelFile> missingModels(const QString &engine, const Request &request, QString *unsupported)
{
    QString error;
    Plugins::Engine *e = engineFor(engine, &error);
    if (!e) {
        *unsupported = error;
        return {};
    }
    const Translation translation(request);
    int code = GP_OK;
    const QStringList ids = e->translateNeeds(translation.raw, &code, &error);
    if (code != GP_OK) {
        *unsupported = error;
        return {};
    }
    QStringList missing;
    for (const QString &id : ids) {
        if (!Plugins::installed(id))
            missing << id;
    }
    return ModelStore::missingFiles(missing);
}

QStringList translate(const QString &engine, const Request &request, QString *error)
{
    const QString options = Plugins::engineOptions(engine); // its settings, as they are now
    State &state = stateOf(engine);
    std::lock_guard lock(state.mutex);
    Plugins::Engine *e = engineFor(engine, error);
    if (!e)
        return {};
    const Translation translation(request);
    int code = GP_OK;
    const QStringList ids = e->translateNeeds(translation.raw, &code, error);
    if (code != GP_OK || !verify(ids, error))
        return {};

    if (state.translator && state.options != options) {
        e->translatorClose(state.translator);
        state.translator = nullptr;
    }
    if (!state.translator) {
        const QByteArray pluginDir = e->directory().toUtf8();
        const QByteArray modelsDir = QDir(Plugins::folder()).absolutePath().toUtf8();
        const QByteArray opts = options.toUtf8();
        char message[1024] = {};
        state.translator = e->translatorOpen(pluginDir.constData(), modelsDir.constData(), opts.constData(), &code,
                                             message, int(sizeof message));
        if (!state.translator) {
            *error = QString::fromUtf8(message);
            return {};
        }
        state.options = options;
    }

    QStringList results(request.texts.size());
    const auto take = [](void *context, int index, const char *text) {
        auto *out = static_cast<QStringList *>(context);
        if (index >= 0 && index < out->size())
            (*out)[index] = QString::fromUtf8(text);
    };
    char message[1024] = {};
    if (e->translate(state.translator, &translation.raw, take, &results, message, int(sizeof message)) != GP_OK) {
        *error = QString::fromUtf8(message); // the engine's, in the interface's language
        return {};
    }
    return results;
}

void release(const QString &engine)
{
    State &state = stateOf(engine);
    std::unique_lock lock(state.mutex, std::try_to_lock);
    if (!lock.owns_lock() || !state.translator)
        return;
    if (Plugins::Engine *e = Plugins::Engine::get(engine, nullptr))
        e->translatorClose(state.translator);
    state.translator = nullptr;
}

} // namespace PluginTranslator
