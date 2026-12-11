#include "EngineSettings.h"

#include "Engine.h"
#include "app/SettingsStore.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include <functional>
#include <vector>

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("EngineSettings", text);
}

QString storeKey(const QString &engine)
{
    return QStringLiteral("plugins/settings/") + engine;
}

QJsonArray formItems(const QString &engine)
{
    const std::optional<Plugins::EngineInfo> info = Plugins::probeEngine(engine, nullptr);
    if (!info || info->settingsForm.isEmpty())
        return {};
    return QJsonDocument::fromJson(info->settingsForm.toUtf8()).object().value(QStringLiteral("items")).toArray();
}

// Every field of a form, in groups too.
void forEachField(const QJsonArray &items, const std::function<void(const QJsonObject &)> &visit)
{
    for (const QJsonValue &value : items) {
        const QJsonObject item = value.toObject();
        if (item.value(QStringLiteral("type")).toString() == QLatin1String("group"))
            forEachField(item.value(QStringLiteral("items")).toArray(), visit);
        else if (!item.value(QStringLiteral("key")).toString().isEmpty())
            visit(item);
    }
}

QString defaultOf(const QJsonObject &item)
{
    const QJsonValue value = item.value(QStringLiteral("default"));
    if (value.isBool())
        return value.toBool() ? QStringLiteral("true") : QStringLiteral("false");
    if (value.isDouble())
        return QString::number(value.toDouble(), 'g', 15);
    return value.toString();
}

// A field of the window: shows a value and gives it back.
struct Field {
    QString key;
    std::function<void(const QString &)> set;
    std::function<QString()> get;
};

// The window of a form: its fields, laid out as the plugin described them.
class FormBuilder
{
public:
    explicit FormBuilder(QWidget *owner) : m_owner(owner) {}

    void build(const QJsonArray &items, QVBoxLayout *layout)
    {
        QFormLayout *form = nullptr;
        for (const QJsonValue &value : items) {
            const QJsonObject item = value.toObject();
            const QString type = item.value(QStringLiteral("type")).toString();
            if (type == QLatin1String("group")) {
                auto *box = new QGroupBox(item.value(QStringLiteral("title")).toString(), m_owner);
                auto *inner = new QVBoxLayout(box);
                build(item.value(QStringLiteral("items")).toArray(), inner);
                layout->addWidget(box);
                form = nullptr;
                continue;
            }
            if (!form) {
                form = new QFormLayout;
                form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
                layout->addLayout(form);
            }
            add(item, type, form);
        }
    }

    std::vector<Field> fields;

private:
    void add(const QJsonObject &item, const QString &type, QFormLayout *form)
    {
        const QString key = item.value(QStringLiteral("key")).toString();
        const QString label = item.value(QStringLiteral("label")).toString();
        if (type == QLatin1String("label")) {
            auto *text = new QLabel(item.value(QStringLiteral("text")).toString(), m_owner);
            text->setWordWrap(true);
            text->setTextInteractionFlags(Qt::TextSelectableByMouse);
            form->addRow(text);
            return;
        }
        if (key.isEmpty())
            return;

        QWidget *field = nullptr;
        if (type == QLatin1String("multiline")) {
            auto *edit = new QPlainTextEdit(m_owner);
            const int rows = item.value(QStringLiteral("rows")).toInt(5);
            edit->setMinimumHeight(edit->fontMetrics().lineSpacing() * std::max(2, rows) + 12);
            edit->setTabChangesFocus(true);
            fields.push_back({key, [edit](const QString &v) { edit->setPlainText(v); },
                              [edit] { return edit->toPlainText(); }});
            field = edit;
        } else if (type == QLatin1String("number")) {
            const int decimals = item.value(QStringLiteral("decimals")).toInt(0);
            const double min = item.value(QStringLiteral("min")).toDouble(0);
            const double max = item.value(QStringLiteral("max")).toDouble(1e9);
            const double step = item.value(QStringLiteral("step")).toDouble(1);
            const QString suffix = item.value(QStringLiteral("suffix")).toString();
            if (decimals > 0) {
                auto *spin = new QDoubleSpinBox(m_owner);
                spin->setDecimals(decimals);
                spin->setRange(min, max);
                spin->setSingleStep(step);
                if (!suffix.isEmpty())
                    spin->setSuffix(QLatin1Char(' ') + suffix);
                fields.push_back({key, [spin](const QString &v) { spin->setValue(v.toDouble()); },
                                  [spin] { return QString::number(spin->value(), 'g', 15); }});
                field = spin;
            } else {
                auto *spin = new QSpinBox(m_owner);
                spin->setRange(int(min), int(std::min(max, 2147483647.0)));
                spin->setSingleStep(std::max(1, int(step)));
                if (!suffix.isEmpty())
                    spin->setSuffix(QLatin1Char(' ') + suffix);
                fields.push_back({key, [spin](const QString &v) { spin->setValue(int(v.toDouble())); },
                                  [spin] { return QString::number(spin->value()); }});
                field = spin;
            }
        } else if (type == QLatin1String("check")) {
            auto *check = new QCheckBox(label, m_owner);
            fields.push_back({key, [check](const QString &v) { check->setChecked(v == QLatin1String("true")); },
                              [check] { return check->isChecked() ? QStringLiteral("true") : QStringLiteral("false"); }});
            form->addRow(check);
            addHelp(item, form);
            return;
        } else if (type == QLatin1String("choice")) {
            auto *combo = new QComboBox(m_owner);
            const QJsonArray choices = item.value(QStringLiteral("choices")).toArray();
            for (const QJsonValue &c : choices) {
                const QJsonObject choice = c.toObject();
                combo->addItem(choice.value(QStringLiteral("text")).toString(),
                               choice.value(QStringLiteral("value")).toString());
            }
            fields.push_back({key,
                              [combo](const QString &v) { combo->setCurrentIndex(std::max(0, combo->findData(v))); },
                              [combo] { return combo->currentData().toString(); }});
            field = combo;
        } else if (type == QLatin1String("file") || type == QLatin1String("folder")) {
            auto *row = new QWidget(m_owner);
            auto *rowLayout = new QHBoxLayout(row);
            rowLayout->setContentsMargins(0, 0, 0, 0);
            auto *edit = new QLineEdit(row);
            auto *browse = new QPushButton(tr("Browse..."), row);
            rowLayout->addWidget(edit, 1);
            rowLayout->addWidget(browse);
            const bool folder = type == QLatin1String("folder");
            const QString filter = item.value(QStringLiteral("filter")).toString();
            QObject::connect(browse, &QPushButton::clicked, row, [row, edit, folder, filter, label] {
                const QString start = QDir::fromNativeSeparators(edit->text().trimmed());
                const QString chosen = folder ? QFileDialog::getExistingDirectory(row, label, start)
                                              : QFileDialog::getOpenFileName(row, label, start, filter);
                if (!chosen.isEmpty())
                    edit->setText(QDir::toNativeSeparators(chosen));
            });
            fields.push_back({key, [edit](const QString &v) { edit->setText(QDir::toNativeSeparators(v)); },
                              [edit] { return QDir::fromNativeSeparators(edit->text().trimmed()); }});
            field = row;
        } else { // text
            auto *edit = new QLineEdit(m_owner);
            edit->setPlaceholderText(item.value(QStringLiteral("placeholder")).toString());
            if (item.value(QStringLiteral("password")).toBool())
                edit->setEchoMode(QLineEdit::Password);
            fields.push_back({key, [edit](const QString &v) { edit->setText(v); }, [edit] { return edit->text(); }});
            field = edit;
        }
        form->addRow(label, field); // its punctuation is the plugin's (a colon, or "：")
        addHelp(item, form);
    }

    void addHelp(const QJsonObject &item, QFormLayout *form)
    {
        const QString help = item.value(QStringLiteral("help")).toString();
        if (help.isEmpty())
            return;
        auto *note = new QLabel(help, m_owner);
        note->setWordWrap(true);
        note->setEnabled(false); // the muted look of a note
        form->addRow(QString(), note);
    }

    QWidget *m_owner;
};

} // namespace

namespace Plugins {

SettingValues parseSettings(const QString &text)
{
    SettingValues values;
    const QStringList lines = text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString &line : lines) {
        const qsizetype eq = line.indexOf(QLatin1Char('='));
        if (eq <= 0)
            continue;
        QString value;
        const QString raw = line.mid(eq + 1);
        for (qsizetype i = 0; i < raw.size(); ++i) {
            if (raw[i] == QLatin1Char('\\') && i + 1 < raw.size()) {
                ++i;
                value += raw[i] == QLatin1Char('n') ? QLatin1Char('\n') : raw[i];
            } else if (raw[i] != QLatin1Char('\r')) {
                value += raw[i];
            }
        }
        values.insert(line.left(eq), value);
    }
    return values;
}

QString formatSettings(const SettingValues &values)
{
    QString text;
    for (auto it = values.cbegin(); it != values.cend(); ++it) {
        QString value = it.value();
        value.replace(QLatin1Char('\\'), QLatin1String("\\\\")).replace(QLatin1Char('\n'), QLatin1String("\\n"));
        value.remove(QLatin1Char('\r'));
        text += it.key() + QLatin1Char('=') + value + QLatin1Char('\n');
    }
    return text;
}

bool hasSettings(const QString &engine)
{
    const std::optional<EngineInfo> info = probeEngine(engine, nullptr);
    return info && engineProblem(*info).isEmpty() && info->hasSettings();
}

bool hasSetting(const QString &engine, const QString &key)
{
    return settingDefaults(engine).contains(key);
}

SettingValues settingDefaults(const QString &engine)
{
    SettingValues values;
    forEachField(formItems(engine), [&values](const QJsonObject &item) {
        values.insert(item.value(QStringLiteral("key")).toString(), defaultOf(item));
    });
    return values;
}

SettingValues storedSettings(const QString &engine)
{
    return parseSettings(SettingsStore::open().value(storeKey(engine)).toString());
}

void storeSettings(const QString &engine, const SettingValues &values)
{
    const SettingValues defaults = settingDefaults(engine);
    SettingValues kept;
    for (auto it = values.cbegin(); it != values.cend(); ++it) {
        if (!defaults.contains(it.key()) || defaults.value(it.key()) != it.value())
            kept.insert(it.key(), it.value());
    }
    if (kept.isEmpty())
        SettingsStore::open().remove(storeKey(engine));
    else
        SettingsStore::open().setValue(storeKey(engine), formatSettings(kept));
}

QString settingValue(const QString &engine, const QString &key)
{
    const SettingValues stored = storedSettings(engine);
    return stored.contains(key) ? stored.value(key) : settingDefaults(engine).value(key);
}

QString engineOptions(const QString &engine)
{
    SettingValues values = settingDefaults(engine);
    const SettingValues stored = storedSettings(engine);
    for (auto it = stored.cbegin(); it != stored.cend(); ++it)
        values.insert(it.key(), it.value());
    return formatSettings(values);
}

bool editSettings(const QString &engine, QWidget *parent)
{
    QString error;
    const std::optional<EngineInfo> info = probeEngine(engine, &error);
    if (!info || !info->hasSettings())
        return false;

    QDialog dialog(parent);
    dialog.setWindowTitle(tr("%1: Advanced Settings").arg(engineName(engine)));
    auto *layout = new QVBoxLayout(&dialog);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    const SettingValues before = storedSettings(engine);
    if (info->settingsWidget) {
        // The plugin's own widget, made with its own code (and Glimpse's Qt).
        Engine *loaded = Engine::get(engine, &error);
        if (!loaded || !loaded->settingsWidget)
            return false;
        const QByteArray values = formatSettings(before).toUtf8();
        auto *content = static_cast<QWidget *>(loaded->settingsWidget(static_cast<void *>(&dialog), values.constData()));
        if (!content)
            return false;
        layout->addWidget(content);
        layout->addWidget(buttons);
        if (dialog.exec() != QDialog::Accepted)
            return false;
        QString text;
        loaded->settingsValues(
            static_cast<void *>(content),
            [](void *context, const char *values) { *static_cast<QString *>(context) = QString::fromUtf8(values); },
            &text);
        const SettingValues after = parseSettings(text);
        if (after == before)
            return false;
        storeSettings(engine, after);
        return true;
    }

    FormBuilder builder(&dialog);
    builder.build(formItems(engine), layout);
    layout->addStretch(1);
    buttons->addButton(QDialogButtonBox::RestoreDefaults);
    layout->addWidget(buttons);
    const SettingValues defaults = settingDefaults(engine);
    const auto show = [&builder](const SettingValues &values) {
        for (const Field &field : builder.fields)
            field.set(values.value(field.key));
    };
    SettingValues current = defaults;
    for (auto it = before.cbegin(); it != before.cend(); ++it)
        current.insert(it.key(), it.value());
    show(current);
    QObject::connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, &dialog,
                     [&show, &defaults] { show(defaults); });
    dialog.resize(std::max(dialog.sizeHint().width(), 560), dialog.sizeHint().height());
    if (dialog.exec() != QDialog::Accepted)
        return false;
    SettingValues after = before;
    for (const Field &field : builder.fields)
        after.insert(field.key, field.get());
    storeSettings(engine, after);
    return storedSettings(engine) != before;
}

} // namespace Plugins
