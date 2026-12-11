#pragma once

#include <QString>
#include <QStringList>

#include <functional>

class QObject;

// Text translation through online services or on this computer, chosen in
// the settings like the OCR engine.
namespace Translate {

// The engine plugins that translate, by their ids ("translate-firefox",
// "translate-llama", any other installed), and the online services:
// "google-free" (no key), "index" (Bilibili, no key), "deepl", "google",
// "microsoft", "claude", "openai" (any OpenAI-compatible API).
QStringList engineIds();
// Whether `engine` is an engine plugin's (see PluginTranslator).
bool isPlugin(const QString &engine);
// The id an engine stored by an earlier version ("local") has now.
QString storedEngineId(const QString &id);
QString engineName(const QString &id);
// One or two sentences on quality, cost and what the key is, for the settings page.
QString engineDescription(const QString &id);
QString defaultEngine();
// Most online services need the user's API key; the free Google service and
// the offline engines do not. (The OpenAI-compatible one takes a key, but a
// server on this computer may not want one.)
bool needsKey(const QString &engine);
bool takesKey(const QString &engine);
// Whether the settings have what the engine needs (key, address, model);
// the files of the offline engines are not checked.
bool isConfigured(const QString &engine);

// The language-model engines take a prompt the user can change: "claude",
// "openai", and an engine plugin with the setting "prompt" (for its general
// models; see PluginTranslator::takesPrompt). {language} in it stands for
// the target language.
bool takesPrompt(const QString &engine);
QString defaultPrompt(const QString &engine);
// The prompt the settings give the engine: the user's or the default.
QString settingsPrompt(const QString &engine);
// The prompt to send for `target`: `custom` (one translation's own) if any,
// else the settings'.
QString prompt(const QString &engine, const QString &target, const QString &custom = QString());

// Target languages: "zh-Hans", "zh-Hant", "ja", "en", "ko", "fr", "de", "es", "ru".
QStringList targetLanguages();
// The language's name in itself ("日本語"), so it reads right in any UI language.
QString languageName(const QString &code);
// The UI language's counterpart (zh_CN -> zh-Hans, ja -> ja, else en).
QString defaultTarget();

// Translates `texts` (one entry per paragraph; the source language is detected)
// into `target` with `engine`, using the key stored in the settings. `done` is
// called on `context`'s thread with one translation per text, or with an error
// message. Nothing is called if `context` is destroyed first. `model` picks
// an engine plugin's model (see PluginTranslator::choices; empty: the
// settings' one); `prompt` replaces the settings' prompt of an engine that
// takes one.
using Callback = std::function<void(const QStringList &translations, const QString &error)>;
void translate(const QString &engine, const QStringList &texts, const QString &target, QObject *context,
               Callback done, const QString &model = QString(), const QString &prompt = QString());

} // namespace Translate
