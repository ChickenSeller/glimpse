#include "SettingsStore.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QVariant>

namespace {

// config.ini once useProgramFolder() takes it; empty: the system's.
QString s_file;
// The program's folder once useProgramFolder() takes it for the models;
// empty: the system's.
QString s_dataFolder;

QString systemDataFolder()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
}

// Moves what is in `from` into `to` by renaming, never by copying (gigabytes
// of models would hold up the start). What cannot be moved (in use) stays,
// to be tried again at the next start; a file `to` already has goes, the
// copy in `to` being the one used. `from` goes once it is empty.
void moveInto(const QString &from, const QString &to)
{
    QDir().mkpath(to);
    const QFileInfoList entries = QDir(from).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
    for (const QFileInfo &entry : entries) {
        const QString target = QDir(to).filePath(entry.fileName());
        if (entry.isDir() && !entry.isSymLink()) {
            if (QFileInfo::exists(target) || !QDir().rename(entry.filePath(), target))
                moveInto(entry.filePath(), target);
        } else if (QFileInfo::exists(target)) {
            QFile::remove(entry.filePath());
        } else {
            QDir().rename(entry.filePath(), target);
        }
    }
    QDir().rmdir(from);
}

// Takes over the models an earlier Glimpse downloaded into the system's
// folder. False when they are on another drive and stay there.
bool takeData(const QString &programFolder)
{
    const QString system = systemDataFolder();
    if (system.isEmpty() || QDir(system) == QDir(programFolder))
        return true;
    const QStringList kinds = {QStringLiteral("models"), QStringLiteral("ocr")};
    bool any = false;
    for (const QString &kind : kinds)
        any = any || QFileInfo(QDir(system).filePath(kind)).isDir();
    if (!any)
        return true;
    if (QStorageInfo(system).rootPath() != QStorageInfo(programFolder).rootPath())
        return false;
    for (const QString &kind : kinds) {
        const QString from = QDir(system).filePath(kind);
        if (QFileInfo(from).isDir())
            moveInto(from, QDir(programFolder).filePath(kind));
    }
    // <local app data>/Glimpse/Glimpse, then <local app data>/Glimpse, if empty.
    QDir dir(system);
    if (QDir().rmdir(dir.absolutePath()) && dir.cdUp())
        QDir().rmdir(dir.absolutePath());
    return true;
}

} // namespace

namespace SettingsStore {

QString programFolder()
{
    static const QString folder = [] {
        const QFileInfo exe(QCoreApplication::applicationFilePath());
        const QString real = exe.canonicalFilePath();
        return real.isEmpty() ? exe.absolutePath() : QFileInfo(real).absolutePath();
    }();
    return folder;
}

void useProgramFolder()
{
    const QDir dir(programFolder());
    const QString file = dir.filePath(QStringLiteral("config.ini"));

    // Glimpse 0.7.1 and 0.7.2 kept it in Glimpse/Glimpse.ini, QSettings' own
    // layout. Its folder goes too when nothing else is left in it.
    const QString earlier = dir.filePath(QStringLiteral("Glimpse/Glimpse.ini"));
    if (!QFileInfo::exists(file) && QFileInfo::exists(earlier) && QFile::rename(earlier, file))
        dir.rmdir(QStringLiteral("Glimpse"));

    const bool existed = QFileInfo::exists(file);
    if (existed) {
        if (!QFileInfo(file).isWritable())
            return;
    } else {
        // Can the folder take it? Tried by making the (empty) file.
        QFile probe(file);
        if (!probe.open(QIODevice::WriteOnly))
            return;
    }

    s_file = file;
    // Read by kImageAnnotator's settings (see cmake/PatchImageAnnotator.cmake).
    qApp->setProperty("glimpseSettingsFile", file);
    if (takeData(dir.absolutePath()))
        s_dataFolder = dir.absolutePath();
    // The first time, everything set so far comes along: from Glimpse/Glimpse.ini
    // when it could not be moved (in use for a moment), else from the system,
    // whose copy stays for an older Glimpse.
    if (!existed) {
        const QSettings from = QFileInfo::exists(earlier) ? QSettings(earlier, QSettings::IniFormat) : QSettings();
        QSettings settings = open();
        const QStringList keys = from.allKeys();
        for (const QString &key : keys)
            settings.setValue(key, from.value(key));
    }
}

void useFile(const QString &file)
{
    s_file = file;
    qApp->setProperty("glimpseSettingsFile", file);
}

QSettings open()
{
    if (s_file.isEmpty())
        return QSettings();
    return QSettings(s_file, QSettings::IniFormat);
}

QString dataFolder()
{
    return s_dataFolder.isEmpty() ? systemDataFolder() : s_dataFolder;
}

} // namespace SettingsStore
