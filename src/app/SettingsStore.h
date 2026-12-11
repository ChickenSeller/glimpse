#pragma once

#include <QSettings>

// Where the settings are kept: config.ini in the program's folder, where
// that can be written (a portable copy, a build), so a copy carries its
// settings along; elsewhere (installed read-only, as on Linux) the system's
// store: the registry on Windows, ~/.config/Glimpse/Glimpse.conf on Linux.
namespace SettingsStore {

// The folder the executable really is in, links followed: started through
// /usr/bin/glimpse, /opt/glimpse/bin (QCoreApplication::applicationDirPath()
// would say /usr/bin). What lies beside the executable (plugins, translations,
// config.ini) is looked for there.
QString programFolder();

// Takes config.ini when the program's folder can hold it, moving there the
// Glimpse/Glimpse.ini of Glimpse 0.7.1 and 0.7.2, or else carrying over the
// settings the system has kept so far, and the downloaded models (see
// dataFolder()). Also points kImageAnnotator's
// settings (the editor's tool colors, widths, fonts...) at the same file.
// Call once at start, after the application and organization names are set
// and before any setting is read.
void useProgramFolder();
// Keeps the settings in `file` instead, nothing carried over (for tools that
// want the defaults, see tests/SiteShots.cpp).
void useFile(const QString &file);

// The settings; what Glimpse uses in place of a default-constructed QSettings.
QSettings open();

// Where downloaded models go (models/, ocr/): the program's folder when
// useProgramFolder() took it, so they move and go away with the folder;
// else the system's (AppLocalDataLocation). Glimpse 1.7.0 and earlier kept
// them in the system's: useProgramFolder() moves them over when they are on
// the same drive, and otherwise leaves them, and this folder, where they are.
QString dataFolder();

} // namespace SettingsStore
