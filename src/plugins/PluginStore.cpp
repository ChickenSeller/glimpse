#include "PluginStore.h"

#include "Engine.h"
#include "app/SettingsStore.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QVersionNumber>

#include <miniz.h>

#include <atomic>
#include <ctime>

namespace {

const QString kManifest = QStringLiteral("plugin.json");
const QString kPending = QStringLiteral(".pending");   // installed while in use
const QString kStaging = QStringLiteral(".staging");   // being unpacked
const QString kRemoved = QStringLiteral(".removed");   // removed while in use
const QString kEngine = QStringLiteral("engine");
const QString kModel = QStringLiteral("model");

QString tr(const char *text)
{
    return QCoreApplication::translate("Plugins", text);
}

// A path from a zip or a manifest that stays inside the plugin's folder.
bool isSafePath(const QString &path)
{
    if (path.isEmpty() || path.startsWith(QLatin1Char('/')) || path.contains(QLatin1Char('\\'))
        || path.contains(QLatin1Char(':')))
        return false;
    const QStringList parts = path.split(QLatin1Char('/'));
    for (const QString &part : parts) {
        if (part == QLatin1String("..") || part == QLatin1String("."))
            return false;
    }
    return true;
}

// --- miniz on QFile ------------------------------------------------------------

size_t readFile(void *opaque, mz_uint64 offset, void *buffer, size_t n)
{
    auto *file = static_cast<QFile *>(opaque);
    if (qint64(offset) != file->pos() && !file->seek(qint64(offset)))
        return 0;
    const qint64 got = file->read(static_cast<char *>(buffer), qint64(n));
    return got < 0 ? 0 : size_t(got);
}

size_t writeFile(void *opaque, mz_uint64 offset, const void *buffer, size_t n)
{
    auto *file = static_cast<QIODevice *>(opaque);
    if (qint64(offset) != file->pos() && !file->seek(qint64(offset)))
        return 0;
    return file->write(static_cast<const char *>(buffer), qint64(n)) == qint64(n) ? n : 0;
}

// A zip open for reading.
class ZipReader
{
public:
    explicit ZipReader(const QString &path)
        : m_file(path)
    {
        if (!m_file.open(QIODevice::ReadOnly))
            return;
        m_zip.m_pRead = readFile;
        m_zip.m_pIO_opaque = &m_file;
        m_open = mz_zip_reader_init(&m_zip, mz_uint64(m_file.size()), 0);
    }
    ~ZipReader()
    {
        if (m_open)
            mz_zip_reader_end(&m_zip);
    }
    ZipReader(const ZipReader &) = delete;
    ZipReader &operator=(const ZipReader &) = delete;

    bool isOpen() const { return m_open; }
    mz_zip_archive *zip() { return &m_zip; }
    QString error() { return QString::fromLatin1(mz_zip_get_error_string(mz_zip_get_last_error(&m_zip))); }

    struct Entry {
        mz_uint index;
        QString name;
        qint64 size;
        bool directory;
    };
    QList<Entry> entries()
    {
        QList<Entry> list;
        const mz_uint count = mz_zip_reader_get_num_files(&m_zip);
        for (mz_uint i = 0; i < count; ++i) {
            mz_zip_archive_file_stat stat;
            if (!mz_zip_reader_file_stat(&m_zip, i, &stat))
                continue;
            list << Entry{i, QString::fromUtf8(stat.m_filename), qint64(stat.m_uncomp_size),
                          bool(mz_zip_reader_is_file_a_directory(&m_zip, i))};
        }
        return list;
    }

    QByteArray read(mz_uint index)
    {
        size_t size = 0;
        void *data = mz_zip_reader_extract_to_heap(&m_zip, index, &size, 0);
        if (!data)
            return {};
        QByteArray bytes(static_cast<const char *>(data), qsizetype(size));
        mz_free(data);
        return bytes;
    }

private:
    QFile m_file;
    mz_zip_archive m_zip{};
    bool m_open = false;
};

// Writes what a zip entry holds into a file, hashing it and reporting progress.
struct Sink {
    QSaveFile *out;
    QCryptographicHash *hash;
    const Plugins::Progress *progress;
    qint64 base;  // bytes of earlier entries
    qint64 total; // of all
    qint64 done = 0;
    bool canceled = false;
};

size_t writeSink(void *opaque, mz_uint64, const void *buffer, size_t n)
{
    auto *sink = static_cast<Sink *>(opaque);
    const char *bytes = static_cast<const char *>(buffer);
    if (sink->out->write(bytes, qint64(n)) != qint64(n))
        return 0;
    sink->hash->addData(QByteArrayView(bytes, qsizetype(n)));
    sink->done += qint64(n);
    if (*sink->progress && !(*sink->progress)(sink->base + sink->done, sink->total)) {
        sink->canceled = true;
        return 0;
    }
    return n;
}

bool removeTree(const QString &path)
{
    return !QFileInfo::exists(path) || QDir(path).removeRecursively();
}

// Moves `from` to `to` (a folder), replacing what is there. False when
// something in the way is in use; nothing has changed then.
bool replaceFolder(const QString &from, const QString &to)
{
    if (QFileInfo::exists(to)) {
        // Aside first, so that a folder in use stays whole.
        const QString aside = to + QStringLiteral(".old");
        removeTree(aside);
        if (!QDir().rename(to, aside))
            return false;
        if (!QDir().rename(from, to)) {
            QDir().rename(aside, to);
            return false;
        }
        removeTree(aside);
        return true;
    }
    QDir().mkpath(QFileInfo(to).absolutePath());
    return QDir().rename(from, to);
}

} // namespace

namespace Plugins {

// --- manifest ------------------------------------------------------------------

std::optional<Manifest> Manifest::fromJson(const QByteArray &json, QString *error)
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
    if (!document.isObject()) {
        if (error)
            *error = tr("plugin.json cannot be read: %1").arg(parseError.errorString());
        return std::nullopt;
    }
    const QJsonObject object = document.object();
    Manifest m;
    m.id = object.value(QStringLiteral("id")).toString();
    m.version = object.value(QStringLiteral("version")).toString();
    const QString kind = object.value(QStringLiteral("kind")).toString();
    m.kind = kind == kEngine ? Kind::Engine : Kind::Model;
    m.engine = object.value(QStringLiteral("engine")).toString();
    m.library = object.value(QStringLiteral("library")).toString();
    const QJsonArray files = object.value(QStringLiteral("files")).toArray();
    for (const QJsonValue &value : files) {
        const QJsonObject f = value.toObject();
        m.files << File{f.value(QStringLiteral("path")).toString(),
                        f.value(QStringLiteral("sha256")).toString().toLatin1().toLower(),
                        qint64(f.value(QStringLiteral("size")).toDouble(-1))};
    }

    QString problem;
    static const QRegularExpression idPattern(QStringLiteral("^[a-z0-9][a-z0-9._-]*$"));
    if (!idPattern.match(m.id).hasMatch())
        problem = tr("plugin.json has no valid id.");
    else if (QVersionNumber::fromString(m.version).isNull())
        problem = tr("plugin.json has no valid version.");
    else if (kind != kEngine && kind != kModel)
        problem = tr("plugin.json has no valid kind.");
    else if (m.files.isEmpty())
        problem = tr("plugin.json lists no files.");
    else if (m.kind == Kind::Engine
             && std::none_of(m.files.cbegin(), m.files.cend(), [&m](const File &f) { return f.path == m.library; }))
        problem = tr("plugin.json names no library among its files.");
    for (const File &f : std::as_const(m.files)) {
        if (problem.isEmpty() && (!isSafePath(f.path) || f.path == kManifest))
            problem = tr("plugin.json lists an invalid file name: %1").arg(f.path);
    }
    if (!problem.isEmpty()) {
        if (error)
            *error = problem;
        return std::nullopt;
    }
    return m;
}

QByteArray Manifest::toJson() const
{
    QJsonArray list;
    for (const File &f : files) {
        QJsonObject o{{QStringLiteral("path"), f.path}};
        if (!f.sha256.isEmpty())
            o.insert(QStringLiteral("sha256"), QString::fromLatin1(f.sha256));
        if (f.size >= 0)
            o.insert(QStringLiteral("size"), double(f.size));
        list << o;
    }
    QJsonObject object{
        {QStringLiteral("id"), id},
        {QStringLiteral("version"), version},
        {QStringLiteral("kind"), kind == Kind::Engine ? kEngine : kModel},
    };
    if (kind == Kind::Engine)
        object.insert(QStringLiteral("library"), library);
    else
        object.insert(QStringLiteral("engine"), engine);
    object.insert(QStringLiteral("files"), list);
    return QJsonDocument(object).toJson(QJsonDocument::Indented);
}

// --- what is installed ---------------------------------------------------------

QString platform()
{
#if defined(Q_OS_WIN)
    return QStringLiteral("windows-x64");
#elif defined(Q_OS_LINUX)
    return QStringLiteral("linux-x64");
#else
    return QStringLiteral("other");
#endif
}

Changes *Changes::instance()
{
    static Changes *changes = [] {
        auto *c = new Changes;
        c->moveToThread(QCoreApplication::instance()->thread());
        return c;
    }();
    return changes;
}

void Changes::tell()
{
    static std::atomic_bool pending{false};
    if (pending.exchange(true))
        return; // one changed() for all until it is sent
    Changes *c = instance();
    QMetaObject::invokeMethod(
        c,
        [c] {
            pending = false;
            emit c->changed();
        },
        Qt::QueuedConnection);
}

int compareVersions(const QString &a, const QString &b)
{
    return QVersionNumber::compare(QVersionNumber::fromString(a), QVersionNumber::fromString(b));
}

QString folder()
{
    return QDir(SettingsStore::dataFolder()).filePath(QStringLiteral("plugins"));
}

QString directory(const QString &id)
{
    return QDir(folder()).filePath(id);
}

namespace {

std::optional<Manifest> manifestIn(const QString &dir, const QString &id)
{
    QFile file(QDir(dir).filePath(kManifest));
    if (!file.open(QIODevice::ReadOnly))
        return std::nullopt;
    std::optional<Manifest> m = Manifest::fromJson(file.readAll(), nullptr);
    if (m && m->id != id)
        return std::nullopt;
    return m;
}

} // namespace

QString bundledFolder()
{
    return QDir(SettingsStore::programFolder()).filePath(QStringLiteral("plugins"));
}

bool isBundled(const QString &id)
{
    // Only where the program's folder is not the plugin folder (where it is,
    // its plugins are installed ones, which can be updated and removed).
    if (QDir(bundledFolder()) == QDir(folder()) || manifestIn(directory(id), id))
        return false;
    const std::optional<Manifest> m = manifestIn(QDir(bundledFolder()).filePath(id), id);
    return m && m->kind == Kind::Engine;
}

std::optional<Manifest> installed(const QString &id)
{
    if (std::optional<Manifest> m = manifestIn(directory(id), id))
        return m;
    if (isBundled(id))
        return manifestIn(QDir(bundledFolder()).filePath(id), id);
    return std::nullopt;
}

QList<Manifest> installedAll()
{
    QList<Manifest> list;
    QStringList ids = QDir(folder()).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    const QStringList bundled = QDir(bundledFolder()).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &id : bundled) {
        if (!ids.contains(id) && isBundled(id))
            ids << id;
    }
    for (const QString &id : std::as_const(ids)) {
        if (id.startsWith(QLatin1Char('.')))
            continue;
        if (std::optional<Manifest> m = installed(id))
            list << *m;
    }
    return list;
}

QString unusableReason(const Manifest &m)
{
    return m.kind == Kind::Engine ? engineUnusableReason(m.id) : QString();
}

bool markInstalled(const Manifest &manifest, QString *error)
{
    const QString dir = directory(manifest.id);
    QDir().mkpath(dir);
    QSaveFile file(QDir(dir).filePath(kManifest));
    if (!file.open(QIODevice::WriteOnly) || file.write(manifest.toJson()) < 0 || !file.commit()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    Changes::tell();
    return true;
}

std::optional<Manifest> knownModel(const QString &id)
{
    const std::optional<ModelInfo> model = findModel(id);
    if (!model)
        return std::nullopt;
    Manifest m;
    m.id = model->id;
    m.version = model->version;
    m.kind = Kind::Model;
    m.engine = model->engine;
    m.name = model->name;
    for (const ModelInfo::File &f : model->files)
        m.files << File{f.path, f.sha256, f.size};
    return m;
}

void recordModels(const QStringList &ids)
{
    for (const QString &id : ids) {
        const std::optional<Manifest> m = knownModel(id);
        if (!m)
            continue;
        const QDir dir(directory(id));
        bool complete = true;
        for (const File &f : m->files)
            complete = complete && QFileInfo::exists(dir.filePath(f.path));
        const std::optional<Manifest> present = installed(id);
        if (complete && (!present || present->version != m->version))
            markInstalled(*m, nullptr);
        else if (!complete && present && QFile::remove(dir.filePath(kManifest)))
            Changes::tell();
    }
}

QString remove(const QString &id)
{
    if (isBundled(id))
        return tr("%1 comes with Glimpse: it goes when Glimpse is uninstalled.").arg(id);
    const QString dir = directory(id);
    if (!QFileInfo::exists(dir))
        return {};
    // Renamed out of the way first: a folder whose libraries are loaded
    // cannot be renamed, and then goes at the next start.
    const QString gone = QDir(QDir(folder()).filePath(kRemoved)).filePath(id);
    removeTree(gone);
    QDir().mkpath(QFileInfo(gone).absolutePath());
    if (QDir().rename(dir, gone)) {
        removeTree(gone);
        Changes::tell();
        return {};
    }
    // In use: plugin.json goes now (the plugin no longer counts as
    // installed), the rest at the next start.
    QFile::remove(QDir(dir).filePath(kManifest));
    Changes::tell();
    QFile marker(gone);
    if (!marker.open(QIODevice::WriteOnly))
        return tr("Could not remove %1: %2").arg(id, marker.errorString());
    return {};
}

void applyPending()
{
    const QDir root(folder());
    // Removed while in use: a marker file per plugin.
    const QDir removed(root.filePath(kRemoved));
    const QFileInfoList gone = removed.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot);
    for (const QFileInfo &entry : gone) {
        if (entry.isFile()) {
            removeTree(root.filePath(entry.fileName()));
            QFile::remove(entry.filePath());
        } else {
            removeTree(entry.filePath());
        }
    }
    root.rmdir(kRemoved);

    // Installed while in use.
    const QDir pending(root.filePath(kPending));
    const QStringList ids = pending.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &id : ids)
        replaceFolder(pending.filePath(id), root.filePath(id));
    root.rmdir(kPending);
    removeTree(root.filePath(kStaging));
}

// --- zips ----------------------------------------------------------------------

namespace {

// The plugin in the zip at `path`, if it is one: plugin.json at its top or
// in a single folder.
std::optional<Package> readPackage(const QString &path)
{
    ZipReader reader(path);
    if (!reader.isOpen())
        return std::nullopt;
    const QList<ZipReader::Entry> entries = reader.entries();
    const ZipReader::Entry *manifestEntry = nullptr;
    for (const ZipReader::Entry &e : entries) {
        if (e.directory)
            continue;
        if (e.name == kManifest || (e.name.endsWith(QLatin1Char('/') + kManifest) && e.name.count(QLatin1Char('/')) == 1)) {
            if (!manifestEntry || e.name.size() < manifestEntry->name.size())
                manifestEntry = &e;
        }
    }
    if (!manifestEntry)
        return std::nullopt;

    Package package;
    package.zip = path;
    package.root = manifestEntry->name.left(manifestEntry->name.size() - kManifest.size());
    QString error;
    const std::optional<Manifest> m = Manifest::fromJson(reader.read(manifestEntry->index), &error);
    if (!m) {
        package.manifest.id = QFileInfo(path).completeBaseName();
        package.error = error;
        return package;
    }
    package.manifest = *m;

    // Every file the manifest lists must be there.
    for (const File &f : std::as_const(m->files)) {
        const QString name = package.root + f.path;
        auto it = std::find_if(entries.cbegin(), entries.cend(), [&name](const ZipReader::Entry &e) { return e.name == name; });
        if (it == entries.cend()) {
            if (package.error.isEmpty())
                package.error = tr("The file %1 is missing.").arg(f.path);
        } else {
            package.unpackedSize += it->size;
        }
    }
    return package;
}

} // namespace

QList<Package> scan(const QStringList &paths)
{
    QStringList zips;
    for (const QString &path : paths) {
        const QFileInfo info(path);
        if (info.isDir()) {
            QDirIterator it(path, {QStringLiteral("*.zip")}, QDir::Files, QDirIterator::Subdirectories);
            while (it.hasNext())
                zips << it.next();
        } else if (info.isFile()) {
            zips << info.absoluteFilePath();
        }
    }
    zips.removeDuplicates();

    QList<Package> packages;
    for (const QString &zip : std::as_const(zips)) {
        if (std::optional<Package> p = readPackage(zip))
            packages << *p;
    }
    return packages;
}

InstallResult install(const Package &package, const Progress &progress)
{
    InstallResult result;
    if (!package.error.isEmpty()) {
        result.error = package.error;
        return result;
    }
    const Manifest &m = package.manifest;
    ZipReader reader(package.zip);
    if (!reader.isOpen()) {
        result.error = tr("Cannot open %1.").arg(QDir::toNativeSeparators(package.zip));
        return result;
    }
    const QList<ZipReader::Entry> entries = reader.entries();

    // Unpacked beside the plugins (same drive), then moved into place.
    const QString staging = QDir(QDir(folder()).filePath(kStaging)).filePath(m.id);
    removeTree(staging);
    QDir().mkpath(staging);

    qint64 done = 0;
    for (const File &f : m.files) {
        const QString name = package.root + f.path;
        auto it = std::find_if(entries.cbegin(), entries.cend(), [&name](const ZipReader::Entry &e) { return e.name == name; });
        if (it == entries.cend()) {
            result.error = tr("The file %1 is missing.").arg(f.path);
            break;
        }
        const QString target = QDir(staging).filePath(f.path);
        QDir().mkpath(QFileInfo(target).absolutePath());
        QSaveFile out(target);
        if (!out.open(QIODevice::WriteOnly)) {
            result.error = tr("Cannot write %1: %2").arg(QDir::toNativeSeparators(target), out.errorString());
            break;
        }
        QCryptographicHash hash(QCryptographicHash::Sha256);
        Sink sink{&out, &hash, &progress, done, package.unpackedSize};
        const bool ok = mz_zip_reader_extract_to_callback(reader.zip(), it->index, writeSink, &sink, 0);
        if (sink.canceled) {
            result.canceled = true;
            break;
        }
        if (!ok) {
            result.error = tr("%1 cannot be unpacked: %2").arg(f.path, reader.error());
            break;
        }
        if (!f.sha256.isEmpty() && hash.result().toHex() != f.sha256) {
            result.error = tr("%1 is damaged (checksum mismatch).").arg(f.path);
            break;
        }
        if (!out.commit()) {
            result.error = tr("Cannot write %1: %2").arg(QDir::toNativeSeparators(target), out.errorString());
            break;
        }
        done += it->size;
    }
    if (result.canceled || !result.error.isEmpty()) {
        removeTree(staging);
        return result;
    }
    QSaveFile manifestFile(QDir(staging).filePath(kManifest));
    if (!manifestFile.open(QIODevice::WriteOnly) || manifestFile.write(m.toJson()) < 0 || !manifestFile.commit()) {
        result.error = manifestFile.errorString();
        removeTree(staging);
        return result;
    }

    if (replaceFolder(staging, directory(m.id))) {
        QDir(folder()).rmdir(kStaging);
        Changes::tell();
        return result;
    }
    // In use: at the next start.
    const QString pending = QDir(QDir(folder()).filePath(kPending)).filePath(m.id);
    removeTree(pending);
    QDir().mkpath(QFileInfo(pending).absolutePath());
    if (!QDir().rename(staging, pending)) {
        result.error = tr("Could not put %1 in place.").arg(m.id);
        removeTree(staging);
        return result;
    }
    QDir(folder()).rmdir(kStaging);
    result.atRestart = true;
    return result;
}

QString exportZip(const QString &id, const QString &zipPath, const Progress &progress)
{
    const std::optional<Manifest> m = installed(id);
    if (!m)
        return tr("%1 is not installed.").arg(id);
    const QDir dir(directory(id));

    qint64 total = 0;
    for (const File &f : m->files)
        total += QFileInfo(dir.filePath(f.path)).size();

    QSaveFile out(zipPath);
    if (!out.open(QIODevice::WriteOnly))
        return out.errorString();
    mz_zip_archive zip{};
    zip.m_pWrite = writeFile;
    zip.m_pIO_opaque = &out;
    if (!mz_zip_writer_init_v2(&zip, 0, MZ_ZIP_FLAG_WRITE_ZIP64)) {
        out.cancelWriting();
        return tr("Cannot write the zip.");
    }

    // Files with their checksums, so that the zip can be checked on install.
    Manifest manifest = *m;
    manifest.files.clear();
    QString error;
    qint64 done = 0;
    bool canceled = false;
    const MZ_TIME_T now = std::time(nullptr);
    const QString root = id + QLatin1Char('/');
    for (const File &f : m->files) {
        QFile file(dir.filePath(f.path));
        if (!file.open(QIODevice::ReadOnly)) {
            error = tr("Cannot read %1: %2").arg(f.path, file.errorString());
            break;
        }
        QCryptographicHash hash(QCryptographicHash::Sha256);
        struct Source {
            QFile *file;
            QCryptographicHash *hash;
            const Progress *progress;
            qint64 base, total;
            bool canceled = false;
        } source{&file, &hash, &progress, done, total};
        const auto read = [](void *opaque, mz_uint64 offset, void *buffer, size_t n) -> size_t {
            auto *s = static_cast<Source *>(opaque);
            const size_t got = readFile(s->file, offset, buffer, n);
            s->hash->addData(QByteArrayView(static_cast<const char *>(buffer), qsizetype(got)));
            if (*s->progress && !(*s->progress)(s->base + qint64(offset + got), s->total)) {
                s->canceled = true;
                return 0;
            }
            return got;
        };
        // Models are packed already: stored as they are, which is fast.
        const mz_uint level = file.size() > 32 * 1024 * 1024 ? MZ_NO_COMPRESSION : MZ_DEFAULT_LEVEL;
        const QByteArray name = (root + f.path).toUtf8();
        const bool ok = mz_zip_writer_add_read_buf_callback(&zip, name.constData(), read, &source, mz_uint64(file.size()), &now,
                                                            nullptr, 0, level, nullptr, 0, nullptr, 0);
        if (source.canceled) {
            canceled = true;
            break;
        }
        if (!ok) {
            error = tr("Cannot pack %1: %2").arg(f.path, QString::fromLatin1(mz_zip_get_error_string(mz_zip_get_last_error(&zip))));
            break;
        }
        manifest.files << File{f.path, hash.result().toHex(), file.size()};
        done += file.size();
    }
    if (error.isEmpty() && !canceled) {
        const QByteArray json = manifest.toJson();
        const QByteArray name = (root + kManifest).toUtf8();
        if (!mz_zip_writer_add_mem(&zip, name.constData(), json.constData(), size_t(json.size()), MZ_DEFAULT_LEVEL)
            || !mz_zip_writer_finalize_archive(&zip))
            error = tr("Cannot write the zip.");
    }
    mz_zip_writer_end(&zip);
    if (canceled || !error.isEmpty()) {
        out.cancelWriting();
        return canceled ? tr("Canceled.") : error;
    }
    return out.commit() ? QString() : out.errorString();
}

} // namespace Plugins
