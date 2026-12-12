#include "PluginCatalog.h"

#include "app/SettingsStore.h"
#include "glimpse_plugin.h"
#include "ocr/ModelStore.h"
#include "plugins/Engine.h"

#include <QApplication>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonArray>
#include <QLabel>
#include <QListWidget>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProgressDialog>
#include <QPushButton>
#include <QSaveFile>
#include <QTimer>
#include <QVBoxLayout>

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("PluginCatalog", text);
}

QString ocrGroup()
{
    return tr("Text recognition");
}

QString translationGroup()
{
    return tr("Translation");
}

// What the engine plugin `id` is: its own words once it is installed, its
// product's name before.
// `group` is where it is listed (text recognition or translation).
PluginCatalog::Entry engine(const QString &id, const QString &group)
{
    PluginCatalog::Entry e;
    e.manifest.id = id;
    e.manifest.kind = Plugins::Kind::Engine;
    e.manifest.engine = id;
    const std::optional<Plugins::EngineInfo> info = Plugins::probeEngine(id, nullptr);
    e.manifest.name = info && !info->name.isEmpty() ? info->name : Plugins::engineProductName(id);
    e.description = info ? info->description : QString();
    e.group = group;
    return e;
}

// The models the engine plugin `id` offers (none before it is installed).
QList<PluginCatalog::Entry> models(const QString &id, const QString &group)
{
    QList<PluginCatalog::Entry> list;
    const QList<Plugins::ModelInfo> models = Plugins::engineModels(id);
    for (const Plugins::ModelInfo &m : models) {
        if (m.files.isEmpty())
            continue; // nothing to install (a file of the user's, say)
        PluginCatalog::Entry e;
        e.manifest.id = m.id;
        e.manifest.version = m.version;
        e.manifest.kind = Plugins::Kind::Model;
        e.manifest.engine = id;
        e.manifest.name = m.name;
        for (const Plugins::ModelInfo::File &f : m.files)
            e.manifest.files << Plugins::File{f.path, f.sha256, f.size};
        e.description = m.description;
        e.group = group;
        e.sources = ModelStore::filesOf(m);
        list << e;
    }
    return list;
}

// Moves the files an earlier Glimpse downloaded to `legacy` into `id`'s
// folder, by renaming (the same drive: the data folder holds both).
void takeOver(const PluginCatalog::Entry &entry, const QString &legacy)
{
    const QDir from(legacy);
    if (!from.exists())
        return;
    const QDir to(Plugins::directory(entry.manifest.id));
    for (const Plugins::File &f : entry.manifest.files) {
        const QString source = from.filePath(f.path);
        const QString target = to.filePath(f.path);
        if (QFileInfo::exists(target) || !QFileInfo::exists(source))
            continue;
        QDir().mkpath(QFileInfo(target).absolutePath());
        QDir().rename(source, target);
    }
    // Gone with the last file.
    QDir().rmdir(legacy);
}

QString formatSize(qint64 bytes)
{
    return QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeTraditionalFormat);
}

// Downloads `url` into `out`, checking size and checksum.
QString fetch(QNetworkAccessManager &network, const QUrl &url, const QByteArray &sha256, QSaveFile &out,
              QProgressDialog &progress)
{
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(30000);
    QNetworkReply *reply = network.get(request);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QString error;
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::readyRead, &loop, [&] {
        const QByteArray chunk = reply->readAll();
        hash.addData(chunk);
        if (out.write(chunk) != chunk.size() && error.isEmpty()) {
            error = out.errorString();
            reply->abort();
        }
    });
    QObject::connect(reply, &QNetworkReply::downloadProgress, &progress, [&progress](qint64 received, qint64 total) {
        if (total > 0) {
            progress.setRange(0, 1000);
            progress.setValue(int(received * 1000 / total));
        }
    });
    QObject::connect(&progress, &QProgressDialog::canceled, reply, &QNetworkReply::abort);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    if (error.isEmpty() && reply->error() != QNetworkReply::NoError)
        error = reply->errorString();
    if (error.isEmpty()) {
        const QByteArray rest = reply->readAll();
        hash.addData(rest);
        if (out.write(rest) != rest.size())
            error = out.errorString();
    }
    if (error.isEmpty() && !sha256.isEmpty() && hash.result().toHex() != sha256.toLower())
        error = tr("The download is damaged (checksum mismatch).");
    reply->deleteLater();
    return error;
}

QString pluginsUrl()
{
    return QStringLiteral(GLIMPSE_PLUGINS_URL);
}

} // namespace

namespace PluginCatalog {

QList<Entry> all()
{
    // Each engine, then its models.
    QList<Entry> list;
    const QStringList engines = Plugins::engineIds();
    const QStringList ocr = Plugins::enginesFor(GP_OCR);
    for (const QString &id : engines) {
        const QString group = ocr.contains(id) ? ocrGroup() : translationGroup();
        list << engine(id, group) << models(id, group);
    }
    return list;
}

std::optional<Entry> find(const QString &id)
{
    const QList<Entry> entries = all();
    for (const Entry &e : entries) {
        if (e.manifest.id == id)
            return e;
    }
    return std::nullopt;
}

QString name(const QString &id)
{
    const std::optional<Entry> e = find(id);
    return e ? e->manifest.name : id;
}

void adoptLegacyModels()
{
    // Glimpse 1.7 and earlier kept the models in <data>/ocr/<engine>/,
    // <data>/models/ and <data>/models/firefox/<from>-<to>/: each goes into
    // its plugin once its engine is there to say which files it has.
    const QDir data(SettingsStore::dataFolder());
    if (!QFileInfo::exists(data.filePath(QStringLiteral("ocr"))) && !QFileInfo::exists(data.filePath(QStringLiteral("models"))))
        return;
    QStringList ids;
    const QList<Entry> entries = all();
    for (const Entry &e : entries) {
        if (e.manifest.kind != Plugins::Kind::Model)
            continue;
        ids << e.manifest.id;
        const QString engine = e.manifest.engine;
        if (engine == QLatin1String("ocr-paddle")) {
            takeOver(e, data.filePath(QStringLiteral("ocr/paddle")));
        } else if (engine == QLatin1String("ocr-tesseract")) {
            takeOver(e, data.filePath(QStringLiteral("ocr/tesseract")));
        } else if (engine == QLatin1String("translate-firefox")) {
            const QDir firefox(data.filePath(QStringLiteral("models/firefox")));
            const QStringList folders = firefox.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
            for (const QString &folder : folders) {
                if ((engine + QLatin1Char('-') + folder).toLower() == e.manifest.id)
                    takeOver(e, firefox.filePath(folder));
            }
        } else if (engine == QLatin1String("translate-llama")) {
            takeOver(e, data.filePath(QStringLiteral("models")));
        }
    }
    for (const QString &folder : {QStringLiteral("ocr"), QStringLiteral("models/firefox"), QStringLiteral("models")})
        data.rmdir(folder);
    Plugins::recordModels(ids);
}

void setUp()
{
    Plugins::applyPending();
    adoptLegacyModels();
}

// --- index -------------------------------------------------------------------------

QUrl indexUrl()
{
    return QUrl(pluginsUrl());
}

std::optional<QList<Release>> fetchIndex(QWidget *parent, QString *error)
{
    const QUrl url(pluginsUrl());
    QNetworkAccessManager network;
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(20000);
    QNetworkReply *reply = network.get(request);

    QProgressDialog progress(tr("Looking for plugins online..."), tr("Cancel"), 0, 0, parent);
    if (parent) {
        progress.setWindowTitle(tr("Plugins"));
        progress.setWindowModality(Qt::WindowModal);
        progress.setMinimumDuration(500);
        QObject::connect(&progress, &QProgressDialog::canceled, reply, &QNetworkReply::abort);
    }
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    reply->deleteLater();
    if (reply->error() != QNetworkReply::NoError) {
        if (error)
            *error = reply->error() == QNetworkReply::OperationCanceledError ? tr("Canceled.") : reply->errorString();
        return std::nullopt;
    }
    std::optional<QList<Release>> list = parseIndex(reply->readAll(), url);
    if (!list && error)
        *error = tr("The plugin list is not readable.");
    return list;
}

std::optional<QList<Release>> parseIndex(const QByteArray &json, const QUrl &url)
{
    const QJsonDocument document = QJsonDocument::fromJson(json);
    if (!document.isObject())
        return std::nullopt;
    QList<Release> list;
    const QJsonArray plugins = document.object().value(QStringLiteral("plugins")).toArray();
    for (const QJsonValue &value : plugins) {
        const QJsonObject o = value.toObject();
        Release r;
        r.id = o.value(QStringLiteral("id")).toString();
        r.version = o.value(QStringLiteral("version")).toString();
        r.platform = o.value(QStringLiteral("platform")).toString();
        r.api = o.value(QStringLiteral("api")).toInt();
        r.url = url.resolved(QUrl(o.value(QStringLiteral("url")).toString()));
        r.sha256 = o.value(QStringLiteral("sha256")).toString().toLatin1().toLower();
        r.size = qint64(o.value(QStringLiteral("size")).toDouble());
        // Only what this Glimpse can use: its system, its engines' interfaces.
        if (r.id.isEmpty() || !r.url.isValid() || (!r.platform.isEmpty() && r.platform != Plugins::platform()))
            continue;
        if (r.api != GP_API_VERSION)
            continue;
        // The newest of several.
        auto it = std::find_if(list.begin(), list.end(), [&r](const Release &o) { return o.id == r.id; });
        if (it == list.end())
            list << r;
        else if (Plugins::compareVersions(r.version, it->version) > 0)
            *it = r;
    }
    return list;
}

QString availableVersion(const QString &id, const QList<Release> &index)
{
    // A model's is what its engine offers (only its engine is looked at,
    // which keeps this quick enough to ask for every plugin listed).
    const std::optional<Plugins::ModelInfo> model = Plugins::findModel(id);
    if (model && !model->files.isEmpty())
        return model->version;
    for (const Release &r : index) {
        if (r.id == id)
            return r.version;
    }
    return {};
}

State state(const QString &id, const QList<Release> &index, QString *installedVersion, QString *reason)
{
    const std::optional<Plugins::Manifest> m = Plugins::installed(id);
    if (installedVersion)
        *installedVersion = m ? m->version : QString();
    if (!m)
        return State::Missing;
    const QString problem = Plugins::unusableReason(*m);
    if (reason)
        *reason = problem;
    if (!problem.isEmpty())
        return State::Unusable;
    const QString available = availableVersion(id, index);
    if (!available.isEmpty() && Plugins::compareVersions(available, m->version) > 0)
        return State::Outdated;
    return State::Installed;
}

QStringList updates(const QList<Release> &index)
{
    QStringList ids;
    const QList<Entry> entries = all();
    for (const Entry &e : entries) {
        const State s = state(e.manifest.id, index);
        // Unusable engines too: an update is what they need.
        if (s == State::Outdated || (s == State::Unusable && !availableVersion(e.manifest.id, index).isEmpty()
                                     && e.manifest.kind == Plugins::Kind::Engine))
            ids << e.manifest.id;
    }
    return ids;
}

// --- getting them ------------------------------------------------------------------

namespace {

// The one progress dialog of a batch: a window that stays while plugin
// after plugin is fetched and installed.
void setUpProgress(QProgressDialog &progress, const QString &title)
{
    progress.setWindowTitle(title);
    progress.setWindowModality(Qt::ApplicationModal);
    progress.setMinimumDuration(0);
    progress.setAutoClose(false);
    progress.setAutoReset(false);
}

QString withHeading(const QString &heading, const QString &text)
{
    return heading.isEmpty() ? text : heading + QLatin1Char('\n') + text;
}

// Installs `packages`, showing it in `progress` under `heading`. Stops when
// canceled (`*canceled` set then).
Outcome installIn(const QList<Plugins::Package> &packages, QProgressDialog &progress, const QString &heading,
                  QStringList *errors, bool *canceled)
{
    Outcome outcome;
    for (qsizetype i = 0; i < packages.size(); ++i) {
        const Plugins::Package &p = packages.at(i);
        const QString name = p.manifest.name.isEmpty() ? p.manifest.id : p.manifest.name;
        progress.setLabelText(withHeading(heading, packages.size() == 1
                                                       ? tr("Installing %1...").arg(name)
                                                       : tr("Installing %1 (%2 of %3)...").arg(name).arg(i + 1).arg(packages.size())));
        progress.setRange(0, 1000);
        progress.setValue(0);
        const Plugins::InstallResult result = Plugins::install(p, [&progress](qint64 done, qint64 total) {
            if (total > 0)
                progress.setValue(int(done * 1000 / total));
            QCoreApplication::processEvents();
            return !progress.wasCanceled();
        });
        if (result.canceled) {
            *canceled = true;
            break;
        }
        if (!result.error.isEmpty()) {
            *errors << QStringLiteral("%1: %2").arg(p.manifest.id, result.error);
            continue;
        }
        outcome.installed << p.manifest.id;
        outcome.atRestart = outcome.atRestart || result.atRestart;
    }
    return outcome;
}

} // namespace

Outcome install(const QList<Plugins::Package> &packages, QWidget *parent)
{
    QStringList errors;
    bool canceled = false;
    QProgressDialog progress(parent);
    setUpProgress(progress, tr("Installing Plugins"));
    const Outcome outcome = installIn(packages, progress, QString(), &errors, &canceled);
    progress.close();
    adoptLegacyModels(); // of engines just installed
    if (!errors.isEmpty())
        QMessageBox::warning(parent, tr("Installing Plugins"),
                             tr("Some plugins could not be installed:\n%1").arg(errors.join(QLatin1Char('\n'))));
    return outcome;
}

Outcome download(const QStringList &ids, const QList<Release> &index, QWidget *parent)
{
    Outcome outcome;
    QStringList errors;
    QNetworkAccessManager network;
    // One window for all of them.
    QProgressDialog progress(parent);
    setUpProgress(progress, tr("Downloading Plugins"));
    for (qsizetype i = 0; i < ids.size(); ++i) {
        const QString &id = ids.at(i);
        const std::optional<Entry> entry = find(id);
        if (!entry)
            continue;
        const QString heading = ids.size() == 1
                                    ? QString()
                                    : tr("Plugin %1 of %2: %3").arg(i + 1).arg(ids.size()).arg(entry->manifest.name);
        if (entry->manifest.kind == Plugins::Kind::Model) {
            // File by file, from their makers or the mirror.
            if (!ModelStore::download(entry->sources, parent, &progress, heading))
                break; // canceled, or an error was shown
            Plugins::recordModels({id});
            if (Plugins::installed(id))
                outcome.installed << id;
            continue;
        }

        auto release = std::find_if(index.cbegin(), index.cend(), [&id](const Release &r) { return r.id == id; });
        if (release == index.cend()) {
            errors << tr("%1: not available online for this system.").arg(entry->manifest.name);
            continue;
        }
        // The zip goes beside the plugins (the same drive), then is unpacked.
        QDir().mkpath(Plugins::folder());
        const QString zipPath = QDir(Plugins::folder()).filePath(QStringLiteral(".%1-%2.zip").arg(id, release->version));
        QSaveFile out(zipPath);
        if (!out.open(QIODevice::WriteOnly)) {
            errors << QStringLiteral("%1: %2").arg(entry->manifest.name, out.errorString());
            continue;
        }
        progress.setLabelText(withHeading(
            heading, tr("Downloading %1 %2 (%3)...").arg(entry->manifest.name, release->version, formatSize(release->size))));
        progress.setRange(0, 0);
        progress.setValue(0);
        const QString error = fetch(network, release->url, release->sha256, out, progress);
        if (progress.wasCanceled()) {
            out.cancelWriting();
            break;
        }
        if (!error.isEmpty() || !out.commit()) {
            out.cancelWriting();
            errors << QStringLiteral("%1: %2").arg(entry->manifest.name, error.isEmpty() ? out.errorString() : error);
            continue;
        }
        const QList<Plugins::Package> packages = Plugins::scan({zipPath});
        if (packages.size() != 1 || packages.first().manifest.id != id) {
            errors << tr("%1: the download is not this plugin.").arg(entry->manifest.name);
        } else {
            bool canceled = false;
            const Outcome done = installIn(packages, progress, heading, &errors, &canceled);
            outcome.installed << done.installed;
            outcome.atRestart = outcome.atRestart || done.atRestart;
            adoptLegacyModels(); // of the engine just installed
            if (canceled) {
                QFile::remove(zipPath);
                break;
            }
        }
        QFile::remove(zipPath);
    }
    progress.close();
    if (!errors.isEmpty())
        QMessageBox::warning(parent, tr("Downloading Plugins"),
                             tr("Some plugins could not be downloaded:\n%1").arg(errors.join(QLatin1Char('\n'))));
    return outcome;
}

bool offerUpdates(const QStringList &ids, const QList<Release> &index, const QString &header, QWidget *parent)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(tr("Plugin Updates"));
    dialog.setWindowFlag(Qt::WindowStaysOnTopHint, !parent);
    const QString available = tr("Newer versions of these plugins are available:");
    auto *text = new QLabel(header.isEmpty() ? available : header + QLatin1Char('\n') + available, &dialog);
    text->setWordWrap(true);
    auto *list = new QListWidget(&dialog);
    for (const QString &id : ids) {
        QString installed;
        state(id, index, &installed);
        auto *item = new QListWidgetItem(tr("%1: %2 → %3").arg(name(id), installed, availableVersion(id, index)), list);
        item->setData(Qt::UserRole, id);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Checked);
    }
    auto *buttons = new QDialogButtonBox(&dialog);
    QPushButton *update = buttons->addButton(tr("&Update"), QDialogButtonBox::AcceptRole);
    buttons->addButton(tr("&Later"), QDialogButtonBox::RejectRole);
    update->setDefault(true);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    auto *layout = new QVBoxLayout(&dialog);
    layout->addWidget(text);
    layout->addWidget(list);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted)
        return false;

    QStringList chosen;
    for (int i = 0; i < list->count(); ++i) {
        if (list->item(i)->checkState() == Qt::Checked)
            chosen << list->item(i)->data(Qt::UserRole).toString();
    }
    if (chosen.isEmpty())
        return false;
    const Outcome outcome = download(chosen, index, parent);
    if (outcome.atRestart)
        tellRestart(parent);
    return true;
}

void tellRestart(QWidget *parent)
{
    QMessageBox::information(parent, tr("Plugins"),
                             tr("Some plugins were in use. They are replaced the next time Glimpse starts."));
}

bool obtain(const QStringList &ids, const QString &title, const QString &message, QWidget *parent)
{
    const auto missing = [&ids] {
        QStringList left;
        for (const QString &id : ids) {
            if (state(id, {}) != State::Installed)
                left << id;
        }
        return left;
    };
    QStringList left = missing();
    if (left.isEmpty())
        return true;

    // Only models: the models' own dialog, which can also take files
    // downloaded by hand.
    bool engines = false;
    QList<ModelFile> files;
    for (const QString &id : std::as_const(left)) {
        const std::optional<Entry> e = find(id);
        if (!e)
            continue;
        engines = engines || e->manifest.kind == Plugins::Kind::Engine;
        files << e->sources;
    }
    if (!engines)
        return ModelStore::obtain(files, title, message, parent) && missing().isEmpty();

    while (!left.isEmpty()) {
        QStringList names;
        for (const QString &id : std::as_const(left))
            names << QStringLiteral("  • ") + name(id);
        QMessageBox box(QMessageBox::Question, title,
                        message + QStringLiteral("\n\n") + tr("Plugins to install:") + QLatin1Char('\n')
                            + names.join(QLatin1Char('\n')),
                        QMessageBox::Cancel, parent);
        QPushButton *downloadButton = box.addButton(tr("&Download"), QMessageBox::AcceptRole);
        QPushButton *fromFiles = box.addButton(tr("Install from &Files..."), QMessageBox::ActionRole);
        box.setDefaultButton(downloadButton);
        box.exec();

        Outcome outcome;
        if (box.clickedButton() == downloadButton) {
            QString error;
            QList<Release> index;
            bool needIndex = false;
            for (const QString &id : std::as_const(left)) {
                const std::optional<Entry> e = find(id);
                needIndex = needIndex || (e && e->manifest.kind == Plugins::Kind::Engine);
            }
            if (needIndex) {
                const std::optional<QList<Release>> fetched = fetchIndex(parent, &error);
                if (!fetched) {
                    QMessageBox::warning(parent, title, tr("The plugins could not be looked up online:\n%1").arg(error));
                    continue;
                }
                index = *fetched;
            }
            outcome = PluginCatalog::download(left, index, parent);
        } else if (box.clickedButton() == fromFiles) {
            const QStringList zips = QFileDialog::getOpenFileNames(parent, tr("Install Plugins"), QString(),
                                                                   tr("Glimpse plugins (*.zip)"));
            if (zips.isEmpty())
                continue;
            QList<Plugins::Package> wanted;
            const QList<Plugins::Package> found = Plugins::scan(zips);
            for (const Plugins::Package &p : found) {
                if (left.contains(p.manifest.id) && p.error.isEmpty())
                    wanted << p;
            }
            if (wanted.isEmpty()) {
                QMessageBox::warning(parent, title, tr("The chosen files hold none of the plugins needed."));
                continue;
            }
            outcome = install(wanted, parent);
        } else {
            return false;
        }
        if (outcome.atRestart)
            tellRestart(parent);
        left = missing();
    }
    return true;
}

} // namespace PluginCatalog
