//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "support/remote_dialog.hpp"

#include "support/plugin_text.hpp"
#include "theme/theme.hpp"
#include "widgets/common.hpp"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QTableView>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace vss::gui::support
{
namespace
{

constexpr auto kRemotePlugin = "com.virtualserialstudio.remote";
constexpr int kMaxLogRows = 1000;
/// The time the other computer batches its reports for, in milliseconds.
constexpr int kReportInterval = 1000;
/// How long a request may wait for the other computer, in milliseconds.
constexpr int kWait = 10'000;
constexpr int kTarget = 28;

QByteArray compact(const QJsonObject& object)
{
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

QPushButton* make_button(const QString& text, const QString& name,
                         QWidget* parent)
{
    auto* button = new QPushButton(text, parent);
    button->setObjectName(name);
    button->setAccessibleName(text);
    button->setMinimumHeight(kTarget);
    return button;
}

QLabel* make_caption(const QString& text, QWidget* parent)
{
    auto* label = new QLabel(text, parent);
    label->setWordWrap(true);
    label->setFont(Theme::instance().font(text_style::caption));
    label->setProperty("muted", true);
    return label;
}

QTableView* make_table(QStandardItemModel* model, const QString& name,
                       const QString& accessible, QWidget* parent)
{
    auto* view = new QTableView(parent);
    view->setObjectName(name);
    view->setAccessibleName(accessible);
    view->setModel(model);
    view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->verticalHeader()->setVisible(false);
    view->horizontalHeader()->setStretchLastSection(true);
    return view;
}

} // namespace

RemoteDialog::RemoteDialog(PluginBackend& backend, QWidget* parent)
    : QDialog(parent), backend_(backend),
      plugin_id_(QString::fromLatin1(kRemotePlugin))
{
    setObjectName(QStringLiteral("remoteDialog"));
    const QString title = tr("Remote computer");
    setWindowTitle(title);
    setAccessibleName(title);
    setProperty("surface", QStringLiteral("panel"));
    polish(this);
    resize(960, 700);

    confirm_ = [this](const QString& name)
    {
        return QMessageBox::question(
                   this, tr("Remove port"),
                   tr("Remove %1 on the other computer? Anything linked to "
                      "it stops.")
                       .arg(name)) == QMessageBox::Yes;
    };

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(10);

    layout->addWidget(make_caption(
        tr("Watch or control Studio on the other computer of your seat. Pair "
           "the two computers with the Remote plugin first. What you may do "
           "there is decided on that computer."),
        this));

    // -- this computer
    auto* here = new QHBoxLayout();
    this_computer_ = new QLabel(this);
    this_computer_->setObjectName(QStringLiteral("remoteThisComputer"));
    this_computer_->setAccessibleName(tr("This computer"));
    this_computer_->setWordWrap(true);
    here->addWidget(this_computer_, 1);
    plugins_ =
        make_button(tr("Plugins..."), QStringLiteral("remotePlugins"), this);
    plugins_->setAccessibleDescription(
        tr("Opens the Plugins page on the Remote plugin, where you pair the "
           "computers and set what the other one may do"));
    connect(plugins_, &QPushButton::clicked, this,
            [this] { Q_EMIT plugins_requested(plugin_id_); });
    here->addWidget(plugins_);
    layout->addLayout(here);

    // -- the other computer
    auto* there = new QHBoxLayout();
    other_computer_ = new QLabel(this);
    other_computer_->setObjectName(QStringLiteral("remoteOtherComputer"));
    other_computer_->setAccessibleName(tr("Other computer"));
    other_computer_->setWordWrap(true);
    there->addWidget(other_computer_, 1);
    connect_ =
        make_button(tr("Connect"), QStringLiteral("remoteConnect"), this);
    connect(connect_, &QPushButton::clicked, this,
            [this] { connect_clicked(); });
    there->addWidget(connect_);
    layout->addLayout(there);

    result_ = new QLabel(this);
    result_->setObjectName(QStringLiteral("remoteResult"));
    result_->setAccessibleName(tr("Result of the last request"));
    result_->setWordWrap(true);
    result_->setFont(Theme::instance().font(text_style::caption));
    layout->addWidget(result_);

    // -- ports
    ports_model_ = new QStandardItemModel(0, 5, this);
    ports_model_->setHorizontalHeaderLabels(
        {tr("Port"), tr("Kind"), tr("State"), tr("Received"), tr("Sent")});
    ports_view_ = make_table(ports_model_, QStringLiteral("remotePorts"),
                             tr("Ports on the other computer"), this);
    ports_view_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    layout->addWidget(ports_view_, 1);

    // -- control
    auto* control = new QHBoxLayout();
    bytes_ = new QLineEdit(this);
    bytes_->setObjectName(QStringLiteral("remoteBytes"));
    bytes_->setAccessibleName(tr("Bytes to send, in hexadecimal"));
    bytes_->setPlaceholderText(tr("48 65 6C 6C 6F"));
    bytes_->setMinimumHeight(kTarget);
    control->addWidget(bytes_, 2);
    send_ = make_button(tr("Send"), QStringLiteral("remoteSend"), this);
    send_->setAccessibleDescription(
        tr("Sends the bytes to the selected port on the other computer"));
    control->addWidget(send_);
    name_ = new QLineEdit(this);
    name_->setObjectName(QStringLiteral("remoteName"));
    name_->setAccessibleName(tr("Name of a new port"));
    name_->setPlaceholderText(tr("Name of a new port"));
    name_->setMinimumHeight(kTarget);
    control->addWidget(name_, 1);
    create_ =
        make_button(tr("Make port"), QStringLiteral("remoteCreate"), this);
    control->addWidget(create_);
    remove_ =
        make_button(tr("Remove port"), QStringLiteral("remoteRemove"), this);
    control->addWidget(remove_);
    link_ = make_button(tr("Link ports"), QStringLiteral("remoteLink"), this);
    link_->setAccessibleDescription(
        tr("Links the two selected ports on the other computer"));
    control->addWidget(link_);
    layout->addLayout(control);

    auto* record_row = new QHBoxLayout();
    record_ = make_button(tr("Record on the other computer"),
                          QStringLiteral("remoteRecord"), this);
    // The gateway has no recording operations yet: off, with the reason.
    record_->setEnabled(false);
    record_->setToolTip(tr("Not available in this build"));
    record_->setAccessibleDescription(tr("Not available in this build"));
    record_row->addWidget(record_);
    traffic_ = new QCheckBox(tr("Show the bytes of the traffic"), this);
    traffic_->setObjectName(QStringLiteral("remoteTraffic"));
    traffic_->setAccessibleName(tr("Show the bytes of the traffic"));
    record_row->addWidget(traffic_);
    record_row->addStretch(1);
    layout->addLayout(record_row);

    // -- what the other computer reports
    log_model_ = new QStandardItemModel(0, 4, this);
    log_model_->setHorizontalHeaderLabels(
        {tr("Time"), tr("Event"), tr("Port"), tr("What")});
    log_view_ = make_table(log_model_, QStringLiteral("remoteLog"),
                           tr("What the other computer reports"), this);
    log_view_->setSelectionMode(QAbstractItemView::SingleSelection);
    layout->addWidget(log_view_, 1);

    log_note_ = make_caption({}, this);
    log_note_->setObjectName(QStringLiteral("remoteLogNote"));
    layout->addWidget(log_note_);

    auto* close = new QPushButton(tr("Close"), this);
    close->setAccessibleName(tr("Close"));
    close->setMinimumHeight(kTarget);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    auto* footer = new QHBoxLayout();
    footer->addStretch(1);
    footer->addWidget(close);
    layout->addLayout(footer);

    refresh_timer_ = new QTimer(this);
    refresh_timer_->setSingleShot(true);
    refresh_timer_->setInterval(250);
    connect(refresh_timer_, &QTimer::timeout, this,
            [this]
            {
                if (ports_refresh_wanted_ && state_ == link_state::connected)
                {
                    ports_refresh_wanted_ = false;
                    ask(purpose::ports, QStringLiteral("ports.list"), {});
                }
            });

    connect(&backend_, &PluginBackend::remote_answered, this,
            &RemoteDialog::answered);
    connect(&backend_, &PluginBackend::remote_events, this,
            &RemoteDialog::events);
    connect(&backend_, &PluginBackend::remote_state_changed, this,
            [this] { refresh_availability(); });
    connect(&backend_, &PluginBackend::snapshot_changed, this,
            [this] { refresh_availability(); });
    connect(ports_view_->selectionModel(),
            &QItemSelectionModel::selectionChanged, this,
            [this] { update_controls(); });
    connect(bytes_, &QLineEdit::textChanged, this,
            [this] { update_controls(); });
    connect(name_, &QLineEdit::textChanged, this,
            [this] { update_controls(); });
    connect(send_, &QPushButton::clicked, this, [this] { send_clicked(); });
    connect(create_, &QPushButton::clicked, this, [this] { create_clicked(); });
    connect(remove_, &QPushButton::clicked, this, [this] { remove_clicked(); });
    connect(link_, &QPushButton::clicked, this, [this] { link_clicked(); });
    connect(traffic_, &QCheckBox::toggled, this,
            [this](bool on) { traffic_toggled(on); });

    refresh_availability();
}

void RemoteDialog::refresh_availability()
{
    supported_ = backend_.remote_supported();
    plugin_ready_ = supported_ && backend_.remote_ready();

    // What this computer says of the plugin.
    const plugin_snapshot_ptr snapshot = backend_.snapshot();
    const plugin_view* found = nullptr;
    if (snapshot)
    {
        for (const plugin_view& each : snapshot->plugins)
        {
            if (each.id == plugin_id_)
            {
                found = &each;
                break;
            }
        }
    }
    QString text;
    if (!supported_)
        text = tr("Not available in this build.");
    else if (found == nullptr)
        text = tr("The Remote plugin is not installed. It is part of the Pro "
                  "edition.");
    else
    {
        text = tr("Remote plugin: %1.").arg(state_text(found->state));
        if (found->has_adapter_state)
        {
            if (found->adapter_listening)
                text += QLatin1Char(' ') +
                        tr("This computer waits for the other one at %1.")
                            .arg(plain_text(found->adapter_address));
            else
                text += QLatin1Char(' ') +
                        tr("This computer is not waiting for the other one.");
        }
        const QString status = plain_text(found->status_text);
        if (!status.isEmpty())
            text += QLatin1Char(' ') +
                    tr("The plugin says: %1").arg(quoted(status));
        if (!plugin_ready_)
            text += QLatin1Char(' ') +
                    tr("It is not running, so this window cannot reach the "
                       "other computer. Switch it on in Plugins.");
    }
    this_computer_->setText(text);

    if (!plugin_ready_ && state_ != link_state::not_connected)
    {
        // The plugin went: nothing more will come.
        state_ = link_state::not_connected;
        waiting_.clear();
        other_computer_->setText(tr("Not connected."));
    }
    else if (state_ == link_state::not_connected)
    {
        other_computer_->setText(tr("Not connected."));
    }
    update_controls();
}

void RemoteDialog::update_controls()
{
    const bool connected = state_ == link_state::connected;
    const QStringList chosen = selected_ids();
    connect_->setText(connected ? tr("Disconnect") : tr("Connect"));
    connect_->setAccessibleName(connect_->text());
    connect_->setEnabled(
        connected || (plugin_ready_ && state_ == link_state::not_connected));
    const bool bytes_ok = remote_hex_bytes(bytes_->text()).has_value();
    send_->setEnabled(connected && chosen.size() == 1 && bytes_ok);
    create_->setEnabled(connected && !name_->text().trimmed().isEmpty());
    remove_->setEnabled(connected && chosen.size() == 1);
    link_->setEnabled(connected && chosen.size() == 2);
    traffic_->setEnabled(connected);
    const QString off = !supported_ ? tr("Not available in this build")
                                    : tr("Connect to the other computer first");
    for (QPushButton* each : {send_, create_, remove_, link_})
        each->setToolTip(each->isEnabled() ? QString() : off);
    if (!supported_)
        connect_->setToolTip(tr("Not available in this build"));
    else if (!plugin_ready_)
        connect_->setToolTip(tr("The Remote plugin is not running"));
    else
        connect_->setToolTip(QString());
}

void RemoteDialog::say(const QString& text, bool failed)
{
    result_->setText(text);
    result_->setProperty("failed", failed);
    polish(result_);
    announce_name_change(result_);
}

QStringList RemoteDialog::selected_ids() const
{
    QStringList ids;
    const QModelIndexList rows = ports_view_->selectionModel()->selectedRows();
    for (const QModelIndex& row : rows)
    {
        const QStandardItem* item = ports_model_->item(row.row(), 0);
        if (item != nullptr)
            ids << item->data(Qt::UserRole).toString();
    }
    return ids;
}

QString RemoteDialog::name_of(const QString& id) const
{
    return names_.value(id, id);
}

void RemoteDialog::ask(purpose what, const QString& call,
                       const QJsonObject& args, const QByteArray& payload,
                       const QString& subject)
{
    const quint64 number =
        backend_.remote_call(call, compact(args), payload, kWait);
    if (number == 0)
    {
        say(tr("Not available in this build."), true);
        if (what == purpose::status)
        {
            state_ = link_state::not_connected;
            update_controls();
        }
        return;
    }
    pending entry;
    entry.what = what;
    entry.subject = subject;
    entry.bytes = static_cast<int>(payload.size());
    waiting_.insert(number, entry);
}

void RemoteDialog::connect_clicked()
{
    if (state_ == link_state::connected)
    {
        disconnect_now();
        return;
    }
    if (state_ != link_state::not_connected)
        return;
    state_ = link_state::connecting;
    other_computer_->setText(tr("Connecting..."));
    say(QString());
    update_controls();
    ask(purpose::status, QStringLiteral("status"), {});
}

void RemoteDialog::disconnect_now()
{
    // The plugin keeps the connection for as long as the other computer
    // allows; telling it to stop sending is enough.
    if (traffic_->isChecked())
    {
        const QSignalBlocker block(traffic_);
        traffic_->setChecked(false);
        ask(purpose::traffic_off, QStringLiteral("traffic.unsubscribe"), {});
    }
    ask(purpose::unsubscribe, QStringLiteral("events.unsubscribe"), {});
    state_ = link_state::not_connected;
    ports_refresh_wanted_ = false;
    other_computer_->setText(tr("Not connected."));
    say(tr("Disconnected."));
    update_controls();
}

void RemoteDialog::answered(const plugin_remote_answer& answer)
{
    const auto found = waiting_.find(answer.request);
    if (found == waiting_.end())
        return;
    const pending entry = found.value();
    waiting_.erase(found);

    if (!answer.answered)
    {
        const QString why = remote_error_text(answer.error_value);
        switch (entry.what)
        {
        case purpose::status:
        case purpose::subscribe:
            state_ = link_state::not_connected;
            other_computer_->setText(tr("Not connected."));
            say(why, true);
            break;
        case purpose::traffic_on:
        {
            const QSignalBlocker block(traffic_);
            traffic_->setChecked(false);
            say(why, true);
            break;
        }
        case purpose::unsubscribe:
        case purpose::traffic_off:
            break;
        default:
            say(why, true);
            break;
        }
        update_controls();
        return;
    }

    switch (entry.what)
    {
    case purpose::status:
    {
        const auto status = read_remote_status(answer.result);
        if (!status)
        {
            state_ = link_state::not_connected;
            other_computer_->setText(tr("Not connected."));
            say(tr("The other computer sent something Studio does not "
                   "understand."),
                true);
            break;
        }
        other_computer_->setText(remote_status_text(*status));
        ask(purpose::ports, QStringLiteral("ports.list"), {});
        QJsonObject args;
        args.insert(QStringLiteral("interval_ms"), kReportInterval);
        ask(purpose::subscribe, QStringLiteral("events.subscribe"), args);
        break;
    }
    case purpose::ports:
    {
        const auto ports = read_remote_ports(answer.result);
        if (ports)
            show_ports(*ports);
        else
            say(tr("The other computer sent something Studio does not "
                   "understand."),
                true);
        break;
    }
    case purpose::subscribe:
        state_ = link_state::connected;
        say(tr("Connected. What the other computer reports is listed below."));
        break;
    case purpose::send:
        say(tr("Sent %1 bytes to %2.")
                .arg(entry.bytes)
                .arg(quoted(entry.subject)));
        break;
    case purpose::create:
        say(tr("Made the port %1.").arg(quoted(entry.subject)));
        ask(purpose::ports, QStringLiteral("ports.list"), {});
        break;
    case purpose::remove:
        say(tr("Removed %1.").arg(quoted(entry.subject)));
        ask(purpose::ports, QStringLiteral("ports.list"), {});
        break;
    case purpose::link:
        say(tr("Linked %1.").arg(entry.subject));
        ask(purpose::ports, QStringLiteral("ports.list"), {});
        break;
    case purpose::traffic_on:
        say(tr("Showing the bytes of the traffic."));
        break;
    case purpose::traffic_off:
    case purpose::unsubscribe:
        break;
    }
    update_controls();
}

void RemoteDialog::show_ports(const remote_ports& ports)
{
    const QStringList chosen = selected_ids();
    ports_revision_ = ports.revision;
    names_.clear();
    ports_model_->setRowCount(0);
    ports_model_->setRowCount(static_cast<int>(ports.ports.size()));
    int row = 0;
    for (const remote_port& port : ports.ports)
    {
        names_.insert(port.id, port.name);
        const QStringList cells = {port.name, port.kind, port.state,
                                   QString::number(port.bytes_rx),
                                   QString::number(port.bytes_tx)};
        for (int column = 0; column < cells.size(); ++column)
        {
            auto* item = new QStandardItem(cells[column]);
            item->setData(port.id, Qt::UserRole);
            ports_model_->setItem(row, column, item);
        }
        ++row;
    }
    for (int index = 0; index < ports_model_->rowCount(); ++index)
    {
        if (chosen.contains(
                ports_model_->item(index, 0)->data(Qt::UserRole).toString()))
            ports_view_->selectionModel()->select(
                ports_model_->index(index, 0),
                QItemSelectionModel::Select | QItemSelectionModel::Rows);
    }
    update_controls();
}

void RemoteDialog::ask_ports_soon()
{
    ports_refresh_wanted_ = true;
    if (!refresh_timer_->isActive())
        refresh_timer_->start();
}

void RemoteDialog::events(const QList<plugin_remote_event>& incoming,
                          quint64 dropped)
{
    if (state_ == link_state::not_connected)
        return;
    left_out_ += dropped;
    for (const plugin_remote_event& each : incoming)
    {
        const auto frame = read_remote_batch(each.event, each.data, names_);
        if (!frame)
            continue;
        left_out_ += frame->dropped;
        if (frame->revision != ports_revision_)
            ask_ports_soon();
        for (const remote_log_line& line : frame->lines)
        {
            const int row = log_model_->rowCount();
            log_model_->setRowCount(row + 1);
            log_model_->setItem(row, 0,
                                new QStandardItem(QLocale().toString(
                                    line.time.time(), QLocale::ShortFormat)));
            log_model_->setItem(row, 1, new QStandardItem(line.kind));
            log_model_->setItem(row, 2, new QStandardItem(line.port));
            log_model_->setItem(row, 3, new QStandardItem(line.text));
        }
    }
    if (log_model_->rowCount() > kMaxLogRows)
        log_model_->removeRows(0, log_model_->rowCount() - kMaxLogRows);
    log_view_->scrollToBottom();
    log_note_->setText(
        left_out_ == 0
            ? QString()
            : tr("%1 reports were left out to keep up.").arg(left_out_));
}

void RemoteDialog::send_clicked()
{
    const QStringList chosen = selected_ids();
    const auto payload = remote_hex_bytes(bytes_->text());
    if (chosen.size() != 1 || !payload)
        return;
    QJsonObject args;
    args.insert(QStringLiteral("port"), chosen.front());
    ask(purpose::send, QStringLiteral("ports.send"), args, *payload,
        name_of(chosen.front()));
}

void RemoteDialog::create_clicked()
{
    const QString name = name_->text().trimmed();
    if (name.isEmpty())
        return;
    QJsonObject args;
    args.insert(QStringLiteral("name"), name);
    ask(purpose::create, QStringLiteral("ports.create"), args, {}, name);
    name_->clear();
}

void RemoteDialog::remove_clicked()
{
    const QStringList chosen = selected_ids();
    if (chosen.size() != 1)
        return;
    const QString name = name_of(chosen.front());
    if (!confirm_ || !confirm_(name))
        return;
    QJsonObject args;
    args.insert(QStringLiteral("port"), chosen.front());
    ask(purpose::remove, QStringLiteral("ports.remove"), args, {}, name);
}

void RemoteDialog::link_clicked()
{
    const QStringList chosen = selected_ids();
    if (chosen.size() != 2)
        return;
    QJsonObject args;
    args.insert(QStringLiteral("first"), chosen[0]);
    args.insert(QStringLiteral("second"), chosen[1]);
    ask(purpose::link, QStringLiteral("links.connect"), args, {},
        tr("%1 and %2")
            .arg(quoted(name_of(chosen[0])), quoted(name_of(chosen[1]))));
}

void RemoteDialog::traffic_toggled(bool on)
{
    if (state_ != link_state::connected)
        return;
    QJsonObject args;
    if (on)
        args.insert(QStringLiteral("interval_ms"), kReportInterval);
    ask(on ? purpose::traffic_on : purpose::traffic_off,
        on ? QStringLiteral("traffic.subscribe")
           : QStringLiteral("traffic.unsubscribe"),
        args);
}

int RemoteDialog::port_count() const
{
    return ports_model_->rowCount();
}

QString RemoteDialog::port_cell(int row, int column) const
{
    const QStandardItem* item = ports_model_->item(row, column);
    return item == nullptr ? QString() : item->text();
}

int RemoteDialog::log_count() const
{
    return log_model_->rowCount();
}

QString RemoteDialog::log_cell(int row, int column) const
{
    const QStandardItem* item = log_model_->item(row, column);
    return item == nullptr ? QString() : item->text();
}

QString RemoteDialog::this_computer_text() const
{
    return this_computer_->text();
}

QString RemoteDialog::other_computer_text() const
{
    return other_computer_->text();
}

QString RemoteDialog::result_text() const
{
    return result_->text();
}

} // namespace vss::gui::support
