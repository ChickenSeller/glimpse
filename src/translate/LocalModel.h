#pragma once

#include "ocr/OcrEngine.h" // ModelFile

#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

// Offline translation with a language model, the plugin translate-llama
// (llama.cpp): the models it offers (presets), their prompts and the
// translation are the plugin's; any GGUF chat model file can be chosen
// instead. See PluginTranslator.
namespace LocalModel {

struct Preset {
    QString id;      // the model plugin's id without the engine's: "hy-mt2-1.8b"
    QString name;    // shown in the settings, in the plugin's words
    ModelFile file;  // where it is fetched from and stored
    bool ownPrompt = false; // made for translation: takes no instructions
};

// The engine's models; none while its plugin is missing.
QList<Preset> presets();
QString engineId();
QString defaultPreset();
// "custom" selects the file from AppSettings::localModelFile().
inline constexpr char kCustom[] = "custom";

// `model` below is a preset id or kCustom; empty means the one the settings
// select.

// The model file (may not exist yet).
QString modelPath(const QString &model = QString());
// The preset to download, if the model is one and missing.
std::optional<Preset> missingPreset(const QString &model = QString());
// The model's name for the UI: the preset's, or the custom file's.
QString modelName(const QString &model);

// Why local translation cannot run here (its plugin is missing); empty if it can.
QString unavailableReason();

// Whether the model file is a preset made for translation, which takes no
// instructions: the user's prompt is for general models only.
bool hasOwnPrompt(const QString &modelFile);

// Translates each text into `language` (its name, e.g. "日本語"). Blocking:
// call it off the GUI thread. The model stays loaded between calls until
// release(). `systemPrompt` instructs a general model (see hasOwnPrompt).
QStringList translate(const QStringList &texts, const QString &language, QString *error,
                      const QString &model = QString(), const QString &systemPrompt = QString());
// Frees the model (and its GPU memory) if it is loaded and not in use.
void release();

} // namespace LocalModel
