#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

// Plugins: the recognition and translation engines other than Windows OCR,
// and their models, each installed on its own, with a version of its own.
//
// A plugin lives in <data folder>/plugins/<id>/ (beside config.ini, see
// SettingsStore::dataFolder()), with its files and a plugin.json that tells
// only what is needed without loading anything:
//
//   {"id": "translate-firefox-ja-en", "version": "2.0.0", "kind": "model",
//    "engine": "translate-firefox",
//    "files": [{"path": "model.jaen.intgemm.alphas.bin", "sha256": "…", "size": 1234}]}
//   {"id": "ocr-paddle", "version": "2.0.0", "kind": "engine", "library": "glimpse-paddle.dll",
//    "files": [...]}
//
// "engine" is, for a model, the engine plugin that runs it; "library" is an
// engine's entry, which says the rest itself, its models' too
// (plugin-api/glimpse_plugin.h, plugins/Engine.h).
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
    QString engine;  // models: their engine plugin
    QString library; // engines: their entry library
    QString name;    // not stored: what the engine says (Engine.h)
    QList<File> files;

    // Null, with `error` set, when `json` is no plugin.json.
    static std::optional<Manifest> fromJson(const QByteArray &json, QString *error);
    QByteArray toJson() const;
};

// Tells when plugins were installed or removed, from wherever (the plugins
// page, the downloads text recognition or translation ask for): changed()
// comes in the main thread, once for the changes made until then.
class Changes : public QObject
{
    Q_OBJECT
public:
    static Changes *instance();
    // Called by what installs or removes plugins, from any thread.
    static void tell();

signals:
    void changed();

private:
    Changes() = default;
};

// The system plugins built for here are for: "windows-x64", "linux-x64".
QString platform();

// Compares versions ("1.10.0" > "1.9.2"); a suffix ("2.1a1") is ignored.
int compareVersions(const QString &a, const QString &b);

// <data folder>/plugins.
QString folder();
// Where plugin `id` is (or goes).
QString directory(const QString &id);

// The engine plugins that come with the full package of Glimpse, in
// plugins/ beside the executable: where that is not folder() (Linux's
// /opt/glimpse, a folder Glimpse cannot write to), they count as installed
// until the same plugin is installed into folder(), which then has the
// newer one; they cannot be removed.
QString bundledFolder();
bool isBundled(const QString &id);

// The installed plugin `id`, as its plugin.json says (in folder(), or one
// that came with Glimpse).
std::optional<Manifest> installed(const QString &id);
QList<Manifest> installedAll();
// Why the installed `manifest` cannot be used here (for an engine: what
// plugins/Engine.h finds); empty if it can.
QString unusableReason(const Manifest &manifest);

// Writes the plugin.json of `manifest`, whose files are in its folder (a
// model just downloaded there).
bool markInstalled(const Manifest &manifest, QString *error);

// The manifest of model `id`, as its engine offers it (plugins/Engine.h).
std::optional<Manifest> knownModel(const QString &id);
// Writes plugin.json for the models among `ids` whose files are all in
// place, and drops it for those missing a file.
void recordModels(const QStringList &ids);

// Removes plugin `id`. When its files are in use, it goes at the next start.
// Empty on success, else the error.
QString remove(const QString &id);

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
