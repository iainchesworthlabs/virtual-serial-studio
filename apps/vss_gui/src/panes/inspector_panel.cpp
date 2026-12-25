//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "panes/inspector_panel.hpp"

#include "backend/connection_text.hpp"
#include "backend/plugin_backend.hpp"
#include "language/bidi.hpp"
#include "panes/fixture_behaviour.hpp"
#include "panes/fixture_panel.hpp"
#include "panes/format.hpp"
#include "panes/port_model.hpp"
#include "support/plugin_parts.hpp"
#include "theme/theme.hpp"
#include "widgets/chips.hpp"
#include "widgets/controls.hpp"
#include "widgets/monitor_direction.hpp"
#include "widgets/notes.hpp"

#include <vss/core/serial_settings.hpp>

#include <QComboBox>
#include <QCoreApplication>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <array>

namespace vss::gui
{
namespace
{

QFont semibold(QFont font)
{
    font.setWeight(QFont::DemiBold);
    return font;
}

/// What the Plugins page calls the state of an instance, in its words.
QString decoder_state_text(plugin_instance_state state)
{
    switch (state)
    {
    case plugin_instance_state::not_running:
        return QCoreApplication::translate("PluginsDialog", "Not running");
    case plugin_instance_state::waiting:
        return QCoreApplication::translate("PluginsDialog", "Waiting");
    case plugin_instance_state::starting:
        return QCoreApplication::translate("PluginsDialog", "Starting");
    case plugin_instance_state::running:
        return QCoreApplication::translate("PluginsDialog", "Running");
    case plugin_instance_state::stopping:
        return QCoreApplication::translate("PluginsDialog", "Stopping");
    case plugin_instance_state::refused:
        return QCoreApplication::translate("PluginsDialog", "Refused");
    }
    return {};
}

QLabel* caption(const QString& text, QWidget* parent)
{
    auto* label = new QLabel(text, parent);
    label->setFont(Theme::instance().font(text_style::caption));
    label->setProperty("muted", true);
    polish(label);
    return label;
}

QString line_name(vss::control_line line)
{
    switch (line)
    {
    case vss::control_line::dtr:
        return QObject::tr("DTR");
    case vss::control_line::rts:
        return QObject::tr("RTS");
    case vss::control_line::cts:
        return QObject::tr("CTS");
    case vss::control_line::dsr:
        return QObject::tr("DSR");
    case vss::control_line::dcd:
        return QObject::tr("DCD");
    case vss::control_line::ri:
        return QObject::tr("RI");
    case vss::control_line::break_signal:
        return QObject::tr("Break");
    case vss::control_line::count:
        break;
    }
    return {};
}

StatusChip::kind chip_kind(port_state_kind kind)
{
    switch (kind)
    {
    case port_state_kind::open:
    case port_state_kind::connected:
        return StatusChip::kind::healthy;
    case port_state_kind::waiting:
        return StatusChip::kind::waiting;
    case port_state_kind::studio_only:
        return StatusChip::kind::studio_only;
    case port_state_kind::closed:
        return StatusChip::kind::closed;
    case port_state_kind::failed:
        return StatusChip::kind::failed;
    case port_state_kind::fixture:
        return StatusChip::kind::fixture;
    case port_state_kind::paused:
        return StatusChip::kind::paused;
    }
    return StatusChip::kind::closed;
}

QString flow_text(vss::flow_control_mode mode)
{
    switch (mode)
    {
    case vss::flow_control_mode::none:
        return QObject::tr("no flow control");
    case vss::flow_control_mode::software:
        return QObject::tr("software flow control");
    case vss::flow_control_mode::hardware:
        return QObject::tr("hardware flow control");
    }
    return {};
}

} // namespace

InspectorPanel::InspectorPanel(StudioBackend& backend, QWidget* parent)
    : QWidget(parent), backend_(backend)
{
    setFocusPolicy(Qt::StrongFocus);
    setAccessibleName(tr("Inspector"));
    build();
    connect(&backend_, &StudioBackend::ports_changed, this,
            [this] { refresh(); });
    connect(&backend_, &StudioBackend::stats_changed, this,
            [this] { refresh(); });
    connect(&backend_, &StudioBackend::lines_changed, this,
            [this](vss::endpoint_id id)
            {
                if (id != selected_)
                    return;
                // The adapter rebuilds its cache after the batch signal.
                QTimer::singleShot(0, this, [this] { refresh(); });
            });
    update_content();
}

void InspectorPanel::build()
{
    // Two mutually exclusive children: a hint shown when no port is selected,
    // and a scroll area holding the details. update_content() picks one.
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    empty_ = new QLabel(tr("Select a port to inspect it."), this);
    empty_->setAlignment(Qt::AlignCenter);
    empty_->setWordWrap(true);
    empty_->setFont(Theme::instance().font(text_style::body));
    empty_->setProperty("muted", true);
    empty_->setContentsMargins(16, 16, 16, 16);
    root->addWidget(empty_, 1);

    scroll_ = new QScrollArea(this);
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setWidgetResizable(true);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    content_ = new QWidget(scroll_);
    scroll_->setWidget(content_);
    root->addWidget(scroll_, 1);

    // Everything below goes into the scrolled content, top to bottom: name,
    // details form, help text, release button, then the control lines.
    auto* layout = new QVBoxLayout(content_);
    content_layout_ = layout;
    layout->setContentsMargins(12, 10, 12, 10);
    layout->setSpacing(8);

    name_ = new QLabel(content_);
    name_->setFont(semibold(Theme::instance().font(text_style::bodyLarge)));
    name_->setWordWrap(true);
    layout->addWidget(name_);

    // "Provided by", for a port that a plugin provides, with the note that
    // says what the port does while its plugin is not available.
    plugin_block_ = new QWidget(content_);
    plugin_block_->setObjectName(QStringLiteral("inspectorPlugin"));
    auto* plugin_layout = new QVBoxLayout(plugin_block_);
    plugin_layout->setContentsMargins(0, 0, 0, 0);
    plugin_layout->setSpacing(6);
    auto* provided_caption =
        new QLabel(tr("Provided by"), plugin_block_);
    provided_caption->setFont(Theme::instance().font(text_style::caption));
    provided_caption->setProperty("muted", true);
    plugin_layout->addWidget(provided_caption);
    plugin_provided_ = new QLabel(plugin_block_);
    plugin_provided_->setObjectName(QStringLiteral("inspectorPluginProvided"));
    plugin_provided_->setTextFormat(Qt::PlainText);
    plugin_provided_->setWordWrap(true);
    plugin_provided_->setFont(Theme::instance().font(text_style::body));
    plugin_layout->addWidget(plugin_provided_);
    auto* plugin_row = new QHBoxLayout();
    plugin_row->setSpacing(8);
    plugin_chip_ = new StatusChip(plugin_block_);
    plugin_chip_->setObjectName(QStringLiteral("inspectorPluginChip"));
    plugin_row->addWidget(plugin_chip_, 0, Qt::AlignVCenter);
    plugin_show_ = new QPushButton(tr("Show in Plugins"), plugin_block_);
    plugin_show_->setObjectName(QStringLiteral("inspectorPluginShow"));
    set_role(plugin_show_, "quiet");
    plugin_show_->setProperty("size", QStringLiteral("small"));
    plugin_show_->setCursor(Qt::PointingHandCursor);
    polish(plugin_show_);
    connect(plugin_show_, &QPushButton::clicked, this,
            [this]
            {
                Q_EMIT plugin_action_requested(
                    plugin_id_,
                    static_cast<int>(vss::gui::part_action::show_in_plugins));
            });
    plugin_row->addWidget(plugin_show_, 0, Qt::AlignVCenter);
    plugin_row->addStretch(1);
    plugin_layout->addLayout(plugin_row);
    plugin_note_ = new NoteBanner(plugin_block_);
    plugin_note_->setObjectName(QStringLiteral("inspectorPluginNote"));
    plugin_note_->set_text_format(Qt::PlainText);
    plugin_note_->set_action(QString(), [this]
                             { Q_EMIT plugin_action_requested(
                                   plugin_id_,
                                   static_cast<int>(plugin_note_action_)); });
    plugin_layout->addWidget(plugin_note_);
    plugin_kept_ = new QLabel(
        tr("These settings are kept. They apply again when the plugin is "
           "available."),
        plugin_block_);
    plugin_kept_->setObjectName(QStringLiteral("inspectorPluginKept"));
    plugin_kept_->setWordWrap(true);
    plugin_kept_->setFont(Theme::instance().font(text_style::caption));
    plugin_kept_->setProperty("muted", true);
    plugin_layout->addWidget(plugin_kept_);
    plugin_block_->hide();
    layout->addWidget(plugin_block_);

    // "Watching", for a port that is the end of a monitor link: it says what
    // the port is, because "waiting for program" alone does not.
    monitor_block_ = new QWidget(content_);
    monitor_block_->setObjectName(QStringLiteral("inspectorMonitor"));
    auto* monitor_layout = new QVBoxLayout(monitor_block_);
    monitor_layout->setContentsMargins(0, 0, 0, 0);
    monitor_layout->setSpacing(6);
    monitor_text_ = new QLabel(monitor_block_);
    monitor_text_->setObjectName(QStringLiteral("inspectorMonitorText"));
    monitor_text_->setTextFormat(Qt::PlainText);
    monitor_text_->setWordWrap(true);
    monitor_text_->setFont(Theme::instance().font(text_style::body));
    monitor_layout->addWidget(monitor_text_);
    auto* monitor_row = new QHBoxLayout();
    monitor_row->setSpacing(8);
    monitor_open_ = new QPushButton(monitor_block_);
    monitor_open_->setObjectName(QStringLiteral("inspectorMonitorOpen"));
    set_role(monitor_open_, "quiet");
    monitor_open_->setProperty("size", QStringLiteral("small"));
    monitor_open_->setCursor(Qt::PointingHandCursor);
    polish(monitor_open_);
    connect(monitor_open_, &QPushButton::clicked, this,
            [this]
            {
                if (watched_ != 0)
                    Q_EMIT monitor_requested(watched_);
            });
    monitor_row->addWidget(monitor_open_, 0, Qt::AlignVCenter);
    monitor_direction_ = new QComboBox(monitor_block_);
    monitor_direction_->setObjectName(QStringLiteral("inspectorMonitorDirection"));
    monitor_direction_->setAccessibleName(tr("Direction"));
    fill_monitor_direction(monitor_direction_, vss::monitor_direction::both);
    connect(monitor_direction_, &QComboBox::activated, this,
            [this]
            {
                if (refreshing_ || monitor_link_ == 0)
                    return;
                const auto link = backend_.link(monitor_link_);
                if (!link)
                    return;
                vss::link_options options = link->options;
                options.direction = static_cast<vss::monitor_direction>(
                    monitor_direction_->currentData().toInt());
                if (const auto done =
                        backend_.set_link_options(monitor_link_, options);
                    !done)
                {
                    Q_EMIT error_message(
                        tr("The monitor's direction could not be changed."));
                }
                refresh();
            });
    auto* direction_caption = new QLabel(tr("Direction"), monitor_block_);
    direction_caption->setFont(Theme::instance().font(text_style::caption));
    direction_caption->setProperty("muted", true);
    monitor_layout->insertWidget(1, direction_caption);
    monitor_layout->insertWidget(2, monitor_direction_);
    monitor_direction_hint_ = new QLabel(monitor_block_);
    monitor_direction_hint_->setObjectName(
        QStringLiteral("inspectorMonitorDirectionHint"));
    monitor_direction_hint_->setWordWrap(true);
    monitor_direction_hint_->setFont(Theme::instance().font(text_style::caption));
    monitor_direction_hint_->setProperty("muted", true);
    monitor_layout->insertWidget(3, monitor_direction_hint_);
    monitor_row->addStretch(1);
    monitor_layout->addLayout(monitor_row);
    monitor_block_->hide();
    layout->addWidget(monitor_block_);

    // Details form: captions in column 0, values in column 1, which stretches.
    auto* form = new QGridLayout();
    form->setHorizontalSpacing(8);
    form->setVerticalSpacing(6);
    form->setColumnStretch(1, 1);

    int row = 0;
    form->addWidget(caption(tr("State"), content_), row, 0, Qt::AlignVCenter);
    state_ = new StatusChip(content_);
    // The same size as the chip in the Ports table.
    state_->set_small(true);
    state_->setObjectName(QStringLiteral("inspectorStateChip"));
    form->addWidget(state_, row++, 1, Qt::AlignLeft | Qt::AlignVCenter);

    // Stop or Start, for a port made from an address: its links stay, and
    // while it is stopped nothing tries to open it.
    run_caption_ = caption(tr("Connection"), content_);
    run_row_ = new QWidget(content_);
    auto* run_layout = new QHBoxLayout(run_row_);
    run_layout->setContentsMargins(0, 0, 0, 0);
    run_layout->setSpacing(8);
    pause_button_ = new QPushButton(tr("Pause"), run_row_);
    pause_button_->setObjectName(QStringLiteral("inspectorPauseButton"));
    pause_button_->setProperty("size", QStringLiteral("small"));
    polish(pause_button_);
    connect(pause_button_, &QPushButton::clicked, this,
            [this]
            {
                if (selected_ != 0 && port_)
                    Q_EMIT pause_requested(selected_, !port_->paused);
            });
    run_layout->addWidget(pause_button_);
    run_button_ = new QPushButton(tr("Stop"), run_row_);
    run_button_->setObjectName(QStringLiteral("inspectorRunButton"));
    run_button_->setProperty("size", QStringLiteral("small"));
    polish(run_button_);
    connect(run_button_, &QPushButton::clicked, this,
            [this]
            {
                if (selected_ != 0 && port_)
                    Q_EMIT run_requested(selected_, port_->stopped);
            });
    run_layout->addWidget(run_button_);
    run_layout->addStretch(1);
    form->addWidget(run_caption_, row, 0, Qt::AlignVCenter);
    form->addWidget(run_row_, row++, 1, Qt::AlignLeft | Qt::AlignVCenter);
    run_caption_->hide();
    run_row_->hide();
    run_button_->hide();

    form->addWidget(caption(tr("Path"), content_), row, 0, Qt::AlignVCenter);
    // The path can be selected with the mouse or copied with its own button.
    auto* path_row = new QWidget(content_);
    auto* path_layout = new QHBoxLayout(path_row);
    path_layout->setContentsMargins(0, 0, 0, 0);
    path_layout->setSpacing(6);
    path_ = new QLabel(path_row);
    path_->setFont(Theme::instance().font(text_style::data));
    keep_left_to_right(path_);
    path_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    path_->setWordWrap(true);
    copy_ = new CopyButton(path_row);
    copy_->set_copy_text({}, tr("path"));
    connect(copy_, &CopyButton::copied, this,
            [this]
            {
                if (port_)
                    ToastManager::instance().show(
                        this, tr("%1 copied.").arg(port_->path));
            });
    path_layout->addWidget(path_, 1);
    path_layout->addWidget(copy_, 0, Qt::AlignVCenter);
    form->addWidget(path_row, row++, 1);

    // The COM number row exists for every port but is only shown for driver
    // ports that have one (see update_content).
    com_caption_ = caption(tr("COM number"), content_);
    form->addWidget(com_caption_, row, 0, Qt::AlignVCenter);
    com_row_ = new QWidget(content_);
    auto* com_layout = new QHBoxLayout(com_row_);
    com_layout->setContentsMargins(0, 0, 0, 0);
    com_layout->setSpacing(6);
    com_value_ = new QLabel(com_row_);
    keep_left_to_right(com_value_);
    com_value_->setFont(Theme::instance().font(text_style::data));
    com_change_ = new QPushButton(tr("Change..."), com_row_);
    com_change_->setObjectName(QStringLiteral("inspectorComChange"));
    com_change_->setProperty("size", QStringLiteral("small"));
    com_change_->setAccessibleName(tr("Change COM number"));
    polish(com_change_);
    connect(com_change_, &QPushButton::clicked, this,
            [this]
            {
                if (selected_ != 0)
                    Q_EMIT com_number_requested(selected_);
            });
    com_layout->addWidget(com_value_);
    com_layout->addWidget(com_change_);
    com_layout->addStretch(1);
    form->addWidget(com_row_, row++, 1);

    form->addWidget(caption(tr("Total traffic"), content_), row, 0,
                    Qt::AlignVCenter);
    traffic_ = new QLabel(content_);
    keep_left_to_right(traffic_);
    traffic_->setFont(Theme::instance().font(text_style::data));
    form->addWidget(traffic_, row++, 1);

    // A network client's connection: where it goes, since when, and what has
    // gone through since it came up.  Shown only for a client.
    const auto add_connection_row = [&](connection_row& entry,
                                        const QString& name)
    {
        entry.caption = caption(name, content_);
        entry.value = new QLabel(content_);
        entry.value->setObjectName(QStringLiteral("inspectorConnectionValue"));
        entry.value->setAccessibleName(name);
        entry.value->setFont(Theme::instance().font(text_style::data));
        entry.value->setWordWrap(true);
        entry.value->setTextInteractionFlags(Qt::TextSelectableByMouse);
        keep_left_to_right(entry.value);
        form->addWidget(entry.caption, row, 0, Qt::AlignTop);
        form->addWidget(entry.value, row++, 1);
        entry.caption->hide();
        entry.value->hide();
    };
    add_connection_row(remote_row_, tr("Remote"));
    add_connection_row(local_row_, tr("Local"));
    add_connection_row(connected_row_, tr("Connected at"));
    add_connection_row(error_row_, tr("Last error"));
    add_connection_row(next_try_row_, tr("Next try"));
    add_connection_row(received_row_, tr("Received"));
    add_connection_row(sent_row_, tr("Sent"));
    add_connection_row(reconnects_row_, tr("Reconnects"));
    add_connection_row(history_row_, tr("Recent events"));

    // The serial number spans both columns and is advanced-only (see
    // set_advanced), and only for physical ports.
    serial_row_ = new QWidget(content_);
    auto* serial_layout = new QHBoxLayout(serial_row_);
    serial_layout->setContentsMargins(0, 0, 0, 0);
    serial_layout->setSpacing(8);
    serial_layout->addWidget(caption(tr("Serial"), content_));
    serial_label_ = new QLabel(content_);
    keep_left_to_right(serial_label_);
    serial_label_->setFont(Theme::instance().font(text_style::data));
    serial_label_->setWordWrap(true);
    serial_layout->addWidget(serial_label_, 1);
    form->addWidget(serial_row_, row++, 0, 1, 2);

    // Every row is as tall as the small button, so the in-row action of the
    // COM number row does not stretch it. The height is set on the widgets,
    // not the grid rows, so a hidden row takes no space.
    for (int index = 0; index < form->count(); ++index)
    {
        if (QWidget* item = form->itemAt(index)->widget();
            item != nullptr && item != serial_row_)
            item->setMinimumHeight(28);
    }
    layout->addLayout(form);

    // Help block: a note about the port's state and a link to troubleshooting.
    // The path is copied with the button beside it in the form above.
    auto* help = new QWidget(content_);
    auto* help_layout = new QVBoxLayout(help);
    help_layout->setContentsMargins(0, 0, 0, 0);
    help_layout->setSpacing(6);
    help_text_ = new QLabel(help);
    help_text_->setFont(Theme::instance().font(text_style::body));
    help_text_->setWordWrap(true);
    help_link_ = new QLabel(
        tr("<a href=\"troubleshoot\">Why is nothing arriving?</a>"), help);
    help_link_->setTextFormat(Qt::RichText);
    help_link_->setFont(Theme::instance().font(text_style::body));
    connect(help_link_, &QLabel::linkActivated, this,
            [this](const QString&) { Q_EMIT troubleshoot_requested(); });
    help_layout->addWidget(help_text_);
    help_layout->addWidget(help_link_);
    layout->addWidget(help);

    // "Decoding": which decoder of which plugin reads this port, how to change
    // it and how to stop it. The rows are made in update_decoding.
    decoding_block_ = new QWidget(content_);
    decoding_block_->setObjectName(QStringLiteral("inspectorDecoding"));
    auto* decoding_layout = new QVBoxLayout(decoding_block_);
    decoding_layout->setContentsMargins(0, 0, 0, 0);
    decoding_layout->setSpacing(6);
    decoding_layout->addWidget(caption(tr("Decoding"), decoding_block_));
    decoding_rows_ = new QVBoxLayout();
    decoding_rows_->setContentsMargins(0, 0, 0, 0);
    decoding_rows_->setSpacing(6);
    decoding_layout->addLayout(decoding_rows_);
    decoding_block_->hide();
    layout->addWidget(decoding_block_);

    // Releasing is not done here: the request is emitted for whoever
    // handles release_port_requested to carry out.
    release_ = new QPushButton(tr("Release port..."), content_);
    release_->setObjectName(QStringLiteral("inspectorRelease"));
    release_->setProperty("size", QStringLiteral("small"));
    release_->setAccessibleName(tr("Release port"));
    polish(release_);
    connect(release_, &QPushButton::clicked, this,
            [this]
            {
                if (selected_ != 0)
                    Q_EMIT release_port_requested(selected_);
            });
    layout->addWidget(release_, 0, Qt::AlignLeft);

    auto* controls_title = caption(tr("Control lines"), content_);
    layout->addWidget(controls_title);

    // Simple mode shows the control lines as read-only chips, two to a row.
    simple_lines_ = new QWidget(content_);
    auto* simple_grid = new QGridLayout(simple_lines_);
    simple_grid->setContentsMargins(0, 0, 0, 0);
    simple_grid->setSpacing(6);
    for (int index = 0; index < static_cast<int>(line_chips_.size()); ++index)
    {
        auto* chip = new StatusChip(simple_lines_);
        chip->set_small(true);
        line_chips_[static_cast<std::size_t>(index)] = chip;
        simple_grid->addWidget(chip, index / 2, index % 2);
    }
    layout->addWidget(simple_lines_);

    // Advanced mode replaces the chips with switches for the output lines, a
    // Break button and a row of chips for the input lines.
    advanced_lines_ = new QWidget(content_);
    auto* advanced_layout = new QVBoxLayout(advanced_lines_);
    advanced_layout->setContentsMargins(0, 0, 0, 0);
    advanced_layout->setSpacing(6);
    auto* switch_row = new QHBoxLayout();
    switch_row->setSpacing(12);
    dtr_ = new Switch(tr("DTR"), advanced_lines_);
    rts_ = new Switch(tr("RTS"), advanced_lines_);
    break_ = new QPushButton(tr("Break"), advanced_lines_);
    break_->setProperty("size", QStringLiteral("small"));
    polish(break_);
    switch_row->addWidget(dtr_);
    switch_row->addWidget(rts_);
    switch_row->addStretch(1);
    switch_row->addWidget(break_);
    advanced_layout->addLayout(switch_row);

    auto* input_grid = new QGridLayout();
    input_grid->setContentsMargins(0, 0, 0, 0);
    input_grid->setSpacing(6);
    for (int index = 0; index < static_cast<int>(input_chips_.size()); ++index)
    {
        auto* chip = new StatusChip(advanced_lines_);
        chip->set_small(true);
        input_chips_[static_cast<std::size_t>(index)] = chip;
        input_grid->addWidget(chip, index / 2, index % 2);
    }
    advanced_layout->addLayout(input_grid);
    layout->addWidget(advanced_lines_);

    // The link only emits a request for the owner of the panel to act on.
    advanced_link_ = new QLabel(
        tr("<a href=\"faults\">Open line matrix and faults</a>"), content_);
    advanced_link_->setTextFormat(Qt::RichText);
    advanced_link_->setFont(Theme::instance().font(text_style::body));
    connect(advanced_link_, &QLabel::linkActivated, this,
            [this](const QString&) { Q_EMIT advanced_tools_requested(); });
    layout->addWidget(advanced_link_);
    layout->addStretch(1);

    // Both switches behave the same. If the backend refuses, put the switch
    // back without re-triggering this handler and report the error. While
    // refresh() updates the switches (refreshing_) their signals are ignored.
    const auto connect_switch = [this](Switch* toggle, vss::control_line line)
    {
        connect(toggle, &Switch::toggled, this,
                [this, toggle, line](bool on)
                {
                    if (refreshing_)
                        return;
                    const auto result = backend_.set_line(selected_, line, on);
                    if (!result)
                    {
                        const QSignalBlocker blocker(toggle);
                        toggle->setChecked(!on);
                        Q_EMIT error_message(error_text(result.error()));
                    }
                });
    };
    connect_switch(dtr_, vss::control_line::dtr);
    connect_switch(rts_, vss::control_line::rts);

    // Break is held for as long as the button is pressed, so it is sent on
    // press and cleared on release rather than on click.
    connect(break_, &QPushButton::pressed, this,
            [this] { set_line(vss::control_line::break_signal, true); });
    connect(break_, &QPushButton::released, this,
            [this] { set_line(vss::control_line::break_signal, false); });
}

void InspectorPanel::set_advanced(bool advanced)
{
    if (advanced_ == advanced)
        return;
    advanced_ = advanced;
    simple_lines_->setVisible(!advanced);
    advanced_lines_->setVisible(advanced);
    serial_row_->setVisible(advanced && port_ &&
                            port_->kind == vss::endpoint_kind::physical);
    advanced_link_->setVisible(advanced);
    update_content();
}

void InspectorPanel::set_behaviours(FixtureBehaviours* behaviours)
{
    if (behaviours == nullptr || fixture_panel_ != nullptr)
        return;
    fixture_panel_ = new FixturePanel(*behaviours, content_);
    content_layout_->insertWidget(content_layout_->indexOf(advanced_link_),
                                  fixture_panel_);
    update_content();
}

void InspectorPanel::set_selected_port(vss::endpoint_id id)
{
    selected_ = id;
    refresh();
}

void InspectorPanel::refresh()
{
    if (selected_ == 0)
    {
        port_.reset();
        update_content();
        return;
    }
    port_ = backend_.port(selected_);
    update_content();
}

void InspectorPanel::set_plugin_backend(PluginBackend* plugins)
{
    if (plugins_ == plugins)
        return;
    if (plugins_ != nullptr)
        disconnect(plugins_, nullptr, this, nullptr);
    plugins_ = plugins;
    if (plugins_ != nullptr)
    {
        connect(plugins_, &PluginBackend::snapshot_changed, this,
                [this] { update_decoding(); });
        connect(plugins_, &QObject::destroyed, this,
                [this]
                {
                    plugins_ = nullptr;
                    update_decoding();
                });
    }
    update_decoding();
}

// Shows how the selected port is decoded: one row for each decoder instance
// that reads it, with Change and Stop, or a "Decode as..." button when none
// does. The rows are rebuilt only when what they show has changed, because the
// plugin snapshot arrives often and a rebuild would take focus from a button.
void InspectorPanel::update_decoding()
{
    // What the port is decoded by, and whether the plugins could decode it.
    std::vector<support::decoder_in_use> in_use;
    support::decode_availability available;
    if (plugins_ != nullptr && port_.has_value())
    {
        if (const plugin_snapshot_ptr snapshot = plugins_->snapshot())
        {
            in_use = support::decoders_reading(*snapshot, port_->name);
            available = support::decode_availability_of(*snapshot);
        }
    }
    // "Decode as..." is an Advanced control, as it is in the port's menu; what
    // a port is decoded with is shown in either mode.
    const bool offer = in_use.empty() && advanced_ && available.shown;
    decoding_block_->setVisible(!in_use.empty() || offer);

    // Everything that decides what the rows say, as one text: the port, the
    // offer, and each decoder with its state. Equal text means nothing to do.
    QString signature = QString::number(selected_) + QLatin1Char('\x1e') +
                        QString::number(offer) +
                        QString::number(available.enabled) +
                        QLatin1Char('\x1e') + available.reason;
    for (const support::decoder_in_use& each : in_use)
        signature += QLatin1Char('\x1e') + each.plugin_id +
                     QLatin1Char('\x1f') + each.plugin_name +
                     QLatin1Char('\x1f') + each.type_name +
                     QLatin1Char('\x1f') + QString::number(each.instance) +
                     QLatin1Char('\x1f') +
                     QString::number(static_cast<int>(each.state)) +
                     QString::number(each.has_settings);
    if (signature == decoding_signature_)
        return;
    decoding_signature_ = signature;

    // Take the old rows out. A row's widget is hidden and given no parent at
    // once, so it does not show for the frame that waits for its deletion.
    while (QLayoutItem* item = decoding_rows_->takeAt(0))
    {
        if (QWidget* gone = item->widget())
        {
            gone->hide();
            gone->setParent(nullptr);
            gone->deleteLater();
        }
        delete item;
    }
    if (in_use.empty() && !offer)
        return;

    // A small quiet button with the name that a screen reader says.
    const auto make_button = [this](const QString& text,
                                    const QString& accessible_name,
                                    const QString& object_name)
    {
        auto* button = new QPushButton(text, decoding_block_);
        button->setObjectName(object_name);
        button->setAccessibleName(accessible_name);
        set_role(button, "quiet");
        button->setProperty("size", QStringLiteral("small"));
        button->setCursor(Qt::PointingHandCursor);
        polish(button);
        return button;
    };
    // A wrapped plain-text label, in the muted style for a note.
    const auto make_text = [this](const QString& text, bool muted,
                                  const QString& object_name)
    {
        auto* label = new QLabel(text, decoding_block_);
        label->setObjectName(object_name);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        label->setFont(Theme::instance().font(muted ? text_style::caption
                                                    : text_style::body));
        if (muted)
            label->setProperty("muted", true);
        return label;
    };

    // One row for each decoder that reads the port. A decoder that is not
    // running says why, and every row can be changed or stopped.
    for (const support::decoder_in_use& each : in_use)
    {
        auto* row = new QWidget(decoding_block_);
        auto* row_layout = new QVBoxLayout(row);
        row_layout->setContentsMargins(0, 0, 0, 0);
        row_layout->setSpacing(4);
        row_layout->addWidget(make_text(
            QCoreApplication::translate("PluginPart",
                                        "%1, from the plugin %2")
                .arg(each.type_name, each.plugin_name),
            false, QStringLiteral("inspectorDecodingText")));
        if (each.state != plugin_instance_state::running)
        {
            row_layout->addWidget(make_text(
                decoder_state_text(each.state), true,
                QStringLiteral("inspectorDecodingState")));
        }
        auto* buttons = new QHBoxLayout();
        buttons->setSpacing(8);
        if (each.has_settings)
        {
            QPushButton* settings =
                make_button(tr("Settings..."), tr("Decoder settings"),
                            QStringLiteral("inspectorDecodingSettings"));
            connect(settings, &QPushButton::clicked, this,
                    [this, plugin_id = each.plugin_id, type_id = each.type_id,
                     number = each.instance]
                    {
                        if (selected_ != 0)
                            Q_EMIT decoder_settings_requested(
                                selected_, plugin_id, type_id, number);
                    });
            buttons->addWidget(settings);
        }
        QPushButton* change =
            make_button(tr("Change..."), tr("Change decoder"),
                        QStringLiteral("inspectorDecodingChange"));
        connect(change, &QPushButton::clicked, this,
                [this, plugin_id = each.plugin_id, number = each.instance]
                {
                    if (selected_ != 0)
                        Q_EMIT decode_requested(selected_, plugin_id, number);
                });
        buttons->addWidget(change);
        QPushButton* stop =
            make_button(tr("Stop decoding"), tr("Stop decoding"),
                        QStringLiteral("inspectorDecodingStop"));
        connect(stop, &QPushButton::clicked, this,
                [this, plugin_id = each.plugin_id, number = each.instance]
                {
                    if (plugins_ != nullptr)
                        plugins_->remove_instance(plugin_id, number);
                });
        buttons->addWidget(stop);
        buttons->addStretch(1);
        row_layout->addLayout(buttons);
        decoding_rows_->addWidget(row);
    }
    // No decoder reads the port: say so, and offer the choice of one. The
    // button is off, with the reason as its tooltip, when no plugin can decode.
    if (in_use.empty() && offer)
    {
        decoding_rows_->addWidget(
            make_text(tr("This port's traffic is not decoded."), false,
                      QStringLiteral("inspectorDecodingText")));
        const QString label =
            QCoreApplication::translate("PortMenu", "Decode as...");
        QPushButton* start =
            make_button(label, tr("Decode as"),
                        QStringLiteral("inspectorDecodingStart"));
        start->setEnabled(available.enabled);
        start->setToolTip(available.enabled ? QString() : available.reason);
        connect(start, &QPushButton::clicked, this,
                [this]
                {
                    if (selected_ != 0)
                        Q_EMIT decode_requested(selected_, QString(), 0);
                });
        auto* row = new QWidget(decoding_block_);
        auto* buttons = new QHBoxLayout(row);
        buttons->setContentsMargins(0, 0, 0, 0);
        start->setParent(row);
        buttons->addWidget(start);
        buttons->addStretch(1);
        decoding_rows_->addWidget(row);
    }
}

void InspectorPanel::set_plugin_parts(
    const QHash<vss::endpoint_id, vss::gui::part_description>& parts)
{
    plugin_parts_ = parts;
    update_plugin_part();
}

void InspectorPanel::update_plugin_part()
{
    const auto part = plugin_parts_.constFind(selected_);
    const bool has = port_.has_value() && part != plugin_parts_.constEnd();
    plugin_block_->setVisible(has);
    if (!has)
        return;
    plugin_id_ = part->plugin_id;
    plugin_provided_->setText(part->provided_by);
    plugin_chip_->set_text(part->state_text);
    plugin_chip_->set_kind(
        part->running ? StatusChip::kind::healthy
        : part->tone == vss::gui::part_tone::danger ? StatusChip::kind::failed
        : part->tone == vss::gui::part_tone::warn   ? StatusChip::kind::waiting
                                                    : StatusChip::kind::closed);
    const bool note = part->note_shown && !part->running;
    plugin_note_->setVisible(note);
    plugin_kept_->setVisible(note);
    if (!note)
        return;
    plugin_note_->set_kind(part->tone == vss::gui::part_tone::danger
                               ? NoteBanner::kind::danger
                           : part->tone == vss::gui::part_tone::warn
                               ? NoteBanner::kind::warn
                               : NoteBanner::kind::info);
    if (plugin_note_->text() != part->note)
        plugin_note_->set_text(part->note);
    plugin_note_action_ = part->action;
    if (QPushButton* button = plugin_note_->action_button())
    {
        button->setText(part->action_text);
        button->setAccessibleName(part->action_text);
        button->setVisible(part->action != vss::gui::part_action::none);
    }
}

void InspectorPanel::update_connection_rows(const port_view& port)
{
    const bool shown = port.connection.has_value();
    for (connection_row* entry :
         {&remote_row_, &local_row_, &connected_row_, &error_row_,
          &next_try_row_, &received_row_, &sent_row_, &reconnects_row_,
          &history_row_})
    {
        entry->caption->setVisible(shown);
        entry->value->setVisible(shown);
    }
    if (!shown)
        return;
    const connection_view& connection = *port.connection;
    const bool up = connection.phase == connect_phase::connected;

    const QUrl target(connection.target);
    remote_row_.value->setText(
        target.port() > 0
            ? tr("%1, port %2").arg(target.host()).arg(target.port())
            : target.host());
    // The engine's client transport does not say which local address and
    // port it uses (capability `network_local_address`), so this says so.
    local_row_.value->setText(backend_.caps().network_local_address && up
                                  ? QString()
                                  : tr("Not reported"));
    connected_row_.value->setText(
        up ? QLocale().toString(connection.connected_at, QLocale::ShortFormat)
           : tr("Not connected"));
    error_row_.value->setText(connection.reason.isEmpty()
                                  ? tr("None")
                                  : connection_text::error_with_code(connection));
    next_try_row_.value->setText(
        connection.phase == connect_phase::retrying &&
                connection.next_try_at.isValid()
            ? QLocale().toString(connection.next_try_at.time(),
                                 QLocale::LongFormat)
            : tr("None planned"));
    // The last events with the time of each, newest last.
    QStringList lines;
    for (const connection_event& entry : connection.history)
        lines << tr("%1  %2").arg(
            QLocale().toString(entry.when.time(), QLocale::LongFormat),
            entry.text);
    history_row_.value->setText(lines.isEmpty() ? tr("None yet")
                                                : lines.join(QLatin1Char('\n')));
    // The counters run from when the connection came up, not from when the
    // port was made.
    const auto since = [](quint64 now, quint64 base)
    { return now >= base ? now - base : now; };
    if (up)
    {
        received_row_.value->setText(
            tr("%1 in %n read(s)", nullptr,
               static_cast<int>(since(port.stats.read_ops,
                                      connection.base_reads)))
                .arg(format_bytes(since(port.stats.bytes_rx,
                                        connection.base_bytes_rx))));
        sent_row_.value->setText(
            tr("%1 in %n write(s)", nullptr,
               static_cast<int>(since(port.stats.write_ops,
                                      connection.base_writes)))
                .arg(format_bytes(since(port.stats.bytes_tx,
                                        connection.base_bytes_tx))));
    }
    else
    {
        received_row_.value->setText(tr("Not connected"));
        sent_row_.value->setText(tr("Not connected"));
    }
    reconnects_row_.value->setText(QString::number(connection.reconnects));
}

void InspectorPanel::update_monitor_block()
{
    watched_ = 0;
    monitor_link_ = 0;
    vss::monitor_direction direction = vss::monitor_direction::both;
    if (port_.has_value())
    {
        for (const link_view& link : backend_.links())
        {
            if (link.shape == link_shape::monitor &&
                link.targets.contains(port_->id) && !link.sources.isEmpty())
            {
                watched_ = link.sources.front();
                monitor_link_ = link.id;
                direction = link.options.direction;
                break;
            }
        }
    }
    const auto source = watched_ != 0 ? backend_.port(watched_)
                                      : std::optional<port_view>{};
    monitor_block_->setVisible(source.has_value());
    if (!source)
        return;
    monitor_text_->setText(
        tr("This port is a monitor. It receives a copy of the traffic on %1, "
           "and what is written to it does not reach %1.")
            .arg(source->name));
    {
        const QSignalBlocker blocker(monitor_direction_);
        monitor_direction_->setCurrentIndex(std::max(
            0, monitor_direction_->findData(static_cast<int>(direction))));
    }
    monitor_direction_hint_->setText(monitor_direction_description(direction));
    monitor_direction_->setAccessibleDescription(
        monitor_direction_description(direction));
    monitor_open_->setText(tr("Open %1 in the Monitor").arg(source->name));
    monitor_open_->setAccessibleName(
        tr("Open %1 in the Monitor").arg(source->name));
}

QString InspectorPanel::fixture_feed_note(const port_view& port) const
{
    // A fixture plays the device.  Its RX is what the device sent; its TX is
    // what Studio wrote to it, which only a link or a program puts there.
    if (port.kind != vss::endpoint_kind::mock || port.stats.bytes_tx == 0)
        return {};
    QStringList names;
    for (const link_view& link : backend_.links())
    {
        if (link.shape == link_shape::monitor)
            continue;
        if (!link.sources.contains(port.id) && !link.targets.contains(port.id))
            continue;
        for (const auto& members : {link.sources, link.targets})
        {
            for (const vss::endpoint_id id : members)
            {
                const auto other = backend_.port(id);
                if (id != port.id && other && !names.contains(other->name))
                    names.push_back(other->name);
            }
        }
    }
    const QString intro =
        tr("The TX count is what Studio wrote to this fixture. The fixture "
           "did not send it.");
    if (names.isEmpty())
    {
        return intro + QLatin1Char(' ') +
               tr("No link ends here, so a program or a plugin wrote it.");
    }
    return intro + QLatin1Char(' ') +
           tr("It came over a link from %1.")
               .arg(names.join(QStringLiteral(", ")));
}

void InspectorPanel::update_content()
{
    const bool has_port = port_.has_value();
    empty_->setVisible(!has_port);
    scroll_->setVisible(has_port);
    if (!has_port)
        return;

    refreshing_ = true;
    const port_view& port = *port_;
    name_->setText(port.name);
    update_plugin_part();
    update_monitor_block();
    update_decoding();
    state_->set_kind(chip_kind(PortModel::state_kind(port)));
    state_->set_text(PortModel::state_text(port));
    if (port.waiting_for_device)
        state_->setToolTip(connection_text::device_wait());
    else
        state_->setToolTip(port.state == vss::endpoint_state::failed
                               ? tr("The engine reported a failure.")
                               : QString());
    path_->setText(port.path);
    copy_->set_copy_text(port.path, tr("path"));
    QString traffic = tr("RX %1, TX %2")
                          .arg(format_bytes(port.stats.bytes_rx),
                               format_bytes(port.stats.bytes_tx));
    // Breaks are shown beside the bytes once there has been one.
    if (port.stats.breaks_rx != 0 || port.stats.breaks_tx != 0)
        traffic += tr(", breaks: %1 in, %2 out")
                       .arg(QString::number(port.stats.breaks_rx),
                            QString::number(port.stats.breaks_tx));
    // Framing, parity and overrun faults are counted here; the Log says which.
    if (port.stats.errors != 0)
        traffic += tr(", errors: %1").arg(QString::number(port.stats.errors));
    traffic_->setText(traffic);
    traffic_->setToolTip(tr("Bytes received and sent in total. The status "
                            "bar shows the current rate."));
    update_connection_rows(port);
    {
        const bool can = port.can_stop && backend_.caps().port_stop;
        run_caption_->setVisible(can);
        run_row_->setVisible(can);
        run_button_->setVisible(can);
        const QString label = port.stopped ? tr("Start") : tr("Stop");
        run_button_->setText(label);
        run_button_->setAccessibleName(
            port.stopped ? tr("Start %1").arg(port.name)
                         : tr("Stop %1").arg(port.name));
        // A stopped port has only Start; any other can be paused or resumed.
        pause_button_->setVisible(backend_.caps().port_pause && !port.stopped);
        pause_button_->setText(port.paused ? tr("Resume") : tr("Pause"));
        pause_button_->setAccessibleName(
            port.paused ? tr("Resume %1").arg(port.name)
                        : tr("Pause %1").arg(port.name));
    }
    serial_row_->setVisible(advanced_ &&
                            port.kind == vss::endpoint_kind::physical);
    serial_label_->setText(serial_description());

    const bool waiting = port.open && port.peer == peer_state::not_open;
    QString note =
        waiting ? tr("No program has opened %1 yet. The program has to open "
                     "exactly %1; a different port will not receive anything.")
                      .arg(port.path)
                : QString();
    const QString status = PortModel::status_text(port);
    if (!status.isEmpty())
        note = note.isEmpty() ? status : note + QStringLiteral(" ") + status;
    if (const auto counts = backend_.port_script_stats(port.id))
    {
        const QString script =
            tr("A script answers on this port. Requests matched: %1. Replies "
               "sent: %2. Poll steps sent: %3.")
                .arg(QString::number(counts->matches),
                     QString::number(counts->replies),
                     QString::number(counts->polls));
        note = note.isEmpty() ? script : note + QStringLiteral(" ") + script;
    }
    if (const QString feed = fixture_feed_note(port); !feed.isEmpty())
        note = note.isEmpty() ? feed : note + QStringLiteral(" ") + feed;
    help_text_->setVisible(!note.isEmpty());
    help_text_->setText(note);
    help_link_->setText(
        tr("<a href=\"troubleshoot\">Why is nothing arriving?</a>"));

    // A driver port has a COM number that can be changed, and in Advanced a
    // program that has it open can be made to let go.
    const capabilities caps = backend_.caps();
    const bool numbered = port.driver_port && port.com_number != 0;
    com_caption_->setVisible(numbered);
    com_row_->setVisible(numbered);
    com_value_->setText(QStringLiteral("COM%1").arg(port.com_number));
    com_change_->setEnabled(caps.com_numbers);
    com_change_->setToolTip(
        caps.com_numbers ? QString() : tr("Not available in this build"));
    release_->setVisible(advanced_ && port.driver_port &&
                         port.peer == peer_state::open);
    release_->setEnabled(caps.release_port);
    release_->setToolTip(caps.release_port ? QString()
                                           : tr("Not available in this build"));

    simple_lines_->setVisible(!advanced_);
    advanced_lines_->setVisible(advanced_);
    advanced_link_->setVisible(advanced_);

    if (fixture_panel_ != nullptr)
    {
        // The behaviours are an Advanced control of a mock fixture.
        const bool fixture = advanced_ && port.kind == vss::endpoint_kind::mock;
        fixture_panel_->set_port(fixture ? port.id : 0);
        fixture_panel_->setVisible(fixture);
    }

    update_lines();
    const bool can_drive = port.supports_control_lines;
    dtr_->setEnabled(can_drive);
    rts_->setEnabled(can_drive);
    break_->setEnabled(can_drive);
    const QString tooltip =
        can_drive ? QString() : tr("This port does not support control lines.");
    dtr_->setToolTip(tooltip);
    rts_->setToolTip(tooltip);
    break_->setToolTip(tooltip);

    if (advanced_)
    {
        const QSignalBlocker dtr_blocker(dtr_);
        const QSignalBlocker rts_blocker(rts_);
        dtr_->setChecked(port.lines.dtr());
        rts_->setChecked(port.lines.rts());
    }
    refreshing_ = false;
}

void InspectorPanel::update_lines()
{
    if (!port_)
        return;
    const port_view& port = *port_;
    const std::array<vss::control_line, 6> lines = {
        vss::control_line::dtr, vss::control_line::rts, vss::control_line::cts,
        vss::control_line::dsr, vss::control_line::dcd, vss::control_line::ri};
    for (int index = 0; index < static_cast<int>(line_chips_.size()); ++index)
    {
        const auto line = lines[static_cast<std::size_t>(index)];
        const bool on = port.lines.test(line);
        StatusChip* chip = line_chips_[static_cast<std::size_t>(index)];
        chip->set_text(on ? tr("%1 on").arg(line_name(line))
                          : tr("%1 off").arg(line_name(line)));
        chip->set_kind(on ? StatusChip::kind::healthy
                          : StatusChip::kind::closed);
    }

    const std::array<vss::control_line, 4> inputs = {
        vss::control_line::cts, vss::control_line::dsr, vss::control_line::dcd,
        vss::control_line::ri};
    for (int index = 0; index < static_cast<int>(input_chips_.size()); ++index)
    {
        const auto line = inputs[static_cast<std::size_t>(index)];
        const bool on = port.lines.test(line);
        StatusChip* chip = input_chips_[static_cast<std::size_t>(index)];
        chip->set_text(on ? tr("%1 on").arg(line_name(line))
                          : tr("%1 off").arg(line_name(line)));
        chip->set_kind(on ? StatusChip::kind::healthy
                          : StatusChip::kind::closed);
    }
}

void InspectorPanel::set_line(vss::control_line line, bool state)
{
    if (selected_ == 0)
        return;
    const auto result = backend_.set_line(selected_, line, state);
    if (!result)
        Q_EMIT error_message(error_text(result.error()));
}

QString InspectorPanel::serial_description() const
{
    if (!port_ || port_->kind != vss::endpoint_kind::physical)
        return {};
    return tr("%1, %2").arg(
        QString::fromStdString(vss::to_label(port_->serial)),
        flow_text(port_->serial.flow_control));
}

} // namespace vss::gui
