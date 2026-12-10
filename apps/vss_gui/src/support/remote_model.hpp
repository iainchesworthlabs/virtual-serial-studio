//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the Remote computer window reads from the other computer, apart from
// the widgets, so a test can read every reply and every sentence. The other
// computer's frames are the control API's (docs/remote-control.md section 9).
// Every text in them is that computer's own and untrusted: it goes through
// `plain_text` before it is shown and is only ever the argument of a
// sentence.
//
// A reader is strict about the shape it needs and ignores what it does not
// know, as the control API's rules say a client must.
//

#pragma once

#include "backend/plugin_view.hpp"

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

#include <optional>

namespace vss::gui::support
{

/// What `status` said: the agent of the other computer and its licence.
struct remote_status
{
    bool agent_running = false;
    QString agent_version;
    QString edition;
    QString licence_state;
    quint64 uptime_ms = 0;
    quint64 sessions = 0;
};

struct remote_port
{
    QString id;
    QString name;
    QString kind;
    QString state;
    bool open = false;
    quint64 bytes_rx = 0;
    quint64 bytes_tx = 0;
};

struct remote_link
{
    QString id;
    QString mode;
    QStringList sources;
    QStringList targets;
    quint64 bytes = 0;
};

struct remote_ports
{
    quint64 revision = 0;
    QList<remote_port> ports;
    QList<remote_link> links;
};

/// One line of the window's log of what the other computer reported.
struct remote_log_line
{
    QDateTime time;
    /// The kind as the control API names it: `started`, `data`, `error`...
    QString kind;
    /// The id of the port, as the other computer sent it.
    QString port;
    /// A short line in Studio's words, with the other computer's text in it
    /// as plain text.
    QString text;
};

/// What one frame of the other computer was.
struct remote_frame
{
    /// The revision of the setup of ports in an event batch.
    quint64 revision = 0;
    /// Frames the other computer left out before this one.
    quint64 dropped = 0;
    QList<remote_log_line> lines;
};

std::optional<remote_status> read_remote_status(const QByteArray& reply);
std::optional<remote_ports> read_remote_ports(const QByteArray& reply);
/// An event batch. `names` maps the ids of ports to the names the log shows.
/// Nothing when `event` is not a batch (a frame this window does not know is
/// ignored).
std::optional<remote_frame>
read_remote_batch(const QByteArray& event, const QByteArray& data,
                  const QMap<QString, QString>& names);

/// The sentence for a failed request: the code of the control API or of the
/// plugin API, as `plugin_remote_answer::error_value` has it. The other
/// computer's own words never go into it.
QString remote_error_text(const QString& value);

/// "Studio 1.0.0, Pro edition, licence in force, up 3 h 12 min, 2 sessions".
QString remote_status_text(const remote_status& status);

/// Hex text such as `48 65 6C 6C 6F` or `48656c6c6f` to bytes. Nothing when it
/// is empty, has an odd number of digits, has a character that is not a hex
/// digit or a separator, or is over 65536 bytes.
std::optional<QByteArray> remote_hex_bytes(const QString& text);

} // namespace vss::gui::support
