//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "support/analysis_strip.hpp"

#include "backend/plugin_backend.hpp"
#include "support/plugin_parts.hpp"
#include "support/plugin_text.hpp"
#include "theme/theme.hpp"
#include "widgets/common.hpp"
#include "widgets/controls.hpp"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>

#include <algorithm>

namespace vss::gui::support
{

AnalysisStrip::AnalysisStrip(PluginBackend& backend, QString plugin_id,
                             QWidget* parent)
    : QWidget(parent), backend_(backend), plugin_id_(std::move(plugin_id))
{
    setObjectName(QStringLiteral("analysisStrip"));
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(12);

    auto* caption = new QLabel(tr("Port or link"), this);
    caption->setFont(Theme::instance().font(text_style::label));
    row->addWidget(caption);
    places_ = new QComboBox(this);
    places_->setObjectName(QStringLiteral("analysisPlace"));
    places_->setAccessibleName(tr("Port or link"));
    places_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    places_->setMinimumHeight(28);
    caption->setBuddy(places_);
    row->addWidget(places_);

    switch_ = new Switch(QString(), this);
    switch_->setObjectName(QStringLiteral("analysisSwitch"));
    row->addWidget(switch_);
    settings_ = new QPushButton(tr("Settings..."), this);
    settings_->setObjectName(QStringLiteral("analysisSettings"));
    settings_->setAutoDefault(false);
    settings_->setCursor(Qt::PointingHandCursor);
    set_role(settings_, "quiet");
    row->addWidget(settings_);
    state_ = new QLabel(this);
    state_->setObjectName(QStringLiteral("analysisState"));
    state_->setTextFormat(Qt::PlainText);
    state_->setFont(Theme::instance().font(text_style::caption));
    state_->setProperty("muted", true);
    state_->setWordWrap(true);
    row->addWidget(state_, 1);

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
    if (known)
    {
        switch_->set_label(mine->choice.type_name);
        switch_->setAccessibleName(
            somewhere ? tr("%1 for %2").arg(mine->choice.type_name, place())
                      : mine->choice.type_name);
    }
    switch_->setEnabled(known && somewhere && mine->choice.usable);
    settings_->setVisible(known && !mine->choice.settings.empty());
    settings_->setEnabled(on);
    settings_->setToolTip(on ? QString()
                             : tr("Switch it on to change its settings."));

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
}

} // namespace vss::gui::support
