//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include <QDateTime>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>

namespace vss
{
class studio;
}

namespace vss::debug
{
class server;
}

namespace vss::gui
{

class PluginBackend;

namespace support
{

/// The window's handle on the debug API (docs/debug-api.md): the one place
/// that turns the debug server on and off, asks the person about each program
/// that wants in, and tells the Settings page and the status bar what is
/// going on.
///
/// Debug access is off every time Studio starts and is never remembered.
/// While it is on a pipe that only this user can open exists, and a program
/// that uses it must be allowed by the person in a dialog first.  Nothing
/// leaves this computer.
class DebugAccess final : public QObject
{
    Q_OBJECT

public:
    static DebugAccess& instance();

    /// The studio and, when there is one, the plugin host that the answers
    /// come from.  Called once by the program, before the window shows.  A
    /// studio that was not given means debug access is not available (the
    /// gallery and the tests that make no studio).
    void attach(vss::studio& engine, PluginBackend* plugins);
    /// Turns debug access off and lets go of the studio and the plugin host,
    /// for a studio that ends before the program does.  For a test, whose
    /// studio is gone when it returns.
    void detach();
    bool available() const noexcept { return attached_.has_value(); }
    /// Where the audit log and the instance file go, in place of the user's
    /// state folder.  For a test, which must not write there.
    void use_directories(std::filesystem::path audit,
                         std::filesystem::path instances);

    bool enabled() const noexcept { return server_ != nullptr; }
    /// Turns it on.  False, with `last_error()`, when the pipe cannot be made.
    bool enable();
    /// Turns it off: every program is disconnected and the pipe is removed.
    void disable();

    /// The second switch: the bytes of traffic.  Needs debug access on, and
    /// turns itself off after ten minutes.
    bool traffic_on() const;
    void set_traffic(bool on);

    QString last_error() const { return error_; }
    /// One sentence for the Settings page and the chip's name.
    QString summary() const;
    /// A short phrase for the status bar chip, empty while it is off.
    QString chip_text() const;

    struct client_row
    {
        QString name;
        QString program;
        quint64 process = 0;
        QString scopes;
    };
    /// The programs that are connected, not the ones still waiting for an
    /// answer.
    QVector<client_row> clients() const;
    /// Disconnects every program and forgets which ones were allowed.
    void disconnect_all();

    /// A program as the Debug access tab lists it: one that waits for the
    /// person's answer, one that is connected, or one the person allowed
    /// until Studio quits that is not connected now.  (`vss_cli debug` is
    /// connected only while a command runs, so it is mostly the third.)
    struct program_row
    {
        enum class state
        {
            waiting,
            connected,
            allowed
        };
        state status = state::connected;
        /// The connection, for `disconnect_program`.  Zero for a program that
        /// is allowed and not connected.
        quint64 id = 0;
        QString name;
        /// The path the system reported: what an approval is kept by.
        QString program;
        quint64 process = 0;
        /// What it was allowed to do, in plain words, one phrase each.
        QStringList can;
        /// The scope names for a screen reader and the logs: `debug.read`.
        QString scopes;
        /// Whether it asked for and was given the traffic scope, and whether
        /// the traffic switch is on as well, which both are needed to read.
        bool has_traffic_scope = false;
        bool can_read_traffic = false;
        QDateTime since;
        quint64 requests = 0;
        QString last_operation;
        bool last_ok = true;
        QDateTime last_at;
    };
    /// Waiting first, then connected, then allowed.  Empty while it is off.
    QVector<program_row> programs() const;
    /// Closes one connection and forgets that its program was allowed, so it
    /// is asked again.  False when it has already gone.
    bool disconnect_program(quint64 id);
    /// Forgets that a program was allowed, and closes it if it is connected.
    bool withdraw_program(const QString& program);
    /// Whole seconds left on the traffic switch, zero while it is off.
    int traffic_seconds_left() const;

    /// Asks the window to show the Debug access tab.  What the status bar
    /// chip and the Settings page do; the window answers `tab_requested`.
    void request_tab() { Q_EMIT tab_requested(); }

Q_SIGNALS:
    void changed();
    void tab_requested();

private:
    DebugAccess();
    ~DebugAccess() override;
    void ask_person(const QString& name, const QString& program,
                    quint64 process, unsigned wanted,
                    std::function<void(unsigned, bool)> answer);

    /// What the answers come from.
    struct attachment
    {
        vss::studio* engine;
        PluginBackend* plugins;
    };

    std::optional<attachment> attached_;
    std::unique_ptr<vss::debug::server> server_;
    QString error_;
    std::filesystem::path audit_directory_;
    std::filesystem::path instance_directory_;
};

} // namespace support
} // namespace vss::gui
