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
#include "panes/traffic_strip.hpp"
#include "support/plugin_parts.hpp"
#include "support/plugin_text.hpp"
#include "support/plugin_widgets.hpp"
#include "theme/theme.hpp"
#include "widgets/chips.hpp"
#include "widgets/controls.hpp"
#include "widgets/monitor_direction.hpp"
#include "widgets/notes.hpp"
#include "widgets/section.hpp"

#include <vss/core/serial_settings.hpp>

#include <QComboBox>
#include <QCoreApplication>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <array>

namespace vss::gui
{
namespace
{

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

/// Which kind of link it is, in one or two words.
QString link_text(link_shape shape)
{
    switch (shape)
    {
    case link_shape::two_way:
        return QObject::tr("Two-way");
    case link_shape::split:
        return QObject::tr("Split");
    case link_shape::join:
        return QObject::tr("Join");
    case link_shape::one_way:
        return QObject::tr("One-way");
    case link_shape::monitor:
        return QObject::tr("Monitor");
    case link_shape::bus:
        return QObject::tr("Bus");
    }
    return {};
}

/// Takes everything out of a layout. A widget is hidden and moved to `holder`,
/// which is never shown, at once, so it does not show for the frame that waits
/// for its deletion. The holder deletes it when no such frame comes.
void clear_rows(QLayout* rows, QWidget* holder)
{
    while (QLayoutItem* item = rows->takeAt(0))
    {
        if (QWidget* gone = item->widget())
        {
            gone->hide();
            gone->setParent(holder);
            gone->deleteLater();
        }
        delete item;
    }
}

/// The name and the owner of the widget with the focus under `parent`, so
/// that the focus can go to the same control when its row is made again.
QStringList focused_control(const QWidget* parent)
{
    const QWidget* focus = parent->window()->focusWidget();
    if (focus == nullptr || !parent->isAncestorOf(focus))
        return {};
    return {focus->objectName(), focus->property("rowKey").toString()};
}

void focus_again(QWidget* parent, const QStringList& control)
{
    if (control.isEmpty())
        return;
    for (QWidget* each : parent->findChildren<QWidget*>(control.at(0)))
    {
        if (each->property("rowKey").toString() == control.at(1))
        {
            each->setFocus(Qt::OtherFocusReason);
            return;
        }
    }
}

/// A small grey button with the name that a screen reader says.
QPushButton* row_button(const QString& text, const QString& accessible_name,
                        const char* object_name, const QString& key,
                        QWidget* parent)
{
    auto* button = new QPushButton(text, parent);
    button->setObjectName(QString::fromLatin1(object_name));
    button->setAccessibleName(accessible_name);
    button->setProperty("rowKey", key);
    button->setProperty("compact", true);
    button->setCursor(Qt::PointingHandCursor);
    polish(button);
    return button;
}

/// The same as text in the colour of a link, for a value that leads somewhere.
QPushButton* row_link(const QString& text, const QString& accessible_name,
                      const char* object_name, const QString& key,
                      QWidget* parent)
{
    QPushButton* button =
        row_button(text, accessible_name, object_name, key, parent);
    button->setProperty("compact", false);
    button->setProperty("link", true);
    polish(button);
    return button;
}

/// How long something lasted, in its two largest units.
QString duration_text(qint64 seconds)
{
    seconds = std::max<qint64>(0, seconds);
    if (seconds < 60)
        return QObject::tr("%1 s").arg(seconds);
    const qint64 minutes = seconds / 60;
    if (minutes < 60)
        return QObject::tr("%1 min").arg(minutes);
    const qint64 hours = minutes / 60;
    if (hours < 48)
        return QObject::tr("%1 h %2 min").arg(hours).arg(minutes % 60);
    return QObject::tr("%1 d %2 h").arg(hours / 24).arg(hours % 24);
}

/// The time of day to the second, without the time zone.
QString clock_text(const QDateTime& when)
{
    return when.toLocalTime().time().toString(QStringLiteral("HH:mm:ss"));
}

/// "08:09 today", or the date and the time.
QString moment_text(const QDateTime& when)
{
    const QLocale locale;
    return when.date() == QDate::currentDate()
               ? QObject::tr("%1 today")
                     .arg(locale.toString(when.time(), QLocale::ShortFormat))
               : locale.toString(when, QLocale::ShortFormat);
}

/// A wrapped plain-text label, in the muted style for a note.
QLabel* row_text(const QString& text, bool muted, const char* object_name,
                 QWidget* parent)
{
    auto* label = new QLabel(text, parent);
    label->setObjectName(QString::fromLatin1(object_name));
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setFont(
        Theme::instance().font(muted ? text_style::caption : text_style::body));
    if (muted)
        label->setProperty("muted", true);
    return label;
}

/// The states of some control lines in one line: "DTR on, RTS off".
QString lines_text(const port_view& port,
                   std::initializer_list<vss::control_line> lines)
{
    QStringList out;
    for (const vss::control_line line : lines)
        out << (port.lines.test(line) ? QObject::tr("%1 on")
                                      : QObject::tr("%1 off"))
                   .arg(line_name(line));
    return out.join(QStringLiteral(", "));
}

constexpr const char* kSectionOpen = "ui/inspector/";

} // namespace

InspectorPanel::fact InspectorPanel::add_fact(QBoxLayout* rows,
                                              const QString& name,
                                              const char* object_name)
{
    fact made;
    made.row = new QWidget(rows->parentWidget());
    auto* layout = new QHBoxLayout(made.row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(12);
    made.caption = new QLabel(name, made.row);
    made.caption->setFont(Theme::instance().font(text_style::body));
    made.caption->setProperty("muted", true);
    polish(made.caption);
    layout->addWidget(made.caption, 0, Qt::AlignTop);
    made.value = new QLabel(made.row);
    made.value->setObjectName(QString::fromLatin1(object_name));
    made.value->setTextFormat(Qt::PlainText);
    made.value->setAccessibleName(name);
    made.value->setFont(Theme::instance().font(text_style::body));
    made.value->setWordWrap(true);
    made.value->setAlignment(Qt::AlignTrailing | Qt::AlignTop);
    made.value->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(made.value, 1);
    rows->addWidget(made.row);
    return made;
}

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
    connect(&backend_, &StudioBackend::links_changed, this,
            [this] { update_links(); });
    // The rates are read once a second, while the pane can be seen.
    sample_timer_ = new QTimer(this);
    sample_timer_->setInterval(1000);
    connect(sample_timer_, &QTimer::timeout, this, [this] { sample(); });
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

    // Everything below goes into the scrolled content, top to bottom: what the
    // port is and its state, what is wrong with it, its traffic, and then one
    // section for each thing that can be done with it.
    auto* page = new QVBoxLayout(content_);
    page->setContentsMargins(0, 0, 0, 10);
    page->setSpacing(0);
    auto* layout = new QVBoxLayout();
    layout->setContentsMargins(Section::kSide, 14, Section::kSide, 12);
    layout->setSpacing(10);
    page->addLayout(layout);
    build_header(layout);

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
    plugin_show_->setProperty("compact", true);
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
    plugin_bus_note_ =
        new NoteBanner(NoteBanner::kind::warn, {}, plugin_block_);
    plugin_bus_note_->setObjectName(QStringLiteral("inspectorPluginBusNote"));
    plugin_bus_note_->hide();
    plugin_layout->addWidget(plugin_bus_note_);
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
    monitor_open_->setProperty("compact", true);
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

    // A note about the port and the way to the troubleshooter.
    help_text_ = new QLabel(content_);
    help_text_->setObjectName(QStringLiteral("inspectorNote"));
    help_text_->setFont(Theme::instance().font(text_style::body));
    help_text_->setWordWrap(true);
    layout->addWidget(help_text_);
    help_link_ = new QLabel(
        tr("<a href=\"troubleshoot\">Why is nothing arriving?</a>"), content_);
    help_link_->setObjectName(QStringLiteral("inspectorNothingArrives"));
    help_link_->setTextFormat(Qt::RichText);
    help_link_->setFont(Theme::instance().font(text_style::body));
    connect(help_link_, &QLabel::linkActivated, this,
            [this](const QString&) { Q_EMIT troubleshoot_requested(); });
    layout->addWidget(help_link_);

    // The traffic, between two lines.
    traffic_line_ = new QFrame(content_);
    traffic_line_->setProperty("divider", true);
    traffic_line_->setFixedHeight(1);
    polish(traffic_line_);
    page->addWidget(traffic_line_);
    traffic_box_ = new QWidget(content_);
    auto* traffic = new QVBoxLayout(traffic_box_);
    traffic->setContentsMargins(Section::kSide, 12, Section::kSide, 12);
    traffic->setSpacing(6);
    traffic_strip_ = new TrafficStrip(content_);
    traffic->addWidget(traffic_strip_);
    // The totals are in the tool tip of the graph, and here once there is more
    // to say than bytes: breaks and errors.
    traffic_ = new QLabel(content_);
    traffic_->setObjectName(QStringLiteral("inspectorTotals"));
    keep_left_to_right(traffic_);
    traffic_->setFont(Theme::instance().font(text_style::caption));
    traffic_->setProperty("muted", true);
    traffic_->setWordWrap(true);
    traffic->addWidget(traffic_);
    delay_ = new QLabel(content_);
    delay_->setObjectName(QStringLiteral("inspectorDelay"));
    delay_->setFont(Theme::instance().font(text_style::caption));
    delay_->setProperty("muted", true);
    delay_->setWordWrap(true);
    delay_->setToolTip(
        tr("The longest time in the last minute that data for this port "
           "waited inside Studio. It is long when other programs keep this "
           "computer busy. The time on the wire, in the network and in the "
           "device is not in it, nor a delay that you set on a link."));
    traffic->addWidget(delay_);
    page->addWidget(traffic_box_);

    // A link keeps the colour it was laid out with, so it is laid out again
    // when the theme changes.
    connect(&Theme::instance(), &Theme::theme_changed, this,
            [this]
            {
                for (QLabel* link : {help_link_, advanced_link_})
                {
                    const QString words = link->text();
                    link->clear();
                    link->setText(words);
                }
            });

    build_sections(page);
    page->addStretch(1);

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

void InspectorPanel::build_header(QVBoxLayout* layout)
{
    auto* title = new QHBoxLayout();
    title->setSpacing(8);
    name_ = new QLabel(content_);
    name_->setObjectName(QStringLiteral("inspectorName"));
    name_->setFont(semibold(Theme::instance().font(text_style::bodyLarge)));
    name_->setWordWrap(true);
    title->addWidget(name_, 1);
    state_ = new StatusChip(content_);
    // The same size as the chip in the Ports table.
    state_->set_small(true);
    state_->setObjectName(QStringLiteral("inspectorStateChip"));
    title->addWidget(state_, 0, Qt::AlignTop);
    layout->addLayout(title);

    // The path can be selected with the mouse or copied with its own button.
    path_row_ = new QWidget(content_);
    auto* path_layout = new QHBoxLayout(path_row_);
    path_layout->setContentsMargins(0, 0, 0, 0);
    path_layout->setSpacing(6);
    path_ = new QLabel(path_row_);
    path_->setObjectName(QStringLiteral("inspectorPath"));
    path_->setAccessibleName(tr("Path"));
    path_->setFont(Theme::instance().font(text_style::data));
    keep_left_to_right(path_);
    path_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    path_->setWordWrap(true);
    copy_ = new CopyButton(path_row_);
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
    layout->addWidget(path_row_);

    // What can be done with the port itself. Stop or Start is for a port made
    // from an address: its links stay, and while it is stopped nothing tries
    // to open it. "More" is the menu of the port.
    auto* actions = new support::FlowLayout(nullptr, 8, 6);
    const auto add_action = [&](const QString& text, const char* object_name)
    {
        auto* button = new QPushButton(text, content_);
        button->setObjectName(QString::fromLatin1(object_name));
        button->setProperty("compact", true);
        polish(button);
        actions->addWidget(button);
        return button;
    };
    pause_button_ = add_action(tr("Pause"), "inspectorPauseButton");
    connect(pause_button_, &QPushButton::clicked, this,
            [this]
            {
                if (selected_ != 0 && port_)
                    Q_EMIT pause_requested(selected_, !port_->paused);
            });
    run_button_ = add_action(tr("Stop"), "inspectorRunButton");
    connect(run_button_, &QPushButton::clicked, this,
            [this]
            {
                if (selected_ != 0 && port_)
                    Q_EMIT run_requested(selected_, port_->stopped);
            });
    send_button_ = add_action(tr("Send..."), "inspectorSend");
    connect(send_button_, &QPushButton::clicked, this,
            [this]
            {
                if (selected_ != 0)
                    Q_EMIT send_requested(selected_);
            });
    com_change_ = add_action(tr("Change number..."), "inspectorComChange");
    com_change_->setAccessibleName(tr("Change COM number"));
    connect(com_change_, &QPushButton::clicked, this,
            [this]
            {
                if (selected_ != 0)
                    Q_EMIT com_number_requested(selected_);
            });
    // Releasing is not done here: the request is emitted for whoever
    // handles release_port_requested to carry out.
    release_ = add_action(tr("Release..."), "inspectorRelease");
    release_->setAccessibleName(tr("Release port"));
    connect(release_, &QPushButton::clicked, this,
            [this]
            {
                if (selected_ != 0)
                    Q_EMIT release_port_requested(selected_);
            });
    more_ = add_action(tr("More"), "inspectorMore");
    more_->setAccessibleDescription(tr("Opens the menu of the port."));
    connect(more_, &QPushButton::clicked, this,
            [this]
            {
                if (selected_ != 0)
                    Q_EMIT menu_requested(selected_, more_->mapToGlobal(QPoint(
                                                         0, more_->height())));
            });
    layout->addLayout(actions);
    pause_button_->hide();
    run_button_->hide();
    release_->hide();
    com_change_->hide();

    problem_ = new NoteBanner(content_);
    problem_->setObjectName(QStringLiteral("inspectorProblem"));
    problem_->set_text_format(Qt::PlainText);
    problem_->set_title(QString());
    problem_->set_action(tr("Find the cause"),
                         [this] { Q_EMIT troubleshoot_requested(); });
    try_now_ =
        problem_->add_primary_action(tr("Try now"),
                                     [this]
                                     {
                                         if (selected_ != 0)
                                             Q_EMIT retry_requested(selected_);
                                     });
    try_now_->setObjectName(QStringLiteral("inspectorTryNow"));
    problem_->hide();
    layout->addWidget(problem_);
}

Section* InspectorPanel::add_section(const char* id, const QString& title,
                                     bool open)
{
    const QString name = QString::fromLatin1(id);
    auto* section = new Section(name, title, content_);
    const QString key = QString::fromLatin1(kSectionOpen) + name;
    section->set_expanded(QSettings().value(key, open).toBool());
    connect(section, &Section::expanded_changed, this,
            [key](bool expanded) { QSettings().setValue(key, expanded); });
    content_layout_->addWidget(section);
    return section;
}

void InspectorPanel::build_sections(QVBoxLayout* layout)
{
    // The sections stand close together; the line of each keeps them apart.
    auto* holder = new QWidget(content_);
    auto* column = new QVBoxLayout(holder);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    layout->addWidget(holder);
    content_layout_ = column;

    // "Decoding": which decoder of which plugin reads this port, how to change
    // it and how to stop it. The rows are made in update_decoding.
    decoding_section_ = add_section("decoding", tr("Decoding"), true);
    decoding_section_->setObjectName(QStringLiteral("inspectorDecoding"));
    decoding_section_->hide();
    analyse_section_ = add_section("analyse", tr("Analyse"), true);
    analyse_section_->setObjectName(QStringLiteral("inspectorAnalyse"));
    analyse_section_->hide();

    connection_section_ = add_section("connection", tr("Connection"), true);
    connection_section_->setObjectName(QStringLiteral("inspectorConnection"));
    // Shown only for a network client. What is said depends on whether it is
    // connected; see update_connection_rows.
    QVBoxLayout* const connection = connection_section_->body_layout();
    const auto add_connection_row = [&](fact& entry, const QString& name)
    { entry = add_fact(connection, name, "inspectorConnectionValue"); };
    add_connection_row(connected_row_, tr("Connected"));
    add_connection_row(up_for_row_, tr("Was up for"));
    add_connection_row(tries_row_, tr("Tries since"));
    add_connection_row(reconnects_row_, tr("Reconnects"));
    add_connection_row(error_row_, tr("Last error"));
    for (fact& each : event_rows_)
    {
        add_connection_row(each, QString());
        each.caption->setObjectName(QStringLiteral("inspectorConnectionTime"));
    }

    // The program that has the port open, and what it set.
    program_section_ = add_section("program", tr("Program"), false);
    program_section_->setObjectName(QStringLiteral("inspectorProgram"));
    program_speed_ = add_fact(program_section_->body_layout(),
                              tr("Speed it set"), "inspectorProgramSpeed");

    // The serial settings are for physical ports in Advanced.
    port_section_ = add_section("port", tr("Port settings"), false);
    port_section_->setObjectName(QStringLiteral("inspectorPort"));
    serial_row_ =
        add_fact(port_section_->body_layout(), tr("Serial"), "inspectorSerial");

    links_section_ = add_section("links", tr("Links"), false);
    links_section_->setObjectName(QStringLiteral("inspectorLinks"));

    lines_section_ = add_section("lines", tr("Control lines"), false);
    lines_section_->setObjectName(QStringLiteral("inspectorLines"));
    QVBoxLayout* const lines = lines_section_->body_layout();
    lines_out_ = add_fact(lines, tr("Out"), "inspectorLinesOut");
    lines_in_ = add_fact(lines, tr("In"), "inspectorLinesIn");
    lines_none_ = add_fact(lines, tr("Lines"), "inspectorLinesNone");

    // Advanced mode can set the output lines and send a break.
    advanced_lines_ = new QWidget(lines_section_->body());
    auto* switch_row = new support::FlowLayout(nullptr, 16, 6);
    advanced_lines_->setLayout(switch_row);
    dtr_ = new Switch(tr("DTR"), advanced_lines_);
    rts_ = new Switch(tr("RTS"), advanced_lines_);
    break_ = new QPushButton(tr("Break"), advanced_lines_);
    break_->setProperty("compact", true);
    polish(break_);
    switch_row->addWidget(dtr_);
    switch_row->addWidget(rts_);
    switch_row->addWidget(break_);
    lines->addWidget(advanced_lines_);

    // The link only emits a request for the owner of the panel to act on.
    advanced_link_ =
        new QLabel(tr("<a href=\"faults\">Open line matrix and faults</a>"),
                   lines_section_->body());
    advanced_link_->setTextFormat(Qt::RichText);
    advanced_link_->setFont(Theme::instance().font(text_style::body));
    connect(advanced_link_, &QLabel::linkActivated, this,
            [this](const QString&) { Q_EMIT advanced_tools_requested(); });
    lines->addWidget(advanced_link_);

    // The fixture behaviours go into this one; see set_behaviours.
    simulate_section_ = add_section("simulate", tr("Simulate"), true);
    simulate_section_->setObjectName(QStringLiteral("inspectorSimulate"));
    simulate_section_->hide();
    record_section_ = add_section("record", tr("Record and replay"), false);
    record_section_->setObjectName(QStringLiteral("inspectorRecord"));
    record_section_->hide();
}

void InspectorPanel::set_advanced(bool advanced)
{
    if (advanced_ == advanced)
        return;
    advanced_ = advanced;
    update_content();
}

void InspectorPanel::set_behaviours(FixtureBehaviours* behaviours)
{
    if (behaviours == nullptr || fixture_panel_ != nullptr)
        return;
    fixture_panel_ = new FixturePanel(*behaviours, simulate_section_->body());
    simulate_section_->body_layout()->addWidget(fixture_panel_);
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
                [this] { update_plugin_sections(); });
        connect(plugins_, &QObject::destroyed, this,
                [this]
                {
                    plugins_ = nullptr;
                    update_plugin_sections();
                });
    }
    update_plugin_sections();
}

QWidget* InspectorPanel::decoding_block() const noexcept
{
    return decoding_section_;
}

void InspectorPanel::update_plugin_sections()
{
    const plugin_snapshot_ptr snapshot =
        plugins_ != nullptr && port_ ? plugins_->snapshot() : nullptr;
    update_decoding(snapshot.get());
    update_analyse(snapshot.get());
    update_record(snapshot.get());
}

void InspectorPanel::add_panel_entries(
    QVBoxLayout* rows, QWidget* parent,
    const std::vector<panel_menu_entry>& entries)
{
    for (const panel_menu_entry& entry : entries)
    {
        QPushButton* button = row_button(
            entry.label, entry.label, "inspectorPanelEntry",
            entry.plugin_id + entry.panel_id + entry.action_id, parent);
        button->setToolTip(
            QCoreApplication::translate("PortMenu", "From the plugin %1")
                .arg(entry.plugin_name));
        connect(button, &QPushButton::clicked, this,
                [this, entry]
                {
                    if (selected_ != 0)
                        Q_EMIT panel_entry_chosen(selected_, entry);
                });
        rows->addWidget(button, 0, Qt::AlignLeading);
    }
}

// What the port is decoded by: how many messages and problems were found, the
// last message, and the buttons to change or stop it, or "Decode as..." when
// nothing reads it. The rows are made again only when the decoders change,
// because the plugin snapshot arrives often and that would take the focus from
// a button; the numbers in them are updated in place.
void InspectorPanel::update_decoding(const plugin_snapshot* snapshot)
{
    // What the port is decoded by, and whether the plugins could decode it.
    std::vector<support::decoder_in_use> in_use;
    support::decode_availability available;
    std::vector<panel_menu_entry> entries;
    if (snapshot != nullptr && port_)
    {
        in_use = support::decoders_reading(*snapshot, port_->name);
        available = support::decode_availability_of(*snapshot);
        if (advanced_ && !in_use.empty())
        {
            for (support::place_panel_entry& each :
                 support::panel_entries_for(*snapshot, false, port_->name))
            {
                if (each.theme == plugin_theme::decode)
                    entries.push_back(std::move(each.entry));
            }
        }
    }
    // "Decode as..." is an Advanced control, as it is in the port's menu; what
    // a port is decoded with is shown in either mode.
    const bool offer = in_use.empty() && advanced_ && available.shown;
    decoding_section_->setVisible(!in_use.empty() || offer);

    // Everything that decides which rows there are, as one text: the port, the
    // offer, and each decoder with its state. Equal text means nothing to do.
    QString signature =
        QString::number(selected_) + QLatin1Char('\x1e') +
        QString::number(offer) + QString::number(available.enabled) +
        QString::number(lost_) + QLatin1Char('\x1e') + available.reason;
    for (const support::decoder_in_use& each : in_use)
    {
        signature += QLatin1Char('\x1e') + each.plugin_id +
                     QLatin1Char('\x1f') + each.plugin_name +
                     QLatin1Char('\x1f') + each.type_name +
                     QLatin1Char('\x1f') + QString::number(each.instance) +
                     QLatin1Char('\x1f') +
                     QString::number(static_cast<int>(each.state)) +
                     QString::number(each.has_settings);
    }
    for (const panel_menu_entry& each : entries)
        signature += QLatin1Char('\x1e') + each.plugin_id + each.panel_id +
                     each.action_id + each.label;
    if (signature == decoding_signature_)
        return;
    decoding_signature_ = signature;
    found_rows_.clear();

    QWidget* const body = decoding_section_->body();
    QVBoxLayout* const rows = decoding_section_->body_layout();
    const QStringList focused = focused_control(body);
    clear_rows(rows, &removed_rows_);
    for (const support::decoder_in_use& each : in_use)
        add_decoder_rows(each, in_use.size() > 1);
    add_panel_entries(rows, body, entries);
    // No decoder reads the port: say what it would do, and offer the choice of
    // one. The button is off, with the reason as its tooltip, when no plugin
    // can decode.
    if (offer)
    {
        rows->addWidget(
            row_text(tr("Show the traffic as messages of a protocol."), false,
                     "inspectorDecodingText", body));
        const QString label =
            QCoreApplication::translate("PortMenu", "Decode as...");
        QPushButton* start = row_button(label, tr("Decode as"),
                                        "inspectorDecodingStart", {}, body);
        start->setEnabled(available.enabled);
        start->setToolTip(available.enabled ? QString() : available.reason);
        connect(start, &QPushButton::clicked, this,
                [this]
                {
                    if (selected_ != 0)
                        Q_EMIT decode_requested(selected_, QString(), 0);
                });
        rows->addWidget(start, 0, Qt::AlignLeading);
    }
    update_found();
    focus_again(body, focused);
}

// The rows of one decoder that reads the port, and its buttons.
void InspectorPanel::add_decoder_rows(const support::decoder_in_use& decoder,
                                      bool several)
{
    QWidget* const body = decoding_section_->body();
    QVBoxLayout* const rows = decoding_section_->body_layout();
    const QString key = decoder.plugin_id + QString::number(decoder.instance);
    const bool running = decoder.state == plugin_instance_state::running;

    found_row found;
    found.plugin_id = decoder.plugin_id;
    found.instance = decoder.instance;
    found.name = running ? decoder.type_name
                         : tr("%1: %2").arg(decoder.type_name,
                                            decoder_state_text(decoder.state));
    // The line of the section names the only decoder. The row does when there
    // are more, or when there is something to say about it.
    const fact protocol =
        add_fact(rows, tr("Protocol"), "inspectorDecodingText");
    protocol.value->setText(decoder.type_name);
    protocol.row->setToolTip(
        QCoreApplication::translate("PluginPart", "%1, from the plugin %2")
            .arg(decoder.type_name, decoder.plugin_name));
    protocol.row->setVisible(several || !running || lost_);
    if (!running)
    {
        add_fact(rows, tr("State"), "inspectorDecodingState")
            .value->setText(decoder_state_text(decoder.state));
    }
    else
    {
        found.messages = add_fact(rows, tr("Messages"), "inspectorMessages");
        // The number of problems leads to them.
        found.problems = add_fact(rows, tr("Problems"), "inspectorProblems");
        found.show = row_link(QString(), tr("Show the problems"),
                              "inspectorShowProblems", key, found.problems.row);
        connect(found.show, &QPushButton::clicked, this,
                [this]
                {
                    if (selected_ != 0)
                        Q_EMIT problems_requested(selected_);
                });
        static_cast<QHBoxLayout*>(found.problems.row->layout())
            ->addWidget(found.show, 0, Qt::AlignTrailing);
        found.problems.row->layout()->setAlignment(found.problems.caption,
                                                   Qt::AlignVCenter);
        found.last = add_fact(rows, tr("Last message"), "inspectorLastMessage");
    }

    auto* buttons_box = new QWidget(body);
    auto* buttons = new support::FlowLayout(nullptr, 8, 6);
    buttons_box->setLayout(buttons);
    if (decoder.has_settings)
    {
        QPushButton* settings =
            row_button(tr("Settings..."), tr("Decoder settings"),
                       "inspectorDecodingSettings", key, buttons_box);
        connect(settings, &QPushButton::clicked, this,
                [this, plugin_id = decoder.plugin_id, type_id = decoder.type_id,
                 number = decoder.instance]
                {
                    if (selected_ != 0)
                        Q_EMIT decoder_settings_requested(selected_, plugin_id,
                                                          type_id, number);
                });
        buttons->addWidget(settings);
    }
    QPushButton* change =
        row_button(tr("Change..."), tr("Change decoder"),
                   "inspectorDecodingChange", key, buttons_box);
    connect(change, &QPushButton::clicked, this,
            [this, plugin_id = decoder.plugin_id, number = decoder.instance]
            {
                if (selected_ != 0)
                    Q_EMIT decode_requested(selected_, plugin_id, number);
            });
    buttons->addWidget(change);
    QPushButton* stop = row_button(tr("Stop decoding"), tr("Stop decoding"),
                                   "inspectorDecodingStop", key, buttons_box);
    connect(stop, &QPushButton::clicked, this,
            [this, plugin_id = decoder.plugin_id, number = decoder.instance]
            {
                if (plugins_ != nullptr)
                    plugins_->remove_instance(plugin_id, number);
            });
    buttons->addWidget(stop);
    rows->addWidget(buttons_box);
    found_rows_.push_back(std::move(found));
}

// What the decoders found so far. It is read once a second from their stores.
void InspectorPanel::update_found()
{
    if (!port_ || plugins_ == nullptr)
        return;
    const QLocale locale;
    QStringList names;
    quint64 problems = 0;
    for (found_row& each : found_rows_)
    {
        names << each.name;
        if (each.messages.value == nullptr)
            continue;
        const plugin_found_ptr found =
            plugins_->found(each.plugin_id, each.instance);
        const quint64 messages = found ? found->messages : 0;
        const quint64 wrong = found ? found->problems : 0;
        problems += wrong;
        each.messages.value->setText(locale.toString(messages));
        each.problems.value->setText(tr("None"));
        each.problems.value->setVisible(wrong == 0);
        each.show->setVisible(wrong != 0);
        each.show->setText(tr("%1, show them").arg(locale.toString(wrong)));
        if (messages != each.seen)
        {
            each.seen = messages;
            each.since.start();
        }
        QString last;
        if (found)
        {
            const auto newest = std::find_if(
                found->rows.begin(), found->rows.end(),
                [](const plugin_found_row& row) { return !row.trigger; });
            if (newest != found->rows.end())
                last = newest->what.isEmpty() ? newest->kind : newest->what;
        }
        last = support::plain_text(last);
        constexpr qsizetype kLongest = 60;
        if (last.size() > kLongest)
            last = last.left(kLongest) + QChar(0x2026);
        if (last.isEmpty())
            last = tr("None yet");
        else if (each.since.isValid() && each.since.elapsed() < 2000)
            last = tr("%1, now").arg(last);
        else if (each.since.isValid())
            last = tr("%1, %2 ago")
                       .arg(last, duration_text(each.since.elapsed() / 1000));
        each.last.value->setText(last);
        each.last.row->setVisible(!lost_);
        each.problems.row->setVisible(!lost_ || wrong != 0);
    }
    QString summary =
        names.isEmpty() ? tr("Off") : names.join(QStringLiteral(", "));
    if (lost_ && !names.isEmpty())
        summary = tr("Waiting for data");
    else if (problems != 0)
        summary = tr("%1, %n problem(s)", nullptr,
                     static_cast<int>(std::min<quint64>(problems, 1000000)))
                      .arg(summary);
    decoding_section_->set_summary(summary);
}

// One row for each tool: its switch, its name with what it is for or what it
// found under it, and the way to its panel while it is on.
void InspectorPanel::update_analyse(const plugin_snapshot* snapshot)
{
    std::vector<support::analysis_tool> tools;
    if (snapshot != nullptr && port_)
        tools = support::analysis_tools_for(*snapshot, port_->name);
    // Simple mode shows only what is on.
    if (!advanced_)
        std::erase_if(tools, [](const support::analysis_tool& each)
                      { return !each.on; });
    analyse_section_->setVisible(!tools.empty());

    const auto line_of = [this, snapshot](const support::analysis_tool& tool)
    {
        if (!tool.on)
            return tool.choice.usable ? support::tool_purpose(tool.choice)
                                      : tool.choice.reason;
        if (tool.state != plugin_instance_state::running)
            return decoder_state_text(tool.state);
        if (lost_)
            return tr("Waiting for data");
        const QString found = support::tool_finding(*snapshot, tool);
        return found.isEmpty() ? support::tool_purpose(tool.choice) : found;
    };
    QString signature = QString::number(selected_);
    QStringList on;
    for (const support::analysis_tool& each : tools)
    {
        signature += QLatin1Char('\x1e') + each.choice.plugin_id +
                     QLatin1Char('\x1f') + each.choice.type_id +
                     QLatin1Char('\x1f') + each.choice.type_name +
                     QLatin1Char('\x1f') + line_of(each) + QLatin1Char('\x1f') +
                     each.panel_id + QLatin1Char('\x1f') +
                     QString::number(each.instance) + QString::number(each.on) +
                     QString::number(each.choice.usable);
        if (each.on)
            on << each.choice.type_name;
    }
    if (signature == analyse_signature_)
        return;
    analyse_signature_ = signature;
    analyse_section_->set_summary(
        on.isEmpty() ? tr("Off")
                     : (lost_ ? tr("%1 waiting") : tr("%1 on"))
                           .arg(on.join(QStringLiteral(", "))));

    QWidget* const body = analyse_section_->body();
    QVBoxLayout* const rows = analyse_section_->body_layout();
    const QStringList focused = focused_control(body);
    clear_rows(rows, &removed_rows_);
    for (const support::analysis_tool& each : tools)
    {
        auto* row = new QWidget(body);
        auto* row_layout = new QHBoxLayout(row);
        row_layout->setContentsMargins(0, 0, 0, 0);
        row_layout->setSpacing(10);
        const QString key = each.choice.plugin_id + each.choice.type_id;
        const QString line = line_of(each);
        auto* toggle = new Switch(QString(), row);
        toggle->setObjectName(QStringLiteral("inspectorToolSwitch"));
        toggle->setProperty("rowKey", key);
        toggle->setAccessibleName(each.choice.type_name);
        toggle->setAccessibleDescription(line);
        toggle->setChecked(each.on);
        // One that is on can be switched off, whatever became of its plugin.
        toggle->setEnabled(each.choice.usable || each.on);
        connect(toggle, &Switch::toggled, this,
                [this, plugin_id = each.choice.plugin_id,
                 type_id = each.choice.type_id](bool checked)
                {
                    // The next snapshot decides what the switch shows, also
                    // when the tool did not start.
                    analyse_signature_.clear();
                    if (selected_ != 0)
                        Q_EMIT tool_switched(selected_, plugin_id, type_id,
                                             checked);
                });
        row_layout->addWidget(toggle, 0, Qt::AlignTop);

        auto* words = new QVBoxLayout();
        words->setSpacing(1);
        words->addWidget(
            row_text(each.choice.type_name, false, "inspectorToolName", row));
        if (!line.isEmpty())
            words->addWidget(row_text(line, true, "inspectorToolState", row));
        row_layout->addLayout(words, 1);
        if (each.on && !each.panel_id.isEmpty())
        {
            QPushButton* open =
                row_button(tr("Open"), tr("Open %1").arg(each.choice.type_name),
                           "inspectorToolOpen", key, row);
            connect(open, &QPushButton::clicked, this,
                    [this, plugin_id = each.choice.plugin_id,
                     panel_id = each.panel_id]
                    {
                        if (selected_ != 0)
                            Q_EMIT tool_open_requested(selected_, plugin_id,
                                                       panel_id);
                    });
            row_layout->addWidget(open, 0, Qt::AlignTop);
        }
        rows->addWidget(row);
    }
    focus_again(body, focused);
}

// The entries of the plugins that record and play, and whether one of them
// uses this port now.
void InspectorPanel::update_record(const plugin_snapshot* snapshot)
{
    std::vector<panel_menu_entry> entries;
    bool on = false;
    if (snapshot != nullptr && advanced_ && port_)
    {
        for (support::place_panel_entry& each :
             support::panel_entries_for(*snapshot, false, port_->name))
        {
            if (each.theme == plugin_theme::record)
                entries.push_back(std::move(each.entry));
        }
        for (const plugin_view& plugin : snapshot->plugins)
        {
            if (plugin.theme != plugin_theme::record)
                continue;
            on = on ||
                 std::any_of(plugin.instances.begin(), plugin.instances.end(),
                             [this](const plugin_instance_view& each)
                             {
                                 return each.state ==
                                            plugin_instance_state::running &&
                                        each.places.contains(port_->name);
                             });
        }
    }
    record_section_->setVisible(!entries.empty());
    record_section_->set_summary(on ? tr("On") : tr("Off"));
    QString signature = QString::number(selected_);
    for (const panel_menu_entry& each : entries)
        signature += QLatin1Char('\x1e') + each.plugin_id + each.panel_id +
                     each.action_id + each.label;
    if (signature == record_signature_)
        return;
    record_signature_ = std::move(signature);
    QWidget* const body = record_section_->body();
    const QStringList focused = focused_control(body);
    clear_rows(record_section_->body_layout(), &removed_rows_);
    add_panel_entries(record_section_->body_layout(), body, entries);
    focus_again(body, focused);
}

// The ports at the other ends, each a way to that port, with the kind of link.
void InspectorPanel::update_links()
{
    if (!port_)
        return;
    struct end
    {
        vss::endpoint_id id = 0;
        QString name;
        QString shape;
    };
    std::vector<end> ends;
    for (const link_view& link : backend_.links())
    {
        if (!link.sources.contains(selected_) &&
            !link.targets.contains(selected_))
            continue;
        for (const auto& members : {link.sources, link.targets})
        {
            for (const vss::endpoint_id id : members)
            {
                if (id == selected_)
                    continue;
                // The ends of one side of a split or a join do not reach each
                // other, so they are not links of this port.
                const bool same_side = link.shape != link_shape::bus &&
                                       link.sources.contains(id) ==
                                           link.sources.contains(selected_);
                const auto other = backend_.port(id);
                if (!same_side && other)
                    ends.push_back({id, other->name, link_text(link.shape)});
            }
        }
    }
    QString signature = QString::number(selected_);
    for (const end& each : ends)
        signature += QLatin1Char('\x1e') + QString::number(each.id) +
                     QLatin1Char('\x1f') + each.name + QLatin1Char('\x1f') +
                     each.shape;
    if (signature == links_signature_)
        return;
    links_signature_ = signature;
    links_section_->set_summary(
        ends.empty()
            ? tr("None")
            : tr("%n port(s)", nullptr, static_cast<int>(ends.size())));

    QWidget* const body = links_section_->body();
    QVBoxLayout* const rows = links_section_->body_layout();
    const QStringList focused = focused_control(body);
    clear_rows(rows, &removed_rows_);
    if (ends.empty())
        rows->addWidget(row_text(tr("Not linked to another port."), true,
                                 "inspectorLinkNone", body));
    for (const end& each : ends)
    {
        auto* row = new QWidget(body);
        auto* row_layout = new QHBoxLayout(row);
        row_layout->setContentsMargins(0, 0, 0, 0);
        row_layout->setSpacing(8);
        QPushButton* go =
            row_link(each.name, tr("Inspect %1").arg(each.name),
                     "inspectorLinkPort", QString::number(each.id), row);
        connect(go, &QPushButton::clicked, this,
                [this, id = each.id] { Q_EMIT port_requested(id); });
        row_layout->addWidget(go);
        row_layout->addStretch(1);
        row_layout->addWidget(
            row_text(each.shape, false, "inspectorLinkShape", row));
        rows->addWidget(row);
    }
    focus_again(body, focused);
}

// What is wrong with the port, before everything else: what happened, what
// Studio does about it, and what can be done now.
void InspectorPanel::update_problem(const port_view& port)
{
    QString title;
    QString text;
    auto kind = NoteBanner::kind::warn;
    bool can_try = false;
    if (port.connection && (port.connection->phase == connect_phase::retrying ||
                            port.connection->phase == connect_phase::failed))
    {
        const connection_view& connection = *port.connection;
        const auto lost = std::find_if(
            connection.history.crbegin(), connection.history.crend(),
            [](const connection_event& each)
            { return each.text == connection_text::event_lost(); });
        title = lost != connection.history.crend()
                    ? tr("The connection was lost at %1")
                          .arg(clock_text(lost->when))
                    : tr("The port is not connected");
        text = connection_text::sentence(connection);
        can_try = port.can_stop && backend_.caps().port_stop;
        if (connection.phase == connect_phase::failed)
            kind = NoteBanner::kind::danger;
        else if (connection.next_try_at.isValid())
            text += QLatin1Char(' ') +
                    tr("The next try is at %1. Links and decoding are kept.")
                        .arg(clock_text(connection.next_try_at));
    }
    else if (port.waiting_for_device)
    {
        title = tr("The device is not connected");
        text = connection_text::device_wait();
    }
    else if (port.state == vss::endpoint_state::failed)
    {
        title = tr("The port does not work");
        text = tr("The engine reported a failure.");
        kind = NoteBanner::kind::danger;
    }
    problem_->setVisible(!text.isEmpty());
    // The graph of a port that is not connected has nothing to say.
    traffic_line_->setVisible(text.isEmpty());
    traffic_box_->setVisible(text.isEmpty());
    if (text.isEmpty())
        return;
    if (problem_->get_kind() != kind)
        problem_->set_kind(kind);
    problem_->set_title(title);
    try_now_->setVisible(can_try);
    if (problem_->text() != text)
        problem_->set_text(text);
}

void InspectorPanel::sample()
{
    const double seconds =
        since_sample_.isValid()
            ? static_cast<double>(since_sample_.nsecsElapsed()) / 1.0e9
            : 0.0;
    since_sample_.start();
    history_.sample(backend_.ports(), seconds);
    update_traffic();
    update_found();
    if (port_)
        update_connection_rows(*port_);
}

void InspectorPanel::update_traffic()
{
    if (port_)
        traffic_strip_->show_traffic(history_.of(selected_),
                                     port_->stats.last_activity,
                                     vss::clock_type::now());
    // The way to the troubleshooter is offered while nothing has arrived. The
    // note about a problem leads there too.
    if (port_)
        help_link_->setVisible(problem_->isHidden() &&
                               port_->stats.bytes_rx == 0);
}

void InspectorPanel::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    // Nothing was read while the pane was hidden, so its minute starts again.
    history_.clear();
    since_sample_.invalidate();
    sample();
    sample_timer_->start();
}

void InspectorPanel::hideEvent(QHideEvent* event)
{
    sample_timer_->stop();
    QWidget::hideEvent(event);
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
    if (plugin_bus_note_->text() != part->bus_warning)
        plugin_bus_note_->set_text(part->bus_warning);
    plugin_bus_note_->setVisible(!part->bus_warning.isEmpty());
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
    connection_section_->setVisible(port.connection.has_value());
    if (!port.connection)
        return;
    const connection_view& connection = *port.connection;
    const bool up = connection.phase == connect_phase::connected;
    const QDateTime now = QDateTime::currentDateTime();
    // How long the last connection lasted: from the last time it came up to
    // the time it was lost after that.
    QDateTime came_up;
    QDateTime went;
    for (const connection_event& each : connection.history)
    {
        if (each.text == connection_text::event_connected())
        {
            came_up = each.when;
            went = QDateTime();
        }
        else if (each.text == connection_text::event_lost())
            went = each.when;
    }
    QString summary = connection_text::state(connection.phase);
    if (up && connection.connected_at.isValid())
        summary =
            tr("Up %1").arg(duration_text(connection.connected_at.secsTo(now)));
    else if (!up && connection.attempts > 0)
        summary = connection.attempts == 1
                      ? tr("1 try")
                      : tr("%n tries", nullptr,
                           static_cast<int>(connection.attempts));
    connection_section_->set_summary(summary);

    connected_row_.row->setVisible(up);
    connected_row_.value->setText(connection.connected_at.isValid()
                                      ? moment_text(connection.connected_at)
                                      : tr("Not known"));
    const bool was_up = !up && came_up.isValid() && went.isValid();
    up_for_row_.row->setVisible(was_up);
    if (was_up)
        up_for_row_.value->setText(duration_text(came_up.secsTo(went)));
    tries_row_.row->setVisible(!up);
    tries_row_.value->setText(QString::number(connection.attempts));
    reconnects_row_.row->setVisible(up);
    reconnects_row_.value->setText(QString::number(connection.reconnects));
    error_row_.value->setText(connection.reason.isEmpty()
                                  ? tr("None")
                                  : connection_text::error_with_code(connection));
    // What happened last while it is not connected, with the time of each.
    const auto shown = static_cast<qsizetype>(event_rows_.size());
    const qsizetype first =
        std::max<qsizetype>(0, connection.history.size() - shown);
    for (qsizetype index = 0; index < shown; ++index)
    {
        const fact& row = event_rows_[static_cast<std::size_t>(index)];
        const bool used = !up && first + index < connection.history.size();
        row.row->setVisible(used);
        if (!used)
            continue;
        const connection_event& event = connection.history.at(first + index);
        const QString when = clock_text(event.when);
        row.caption->setText(when);
        row.value->setAccessibleName(when);
        row.value->setText(event.text);
    }

    // What this connection moved, which the counters of the port do not say
    // after a reconnect.
    const auto since = [](quint64 count, quint64 base)
    { return count >= base ? count - base : count; };
    connection_section_->body()->setToolTip(
        up ? tr("Received %1 and sent %2 since it connected.")
                 .arg(format_bytes(
                          since(port.stats.bytes_rx, connection.base_bytes_rx)),
                      format_bytes(
                          since(port.stats.bytes_tx, connection.base_bytes_tx)))
           : QString());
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
    set_lost(port.connection &&
             port.connection->phase != connect_phase::connected);
    name_->setText(port.name);
    update_plugin_part();
    update_monitor_block();
    update_plugin_sections();
    update_links();
    update_problem(port);
    update_traffic();
    state_->set_kind(chip_kind(PortModel::state_kind(port)));
    state_->set_text(PortModel::state_text(port));
    if (port.waiting_for_device)
        state_->setToolTip(connection_text::device_wait());
    else
        state_->setToolTip(port.state == vss::endpoint_state::failed
                               ? tr("The engine reported a failure.")
                               : QString());
    path_->setText(PortModel::place_text(port, true));
    path_->setToolTip(port.path);
    path_row_->setVisible(!port.path.isEmpty());
    copy_->set_copy_text(port.path, tr("path"));
    QString traffic = tr("RX %1, TX %2 in total")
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
    traffic_->setVisible(port.stats.breaks_rx != 0 ||
                         port.stats.breaks_tx != 0 || port.stats.errors != 0);
    traffic_strip_->setToolTip(traffic);
    delay_->setVisible(port.stats.worst_delay.has_value());
    if (port.stats.worst_delay)
        delay_->setText(tr("Longest delay in the last minute: %1")
                            .arg(length_text(*port.stats.worst_delay)));
    update_connection_rows(port);
    {
        const bool can = port.can_stop && backend_.caps().port_stop;
        run_button_->setVisible(can);
        const QString label = port.stopped ? tr("Start") : tr("Stop");
        run_button_->setText(label);
        run_button_->setAccessibleName(
            port.stopped ? tr("Start %1").arg(port.name)
                         : tr("Stop %1").arg(port.name));
        // A stopped port has only Start; any other can be paused or resumed.
        pause_button_->setVisible(can && backend_.caps().port_pause &&
                                  !port.stopped);
        pause_button_->setText(port.paused ? tr("Resume") : tr("Pause"));
        pause_button_->setAccessibleName(
            port.paused ? tr("Resume %1").arg(port.name)
                        : tr("Pause %1").arg(port.name));
    }
    const bool serial = advanced_ && port.kind == vss::endpoint_kind::physical;
    serial_row_.value->setText(serial_description());

    const bool waiting = port.open && port.peer == peer_state::not_open;
    QString note =
        waiting ? tr("No program has opened %1 yet. The program has to open "
                     "exactly %1; a different port will not receive anything.")
                      .arg(port.path)
                : QString();
    // The state of a connection is the chip, the note about a problem and the
    // section "Connection", so it is not said here again.
    port_view rest = port;
    rest.connection.reset();
    rest.waiting_for_device = false;
    const QString status = PortModel::status_text(rest);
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

    // A driver port has a COM number that can be changed, and in Advanced a
    // program that has it open can be made to let go.
    const capabilities caps = backend_.caps();
    const bool numbered = port.driver_port && port.com_number != 0;
    com_change_->setVisible(numbered);
    port_section_->setVisible(serial);
    port_section_->set_summary(
        serial ? QString::fromStdString(vss::to_label(port.serial))
               : QString());
    const bool program = port.peer == peer_state::open && !port.connection;
    program_section_->setVisible(program);
    program_section_->set_summary(tr("Has the port open"));
    program_speed_.value->setText(
        port.peer_format
            ? QString::fromStdString(vss::to_label(*port.peer_format))
            : tr("Not known"));
    // A paused or stopped port has nothing to send to, and in Simple mode
    // sending is the pane beside this one.
    send_button_->setVisible(!numbered && !port.paused && !port.stopped);
    send_button_->setAccessibleName(tr("Send bytes to %1").arg(port.name));
    com_change_->setEnabled(caps.com_numbers);
    com_change_->setToolTip(
        caps.com_numbers ? QString() : tr("Not available in this build"));
    release_->setVisible(advanced_ && port.driver_port &&
                         port.peer == peer_state::open);
    release_->setEnabled(caps.release_port);
    release_->setToolTip(caps.release_port ? QString()
                                           : tr("Not available in this build"));

    advanced_link_->setVisible(advanced_);

    if (fixture_panel_ != nullptr)
    {
        // The behaviours are an Advanced control of a mock fixture.
        const bool fixture = advanced_ && port.kind == vss::endpoint_kind::mock;
        fixture_panel_->set_port(fixture ? port.id : 0);
        simulate_section_->setVisible(fixture);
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
    // A port that lost its connection does not know what its lines are now.
    const bool known = port.supports_control_lines && !lost_;
    const QString out =
        lines_text(port, {vss::control_line::dtr, vss::control_line::rts});
    lines_section_->set_summary(known                         ? out
                                : port.supports_control_lines ? tr("Not known")
                                                              : tr("None"));
    lines_out_.row->setVisible(known);
    lines_in_.row->setVisible(known);
    lines_none_.row->setVisible(!known);
    lines_out_.value->setText(out);
    lines_in_.value->setText(
        lines_text(port, {vss::control_line::cts, vss::control_line::dsr,
                          vss::control_line::dcd, vss::control_line::ri}));
    lines_none_.value->setText(port.supports_control_lines
                                   ? tr("Not known while disconnected")
                                   : tr("This port has none"));
    advanced_lines_->setVisible(advanced_ && known);
}

// While a connection is down, what is known about it comes before the rest.
void InspectorPanel::set_lost(bool lost)
{
    if (lost_ == lost)
        return;
    lost_ = lost;
    content_layout_->removeWidget(connection_section_);
    content_layout_->insertWidget(
        lost ? 0 : content_layout_->indexOf(analyse_section_) + 1,
        connection_section_);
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
