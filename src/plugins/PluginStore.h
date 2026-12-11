#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

// Plugins: the recognition and translation engines other than Windows OCR,
// and their models, each installed on its own, with a version of its own.
//
// A plugin lives in <data folder>/plugins/<id>/ (the program's folder on
// Windows, see SettingsStore::dataFolder()), with its files and a
// plugin.json that tells what it is:
//
//   {"id": "translate-firefox-ja-en", "version": "2.0.0", "kind": "model",
//    "engine": "translate-firefox", "platform": "", "api": 0,
//    "name": "Firefox translation: Japanese → English",
//    "files": [{"path": "model.jaen.intgemm.alphas.bin", "sha256": "…", "size": 1234}]}
//
// "engine" is, for a model, the engine plugin that runs it; "platform" and
// "api" matter for engines (native libraries): the system they were built
// for ("windows-x64") and the version of the interface Glimpse calls them
// through, which must be the one this Glimpse expects.
//
// A plugin zip holds the same: plugin.json and the files, at its top or in
// one folder. Installing one unpacks it beside the others; when the plugin
// is in use (an engine's libraries loaded), the new copy waits in
// plugins/.pending/ and takes its place at the next start.
namespace Plugins {

enum class Kind {
    Engine,
    Model,
};

struct File {
    QString path; // relative to the plugin's folder, '/'-separated
    QByteArray sha256 = {}; // hex, lower case; empty: not checked
    qint64 size = -1;       // -1: not known
};

struct Manifest {
    QString id;
    QString version;
    Kind kind = Kind::Model;
    QString engine;
    QString platform; // empty: any
    int api = 0;
    QString name;
    QList<File> files;

    // Null, with `error` set, when `json` is no plugin.json.
    static std::optional<Manifest> fromJson(const QByteArray &json, QString *error);
    QByteArray toJson() const;
};

// The system plugins built for here are for: "windows-x64", "linux-x64".
QString platform();
// The interface version an engine plugin must have for this Glimpse; 0 for
// ids that are no engine.
int engineApi(const QString &engine);

// Compares versions ("1.10.0" > "1.9.2"); a suffix ("2.1a1") is ignored.
int compareVersions(const QString &a, const QString &b);

// <data folder>/plugins.
QString folder();
// Where plugin `id` is (or goes).
QString directory(const QString &id);

// The installed plugin `id`, as its plugin.json says.
std::optional<Manifest> installed(const QString &id);
QList<Manifest> installedAll();
// Why the installed `id` cannot be used here (built for another system, or
// for another interface); empty if it can, or if it is not installed.
QString unusableReason(const Manifest &manifest);

// Writes the plugin.json of `manifest`, whose files are in its folder (a
// model just downloaded there).
bool markInstalled(const Manifest &manifest, QString *error);

// Model plugins: the manifests of those this Glimpse knows, given at start
// by the application (see PluginCatalog.h), so that models downloaded or
// chosen through ModelStore are recorded as installed.
void setModelCatalog(std::function<QList<Manifest>()> catalog);
std::optional<Manifest> knownModel(const QString &id);
// Writes plugin.json for the models among `ids` whose files are all in
// place, and drops it for those missing a file.
void recordModels(const QStringList &ids);

// Removes plugin `id`. When its files are in use, it goes at the next start.
// Empty on success, else the error.
QString remove(const QString &id);

// The path of `file` of engine `engine`: in its plugin folder when the
// plugin is installed and usable, else next to the executable (where Linux
// packages and builds keep the libraries they bring along). Empty when it is
// in neither.
QString enginePath(const QString &engine, const QString &file);

// Finishes what waited for a restart: plugins installed or removed while in
// use. Call once at start, before any engine is loaded.
void applyPending();

// --- Plugin zips ---------------------------------------------------------------

struct Package {
    QString zip;      // the file
    QString root;     // the folder in the zip with plugin.json ("" or "name/")
    Manifest manifest;
    qint64 unpackedSize = 0;
    QString error;    // non-empty: not a usable plugin package
};

// The plugin zips among `paths`: zip files, and folders searched for them
// (with their subfolders). Zips that are no plugin are left out; those that
// are but cannot be used here come with their error.
QList<Package> scan(const QStringList &paths);

// Reports progress (bytes done of `total`) and returns false to stop.
using Progress = std::function<bool(qint64 done, qint64 total)>;

struct InstallResult {
    QString error;        // non-empty: not installed
    bool canceled = false;
    bool atRestart = false; // in use: installed at the next start
};

// Unpacks `package` into its plugin's folder, checking each file against
// the manifest.
InstallResult install(const Package &package, const Progress &progress = {});

// Packs installed plugin `id` into the zip `zipPath` (to carry it to another
// computer). Empty on success, else the error.
QString exportZip(const QString &id, const QString &zipPath, const Progress &progress = {});

} // namespace Plugins
