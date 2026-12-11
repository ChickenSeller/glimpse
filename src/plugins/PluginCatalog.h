#pragma once

#include "ocr/OcrEngine.h" // ModelFile
#include "plugins/PluginStore.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <optional>

class QWidget;

// The plugins this Glimpse knows, where they come from, and getting them.
//
// Engine plugins (native libraries) are published on their own, each with
// its own version: the homepage's plugins.json lists the latest of each
// (served live from the package registry, see deploy/nginx/):
//
//   {"plugins": [{"id", "version", "platform", "api", "url", "sha256", "size"}, ...]}
//
// Model plugins are downloaded file by file from where their makers publish
// them (or the mirror, see ModelStore::sources()), as their engine plugin
// says; a new version of one comes with a new version of its engine. Either kind can also be installed from a plugin
// zip (made with "Export" on another computer, or downloaded by hand).
namespace PluginCatalog {

struct Entry {
    Plugins::Manifest manifest; // models: their version and files; engines: their id and name
    QString description;        // the plugin's own, once its engine is installed
    QString group;              // "Text recognition", "Translation"
    QList<ModelFile> sources;   // models: where each file is downloaded from
};

// Every plugin: each engine, followed by its models (those its plugin
// offers, once it is installed).
QList<Entry> all();
std::optional<Entry> find(const QString &id);
QString name(const QString &id);

// At start, after SettingsStore and before any engine is used: finishes
// installs that waited for a restart, moves the models an earlier Glimpse
// downloaded (to <data>/models and <data>/ocr) into their plugins, and
// records the complete ones as installed.
void setUp();
// Moves the models an earlier Glimpse downloaded into the plugins of the
// engines now installed.
void adoptLegacyModels();

enum class State {
    Missing,
    Installed,
    Outdated, // a newer version is known (models: this Glimpse's; engines: the index's)
    Unusable, // installed, but not for this system or this Glimpse
};

// --- The online index ------------------------------------------------------------

struct Release {
    QString id;
    QString version;
    QString platform;
    int api = 0;
    QUrl url;
    QByteArray sha256;
    qint64 size = 0;
};

// The homepage's plugins.json, with a progress dialog when `parent` is
// given. Null with `error` set when it cannot be had.
std::optional<QList<Release>> fetchIndex(QWidget *parent, QString *error);
QUrl indexUrl();
// The releases in a plugins.json this Glimpse can use (its system, its
// engines' interfaces), the newest of each plugin; null if it is none.
std::optional<QList<Release>> parseIndex(const QByteArray &json, const QUrl &base);

// Offers updating the installed plugins among `ids` (from updates()),
// each to be checked or not; `header` starts the message. Downloads and
// installs the checked ones. False if the user declined.
bool offerUpdates(const QStringList &ids, const QList<Release> &index, const QString &header, QWidget *parent);

// The state of plugin `id`: `index` (may be empty) tells whether a newer
// engine is out. `reason` explains Unusable.
State state(const QString &id, const QList<Release> &index, QString *installedVersion = nullptr, QString *reason = nullptr);
// The newest version known of `id`: the index's for engines, this Glimpse's
// for models. Empty when not known.
QString availableVersion(const QString &id, const QList<Release> &index);
// The installed plugins that have a newer version.
QStringList updates(const QList<Release> &index);

// --- Getting plugins -------------------------------------------------------------

struct Outcome {
    QStringList installed; // ids now in place
    bool atRestart = false; // some of them only once Glimpse restarts
};

// Downloads and installs `ids`: engines from `index`, models from their
// sources. Errors are shown; what could be installed is.
Outcome download(const QStringList &ids, const QList<Release> &index, QWidget *parent);
// Installs `packages` (from Plugins::scan()) with a progress dialog.
Outcome install(const QList<Plugins::Package> &packages, QWidget *parent);

// Asks for plugins `ids` that a feature needs (`message` says which): to
// download them, or to install them from plugin zips. True once all of them
// are in place.
bool obtain(const QStringList &ids, const QString &title, const QString &message, QWidget *parent);

// Says that Glimpse has to restart for plugins in use to be replaced.
void tellRestart(QWidget *parent);

} // namespace PluginCatalog
