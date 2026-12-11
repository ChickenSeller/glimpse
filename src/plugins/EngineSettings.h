#pragma once

#include <QMap>
#include <QString>

class QWidget;

// The settings of engine plugins (see "Settings" in
// plugin-api/glimpse_plugin.h): the window of an engine's Advanced button,
// drawn from the form the plugin describes or made by the plugin itself, and
// the values Glimpse keeps for it and passes to it.
namespace Plugins {

using SettingValues = QMap<QString, QString>;

// Lines of key=value, a value's backslashes and line breaks escaped, as the
// plugins take them.
SettingValues parseSettings(const QString &text);
QString formatSettings(const SettingValues &values);

// Whether engine `engine` has settings (its plugin is installed and says so).
bool hasSettings(const QString &engine);
// Whether its form has the setting `key` (a translation engine's "prompt").
bool hasSetting(const QString &engine, const QString &key);
// The defaults of its form.
SettingValues settingDefaults(const QString &engine);
// What the user set (over the defaults).
SettingValues storedSettings(const QString &engine);
// Keeps `values`, but those equal to the form's defaults, which then follow
// later versions of the plugin.
void storeSettings(const QString &engine, const SettingValues &values);
// The setting `key`: the user's, else the form's default.
QString settingValue(const QString &engine, const QString &key);
// What the engine is opened with: the defaults with the user's values over
// them, formatted.
QString engineOptions(const QString &engine);

// Shows the engine's settings window; true when OK changed them.
bool editSettings(const QString &engine, QWidget *parent);

} // namespace Plugins
