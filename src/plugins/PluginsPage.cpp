#include "PluginsPage.h"

#include "app/SettingsStore.h"
#include "plugins/Engine.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTimer>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {

enum Column {
    NameColumn,
    InstalledColumn,
    AvailableColumn,
    ColumnCount,
};

constexpr int kIdRole = Qt::UserRole;

// TEMP: timings of the plugins page, to find what makes it slow.
void timingLog(const QString &line)
{
    static const QString path = [] {
        QFile f(QDir(SettingsStore::programFolder()).filePath(QStringLiteral("plugins-page.log")));
        return f.open(QIODevice::Append | QIODevice::Text) ? f.fileName()
                                                            : QDir::temp().filePath(QStringLiteral("glimpse-plugins-page.log"));
    }();
    QFile file(path);
    if (file.open(QIODevice::Append | QIODevice::Text)) {
        file.write((QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz ")) + line + u'\n').toUtf8());
        file.close();
    }
}

QString stateText(PluginCatalog::State state, const QString &installed, const QString &reason)
{
    switch (state) {
    case PluginCatalog::State::Missing:
        return PluginsPage::tr("Not installed");
    case PluginCatalog::State::Unusable:
        return PluginsPage::tr("%1 (unusable: %2)").arg(installed, reason);
    case PluginCatalog::State::Outdated:
        return PluginsPage::tr("%1 (update available)").arg(installed);
    case PluginCatalog::State::Installed:
        break;
    }
    return installed;
}

// Partly checked only by what it stands for: a click checks all, or
// unchecks all when all are.
class AllBox : public QCheckBox
{
public:
    using QCheckBox::QCheckBox;

protected:
    void nextCheckState() override { setCheckState(checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked); }
};

} // namespace

PluginsPage::PluginsPage(QWidget *parent)
    : QWidget(parent)
    , m_all(new AllBox(tr("Select &all"), this))
    , m_tree(new QTreeWidget(this))
    , m_folder(new QLineEdit(this))
    , m_download(new QPushButton(tr("&Download"), this))
    , m_remove(new QPushButton(tr("&Remove"), this))
    , m_export(new QPushButton(tr("E&xport..."), this))
{
    auto *intro = new QLabel(tr("Text recognition and translation other than Windows OCR come as plugins: the "
                                "engines, and each model or language. Each has its own version. Check plugins "
                                "to download, update, remove or export them; install plugin zips (exported on "
                                "another computer, or downloaded) from files or a folder."),
                             this);
    intro->setWordWrap(true);

    m_tree->setColumnCount(ColumnCount);
    m_tree->setHeaderLabels({tr("Plugin"), tr("Installed"), tr("Newest")});
    m_tree->setRootIsDecorated(true);
    m_tree->setUniformRowHeights(true);
    m_tree->header()->setStretchLastSection(false);
    m_tree->header()->setSectionResizeMode(NameColumn, QHeaderView::Stretch);
    m_tree->header()->setSectionResizeMode(InstalledColumn, QHeaderView::ResizeToContents);
    m_tree->header()->setSectionResizeMode(AvailableColumn, QHeaderView::ResizeToContents);
    // Once for all the items a check changes (a group checks each of its own).
    auto *checksChanged = new QTimer(this);
    checksChanged->setSingleShot(true);
    checksChanged->setInterval(0);
    connect(checksChanged, &QTimer::timeout, this, [this] {
        QElapsedTimer t; // TEMP
        t.start();
        updateButtons();
        timingLog(QStringLiteral("checks: updateButtons %1 ms").arg(t.elapsed()));
    });
    connect(m_tree, &QTreeWidget::itemChanged, checksChanged, qOverload<>(&QTimer::start));
    connect(m_all, &QCheckBox::clicked, this, [this] { checkAll(m_all->checkState() == Qt::Checked); });
    // TEMP: the event loop held up (anything that makes the page stall).
    auto *beat = new QTimer(this);
    auto *sinceBeat = new QElapsedTimer;
    sinceBeat->start();
    connect(beat, &QTimer::timeout, this, [this, sinceBeat] {
        const qint64 gap = sinceBeat->restart();
        if (gap > 120 && isVisible())
            timingLog(QStringLiteral("stall %1 ms").arg(gap));
    });
    beat->start(20);
    // Installed or removed elsewhere too (a download text recognition asked for).
    connect(Plugins::Changes::instance(), &Plugins::Changes::changed, this, [this] {
        timingLog(QStringLiteral("plugins changed")); // TEMP
        refresh();
    });

    auto *install = new QPushButton(tr("&Install from Files"), this);
    auto *installMenu = new QMenu(install);
    installMenu->addAction(tr("Plugin &Zips..."), this, [this] { installFromFiles(false); });
    installMenu->addAction(tr("A &Folder of Plugin Zips..."), this, [this] { installFromFiles(true); });
    install->setMenu(installMenu);
    auto *check = new QPushButton(tr("Check for &Updates"), this);
    connect(check, &QPushButton::clicked, this, &PluginsPage::checkForUpdates);
    connect(m_download, &QPushButton::clicked, this, &PluginsPage::downloadChecked);
    connect(m_remove, &QPushButton::clicked, this, &PluginsPage::removeChecked);
    connect(m_export, &QPushButton::clicked, this, &PluginsPage::exportChecked);

    auto *buttons = new QHBoxLayout;
    buttons->addWidget(install);
    buttons->addWidget(check);
    buttons->addStretch();
    buttons->addWidget(m_download);
    buttons->addWidget(m_remove);
    buttons->addWidget(m_export);

    // Where they are: a field to select and copy the path from.
    auto *folderLabel = new QLabel(tr("Plugin folder:"), this);
    m_folder->setReadOnly(true);
    m_folder->setText(QDir::toNativeSeparators(Plugins::folder()));
    folderLabel->setBuddy(m_folder);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(intro);
    layout->addWidget(m_all);
    layout->addWidget(m_tree, 1);
    layout->addLayout(buttons);
    layout->addWidget(folderLabel);
    layout->addWidget(m_folder);

    refresh();
}

void PluginsPage::refresh()
{
    QElapsedTimer refreshTimer; // TEMP
    refreshTimer.start();
    const QStringList checked = checkedIds();
    const QSignalBlocker blocker(m_tree);
    m_tree->clear();
    QHash<QString, QTreeWidgetItem *> groups;
    const QList<PluginCatalog::Entry> entries = PluginCatalog::all();
    for (const PluginCatalog::Entry &e : entries) {
        QTreeWidgetItem *group = groups.value(e.group);
        if (!group) {
            group = new QTreeWidgetItem(m_tree, {e.group});
            // Checked as its plugins are: all, some (a square) or none;
            // checking it checks them all. Set before they are there.
            group->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsAutoTristate);
            group->setCheckState(NameColumn, Qt::Unchecked);
            group->setFirstColumnSpanned(true);
            QFont bold = group->font(NameColumn);
            bold.setBold(true);
            group->setFont(NameColumn, bold);
            groups.insert(e.group, group);
        }
        QString installed, reason;
        const PluginCatalog::State state = PluginCatalog::state(e.manifest.id, m_index, &installed, &reason);
        QString available = PluginCatalog::availableVersion(e.manifest.id, m_index);
        if (available.isEmpty())
            available = e.manifest.kind == Plugins::Kind::Engine && !m_haveIndex ? tr("(check online)") : tr("unknown");
        auto *item = new QTreeWidgetItem(group, {e.manifest.name, stateText(state, installed, reason), available});
        item->setData(NameColumn, kIdRole, e.manifest.id);
        item->setToolTip(NameColumn, e.manifest.id);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable);
        item->setCheckState(NameColumn, checked.contains(e.manifest.id) ? Qt::Checked : Qt::Unchecked);
        if (e.manifest.kind == Plugins::Kind::Engine) {
            QFont bold = item->font(NameColumn);
            bold.setBold(true);
            item->setFont(NameColumn, bold);
            // What the installed engine says of itself.
            if (state != PluginCatalog::State::Missing) {
                if (const std::optional<Plugins::EngineInfo> info = Plugins::probeEngine(e.manifest.id, nullptr)) {
                    QStringList lines{e.manifest.id};
                    if (!info->details.isEmpty())
                        lines << info->details;
                    lines << tr("For %1, interface %2").arg(info->platform).arg(info->api);
                    if (!info->qt.isEmpty())
                        lines << tr("Uses Glimpse's Qt (built with %1)").arg(info->qt);
                    item->setToolTip(NameColumn, lines.join(QLatin1Char('\n')));
                }
            }
        }
    }
    m_tree->expandAll();
    updateButtons();
    timingLog(QStringLiteral("refresh %1 ms, %2 entries").arg(refreshTimer.elapsed()).arg(entries.size())); // TEMP
}

QStringList PluginsPage::checkedIds() const
{
    QStringList ids;
    for (int g = 0; g < m_tree->topLevelItemCount(); ++g) {
        const QTreeWidgetItem *group = m_tree->topLevelItem(g);
        for (int i = 0; i < group->childCount(); ++i) {
            const QTreeWidgetItem *item = group->child(i);
            if (item->checkState(NameColumn) == Qt::Checked)
                ids << item->data(NameColumn, kIdRole).toString();
        }
    }
    return ids;
}

void PluginsPage::updateButtons()
{
    bool anyInstalled = false, anyToGet = false;
    const QStringList ids = checkedIds();
    for (const QString &id : ids) {
        const PluginCatalog::State state = PluginCatalog::state(id, m_index);
        anyInstalled = anyInstalled || state != PluginCatalog::State::Missing;
        anyToGet = anyToGet || state != PluginCatalog::State::Installed;
    }
    m_download->setEnabled(anyToGet);
    m_download->setText(anyInstalled && anyToGet ? tr("&Download / Update") : tr("&Download"));
    m_remove->setEnabled(anyInstalled);
    m_export->setEnabled(anyInstalled);

    int count = 0;
    for (int g = 0; g < m_tree->topLevelItemCount(); ++g)
        count += m_tree->topLevelItem(g)->childCount();
    m_all->setEnabled(count > 0);
    m_all->setCheckState(ids.isEmpty() ? Qt::Unchecked : ids.size() == count ? Qt::Checked : Qt::PartiallyChecked);
}

void PluginsPage::checkAll(bool checked)
{
    {
        const QSignalBlocker blocker(m_tree);
        for (int g = 0; g < m_tree->topLevelItemCount(); ++g) {
            QTreeWidgetItem *group = m_tree->topLevelItem(g);
            for (int i = 0; i < group->childCount(); ++i)
                group->child(i)->setCheckState(NameColumn, checked ? Qt::Checked : Qt::Unchecked);
        }
    }
    updateButtons();
}

bool PluginsPage::ensureIndex(bool needed)
{
    if (!needed || m_haveIndex)
        return true;
    QString error;
    const std::optional<QList<PluginCatalog::Release>> index = PluginCatalog::fetchIndex(this, &error);
    if (!index) {
        QMessageBox::warning(this, tr("Plugins"), tr("The plugins could not be looked up online:\n%1").arg(error));
        return false;
    }
    m_index = *index;
    m_haveIndex = true;
    return true;
}

void PluginsPage::installFromFiles(bool folder)
{
    QStringList paths;
    if (folder) {
        const QString dir = QFileDialog::getExistingDirectory(this, tr("Install Plugins from a Folder"));
        if (!dir.isEmpty())
            paths << dir;
    } else {
        paths = QFileDialog::getOpenFileNames(this, tr("Install Plugins"), QString(), tr("Glimpse plugins (*.zip)"));
    }
    if (paths.isEmpty())
        return;

    QList<Plugins::Package> packages;
    {
        QProgressDialog progress(tr("Looking for plugins..."), QString(), 0, 0, this);
        progress.setWindowModality(Qt::WindowModal);
        progress.setMinimumDuration(500);
        packages = Plugins::scan(paths);
    }
    if (packages.isEmpty()) {
        QMessageBox::information(this, tr("Install Plugins"), tr("No Glimpse plugins were found there."));
        return;
    }
    PluginImportDialog dialog(packages, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const PluginCatalog::Outcome outcome = PluginCatalog::install(dialog.chosen(), this);
    refresh();
    if (outcome.atRestart)
        PluginCatalog::tellRestart(this);
}

void PluginsPage::downloadChecked()
{
    QStringList ids;
    bool engines = false;
    const QStringList checked = checkedIds();
    for (const QString &id : checked) {
        if (PluginCatalog::state(id, m_index) == PluginCatalog::State::Installed)
            continue;
        ids << id;
        const std::optional<PluginCatalog::Entry> e = PluginCatalog::find(id);
        engines = engines || (e && e->manifest.kind == Plugins::Kind::Engine);
    }
    if (ids.isEmpty() || !ensureIndex(engines))
        return;
    // Installed engines are only updated when the index has a newer one.
    const PluginCatalog::Outcome outcome = PluginCatalog::download(ids, m_index, this);
    refresh();
    if (outcome.atRestart)
        PluginCatalog::tellRestart(this);
}

void PluginsPage::checkForUpdates()
{
    m_haveIndex = false;
    if (!ensureIndex(true))
        return;
    const QStringList updates = PluginCatalog::updates(m_index);
    refresh();
    if (updates.isEmpty()) {
        QMessageBox::information(this, tr("Plugins"), tr("The installed plugins are up to date."));
        return;
    }
    // Checked, ready for Download / Update.
    const QSignalBlocker blocker(m_tree);
    for (int g = 0; g < m_tree->topLevelItemCount(); ++g) {
        QTreeWidgetItem *group = m_tree->topLevelItem(g);
        for (int i = 0; i < group->childCount(); ++i) {
            QTreeWidgetItem *item = group->child(i);
            item->setCheckState(NameColumn, updates.contains(item->data(NameColumn, kIdRole).toString()) ? Qt::Checked
                                                                                                          : Qt::Unchecked);
        }
    }
    updateButtons();
    QStringList names;
    for (const QString &id : updates)
        names << QStringLiteral("  • ") + PluginCatalog::name(id);
    QMessageBox::information(this, tr("Plugins"),
                             tr("Updates are available for:\n%1\n\nThey are checked: press Download / Update.")
                                 .arg(names.join(QLatin1Char('\n'))));
}

void PluginsPage::removeChecked()
{
    QStringList ids, names;
    const QStringList checked = checkedIds();
    for (const QString &id : checked) {
        if (Plugins::installed(id)) {
            ids << id;
            names << QStringLiteral("  • ") + PluginCatalog::name(id);
        }
    }
    if (ids.isEmpty())
        return;
    if (QMessageBox::question(this, tr("Remove Plugins"),
                              tr("Remove these plugins and their files from this computer?\n%1\n\nThey can be "
                                 "downloaded or installed again later.")
                                  .arg(names.join(QLatin1Char('\n'))))
        != QMessageBox::Yes)
        return;
    QStringList errors;
    for (const QString &id : std::as_const(ids)) {
        const QString error = Plugins::remove(id);
        if (!error.isEmpty())
            errors << error;
    }
    refresh();
    if (!errors.isEmpty())
        QMessageBox::warning(this, tr("Remove Plugins"), errors.join(QLatin1Char('\n')));
}

void PluginsPage::exportChecked()
{
    QStringList ids;
    const QStringList checked = checkedIds();
    for (const QString &id : checked) {
        if (Plugins::installed(id))
            ids << id;
    }
    if (ids.isEmpty())
        return;
    const QString dir = QFileDialog::getExistingDirectory(this, tr("Export Plugins to"));
    if (dir.isEmpty())
        return;

    QProgressDialog progress(this);
    progress.setWindowTitle(tr("Export Plugins"));
    progress.setWindowModality(Qt::ApplicationModal);
    progress.setMinimumDuration(0);
    progress.setAutoClose(false);
    progress.setAutoReset(false);
    QStringList errors, written;
    for (qsizetype i = 0; i < ids.size(); ++i) {
        const QString &id = ids.at(i);
        const std::optional<Plugins::Manifest> m = Plugins::installed(id);
        const QString zip = QDir(dir).filePath(QStringLiteral("glimpse-plugin-%1-%2%3.zip")
                                                   .arg(id, m->version,
                                                        m->kind == Plugins::Kind::Engine ? QLatin1Char('-') + Plugins::platform()
                                                                                         : QString()));
        progress.setLabelText(tr("Exporting %1 (%2 of %3)...").arg(PluginCatalog::name(id)).arg(i + 1).arg(ids.size()));
        progress.setRange(0, 1000);
        progress.setValue(0);
        const QString error = Plugins::exportZip(id, zip, [&progress](qint64 done, qint64 total) {
            if (total > 0)
                progress.setValue(int(done * 1000 / total));
            QCoreApplication::processEvents();
            return !progress.wasCanceled();
        });
        if (progress.wasCanceled())
            break;
        if (error.isEmpty())
            written << QDir::toNativeSeparators(zip);
        else
            errors << QStringLiteral("%1: %2").arg(id, error);
    }
    progress.close();
    if (!errors.isEmpty())
        QMessageBox::warning(this, tr("Export Plugins"), errors.join(QLatin1Char('\n')));
    else if (!written.isEmpty())
        QMessageBox::information(this, tr("Export Plugins"),
                                 tr("Exported to %1. On another computer, install them with Install from Files.")
                                     .arg(QDir::toNativeSeparators(dir)));
}

// --- PluginImportDialog ----------------------------------------------------------

PluginImportDialog::PluginImportDialog(const QList<Plugins::Package> &packages, QWidget *parent)
    : QDialog(parent)
    , m_packages(packages)
    , m_tree(new QTreeWidget(this))
{
    setWindowTitle(tr("Install Plugins"));
    auto *intro = new QLabel(tr("These plugins were found. Check the ones to install."), this);

    m_tree->setColumnCount(4);
    m_tree->setHeaderLabels({tr("Plugin"), tr("Version"), tr("Installed"), tr("Note")});
    m_tree->setRootIsDecorated(false);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c = 1; c < 4; ++c)
        m_tree->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);

    for (qsizetype i = 0; i < m_packages.size(); ++i) {
        const Plugins::Package &p = m_packages.at(i);
        const std::optional<Plugins::Manifest> present = Plugins::installed(p.manifest.id);
        const std::optional<PluginCatalog::Entry> known = PluginCatalog::find(p.manifest.id);
        QString note = p.error;
        bool preselect = p.error.isEmpty();
        if (note.isEmpty() && !known) {
            note = tr("Not a plugin this Glimpse uses.");
            preselect = false;
        }
        if (note.isEmpty() && present) {
            const int order = Plugins::compareVersions(p.manifest.version, present->version);
            note = order > 0 ? tr("Newer") : order == 0 ? tr("Already installed") : tr("Older than the installed one");
            preselect = order > 0 || !Plugins::unusableReason(*present).isEmpty();
        } else if (note.isEmpty()) {
            note = tr("New");
        }
        const QString name = known ? known->manifest.name : (p.manifest.name.isEmpty() ? p.manifest.id : p.manifest.name);
        auto *item = new QTreeWidgetItem(m_tree, {name, p.manifest.version, present ? present->version : QString(), note});
        item->setToolTip(0, QDir::toNativeSeparators(p.zip));
        item->setData(0, Qt::UserRole, int(i));
        if (p.error.isEmpty() && known) {
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
            item->setCheckState(0, preselect ? Qt::Checked : Qt::Unchecked);
        } else {
            item->setFlags(Qt::NoItemFlags);
        }
    }

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    m_install = buttons->addButton(tr("&Install"), QDialogButtonBox::AcceptRole);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    const auto update = [this] { m_install->setEnabled(!chosen().isEmpty()); };
    connect(m_tree, &QTreeWidget::itemChanged, this, update);
    update();

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(intro);
    layout->addWidget(m_tree, 1);
    layout->addWidget(buttons);
    resize(720, 420);
}

QList<Plugins::Package> PluginImportDialog::chosen() const
{
    QList<Plugins::Package> list;
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        const QTreeWidgetItem *item = m_tree->topLevelItem(i);
        if (item->checkState(0) == Qt::Checked)
            list << m_packages.at(item->data(0, Qt::UserRole).toInt());
    }
    return list;
}
