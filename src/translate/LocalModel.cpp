#include "LocalModel.h"

#include "app/AppSettings.h"
#include "app/SettingsStore.h"
#include "plugins/Engine.h"
#include "plugins/PluginStore.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include <algorithm>
#include <mutex>
#include <string>
#include <vector>

namespace {

const QString kEnginePlugin = QStringLiteral("translate-llama");
const QString kModelVersion = QStringLiteral("1.0.0");

// Each preset model is a plugin of its own: translate-llama-hy-mt2-1.8b, ...
QString pluginOf(const char *preset)
{
    return kEnginePlugin + QLatin1Char('-') + QString::fromLatin1(preset);
}

} // namespace

namespace LocalModel {

QList<Preset> presets()
{
    const auto preset = [](const char *id, const QString &name, const char *file, const char *url,
                           const char *sha256 = "") {
        return Preset{QString::fromLatin1(id), name,
                      ModelFile{QString::fromLatin1(file), QUrl(QString::fromLatin1(url)),
                                QDir(Plugins::directory(pluginOf(id))).filePath(QString::fromLatin1(file)),
                                QByteArray(sha256), pluginOf(id)}};
    };
    // Tencent's Hy-MT2 models are made for translation (33 languages, Apache 2.0).
    return {
        preset("hy-mt2-1.8b", QCoreApplication::translate("LocalModel", "Hy-MT2 1.8B (1.1 GB, light: runs on any laptop)"),
               "Hy-MT2-1.8B-Q4_K_M.gguf",
               "https://huggingface.co/tencent/Hy-MT2-1.8B-GGUF/resolve/main/Hy-MT2-1.8B-Q4_K_M.gguf"),
        preset("qwen3-4b", QCoreApplication::translate("LocalModel", "Qwen3 4B (2.5 GB, general model)"),
               "Qwen3-4B-Q4_K_M.gguf",
               "https://huggingface.co/Qwen/Qwen3-4B-GGUF/resolve/main/Qwen3-4B-Q4_K_M.gguf"),
        preset("hy-mt2-7b", QCoreApplication::translate("LocalModel", "Hy-MT2 7B (4.6 GB, best; wants a graphics card)"),
               "Hy-MT2-7B-Q4_K_M.gguf",
               "https://huggingface.co/tencent/Hy-MT2-7B-GGUF/resolve/main/Hy-MT2-7B-Q4_K_M.gguf"),
        // Bilibili's Index-Translate (on Qwen3.5, 150 languages, Apache 2.0).
        preset("index-translate-2b",
               QCoreApplication::translate("LocalModel", "Index-Translate 2B (1.3 GB, light, by Bilibili)"),
               "Index-Translate-2B.Q4_K_M.gguf",
               "https://huggingface.co/IndexTeam/Index-Translate-2B-GGUF/resolve/main/Index-Translate-2B.Q4_K_M.gguf",
               "044b313d29342bd3b2c77cbb64023ca0d209bd9b3247763f9d162767ef2d746a"),
        preset("index-translate-9b",
               QCoreApplication::translate("LocalModel", "Index-Translate 9B (5.8 GB, by Bilibili; wants a graphics card)"),
               "Index-Translate-9B.Q4_K_M.gguf",
               "https://huggingface.co/IndexTeam/Index-Translate-9B-GGUF/resolve/main/Index-Translate-9B.Q4_K_M.gguf",
               "9cc6758b0007f4cbf42ea3400768cbff91ae74ef8d640e467158348426d33713"),
    };
}

QString engineId()
{
    return kEnginePlugin;
}

QList<Plugins::Manifest> modelPlugins()
{
    QList<Plugins::Manifest> list;
    const QList<Preset> all = presets();
    for (const Preset &p : all) {
        Plugins::Manifest m;
        m.id = p.file.plugin;
        m.version = kModelVersion;
        m.kind = Plugins::Kind::Model;
        m.engine = kEnginePlugin;
        m.name = QCoreApplication::translate("LocalModel", "Local translation model: %1").arg(p.name);
        m.files << Plugins::File{p.file.name, p.file.sha256};
        list << m;
    }
    return list;
}

QString defaultPreset()
{
    // The light model: fast enough on an office laptop without a graphics card.
    return QStringLiteral("hy-mt2-1.8b");
}

QString modelPath(const QString &model)
{
    const QString selected = model.isEmpty() ? AppSettings::localModel() : model;
    if (selected == QLatin1String(kCustom))
        return AppSettings::localModelFile();
    const QList<Preset> all = presets();
    for (const Preset &p : all) {
        if (p.id == selected)
            return p.file.path;
    }
    return all.first().file.path;
}

QString modelName(const QString &model)
{
    if (model == QLatin1String(kCustom))
        return QFileInfo(AppSettings::localModelFile()).fileName();
    const QList<Preset> all = presets();
    for (const Preset &p : all) {
        if (p.id == model)
            return p.name;
    }
    return model;
}

std::optional<Preset> missingPreset(const QString &model)
{
    const QString selected = model.isEmpty() ? AppSettings::localModel() : model;
    if (selected == QLatin1String(kCustom))
        return std::nullopt;
    const QList<Preset> all = presets();
    Preset chosen = all.first();
    for (const Preset &p : all) {
        if (p.id == selected)
            chosen = p;
    }
    return QFileInfo::exists(chosen.file.path) ? std::nullopt : std::optional<Preset>(chosen);
}

bool hasOwnPrompt(const QString &modelFile)
{
    const QString name = QFileInfo(modelFile).fileName();
    return name.contains(QLatin1String("index-translate"), Qt::CaseInsensitive)
           || name.contains(QLatin1String("hy-mt"), Qt::CaseInsensitive)
           || name.contains(QLatin1String("hunyuan-mt"), Qt::CaseInsensitive);
}

namespace {

std::mutex g_mutex; // one translation at a time; guards everything below
Plugins::Engine *g_engine = nullptr;
gp_chat *g_chat = nullptr;
QString g_loadedPath;

void unloadLocked()
{
    if (g_chat)
        g_engine->chatClose(g_chat);
    g_chat = nullptr;
    g_loadedPath.clear();
}

bool ensureModel(const QString &path, QString *error)
{
    if (!g_engine) {
        Plugins::Engine *engine = Plugins::Engine::get(kEnginePlugin, error);
        if (engine && !engine->can(GP_CHAT)) {
            *error = QCoreApplication::translate("LocalModel", "The installed engine plugin cannot run language models.");
            engine = nullptr;
        }
        if (!engine)
            return false;
        g_engine = engine;
    }
    if (g_chat && g_loadedPath == path)
        return true;
    unloadLocked();
    if (!QFileInfo::exists(path)) {
        *error = QCoreApplication::translate("LocalModel", "The model file does not exist: %1").arg(QDir::toNativeSeparators(path));
        return false;
    }
    // Everything the GPU can take. GLIMPSE_LLAMA_GPU_LAYERS=0 forces the CPU,
    // e.g. to see how an office laptop without a graphics card would fare.
    bool overridden = false;
    const int gpuLayers = qEnvironmentVariableIntValue("GLIMPSE_LLAMA_GPU_LAYERS", &overridden);
    const QByteArray options = QStringLiteral("gpu_layers=%1\ncontext=4096\n").arg(overridden ? gpuLayers : 999).toUtf8();
    const QByteArray pluginDir = g_engine->directory().toUtf8();
    const QByteArray file = path.toUtf8();
    int code = GP_OK;
    char message[1024] = {};
    g_chat = g_engine->chatOpen(pluginDir.constData(), file.constData(), options.constData(), &code, message,
                                int(sizeof message));
    if (!g_chat) {
        switch (code) {
        case GP_ERROR_MODEL:
            *error = QCoreApplication::translate("LocalModel", "The model could not be loaded (is it a GGUF model llama.cpp supports?): %1")
                         .arg(QDir::toNativeSeparators(path));
            break;
        case GP_ERROR_MEMORY:
            *error = QCoreApplication::translate("LocalModel", "Not enough memory to run the model.");
            break;
        default:
            *error = QString::fromUtf8(message);
        }
        return false;
    }
    g_loadedPath = path;
    return true;
}

// The conversation for one paragraph, as each model wants it.
struct Prompt {
    QByteArray system;
    QByteArray user;
    QByteArray replyPrefix;
};

Prompt buildPrompt(const QString &text, const QString &language, const QString &systemPrompt, const QString &modelFile)
{
    const QByteArray userText = text.toUtf8();
    Prompt prompt;
    if (modelFile.contains(QLatin1String("index-translate"), Qt::CaseInsensitive)) {
        // Index-Translate's documented prompt; it answers without thinking
        // only when the thinking block is already closed (enable_thinking=False).
        prompt.user = QStringLiteral("请将以下文本翻译为%1，直接输出翻译结果，不要进行任何解释。\n\n").arg(language).toUtf8()
                      + userText;
        prompt.replyPrefix = "<think>\n\n</think>\n\n";
    } else if (hasOwnPrompt(modelFile)) {
        // The Hy-MT models' documented prompts (Chinese ones for Chinese);
        // they take no system message.
        prompt.user = language.contains(QStringLiteral("中文"))
                          ? QStringLiteral("将以下文本翻译为%1，注意只需要输出翻译后的结果，不要额外解释：\n\n").arg(language).toUtf8()
                                + userText
                          : QStringLiteral("Translate the following text into %1. Note that you should only output the "
                                           "translated result without any additional explanation:\n\n")
                                    .arg(language)
                                    .toUtf8()
                                + userText;
    } else {
        // A general model: the user's prompt (or the default one).
        prompt.system = systemPrompt.isEmpty()
                            ? QStringLiteral("Translate the text into %1. Reply with the translation only, without notes "
                                             "or quotes.")
                                  .arg(language)
                                  .toUtf8()
                            : systemPrompt.toUtf8();
        prompt.user = userText;
        // Qwen3 thinks before answering unless told not to.
        if (modelFile.contains(QLatin1String("qwen3"), Qt::CaseInsensitive))
            prompt.user += "\n/no_think";
    }
    return prompt;
}

QString translateOne(const QString &text, const QString &language, const QString &systemPrompt, QString *error)
{
    const Prompt prompt = buildPrompt(text, language, systemPrompt, QFileInfo(g_loadedPath).fileName());
    std::vector<gp_message> messages;
    if (!prompt.system.isEmpty())
        messages.push_back({"system", prompt.system.constData()});
    messages.push_back({"user", prompt.user.constData()});

    QString result;
    const auto take = [](void *context, int, const char *reply) { *static_cast<QString *>(context) = QString::fromUtf8(reply); };
    char message[1024] = {};
    const int code = g_engine->chatComplete(g_chat, messages.data(), int(messages.size()), prompt.replyPrefix.constData(),
                                            2048, take, &result, message, int(sizeof message));
    if (code == GP_ERROR_TOO_LONG) {
        *error = QCoreApplication::translate("LocalModel", "A paragraph is too long for the local model; split it with blank lines.");
        return {};
    }
    if (code != GP_OK) {
        *error = QCoreApplication::translate("LocalModel", "The local model failed to read the text.")
                 + QLatin1Char(' ') + QString::fromUtf8(message);
        return {};
    }
    // Reasoning models may still emit an (empty) thinking block first.
    static const QRegularExpression think(QStringLiteral("<think>.*?</think>"),
                                          QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression strayTag(QStringLiteral("</?think>"));
    result.remove(think);
    result.remove(strayTag);
    return result.trimmed();
}

} // namespace

QString unavailableReason()
{
    if (Plugins::engineLibrary(kEnginePlugin).isEmpty())
        return QCoreApplication::translate("LocalModel", "Needs the local translation engine plugin (llama.cpp).");
    return Plugins::engineUnusableReason(kEnginePlugin);
}

QStringList translate(const QStringList &texts, const QString &language, QString *error, const QString &model,
                      const QString &systemPrompt)
{
    std::lock_guard lock(g_mutex);
    if (!ensureModel(modelPath(model), error))
        return {};
    QStringList results;
    for (const QString &text : texts) {
        results << translateOne(text, language, systemPrompt, error);
        if (!error->isEmpty())
            return {};
    }
    return results;
}

void release()
{
    // A translation in progress keeps the model; it is released next time.
    std::unique_lock lock(g_mutex, std::try_to_lock);
    if (lock.owns_lock())
        unloadLocked();
}

} // namespace LocalModel
