//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Remote computer window: the Studio side of the Remote control and
// monitoring plugin. It connects to the paired computer through the plugin,
// shows that computer's state and ports, lists what it reports as it
// happens, and, when that computer allows it, sends bytes and makes, removes
// and links ports there.
//
// Everything goes through `PluginBackend::remote_call`, one request of the
// control API at a time (docs/plugin-api-reference.md, "The other computer").
// The window never opens a connection and holds no credential. What the other
// computer allows is decided there: a refused request is shown in Studio's
// own words. Pairing and the settings of the plugin are on the Plugins page.
//
// Recording on the other computer is not offered: the gateway does not have
// `record.start`, `record.stop` and `record.fetch` yet, so the button is off
// with "Not available in this build".
//

#pragma once

#include "backend/plugin_backend.hpp"
#include "support/remote_model.hpp"

#include <QDialog>
#include <QHash>
#include <QJsonObject>
#include <QMap>

#include <functional>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QStandardItemModel;
class QTableView;
class QTimer;

namespace vss::gui::support
{

class RemoteDialog final : public QDialog
{
    Q_OBJECT

public:
    explicit RemoteDialog(PluginBackend& backend, QWidget* parent = nullptr);

    /// What the window is doing with the other computer.
    enum class link_state
    {
        not_connected,
        connecting,
        connected
    };

    link_state state() const noexcept { return state_; }

    /// Reads the plugin's state again, as at a change of the snapshot.
    void refresh_availability();

    // -- for tests and for the pictures
    int port_count() const;
    QString port_cell(int row, int column) const;
    int log_count() const;
    QString log_cell(int row, int column) const;
    QString this_computer_text() const;
    QString other_computer_text() const;
    QString result_text() const;
    QPushButton* connect_button() const noexcept { return connect_; }
    QPushButton* send_button() const noexcept { return send_; }
    QPushButton* create_button() const noexcept { return create_; }
    QPushButton* remove_button() const noexcept { return remove_; }
    QPushButton* link_button() const noexcept { return link_; }
    QPushButton* record_button() const noexcept { return record_; }
    QPushButton* plugins_button() const noexcept { return plugins_; }
    QCheckBox* traffic_check() const noexcept { return traffic_; }
    QLineEdit* bytes_edit() const noexcept { return bytes_; }
    QLineEdit* name_edit() const noexcept { return name_; }
    QTableView* ports_view() const noexcept { return ports_view_; }
    /// Asks the user before a port of the other computer is removed. A test
    /// sets one that answers at once.
    void set_confirm(std::function<bool(const QString& port_name)> confirm)
    {
        confirm_ = std::move(confirm);
    }

Q_SIGNALS:
    /// The user wants the Plugins page, on the Remote plugin.
    void plugins_requested(const QString& plugin_id);

private:
    enum class purpose
    {
        status,
        ports,
        subscribe,
        unsubscribe,
        traffic_on,
        traffic_off,
        send,
        create,
        remove,
        link
    };
    struct pending
    {
        purpose what = purpose::status;
        /// What the user was doing, for the line that says how it went.
        QString subject;
        int bytes = 0;
    };

    void connect_clicked();
    void disconnect_now();
    void ask(purpose what, const QString& call, const QJsonObject& args,
             const QByteArray& payload = {}, const QString& subject = {});
    void answered(const plugin_remote_answer& answer);
    void events(const QList<plugin_remote_event>& events, quint64 dropped);
    void show_ports(const remote_ports& ports);
    void ask_ports_soon();
    void send_clicked();
    void create_clicked();
    void remove_clicked();
    void link_clicked();
    void traffic_toggled(bool on);
    void update_controls();
    void say(const QString& text, bool failed = false);
    QStringList selected_ids() const;
    QString name_of(const QString& id) const;

    PluginBackend& backend_;
    link_state state_ = link_state::not_connected;
    QHash<quint64, pending> waiting_;
    QMap<QString, QString> names_;
    quint64 ports_revision_ = 0;
    quint64 left_out_ = 0;
    bool ports_refresh_wanted_ = false;
    bool plugin_ready_ = false;
    bool supported_ = false;
    QString plugin_id_;
    std::function<bool(const QString&)> confirm_;

    QLabel* this_computer_ = nullptr;
    QLabel* other_computer_ = nullptr;
    QLabel* result_ = nullptr;
    QLabel* log_note_ = nullptr;
    QPushButton* connect_ = nullptr;
    QPushButton* plugins_ = nullptr;
    QPushButton* send_ = nullptr;
    QPushButton* create_ = nullptr;
    QPushButton* remove_ = nullptr;
    QPushButton* link_ = nullptr;
    QPushButton* record_ = nullptr;
    QCheckBox* traffic_ = nullptr;
    QLineEdit* bytes_ = nullptr;
    QLineEdit* name_ = nullptr;
    QTableView* ports_view_ = nullptr;
    QStandardItemModel* ports_model_ = nullptr;
    QTableView* log_view_ = nullptr;
    QStandardItemModel* log_model_ = nullptr;
    QTimer* refresh_timer_ = nullptr;
};

} // namespace vss::gui::support
