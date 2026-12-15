//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "support/debug_access_panel.hpp"

#include "theme/theme.hpp"
#include "widgets/chips.hpp"
#include "widgets/common.hpp"
#include "widgets/controls.hpp"
#include "widgets/dialogs.hpp"
#include "widgets/surfaces.hpp"

#include <QApplication>
#include <QCoreApplication>
#include <QDateTime>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace vss::gui::support
{
namespace
{

using row_state = DebugAccess::program_row::state;

QLabel* make_text(QWidget* parent, text_style style, bool muted)
{
    auto* label = new QLabel(parent);
    label->setFont(Theme::instance().font(style));
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    if (muted)
    {
        label->setProperty("muted", true);
        polish(label);
    }
    return label;
}

/// A path that can break after a separator, so a long one wraps in the row.
QString breakable(QString path)
{
    path.replace(QLatin1Char('\\'), QStringLiteral("\\\u200b"));
    path.replace(QLatin1Char('/'), QStringLiteral("/\u200b"));
    return path;
}

QString clock_text(const QDateTime& when)
{
    const QDateTime local = when.toLocalTime();
    if (local.date() == QDate::currentDate())
        return QLocale().toString(local.time(), QLocale::ShortFormat);
    return QLocale().toString(local, QLocale::ShortFormat);
}

QString age_text(const QDateTime& when)
{
    const qint64 seconds =
        std::max<qint64>(0, when.secsTo(QDateTime::currentDateTime()));
    if (seconds < 2)
        return QCoreApplication::translate("DebugAccessPanel", "just now");
    if (seconds < 60)
        return QCoreApplication::translate("DebugAccessPanel", "%1 s ago")
            .arg(seconds);
    if (seconds < 3600)
        return QCoreApplication::translate("DebugAccessPanel", "%1 min ago")
            .arg(seconds / 60);
    return QCoreApplication::translate("DebugAccessPanel", "%1 h ago")
        .arg(seconds / 3600);
}

QString countdown_text(int seconds)
{
    return QStringLiteral("%1:%2")
        .arg(seconds / 60)
        .arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

QString row_key(const DebugAccess::program_row& item)
{
    if (item.id != 0)
        return QStringLiteral("c%1").arg(item.id);
    return QStringLiteral("a") + item.program;
}

} // namespace

DebugAccessPanel::DebugAccessPanel(QWidget* parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("debugAccessPanel"));
    setAccessibleName(
        QCoreApplication::translate("DebugAccessPanel", "Debug access"));

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea(this);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    outer->addWidget(scroll);

    auto* content = new QWidget(scroll);
    scroll->setWidget(content);
    auto* column = new QVBoxLayout(content);
    column->setContentsMargins(16, 12, 16, 12);
    column->setSpacing(10);

    summary_ = make_text(content, text_style::body, false);
    summary_->setObjectName(QStringLiteral("debugPanelSummary"));
    column->addWidget(summary_);

    auto* buttons = new QHBoxLayout();
    buttons->setSpacing(8);
    turn_off_ =
        make_dialog_button(QCoreApplication::translate("DebugAccessPanel",
                                                       "Turn off debug access"),
                           nullptr, content);
    turn_off_->setObjectName(QStringLiteral("debugPanelTurnOff"));
    disconnect_all_ =
        make_dialog_button(QCoreApplication::translate(
                               "DebugAccessPanel", "Disconnect all programs"),
                           "quiet", content);
    disconnect_all_->setObjectName(QStringLiteral("debugPanelDisconnectAll"));
    settings_ = make_dialog_button(
        QCoreApplication::translate("DebugAccessPanel", "Open Settings"),
        "quiet", content);
    settings_->setObjectName(QStringLiteral("debugPanelSettings"));
    settings_->setToolTip(QCoreApplication::translate(
        "DebugAccessPanel", "Opens the Debug access section of Settings."));
    buttons->addWidget(turn_off_);
    buttons->addWidget(disconnect_all_);
    buttons->addWidget(settings_);
    buttons->addStretch(1);
    column->addLayout(buttons);

    traffic_ =
        new Switch(QCoreApplication::translate(
                       "DebugAccessPanel",
                       "Let them read the bytes of traffic for ten minutes"),
                   content);
    traffic_->setObjectName(QStringLiteral("debugPanelTraffic"));
    column->addWidget(traffic_, 0, Qt::AlignLeft);
    traffic_note_ = make_text(content, text_style::caption, true);
    traffic_note_->setObjectName(QStringLiteral("debugPanelTrafficNote"));
    column->addWidget(traffic_note_);

    list_title_ = new QLabel(
        QCoreApplication::translate("DebugAccessPanel", "Programs"), content);
    QFont title = Theme::instance().font(text_style::subtitle);
    title.setWeight(QFont::DemiBold);
    list_title_->setFont(title);
    column->addWidget(list_title_);

    empty_ = make_text(content, text_style::body, true);
    empty_->setObjectName(QStringLiteral("debugPanelEmpty"));
    empty_->setText(QCoreApplication::translate(
        "DebugAccessPanel",
        "No program is connected or allowed. A program that wants to use debug "
        "access asks you first. It is listed here while it waits for your "
        "answer and for as long as it is connected."));
    column->addWidget(empty_);

    rows_holder_ = new QWidget(content);
    rows_holder_->setObjectName(QStringLiteral("debugPanelRows"));
    rows_ = new QVBoxLayout(rows_holder_);
    rows_->setContentsMargins(0, 0, 0, 0);
    rows_->setSpacing(8);
    column->addWidget(rows_holder_);

    explain_ = make_text(content, text_style::caption, true);
    explain_->setObjectName(QStringLiteral("debugPanelExplain"));
    explain_->setText(QCoreApplication::translate(
        "DebugAccessPanel",
        "Disconnect closes the connection and forgets that you allowed the "
        "program, so it asks you again. Turn off debug access to remove the "
        "pipe for every program. Each use is written to a log in Studio's data "
        "folder."));
    column->addWidget(explain_);
    column->addStretch(1);

    auto& access = DebugAccess::instance();
    connect(turn_off_, &QPushButton::clicked, this,
            [] { DebugAccess::instance().disable(); });
    connect(disconnect_all_, &QPushButton::clicked, this,
            [] { DebugAccess::instance().disconnect_all(); });
    connect(settings_, &QPushButton::clicked, this,
            [this] { Q_EMIT settings_requested(); });
    connect(traffic_, &Switch::toggled, this,
            [this](bool on)
            {
                if (!syncing_)
                    DebugAccess::instance().set_traffic(on);
            });

    // Changes arrive in bursts (a program connects, asks and leaves within a
    // second), so the list is read once after a short pause.
    coalesce_ = new QTimer(this);
    coalesce_->setSingleShot(true);
    coalesce_->setInterval(80);
    connect(coalesce_, &QTimer::timeout, this, [this] { refresh(); });
    connect(&access, &DebugAccess::changed, this,
            [this] { coalesce_->start(); });
    // The ages and the countdown move while the tab is shown.
    tick_ = new QTimer(this);
    tick_->setInterval(1000);
    connect(tick_, &QTimer::timeout, this, [this] { refresh(); });
    refresh();
}

int DebugAccessPanel::program_count() const
{
    return static_cast<int>(shown_.size());
}

void DebugAccessPanel::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    refresh();
    tick_->start();
}

void DebugAccessPanel::hideEvent(QHideEvent* event)
{
    QWidget::hideEvent(event);
    tick_->stop();
}

DebugAccessPanel::row_widgets DebugAccessPanel::make_row(const QString& key)
{
    Q_UNUSED(key);
    row_widgets row;
    row.frame = new Group(rows_holder_);
    row.frame->setObjectName(QStringLiteral("debugProgramRow"));
    auto* body = new QWidget(row.frame);
    auto* layout = new QVBoxLayout(body);
    layout->setContentsMargins(12, 10, 12, 10);
    layout->setSpacing(4);

    auto* head = new QHBoxLayout();
    head->setSpacing(8);
    row.name = make_text(body, text_style::body, false);
    QFont bold = row.name->font();
    bold.setWeight(QFont::DemiBold);
    row.name->setFont(bold);
    row.name->setObjectName(QStringLiteral("debugProgramName"));
    row.chip = new StatusChip(body);
    row.chip->setObjectName(QStringLiteral("debugProgramState"));
    row.button = make_dialog_button({}, "quiet", body);
    row.button->setObjectName(QStringLiteral("debugProgramDisconnect"));
    head->addWidget(row.name, 1);
    head->addWidget(row.chip, 0, Qt::AlignVCenter);
    head->addWidget(row.button, 0, Qt::AlignVCenter);
    layout->addLayout(head);

    row.where = make_text(body, text_style::caption, true);
    row.where->setObjectName(QStringLiteral("debugProgramPath"));
    row.can = make_text(body, text_style::caption, false);
    row.can->setObjectName(QStringLiteral("debugProgramCan"));
    row.activity = make_text(body, text_style::caption, false);
    row.activity->setObjectName(QStringLiteral("debugProgramActivity"));
    row.traffic = make_text(body, text_style::caption, false);
    row.traffic->setObjectName(QStringLiteral("debugProgramTraffic"));
    layout->addWidget(row.where);
    layout->addWidget(row.can);
    layout->addWidget(row.activity);
    layout->addWidget(row.traffic);
    row.frame->add_row(body);
    return row;
}

void DebugAccessPanel::fill_row(row_widgets& row,
                                const DebugAccess::program_row& entry)
{
    const QString name =
        entry.name.isEmpty()
            ? QCoreApplication::translate("DebugAccessPanel", "A program")
            : entry.name;
    row.name->setText(name);

    QString state_text;
    switch (entry.status)
    {
    case row_state::waiting:
        state_text =
            QCoreApplication::translate("DebugAccessPanel", "Waiting for you");
        row.chip->set_kind(StatusChip::kind::waiting);
        break;
    case row_state::connected:
        state_text =
            QCoreApplication::translate("DebugAccessPanel", "Connected");
        row.chip->set_kind(StatusChip::kind::connected);
        break;
    case row_state::allowed:
        state_text = QCoreApplication::translate("DebugAccessPanel",
                                                 "Allowed, not connected");
        row.chip->set_kind(StatusChip::kind::neutral);
        break;
    }
    row.chip->set_text(state_text);

    // One button for what a person wants: stop this program now.  A program
    // that is only allowed has nothing to close, so the button takes back the
    // answer.  Either way the program is asked again next time.
    row.button->setVisible(entry.status != row_state::waiting);
    if (entry.status == row_state::connected)
    {
        row.button->setText(
            QCoreApplication::translate("DebugAccessPanel", "Disconnect"));
        row.button->setAccessibleName(
            QCoreApplication::translate("DebugAccessPanel",
                                        "Disconnect %1 (process %2)")
                .arg(name)
                .arg(entry.process));
        row.button->setToolTip(QCoreApplication::translate(
            "DebugAccessPanel",
            "Closes the connection and forgets that you allowed this program, "
            "so it asks you again."));
    }
    else
    {
        row.button->setText(QCoreApplication::translate("DebugAccessPanel",
                                                        "Withdraw approval"));
        row.button->setAccessibleName(
            QCoreApplication::translate("DebugAccessPanel",
                                        "Withdraw approval for %1")
                .arg(name));
        row.button->setToolTip(QCoreApplication::translate(
            "DebugAccessPanel",
            "Forgets that you allowed this program, so it asks you "
            "again."));
    }
    row.button->disconnect(this);
    const quint64 id = entry.id;
    const QString program = entry.program;
    if (entry.status == row_state::connected)
        connect(row.button, &QPushButton::clicked, this,
                [id] { DebugAccess::instance().disconnect_program(id); });
    else
        connect(row.button, &QPushButton::clicked, this, [program]
                { DebugAccess::instance().withdraw_program(program); });

    QString where = entry.program.isEmpty()
                        ? QCoreApplication::translate(
                              "DebugAccessPanel", "The program is not known.")
                        : breakable(entry.program);
    if (entry.process != 0)
        where += QStringLiteral("  ") +
                 QCoreApplication::translate("DebugAccessPanel", "Process %1")
                     .arg(entry.process);
    row.where->setText(where);
    row.where->setToolTip(entry.program);

    const bool waiting = entry.status == row_state::waiting;
    row.can->setVisible(!waiting);
    row.traffic->setVisible(!waiting);
    if (!waiting)
        row.can->setText(
            QCoreApplication::translate("DebugAccessPanel", "Allowed to: %1")
                .arg(entry.can.join(QStringLiteral("; "))));

    QString activity;
    if (waiting)
    {
        activity = QCoreApplication::translate(
            "DebugAccessPanel",
            "Studio is asking you whether to allow this program. "
            "Nothing is served until you answer.");
    }
    else if (entry.status == row_state::allowed)
    {
        activity = QCoreApplication::translate(
            "DebugAccessPanel",
            "Allowed until Studio quits. It is not connected now, "
            "and it is not asked again when it connects.");
    }
    else
    {
        activity = QCoreApplication::translate("DebugAccessPanel",
                                               "Connected since %1.")
                       .arg(clock_text(entry.since));
        activity += QLatin1Char(' ') + QCoreApplication::translate(
                                           "DebugAccessPanel", "Requests: %1.")
                                           .arg(entry.requests);
        if (entry.last_at.isValid())
        {
            const QString what =
                entry.last_ok
                    ? QCoreApplication::translate("DebugAccessPanel",
                                                  "Last request: %1, %2.")
                          .arg(entry.last_operation, age_text(entry.last_at))
                    : QCoreApplication::translate(
                          "DebugAccessPanel", "Last request: %1, refused, %2.")
                          .arg(entry.last_operation, age_text(entry.last_at));
            activity += QLatin1Char(' ') + what;
        }
    }
    row.activity->setText(activity);

    QString traffic;
    if (!entry.has_traffic_scope)
        traffic = QCoreApplication::translate(
            "DebugAccessPanel", "Cannot read the bytes of traffic.");
    else if (entry.can_read_traffic)
        traffic = QCoreApplication::translate(
            "DebugAccessPanel", "Can read the bytes of traffic now.");
    else
        traffic = QCoreApplication::translate(
            "DebugAccessPanel",
            "Allowed to read the bytes of traffic, but the traffic "
            "switch is off.");
    row.traffic->setText(traffic);

    row.frame->setAccessibleName(
        QCoreApplication::translate("DebugAccessPanel", "%1, %2")
            .arg(name, state_text));
    row.frame->setAccessibleDescription(
        entry.program.isEmpty() ? QString() : entry.program);
}

void DebugAccessPanel::drop_row(const QString& key)
{
    const auto found = shown_.find(key);
    if (found == shown_.end())
        return;
    row_widgets row = found.value();
    shown_.erase(found);
    // The focus must not fall off the window when the button that has it goes.
    QWidget* focus = QApplication::focusWidget();
    if (focus != nullptr && row.frame->isAncestorOf(focus))
    {
        QWidget* next =
            disconnect_all_->isEnabled() ? disconnect_all_ : turn_off_;
        next->setFocus(Qt::OtherFocusReason);
    }
    rows_->removeWidget(row.frame);
    row.frame->hide();
    row.frame->deleteLater();
}

void DebugAccessPanel::refresh()
{
    show_programs(DebugAccess::instance().programs());
}

void DebugAccessPanel::show_programs(
    const QVector<DebugAccess::program_row>& programs)
{
    auto& access = DebugAccess::instance();
    const bool on = access.enabled();

    QString summary = access.summary();
    if (!access.last_error().isEmpty())
        summary = access.last_error();
    summary_->setText(summary);
    summary_->setAccessibleName(summary);

    turn_off_->setEnabled(on);
    disconnect_all_->setEnabled(on && !programs.isEmpty());
    // Not a signal blocker: the switch writes "on" or "off" after its label
    // when it toggles, and that must follow too.
    syncing_ = true;
    traffic_->setChecked(access.traffic_on());
    syncing_ = false;
    traffic_->setEnabled(on);
    if (access.traffic_on())
        traffic_note_->setText(
            QCoreApplication::translate("DebugAccessPanel",
                                        "On. It turns itself off in %1.")
                .arg(countdown_text(access.traffic_seconds_left())));
    else
        traffic_note_->setText(QCoreApplication::translate(
            "DebugAccessPanel",
            "Off. A program cannot read the bytes your ports carry."));
    traffic_note_->setAccessibleName(traffic_note_->text());

    // Add and update the rows that are there, in order, and drop the others.
    QStringList wanted;
    for (const auto& item : programs)
        wanted << row_key(item);
    const QStringList have = shown_.keys();
    for (const QString& key : have)
    {
        if (!wanted.contains(key))
            drop_row(key);
    }
    int index = 0;
    for (const auto& item : programs)
    {
        const QString key = row_key(item);
        auto found = shown_.find(key);
        if (found == shown_.end())
            found = shown_.insert(key, make_row(key));
        row_widgets& row = found.value();
        fill_row(row, item);
        const int at = rows_->indexOf(row.frame);
        if (at != index)
        {
            if (at >= 0)
                rows_->removeWidget(row.frame);
            rows_->insertWidget(index, row.frame);
        }
        row.frame->show();
        ++index;
    }
    empty_->setVisible(programs.isEmpty());
    if (programs.isEmpty() && !on)
        empty_->setText(QCoreApplication::translate(
            "DebugAccessPanel",
            "Debug access is off, so no program can connect."));
    else if (programs.isEmpty())
        empty_->setText(QCoreApplication::translate(
            "DebugAccessPanel",
            "No program is connected or allowed. A program that wants to use "
            "debug access asks you first. It is listed here while it waits "
            "for your answer and for as long as it is connected."));
}

} // namespace vss::gui::support
