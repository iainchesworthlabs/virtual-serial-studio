//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "support/remote_model.hpp"

#include "support/plugin_text.hpp"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QMap>
#include <QStringList>

#include <algorithm>

namespace vss::gui::support
{
namespace
{

constexpr qsizetype most_hex_bytes = 65536;
/// The most bytes of an event's data shown in one line of the log.
constexpr qsizetype most_shown_bytes = 16;

std::optional<QJsonObject> object_of(const QByteArray& json)
{
    QJsonParseError failed;
    const QJsonDocument document = QJsonDocument::fromJson(json, &failed);
    if (failed.error != QJsonParseError::NoError || !document.isObject())
        return std::nullopt;
    return document.object();
}

/// A whole number from 0 up, as the control API writes them.
quint64 number_of(const QJsonValue& value)
{
    if (!value.isDouble())
        return 0;
    const double number = value.toDouble();
    if (number < 0)
        return 0;
    return static_cast<quint64>(number);
}

QString text_of(const QJsonObject& object, const char* key)
{
    const QJsonValue value = object.value(QLatin1String(key));
    return value.isString() ? plain_text(value.toString()) : QString();
}

QStringList texts_of(const QJsonValue& value)
{
    QStringList out;
    if (!value.isArray())
        return out;
    for (const QJsonValue item : value.toArray())
    {
        if (item.isString())
            out << plain_text(item.toString());
    }
    return out;
}

remote_port read_port(const QJsonObject& object)
{
    remote_port port;
    port.id = text_of(object, "id");
    port.name = text_of(object, "name");
    port.kind = text_of(object, "kind");
    port.state = text_of(object, "state");
    port.open = object.value(QLatin1String("open")).toBool(false);
    port.bytes_rx = number_of(object.value(QLatin1String("bytes_rx")));
    port.bytes_tx = number_of(object.value(QLatin1String("bytes_tx")));
    return port;
}

QString hex_of(const QByteArray& bytes, qsizetype from, qsizetype count)
{
    const qsizetype shown = std::min(count, most_shown_bytes);
    QString text =
        QString::fromLatin1(bytes.mid(from, shown).toHex(' ').toUpper());
    if (shown < count)
        text += QStringLiteral(" ...");
    return text;
}

} // namespace

std::optional<remote_status> read_remote_status(const QByteArray& reply)
{
    const auto object = object_of(reply);
    if (!object || object->value(QLatin1String("reply")).toString() !=
                       QLatin1String("status"))
        return std::nullopt;
    const QJsonValue agent = object->value(QLatin1String("agent"));
    const QJsonValue licence = object->value(QLatin1String("licence"));
    if (!agent.isObject() || !licence.isObject())
        return std::nullopt;
    remote_status out;
    out.agent_running =
        agent.toObject().value(QLatin1String("running")).toBool(false);
    out.agent_version = text_of(agent.toObject(), "version");
    out.edition = text_of(licence.toObject(), "edition");
    out.licence_state = text_of(licence.toObject(), "state");
    out.uptime_ms = number_of(object->value(QLatin1String("uptime_ms")));
    out.sessions = number_of(object->value(QLatin1String("sessions")));
    return out;
}

std::optional<remote_ports> read_remote_ports(const QByteArray& reply)
{
    const auto object = object_of(reply);
    if (!object ||
        object->value(QLatin1String("reply")).toString() !=
            QLatin1String("ports") ||
        !object->value(QLatin1String("ports")).isArray())
        return std::nullopt;
    remote_ports out;
    out.revision = number_of(object->value(QLatin1String("revision")));
    for (const QJsonValue item :
         object->value(QLatin1String("ports")).toArray())
    {
        if (item.isObject())
            out.ports.push_back(read_port(item.toObject()));
    }
    for (const QJsonValue item :
         object->value(QLatin1String("links")).toArray())
    {
        if (!item.isObject())
            continue;
        const QJsonObject each = item.toObject();
        remote_link link;
        link.id = text_of(each, "id");
        link.mode = text_of(each, "mode");
        link.sources = texts_of(each.value(QLatin1String("sources")));
        link.targets = texts_of(each.value(QLatin1String("targets")));
        link.bytes = number_of(each.value(QLatin1String("bytes")));
        out.links.push_back(std::move(link));
    }
    return out;
}

std::optional<remote_frame>
read_remote_batch(const QByteArray& event, const QByteArray& data,
                  const QMap<QString, QString>& names)
{
    const auto object = object_of(event);
    if (!object || object->value(QLatin1String("event")).toString() !=
                       QLatin1String("batch"))
        return std::nullopt;
    remote_frame out;
    out.revision = number_of(object->value(QLatin1String("revision")));
    out.dropped = number_of(object->value(QLatin1String("dropped")));
    const QJsonObject time = object->value(QLatin1String("time")).toObject();
    const QDateTime when = QDateTime::fromMSecsSinceEpoch(
        static_cast<qint64>(number_of(time.value(QLatin1String("wall_ms")))));
    qsizetype cursor = 0;
    for (const QJsonValue item :
         object->value(QLatin1String("events")).toArray())
    {
        if (!item.isObject())
            continue;
        const QJsonObject each = item.toObject();
        remote_log_line line;
        line.time = when;
        line.kind = text_of(each, "kind");
        line.port = text_of(each, "port");
        if (line.kind.isEmpty())
            continue;
        const QString port_name = names.value(line.port, line.port);
        const quint64 size = number_of(each.value(QLatin1String("size")));
        const quint64 stored = number_of(each.value(QLatin1String("stored")));
        const QString direction = text_of(each, "direction");
        const QString message = text_of(each, "message");
        const QString error = text_of(each, "error");
        QStringList parts;
        if (line.kind == QLatin1String("data"))
        {
            parts << (direction == QLatin1String("tx")
                          ? QCoreApplication::translate("RemoteModel",
                                                        "Sent %1 bytes")
                                .arg(size)
                          : QCoreApplication::translate("RemoteModel",
                                                        "Received %1 bytes")
                                .arg(size));
        }
        else if (size != 0)
        {
            parts << QCoreApplication::translate("RemoteModel", "%1 bytes")
                         .arg(size);
        }
        if (!message.isEmpty())
            parts << message;
        if (!error.isEmpty())
            parts << error;
        // The bytes lie in the blob in order. A frame that names more than
        // the blob holds is shown without them.
        if (stored != 0 &&
            cursor + static_cast<qsizetype>(stored) <= data.size())
        {
            parts << hex_of(data, cursor, static_cast<qsizetype>(stored));
        }
        cursor += static_cast<qsizetype>(
            std::min<quint64>(stored, static_cast<quint64>(data.size())));
        line.text = parts.join(QStringLiteral(": "));
        line.port = port_name;
        out.lines.push_back(std::move(line));
    }
    return out;
}

QString remote_error_text(const QString& value)
{
    if (value == QLatin1String("forbidden"))
        return QCoreApplication::translate(
            "RemoteModel",
            "The other computer does not allow this. Change what it "
            "allows in the Remote plugin on that computer.");
    if (value == QLatin1String("unauthenticated"))
        return QCoreApplication::translate(
            "RemoteModel",
            "The other computer does not know this computer. Pair them "
            "again.");
    if (value == QLatin1String("unavailable"))
        return QCoreApplication::translate(
            "RemoteModel", "Studio on the other computer is not running.");
    if (value == QLatin1String("plugin_unavailable"))
        return QCoreApplication::translate(
            "RemoteModel",
            "The Remote plugin is not running on this computer.");
    if (value == QLatin1String("timeout"))
        return QCoreApplication::translate(
            "RemoteModel", "The other computer did not answer in time.");
    if (value == QLatin1String("refused"))
        return QCoreApplication::translate(
            "RemoteModel",
            "This computer is not paired to connect. Pair it with the "
            "other computer in the Remote plugin.");
    if (value == QLatin1String("unsupported"))
        return QCoreApplication::translate(
            "RemoteModel",
            "The other computer, or the plugin, does not do this.");
    if (value == QLatin1String("busy"))
        return QCoreApplication::translate(
            "RemoteModel",
            "Too many requests are waiting. Try again in a moment.");
    if (value == QLatin1String("not_found"))
        return QCoreApplication::translate(
            "RemoteModel",
            "The other computer has no such port or link any more.");
    if (value == QLatin1String("invalid_argument") ||
        value == QLatin1String("bad_request"))
        return QCoreApplication::translate(
            "RemoteModel", "The other computer did not accept the request.");
    if (value == QLatin1String("conflict"))
        return QCoreApplication::translate(
            "RemoteModel", "The other computer already has something with that "
                           "name.");
    if (value == QLatin1String("limit_exceeded"))
        return QCoreApplication::translate(
            "RemoteModel",
            "The other computer is at a limit and refused the request.");
    return QCoreApplication::translate("RemoteModel", "The request failed.");
}

QString remote_status_text(const remote_status& status)
{
    QStringList parts;
    parts << (status.agent_running
                  ? QCoreApplication::translate("RemoteModel", "Studio %1")
                        .arg(status.agent_version)
                  : QCoreApplication::translate("RemoteModel",
                                                "Studio is not running"));
    if (status.edition == QLatin1String("pro"))
        parts << QCoreApplication::translate("RemoteModel", "Pro edition");
    else if (status.edition == QLatin1String("enterprise"))
        parts << QCoreApplication::translate("RemoteModel",
                                             "Enterprise edition");
    else if (status.edition == QLatin1String("community"))
        parts << QCoreApplication::translate("RemoteModel",
                                             "Community edition");
    if (status.licence_state == QLatin1String("valid") ||
        status.licence_state == QLatin1String("expiring") ||
        status.licence_state == QLatin1String("grace"))
        parts << QCoreApplication::translate("RemoteModel", "licence in force");
    const quint64 minutes = status.uptime_ms / 60000;
    parts << (minutes >= 60
                  ? QCoreApplication::translate("RemoteModel", "up %1 h %2 min")
                        .arg(minutes / 60)
                        .arg(minutes % 60)
                  : QCoreApplication::translate("RemoteModel", "up %1 min")
                        .arg(minutes));
    parts << QCoreApplication::translate("RemoteModel", "sessions: %1")
                 .arg(status.sessions);
    return parts.join(QStringLiteral(", "));
}

std::optional<QByteArray> remote_hex_bytes(const QString& text)
{
    QByteArray digits;
    for (const QChar c : text)
    {
        if (c == QLatin1Char(' ') || c == QLatin1Char(',') ||
            c == QLatin1Char(':') || c == QLatin1Char('-') ||
            c == QLatin1Char('\t'))
            continue;
        const char16_t unit = c.unicode();
        const bool digit = (unit >= u'0' && unit <= u'9') ||
                           (unit >= u'a' && unit <= u'f') ||
                           (unit >= u'A' && unit <= u'F');
        if (!digit)
            return std::nullopt;
        digits.append(static_cast<char>(unit));
    }
    if (digits.isEmpty() || digits.size() % 2 != 0 ||
        digits.size() / 2 > most_hex_bytes)
        return std::nullopt;
    return QByteArray::fromHex(digits);
}

} // namespace vss::gui::support
