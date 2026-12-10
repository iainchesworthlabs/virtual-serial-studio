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
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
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

QString accessible_label(const plugin_setting_view& setting)
{
    QString name = plain_text(setting.label);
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
            layout->addWidget(plain_label(setting.label, this, false));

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
        {
            const bool whole = setting.type == plugin_setting_type::integer;
            auto* spin = new QDoubleSpinBox(this);
            spin->setDecimals(whole ? 0 : 3);
            spin->setRange(setting.has_minimum ? setting.minimum : -kUnbounded,
                           setting.has_maximum ? setting.maximum : kUnbounded);
            spin->setSingleStep(setting.step > 0 ? setting.step : 1.0);
            spin->setValue(setting.default_number);
            spin->setKeyboardTracking(false);
            if (!setting.unit.isEmpty())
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
            connect(combo, &QComboBox::currentIndexChanged, this,
                    [this] { Q_EMIT changed(); });
            control = combo;
            break;
        }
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
        fields_.push_back({setting.id, setting.type, control});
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
        {
            const QString text =
                qobject_cast<QLineEdit*>(each.control)->text().trimmed();
            if (!text.isEmpty())
                values.insert(each.id, text);
            break;
        }
        }
    }
    return QString::fromUtf8(
        QJsonDocument(values).toJson(QJsonDocument::Compact));
}

} // namespace vss::gui::support
