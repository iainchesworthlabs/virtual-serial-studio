//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "support/bundle_settings_form.hpp"

#include "support/plugin_text.hpp"
#include "theme/theme.hpp"
#include "widgets/common.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace vss::gui::support
{
namespace
{

/// The least height of a control, in pixels. The targets of the form are at
/// least 24 pixels.
constexpr int kControlHeight = 28;

/// A bound a setting does not state: far enough out to hold any value the
/// manifest reader allows, and still a number a spin box can show exactly.
constexpr double kUnbounded = 1.0e12;

/// A number with only the decimals it has: 1.75, not 1.750.
class NumberBox final : public QDoubleSpinBox
{
public:
    using QDoubleSpinBox::QDoubleSpinBox;

    QString textFromValue(double value) const override
    {
        QString text = QDoubleSpinBox::textFromValue(value);
        const QString point = locale().decimalPoint();
        if (!text.contains(point))
            return text;
        while (text.endsWith(locale().zeroDigit()))
            text.chop(1);
        if (text.endsWith(point))
            text.chop(point.size());
        return text;
    }
};

/// The label of a setting, in the plugin's words. A setting that may be left
/// out says so, in Studio's own words after the plugin's.
QString shown_label(const plugin_setting_view& setting)
{
    QString label = plain_text(setting.label);
    if (!setting.optional)
        return label;
    return QCoreApplication::translate("BundleSettingsForm", "%1 (optional)")
        .arg(label);
}

QString accessible_label(const plugin_setting_view& setting)
{
    QString name = shown_label(setting);
    if (!setting.unit.isEmpty())
        name += QStringLiteral(" (%1)").arg(plain_text(setting.unit));
    return name;
}

QLabel* plain_label(const QString& text, QWidget* parent, bool muted)
{
    auto* label = new QLabel(parent);
    label->setTextFormat(Qt::PlainText);
    label->setText(wrappable_text(text));
    label->setWordWrap(true);
    label->setFont(Theme::instance().font(text_style::caption));
    if (muted)
    {
        label->setProperty("muted", true);
        polish(label);
    }
    return label;
}

} // namespace

QString encode_places(const QStringList& names)
{
    return plugin_list_value(names);
}

QStringList decode_places(const QString& text)
{
    const QString trimmed = text.trimmed();
    if (trimmed.startsWith(QLatin1Char('[')))
    {
        const QJsonDocument parsed =
            QJsonDocument::fromJson(trimmed.toUtf8());
        if (parsed.isArray())
        {
            QStringList out;
            for (const QJsonValue each : parsed.array())
            {
                if (each.isString() && !each.toString().isEmpty())
                    out << each.toString();
            }
            return out;
        }
    }
    // Otherwise it is one name, and a comma in it is part of the name.
    QStringList out;
    if (!trimmed.isEmpty())
        out << trimmed;
    return out;
}

QString encode_duration(double milliseconds)
{
    return QStringLiteral("%1us").arg(std::llround(milliseconds * 1000.0));
}

std::optional<double> decode_duration(const QString& text)
{
    static const QRegularExpression form(
        QStringLiteral("^(\\d+)(ns|us|ms|s)$"));
    const QRegularExpressionMatch read = form.match(text.trimmed());
    if (!read.hasMatch())
        return std::nullopt;
    const double count = read.captured(1).toDouble();
    const QString unit = read.captured(2);
    if (unit == QLatin1String("ns"))
        return count / 1.0e6;
    if (unit == QLatin1String("us"))
        return count / 1000.0;
    if (unit == QLatin1String("ms"))
        return count;
    return count * 1000.0;
}

std::vector<plugin_setting_view>
settings_with_values(std::vector<plugin_setting_view> settings,
                     const QMap<QString, QString>& values)
{
    for (plugin_setting_view& each : settings)
    {
        const auto given = values.constFind(each.id);
        if (given == values.constEnd())
            continue;
        switch (each.type)
        {
        case plugin_setting_type::boolean:
            each.default_bool = given.value() == QLatin1String("true");
            break;
        case plugin_setting_type::integer:
        case plugin_setting_type::number:
        {
            bool read = false;
            const double number = given.value().toDouble(&read);
            if (read)
                each.default_number = number;
            break;
        }
        case plugin_setting_type::duration:
            if (const auto number = decode_duration(given.value()))
                each.default_number = *number;
            break;
        case plugin_setting_type::choice:
        case plugin_setting_type::text:
        case plugin_setting_type::bytes:
        case plugin_setting_type::place:
        case plugin_setting_type::places:
        case plugin_setting_type::path:
            each.default_text = given.value();
            break;
        }
    }
    return settings;
}

QMap<QString, QString>
values_that_differ(const std::vector<plugin_setting_view>& settings,
                   QMap<QString, QString> values)
{
    for (const plugin_setting_view& each : settings)
    {
        // A setting with no default is always the person's own.
        const auto given = values.constFind(each.id);
        if (given == values.constEnd() || each.required || each.optional)
            continue;
        bool same = false;
        switch (each.type)
        {
        case plugin_setting_type::boolean:
            same =
                (given.value() == QLatin1String("true")) == each.default_bool;
            break;
        case plugin_setting_type::integer:
        case plugin_setting_type::number:
            // The form shows three decimals.
            same = std::abs(given.value().toDouble() - each.default_number) <
                   0.0005;
            break;
        case plugin_setting_type::duration:
            same = given.value() == encode_duration(each.default_number);
            break;
        case plugin_setting_type::choice:
        case plugin_setting_type::text:
        case plugin_setting_type::bytes:
        case plugin_setting_type::place:
        case plugin_setting_type::places:
        case plugin_setting_type::path:
            same = given.value() == each.default_text;
            break;
        }
        if (same)
            values.remove(each.id);
    }
    return values;
}

QString BundleSettingsForm::missing() const
{
    for (const field& each : fields_)
    {
        if (each.required_label.isEmpty())
            continue;
        bool given = true;
        if (const auto* edit = qobject_cast<QLineEdit*>(each.control))
            given = !edit->text().trimmed().isEmpty();
        else if (each.type == plugin_setting_type::place)
            given = !qobject_cast<QComboBox*>(each.control)
                         ->currentData()
                         .toString()
                         .isEmpty();
        else if (const auto* list = qobject_cast<QListWidget*>(each.control))
        {
            given = false;
            for (int at = 0; at < list->count(); ++at)
                given = given || list->item(at)->checkState() == Qt::Checked;
        }
        if (!given)
            return each.required_label;
    }
    return {};
}

QString BundleSettingsForm::pick(const QString& title, plugin_path_kind kind,
                                 plugin_path_access access,
                                 const QString& start) const
{
    if (picker_)
        return picker_(title, kind, access, start);
    if (kind == plugin_path_kind::directory)
        return QFileDialog::getExistingDirectory(window(), title, start);
    if (access == plugin_path_access::write)
        return QFileDialog::getSaveFileName(window(), title, start);
    return QFileDialog::getOpenFileName(window(), title, start);
}

QPushButton* BundleSettingsForm::browse_button(const QString& id) const
{
    for (const field& each : fields_)
    {
        if (each.id == id)
            return each.browse;
    }
    return nullptr;
}

QWidget*
BundleSettingsForm::make_places_list(const plugin_setting_view& setting,
                                     const QStringList& places)
{
    auto* list = new QListWidget(this);
    list->setSelectionMode(QAbstractItemView::NoSelection);
    list->setMaximumHeight(kControlHeight * 5);
    const QStringList chosen = decode_places(setting.default_text);
    for (const QString& place : places)
    {
        auto* entry = new QListWidgetItem(place, list);
        entry->setData(Qt::UserRole, place);
        entry->setFlags(entry->flags() | Qt::ItemIsUserCheckable);
        entry->setCheckState(chosen.contains(place) ? Qt::Checked
                                                    : Qt::Unchecked);
    }
    // A setting takes at most `max_items` names: a name ticked past that is
    // not kept.
    const int most = std::max(1, setting.max_items);
    connect(list, &QListWidget::itemChanged, this,
            [this, list, most](QListWidgetItem* changed_item)
            {
                int ticked = 0;
                for (int at = 0; at < list->count(); ++at)
                {
                    if (list->item(at)->checkState() == Qt::Checked)
                        ++ticked;
                }
                if (ticked > most && changed_item->checkState() == Qt::Checked)
                {
                    const QSignalBlocker blocker(list);
                    changed_item->setCheckState(Qt::Unchecked);
                }
                Q_EMIT changed();
            });
    return list;
}

void BundleSettingsForm::add_path_setting(QVBoxLayout* layout,
                                          const plugin_setting_view& setting,
                                          const QString& name)
{
    auto* line = new QWidget(this);
    auto* row = new QHBoxLayout(line);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(6);
    auto* edit = new QLineEdit(line);
    edit->setText(setting.default_text);
    edit->setPlaceholderText(
        setting.path_kind == plugin_path_kind::directory
            ? QCoreApplication::translate("BundleSettingsForm", "A folder")
            : QCoreApplication::translate("BundleSettingsForm", "A file"));
    connect(edit, &QLineEdit::textChanged, this, [this] { Q_EMIT changed(); });
    row->addWidget(edit, 1);
    auto* browse = new QPushButton(
        QCoreApplication::translate("BundleSettingsForm", "Browse..."), line);
    browse->setObjectName(QStringLiteral("bundleBrowse_") + setting.id);
    browse->setMinimumHeight(kControlHeight);
    browse->setAccessibleName(
        QCoreApplication::translate("BundleSettingsForm", "Browse for %1")
            .arg(name));
    set_role(browse, "secondary");
    const plugin_path_kind kind = setting.path_kind;
    const plugin_path_access access = setting.path_access;
    // The window that opens is named for the setting alone.
    const QString title = plain_text(setting.label);
    connect(browse, &QPushButton::clicked, this,
            [this, edit, title, kind, access]
            {
                const QString chosen = pick(title, kind, access, edit->text());
                if (!chosen.isEmpty())
                    edit->setText(chosen);
            });
    row->addWidget(browse);
    fields_.push_back({setting.id, setting.type, edit, browse,
                       setting.required ? title : QString()});
    // The row is what the form lays out; the line is what the person types in,
    // so it is the control the form reads.
    edit->setAccessibleName(name);
    edit->setMinimumHeight(kControlHeight);
    edit->setObjectName(QStringLiteral("bundleSetting_") + setting.id);
    layout->addWidget(line);
    if (!setting.help.isEmpty())
    {
        edit->setAccessibleDescription(plain_text(setting.help));
        layout->addWidget(plain_label(setting.help, this, true));
    }
    controls_.push_back(edit);
}

BundleSettingsForm::BundleSettingsForm(
    const plugin_bundle_section_view& section, const QStringList& places,
    QWidget* parent)
    : QWidget(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);

    // One row for each setting the plugin declared, in its order. The type of
    // the setting picks the control, and the control starts at the plugin's
    // default. A change of any of them is reported as one signal, so that the
    // dialog asks the plugin again.
    for (const plugin_setting_view& setting : section.settings)
    {
        QWidget* control = nullptr;
        const QString name = accessible_label(setting);
        const bool box = setting.type == plugin_setting_type::boolean;

        // A check box carries its own words; the others have a label above.
        if (!box)
            layout->addWidget(plain_label(shown_label(setting), this, false));

        switch (setting.type)
        {
        case plugin_setting_type::boolean:
        {
            auto* check = new QCheckBox(this);
            check->setText(plain_text(setting.label));
            check->setChecked(setting.default_bool);
            connect(check, &QCheckBox::toggled, this,
                    [this] { Q_EMIT changed(); });
            control = check;
            break;
        }
        case plugin_setting_type::integer:
        case plugin_setting_type::number:
        case plugin_setting_type::duration:
        {
            const bool whole = setting.type == plugin_setting_type::integer;
            auto* spin = new NumberBox(this);
            spin->setDecimals(whole ? 0 : 3);
            spin->setRange(setting.has_minimum ? setting.minimum : -kUnbounded,
                           setting.has_maximum ? setting.maximum : kUnbounded);
            spin->setSingleStep(setting.step > 0 ? setting.step : 1.0);
            spin->setValue(setting.default_number);
            spin->setKeyboardTracking(false);
            if (setting.type == plugin_setting_type::duration)
                spin->setSuffix(tr(" ms"));
            else if (!setting.unit.isEmpty())
                spin->setSuffix(QStringLiteral(" ") + plain_text(setting.unit));
            connect(spin, &QDoubleSpinBox::valueChanged, this,
                    [this] { Q_EMIT changed(); });
            control = spin;
            break;
        }
        case plugin_setting_type::choice:
        {
            auto* combo = new QComboBox(this);
            for (const plugin_setting_choice& option : setting.choices)
                combo->addItem(plain_text(option.label), option.value);
            const int at = combo->findData(setting.default_text);
            combo->setCurrentIndex(at >= 0 ? at : 0);
            connect(combo, &QComboBox::currentIndexChanged, this,
                    [this] { Q_EMIT changed(); });
            control = combo;
            break;
        }
        case plugin_setting_type::place:
        {
            auto* combo = new QComboBox(this);
            // The first entry has no place, so that nothing is chosen for
            // the user.
            combo->addItem(QCoreApplication::translate("SupportBundleDialog",
                                                       "Not chosen"),
                           QString());
            for (const QString& place : places)
                combo->addItem(plain_text(place), place);
            combo->setCurrentIndex(
                std::max(0, combo->findData(setting.default_text)));
            connect(combo, &QComboBox::currentIndexChanged, this,
                    [this] { Q_EMIT changed(); });
            control = combo;
            break;
        }
        case plugin_setting_type::places:
            control = make_places_list(setting, places);
            break;
        case plugin_setting_type::path:
            // This one lays out its own row, so the common step below is not
            // for it.
            add_path_setting(layout, setting, name);
            continue;
        case plugin_setting_type::text:
        case plugin_setting_type::bytes:
        {
            auto* edit = new QLineEdit(this);
            const bool hex = setting.type == plugin_setting_type::bytes;
            if (hex)
            {
                // Hexadecimal bytes, with or without spaces between them.
                edit->setValidator(new QRegularExpressionValidator(
                    QRegularExpression(QStringLiteral("[0-9A-Fa-f ]*")), edit));
                edit->setMaxLength(
                    setting.max_length > 0 ? setting.max_length * 3 : 2048);
            }
            else
            {
                edit->setMaxLength(setting.max_length > 0 ? setting.max_length
                                                          : 4096);
            }
            edit->setText(setting.default_text);
            connect(edit, &QLineEdit::textChanged, this,
                    [this] { Q_EMIT changed(); });
            control = edit;
            break;
        }
        }

        // What every control has, whatever its type: a name for a screen
        // reader, a target tall enough to hit, an id for the tests and the
        // plugin's help under it.
        control->setAccessibleName(name);
        control->setMinimumHeight(kControlHeight);
        control->setObjectName(QStringLiteral("bundleSetting_") + setting.id);
        layout->addWidget(control);
        if (!setting.help.isEmpty())
        {
            control->setAccessibleDescription(plain_text(setting.help));
            layout->addWidget(plain_label(setting.help, this, true));
        }
        fields_.push_back(
            {setting.id, setting.type, control, nullptr,
             setting.required ? plain_text(setting.label) : QString()});
        controls_.push_back(control);
    }
}

QString BundleSettingsForm::settings_json() const
{
    QJsonObject values;
    for (const field& each : fields_)
    {
        switch (each.type)
        {
        case plugin_setting_type::boolean:
            values.insert(each.id,
                          qobject_cast<QCheckBox*>(each.control)->isChecked());
            break;
        case plugin_setting_type::integer:
            values.insert(
                each.id,
                static_cast<qint64>(std::llround(
                    qobject_cast<QDoubleSpinBox*>(each.control)->value())));
            break;
        case plugin_setting_type::number:
            values.insert(each.id,
                          qobject_cast<QDoubleSpinBox*>(each.control)->value());
            break;
        case plugin_setting_type::duration:
            values.insert(
                each.id,
                encode_duration(
                    qobject_cast<QDoubleSpinBox*>(each.control)->value()));
            break;
        case plugin_setting_type::choice:
        case plugin_setting_type::place:
        {
            const QString value = qobject_cast<QComboBox*>(each.control)
                                      ->currentData()
                                      .toString();
            if (each.type == plugin_setting_type::choice || !value.isEmpty())
                values.insert(each.id, value);
            break;
        }
        case plugin_setting_type::text:
        case plugin_setting_type::bytes:
        case plugin_setting_type::path:
        {
            const QString text =
                qobject_cast<QLineEdit*>(each.control)->text().trimmed();
            if (!text.isEmpty())
                values.insert(each.id, text);
            break;
        }
        case plugin_setting_type::places:
        {
            const auto* list = qobject_cast<QListWidget*>(each.control);
            QJsonArray chosen;
            for (int at = 0; at < list->count(); ++at)
            {
                if (list->item(at)->checkState() == Qt::Checked)
                    chosen.push_back(
                        list->item(at)->data(Qt::UserRole).toString());
            }
            if (!chosen.isEmpty())
                values.insert(each.id, chosen);
            break;
        }
        }
    }
    return QString::fromUtf8(
        QJsonDocument(values).toJson(QJsonDocument::Compact));
}

} // namespace vss::gui::support
