#include "LocalModel.h"

#include "PluginTranslator.h"
#include "app/AppSettings.h"
#include "ocr/ModelStore.h"
#include "plugins/Engine.h"

#include <QFileInfo>

namespace {

const QString kEngine = QStringLiteral("translate-llama");

// A model plugin's id is its engine's, a dash, and its own name.
QString pluginOf(const QString &preset)
{
    return kEngine + QLatin1Char('-') + preset;
}

QString selected(const QString &model)
{
    return model.isEmpty() ? AppSettings::localModel() : model;
}

} // namespace

namespace LocalModel {

QString engineId()
{
    return kEngine;
}

QList<Preset> presets()
{
    QList<Preset> list;
    const QList<Plugins::ModelInfo> models = Plugins::engineModels(kEngine);
    for (const Plugins::ModelInfo &m : models) {
        const QList<ModelFile> files = ModelStore::filesOf(m.id);
        if (files.isEmpty())
            continue;
        Preset p{m.id.mid(kEngine.size() + 1), m.name, files.first(), (m.flags & GP_MODEL_OWN_PROMPT) != 0};
        if (m.flags & GP_MODEL_DEFAULT)
            list.prepend(p);
        else
            list << p;
    }
    return list;
}

QString defaultPreset()
{
    const QList<Preset> all = presets();
    return all.isEmpty() ? QString() : all.first().id;
}

QString modelPath(const QString &model)
{
    const QString chosen = selected(model);
    if (chosen == QLatin1String(kCustom))
        return AppSettings::localModelFile();
    const QList<Preset> all = presets();
    for (const Preset &p : all) {
        if (p.id == chosen)
            return p.file.path;
    }
    return all.isEmpty() ? QString() : all.first().file.path;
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
    const QString chosen = selected(model);
    if (chosen == QLatin1String(kCustom))
        return std::nullopt;
    const QList<Preset> all = presets();
    if (all.isEmpty())
        return std::nullopt;
    Preset found = all.first();
    for (const Preset &p : all) {
        if (p.id == chosen)
            found = p;
    }
    return QFileInfo::exists(found.file.path) ? std::nullopt : std::optional<Preset>(found);
}

bool hasOwnPrompt(const QString &modelFile)
{
    const QList<Preset> all = presets();
    for (const Preset &p : all) {
        if (p.file.path == modelFile)
            return p.ownPrompt;
    }
    return false;
}

QString unavailableReason()
{
    return PluginTranslator::unavailableReason(kEngine);
}

QStringList translate(const QStringList &texts, const QString &language, QString *error, const QString &model,
                      const QString &systemPrompt)
{
    const QString chosen = selected(model);
    const QString which = chosen == QLatin1String(kCustom) ? AppSettings::localModelFile() : pluginOf(chosen);
    // Everything the GPU can take. GLIMPSE_LLAMA_GPU_LAYERS=0 forces the CPU,
    // e.g. to see how an office laptop without a graphics card would fare.
    bool overridden = false;
    const int gpuLayers = qEnvironmentVariableIntValue("GLIMPSE_LLAMA_GPU_LAYERS", &overridden);
    const QString options = QStringLiteral("gpu_layers=%1\ncontext=4096\n").arg(overridden ? gpuLayers : 999);
    return PluginTranslator::translate(kEngine, PluginTranslator::Request{texts, QString(), language, which, systemPrompt},
                                       error, options);
}

void release()
{
    PluginTranslator::release(kEngine);
}

} // namespace LocalModel
