//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "support/analysis_strip.hpp"

#include "backend/plugin_backend.hpp"
#include "support/bundle_settings_form.hpp"
#include "support/plugin_parts.hpp"
#include "support/plugin_text.hpp"
#include "support/plugin_widgets.hpp"
#include "theme/icon_provider.hpp"
#include "theme/theme.hpp"
#include "widgets/common.hpp"
#include "widgets/controls.hpp"

#include <QAbstractItemView>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace vss::gui::support
{
namespace
{

constexpr int kFieldHeight = 30;
constexpr int kFieldWidth = 180;
constexpr int kTimeWidth = 116;
/// How many settings the row has room for.
constexpr std::size_t kMostFields = 3;

/// A time in milliseconds, without ".0" after a whole number.
class TimeBox final : public QDoubleSpinBox
{
public:
    using QDoubleSpinBox::QDoubleSpinBox;

    [[nodiscard]] QString textFromValue(double value) const override
    {
        if (std::abs(value - std::round(value)) >= 0.05)
            return QDoubleSpinBox::textFromValue(value);
        return QString::number(value, 'f', 0);
    }
};

} // namespace

AnalysisStrip::AnalysisStrip(PluginBackend& backend, QString plugin_id,
                             QWidget* parent)
    : QWidget(parent), backend_(backend), plugin_id_(std::move(plugin_id))
{
    setObjectName(QStringLiteral("analysisStrip"));
    auto* page = new QVBoxLayout(this);
    page->setContentsMargins(0, 0, 0, 0);
    page->setSpacing(6);
    line_ = new QHBoxLayout();
    line_->setContentsMargins(0, 0, 0, 0);
    line_->setSpacing(14);
    page->addLayout(line_);
    row_ = new QWidget(this);
    new FlowLayout(row_, 14, 8);
    line_->addWidget(row_, 1, Qt::AlignTop);

    places_ = new QComboBox(row_);
    places_->setObjectName(QStringLiteral("analysisPlace"));
    places_->setAccessibleName(tr("Port or link"));
    places_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    places_->setMinimumWidth(150);
    row_->layout()->addWidget(add_field(tr("Port or link"), places_));

    switch_ = new Switch(QString(), row_);
    switch_->setObjectName(QStringLiteral("analysisSwitch"));
    switch_box_ = add_field(QString(), switch_);
    switch_word_ = new QLabel(switch_box_);
    switch_word_->setObjectName(QStringLiteral("analysisSwitchWord"));
    switch_word_->setFont(Theme::instance().font(text_style::body));
    auto* beside = new QHBoxLayout();
    beside->setContentsMargins(0, 0, 0, 0);
    beside->setSpacing(6);
    auto* column = static_cast<QVBoxLayout*>(switch_box_->layout());
    column->removeWidget(switch_);
    beside->addWidget(switch_);
    beside->addWidget(switch_word_, 1);
    column->addLayout(beside);
    row_->layout()->addWidget(switch_box_);

    settings_ = new QPushButton(tr("Settings..."), row_);
    settings_->setObjectName(QStringLiteral("analysisSettings"));
    settings_->setAutoDefault(false);
    settings_->setCursor(Qt::PointingHandCursor);
    set_role(settings_, "quiet");
    settings_box_ = add_field(QString(), settings_);
    row_->layout()->addWidget(settings_box_);

    state_ = new QLabel(this);
    state_->setObjectName(QStringLiteral("analysisState"));
    state_->setTextFormat(Qt::PlainText);
    state_->setFont(Theme::instance().font(text_style::caption));
    state_->setProperty("muted", true);
    state_->setWordWrap(true);
    page->addWidget(state_);

    connect(places_, &QComboBox::currentIndexChanged, this,
            [this]
            {
                if (const plugin_snapshot_ptr now = backend_.snapshot())
                    draw(*now);
                Q_EMIT place_changed(place());
            });
    connect(switch_, &QCheckBox::toggled, this,
            [this](bool on)
            {
                const plugin_snapshot_ptr now = backend_.snapshot();
                if (now && !place().isEmpty())
                    switch_analysis(backend_, *now, plugin_id_, type_id_,
                                    place(), on);
            });
    connect(settings_, &QPushButton::clicked, this,
            [this]
            {
                if (instance_ != 0)
                    Q_EMIT settings_requested(type_id_, place(), instance_);
            });
}

QWidget* AnalysisStrip::add_field(const QString& caption, QWidget* control)
{
    auto* box = new QWidget(row_);
    auto* column = new QVBoxLayout(box);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(4);
    // A field without a caption keeps the line of the others.
    auto* name = new QLabel(caption, box);
    name->setObjectName(QStringLiteral("analysisCaption"));
    name->setTextFormat(Qt::PlainText);
    name->setFont(Theme::instance().font(text_style::caption));
    name->setProperty("muted", true);
    name->setBuddy(control);
    column->addWidget(name);
    control->setParent(box);
    control->setMinimumHeight(kFieldHeight);
    column->addWidget(control);
    return box;
}

void AnalysisStrip::set_actions(QWidget* actions)
{
    if (actions_ != nullptr)
    {
        line_->removeWidget(actions_);
        actions_->hide();
        actions_->deleteLater();
    }
    actions_ = actions;
    if (actions_ == nullptr)
        return;
    // In line with the controls, which stand under their captions.
    const QFontMetrics caption(Theme::instance().font(text_style::caption));
    actions_->setContentsMargins(0, caption.height() + 4, 0, 0);
    line_->addWidget(actions_, 0, Qt::AlignTop);
}

QWidget* AnalysisStrip::setting_control(const QString& id) const
{
    for (const field& each : fields_)
    {
        if (each.id == id)
            return each.control;
    }
    return nullptr;
}

QString AnalysisStrip::place() const
{
    return places_->currentData().toString();
}

bool AnalysisStrip::show_place(const QString& place)
{
    const int at = places_->findData(place);
    if (at < 0)
        return false;
    if (at == places_->currentIndex())
        // Said again, for a plugin that was started since.
        Q_EMIT place_changed(place);
    else
        places_->setCurrentIndex(at);
    return true;
}

void AnalysisStrip::update_from(const plugin_snapshot& snapshot,
                                const QStringList& places)
{
    // Which places it is on for is in the list, so that they are found
    // without trying each.
    QStringList on;
    for (const plugin_view& plugin : snapshot.plugins)
    {
        if (plugin.id != plugin_id_)
            continue;
        for (const plugin_instance_view& each : plugin.instances)
        {
            if (each.decoder)
                on << each.places;
        }
    }
    QStringList listed;
    for (const QString& each : places)
        listed << each + (on.contains(each) ? QStringLiteral("\x1f+")
                                            : QStringLiteral("\x1f"));
    if (listed != listed_ || places_->count() == 0)
    {
        const QString before = place();
        listed_ = listed;
        {
            const QSignalBlocker blocker(places_);
            places_->clear();
            for (const QString& each : places)
                places_->addItem(on.contains(each)
                                     ? tr("%1, on").arg(plain_text(each))
                                     : plain_text(each),
                                 each);
            int at = places_->findData(before);
            for (int index = 0; at < 0 && index < places_->count(); ++index)
            {
                if (on.contains(places_->itemData(index).toString()))
                    at = index;
            }
            for (int index = 0; at < 0 && index < places_->count(); ++index)
            {
                if (!decoders_reading(snapshot,
                                      places_->itemData(index).toString())
                         .empty())
                    at = index;
            }
            places_->setCurrentIndex(places_->count() == 0 ? -1
                                                           : std::max(at, 0));
        }
        if (place() != before)
        {
            draw(snapshot);
            Q_EMIT place_changed(place());
            show();
            return;
        }
    }
    draw(snapshot);
    show();
}

void AnalysisStrip::draw(const plugin_snapshot& snapshot)
{
    // A plugin has one tool; the first is the one the panel switches.
    std::vector<analysis_tool> tools = analysis_tools_for(snapshot, place());
    const auto mine =
        std::find_if(tools.begin(), tools.end(), [this](const auto& each)
                     { return each.choice.plugin_id == plugin_id_; });
    const bool known = mine != tools.end();
    const bool somewhere = !place().isEmpty();
    type_id_ = known ? mine->choice.type_id : QString();
    instance_ = known ? mine->instance : 0;
    const bool on = known && mine->on;
    places_->setEnabled(places_->count() > 0);
    {
        const QSignalBlocker blocker(switch_);
        switch_->setChecked(on);
    }
    // After the state: the label says it in words.
    switch_word_->setText(on ? tr("On") : tr("Off"));
    if (known)
    {
        choice_ = mine->choice;
        values_ = mine->values;
        if (auto* caption = switch_box_->findChild<QLabel*>(
                QStringLiteral("analysisCaption")))
            caption->setText(mine->choice.type_name);
        switch_->setAccessibleName(
            somewhere ? tr("%1 for %2").arg(mine->choice.type_name, place())
                      : mine->choice.type_name);
    }
    switch_->setEnabled(known && somewhere && mine->choice.usable);
    std::vector<plugin_setting_view> settings;
    if (known)
        settings = settings_with_values(
            mine->choice.settings,
            on ? mine->values
               : suggested_values(mine->choice.settings, snapshot, place()));
    draw_settings(settings);
    for (const field& each : fields_)
        each.control->setEnabled(on);
    settings_box_->setVisible(settings.size() > fields_.size());
    // Beside the fields a mark is enough, and the row stays one row.
    const bool beside_fields = !fields_.empty();
    settings_->setText(beside_fields ? QString() : tr("Settings..."));
    settings_->setIcon(beside_fields
                           ? IconProvider::instance().icon(
                                 QStringLiteral("more"), colour_role::ink2, 16)
                           : QIcon());
    settings_->setMaximumWidth(beside_fields ? kFieldHeight : QWIDGETSIZE_MAX);
    settings_->setAccessibleName(beside_fields ? tr("More settings")
                                               : tr("Settings"));
    settings_->setEnabled(on);
    settings_->setToolTip(!on ? tr("Switch it on to change its settings.")
                          : beside_fields ? tr("More settings")
                                          : QString());

    QString text;
    if (!somewhere)
        text = tr("Add a port to use this.");
    else if (known && !mine->choice.usable)
        text = mine->choice.reason;
    else if (!on)
        text =
            tr("Off. Switch it on to look at the traffic on %1.").arg(place());
    else if (mine->state == plugin_instance_state::refused)
        text = tr("The plugin refused to start it.");
    else if (mine->state != plugin_instance_state::running)
        text = tr("Starting.");
    state_->setText(text);
    state_->setVisible(!text.isEmpty());
}

void AnalysisStrip::draw_settings(
    const std::vector<plugin_setting_view>& settings)
{
    // The first settings are the ones that a person needs most. The others,
    // and those of a kind that needs room, are behind the button.
    std::vector<const plugin_setting_view*> shown;
    QStringList ids;
    for (const plugin_setting_view& each : settings)
    {
        if (shown.size() == kMostFields)
            break;
        if (each.type != plugin_setting_type::choice &&
            each.type != plugin_setting_type::duration)
            break;
        shown.push_back(&each);
        ids << each.id;
    }
    auto* flow = static_cast<FlowLayout*>(row_->layout());
    if (ids != field_ids_)
    {
        field_ids_ = ids;
        for (QWidget* box : field_boxes_)
        {
            flow->removeWidget(box);
            box->hide();
            box->deleteLater();
        }
        field_boxes_.clear();
        fields_.clear();
        for (const plugin_setting_view* each : shown)
        {
            const QString id = each->id;
            QWidget* control = nullptr;
            if (each->type == plugin_setting_type::choice)
            {
                auto* combo = new QComboBox(row_);
                combo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
                combo->setMaximumWidth(kFieldWidth);
                connect(combo, &QComboBox::activated, this,
                        [this, id, combo] {
                            change_setting(id, combo->currentData().toString());
                        });
                control = combo;
            }
            else
            {
                auto* spin = new TimeBox(row_);
                spin->setMaximumWidth(kTimeWidth);
                spin->setDecimals(1);
                spin->setKeyboardTracking(false);
                spin->setSuffix(tr(" ms"));
                connect(spin, &QDoubleSpinBox::editingFinished, this,
                        [this, id, spin] {
                            change_setting(id, encode_duration(spin->value()));
                        });
                control = spin;
            }
            control->setObjectName(QStringLiteral("analysisSetting"));
            QWidget* box = add_field(plain_text(each->label), control);
            field_boxes_.push_back(box);
            fields_.push_back({id, control});
            box->show();
        }
        // The fields stand before the button for the others.
        flow->removeWidget(settings_box_);
        for (QWidget* box : field_boxes_)
            flow->addWidget(box);
        flow->addWidget(settings_box_);
    }
    for (std::size_t index = 0; index < shown.size(); ++index)
    {
        const plugin_setting_view& setting = *shown[index];
        QWidget* control = fields_[index].control;
        const QSignalBlocker blocker(control);
        control->setAccessibleName(plain_text(setting.label));
        control->setAccessibleDescription(plain_text(setting.help));
        control->setToolTip(plain_text(setting.help));
        if (auto* combo = qobject_cast<QComboBox*>(control))
        {
            if (combo->count() != static_cast<int>(setting.choices.size()))
            {
                combo->clear();
                for (const plugin_setting_choice& option : setting.choices)
                    combo->addItem(plain_text(option.label), option.value);
                combo->view()->setMinimumWidth(
                    combo->view()->sizeHintForColumn(0) + 24);
            }
            combo->setCurrentIndex(combo->findData(setting.default_text));
        }
        else if (auto* spin = qobject_cast<QDoubleSpinBox*>(control);
                 spin != nullptr && !spin->hasFocus())
        {
            spin->setRange(setting.has_minimum ? setting.minimum : 0,
                           setting.has_maximum ? setting.maximum : 1e9);
            spin->setValue(setting.default_number);
        }
    }
}

void AnalysisStrip::change_setting(const QString& id, const QString& value)
{
    if (instance_ == 0)
        return;
    QMap<QString, QString> values = values_;
    values.insert(id, value);
    values.remove(choice_.place_setting);
    values = values_that_differ(choice_.settings, values);
    QMap<QString, QString> before = values_;
    before.remove(choice_.place_setting);
    if (values == values_that_differ(choice_.settings, before))
        return;
    // The engine has no way to change a setting of a tool that runs, so it
    // starts again.
    const QString where = place();
    backend_.remove_instance(plugin_id_, instance_);
    start_decoder(backend_, choice_, where, values);
}

QString AnalysisStrip::tool_name() const
{
    const QLabel* caption = switch_box_->findChild<QLabel*>(
        QStringLiteral("analysisCaption"), Qt::FindDirectChildrenOnly);
    return caption == nullptr ? QString() : caption->text();
}

} // namespace vss::gui::support
