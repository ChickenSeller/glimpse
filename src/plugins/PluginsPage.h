#pragma once

#include "plugins/PluginCatalog.h"

#include <QDialog>
#include <QWidget>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

// Settings > Plugins: every plugin with its installed and newest version;
// checked ones can be downloaded, updated, removed or exported, and plugin
// zips installed from files or folders.
class PluginsPage : public QWidget
{
    Q_OBJECT

public:
    explicit PluginsPage(QWidget *parent = nullptr);

    // Shows the state of each plugin again.
    void refresh();

private:
    QStringList checkedIds() const;
    void installFromFiles(bool folder);
    void downloadChecked();
    void checkForUpdates();
    void removeChecked();
    void exportChecked();
    void updateButtons();
    void checkAll(bool checked);
    bool ensureIndex(bool needed);

    QCheckBox *m_all; // checks or unchecks every plugin; partly checked when some are
    QTreeWidget *m_tree;
    QLineEdit *m_folder; // the plugins' folder, to copy
    QPushButton *m_download;
    QPushButton *m_remove;
    QPushButton *m_export;
    QList<PluginCatalog::Release> m_index;
    bool m_haveIndex = false;
};

// The plugins found in zips, to choose which to install.
class PluginImportDialog : public QDialog
{
    Q_OBJECT

public:
    PluginImportDialog(const QList<Plugins::Package> &packages, QWidget *parent = nullptr);

    QList<Plugins::Package> chosen() const;

private:
    QList<Plugins::Package> m_packages;
    QTreeWidget *m_tree;
    QPushButton *m_install;
};
