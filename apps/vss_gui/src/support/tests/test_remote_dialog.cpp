//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Remote computer window and the replies it reads
// (docs/plugin-api-reference.md, "The other computer"). The fake plugin
// backend plays the Remote plugin: a test answers each request as the other
// computer would, and reads what the window asked.
//

#include "qt_wait.hpp"
#include "test_framework.hpp"

#include "backend/fake_plugin_backend.hpp"
#include "support/remote_dialog.hpp"
#include "support/remote_model.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QItemSelectionModel>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableView>

using namespace vss::gui;
using namespace vss::gui::support;

namespace
{

void settle()
{
    for (int round = 0; round < 4; ++round)
        QApplication::processEvents();
}

constexpr auto kStatus =
    R"({"reply":"status","uptime_ms":7380000,"sessions":2,)"
    R"("agent":{"running":true,"version":"1.0.0"},)"
    R"("licence":{"edition":"pro","state":"valid"}})";

constexpr auto kPorts =
    R"({"reply":"ports","revision":4,"ports":[)"
    R"({"id":"p_1","name":"Lab A","path":"","kind":"loopback","state":"open",)"
    R"("open":true,"bytes_rx":12,"bytes_tx":7},)"
    R"({"id":"p_2","name":"<b>Lab B</b>","path":"","kind":"loopback",)"
    R"("state":"open","open":true,"bytes_rx":0,"bytes_tx":0}],)"
    R"("links":[{"id":"l_1","mode":"duplex","sources":["p_1"],)"
    R"("targets":["p_2"],"bytes":19}]})";

plugin_view remote_plugin()
{
    plugin_view plugin;
    plugin.id = QStringLiteral("com.virtualserialstudio.remote");
    plugin.name = QStringLiteral("Remote control and monitoring");
    plugin.state = plugin_state::available;
    plugin.status_text = QStringLiteral("paired; connects when asked");
    plugin.has_adapter_state = true;
    plugin.adapter_listening = true;
    plugin.adapter_address = QStringLiteral("127.0.0.1:5000");
    plugin.adapter_protocol = QStringLiteral("vss-control/1");
    return plugin;
}

/// The window, a fake plugin backend and what is needed to play the other
/// computer.
struct rig
{
    FakePluginBackend backend;
    RemoteDialog dialog;

    rig() : dialog(backend)
    {
        backend.set_plugins({remote_plugin()});
        backend.flush();
        dialog.set_confirm([](const QString&) { return true; });
        dialog.show();
        settle();
    }

    /// The last request the window made, and answers it.
    const FakePluginBackend::remote_request& last() const
    {
        return backend.remote_requests().back();
    }

    void answer(const char* json)
    {
        backend.answer_remote(last().number, QByteArray(json));
        settle();
    }

    /// Connects, answering as a healthy other computer would.
    void connect_up()
    {
        dialog.connect_button()->click();
        REQUIRE_EQ(last().call, QStringLiteral("status"));
        answer(kStatus);
        // ports.list and events.subscribe follow.
        REQUIRE_EQ(backend.remote_requests().size(), std::size_t{3});
        REQUIRE_EQ(backend.remote_requests()[1].call,
                   QStringLiteral("ports.list"));
        REQUIRE_EQ(backend.remote_requests()[2].call,
                   QStringLiteral("events.subscribe"));
        backend.answer_remote(backend.remote_requests()[1].number,
                              QByteArray(kPorts));
        backend.answer_remote(backend.remote_requests()[2].number,
                              QByteArray(R"({"reply":"subscribed"})"));
        settle();
        backend.clear_remote_requests();
    }

    void select_rows(const QList<int>& rows)
    {
        auto* selection = dialog.ports_view()->selectionModel();
        selection->clearSelection();
        for (const int row : rows)
            selection->select(dialog.ports_view()->model()->index(row, 0),
                              QItemSelectionModel::Select |
                                  QItemSelectionModel::Rows);
        settle();
    }
};

QByteArray hex_of(const QString& text)
{
    const auto bytes = remote_hex_bytes(text);
    if (!bytes)
        throw vss_test::failure("the hex text was refused");
    return *bytes;
}

QByteArray batch(const char* events, quint64 revision = 4, quint64 dropped = 0)
{
    return QByteArray(R"({"event":"batch","seq":1,"revision":)") +
           QByteArray::number(revision) + R"(,"dropped":)" +
           QByteArray::number(dropped) +
           R"(,"time":{"mono_ns":5,"wall_ms":1700000000000},"events":)" +
           events + "}";
}

} // namespace

TEST_CASE("remote model: status, ports and links are read, and text from the "
          "other computer is plain")
{
    const auto status = read_remote_status(QByteArray(kStatus));
    REQUIRE(status.has_value());
    REQUIRE(status->agent_running);
    REQUIRE_EQ(status->agent_version, QStringLiteral("1.0.0"));
    REQUIRE_EQ(status->edition, QStringLiteral("pro"));
    REQUIRE_EQ(status->sessions, quint64{2});
    REQUIRE_EQ(remote_status_text(*status),
               QStringLiteral("Studio 1.0.0, Pro edition, licence in force, "
                              "up 2 h 3 min, sessions: 2"));

    const auto ports = read_remote_ports(QByteArray(kPorts));
    REQUIRE(ports.has_value());
    REQUIRE_EQ(ports->revision, quint64{4});
    REQUIRE_EQ(ports->ports.size(), 2);
    REQUIRE_EQ(ports->ports[0].bytes_rx, quint64{12});
    // Markup is only text.
    REQUIRE_EQ(ports->ports[1].name, QStringLiteral("<b>Lab B</b>"));
    REQUIRE_EQ(ports->links.size(), 1);
    REQUIRE_EQ(ports->links[0].targets, QStringList{QStringLiteral("p_2")});

    // A reply that is not the one asked for, or not JSON, is nothing.
    REQUIRE(!read_remote_status(QByteArray(kPorts)).has_value());
    REQUIRE(!read_remote_ports(QByteArray("not json")).has_value());
    REQUIRE(!read_remote_ports(QByteArray(R"({"reply":"ports"})")).has_value());
}

TEST_CASE("remote model: an event batch becomes lines, with the bytes of the "
          "blob in order")
{
    QMap<QString, QString> names;
    names.insert(QStringLiteral("p_1"), QStringLiteral("Lab A"));
    const QByteArray event = batch(
        R"([{"kind":"data","port":"p_1","direction":"rx","size":3,"stored":3},)"
        R"({"kind":"error","port":"p_1","error":"engine.not_open"},)"
        R"({"kind":"data","port":"p_9","direction":"tx","size":2,"stored":2},)"
        R"({"size":1}])");
    const QByteArray bytes("\x48\x65\x6C\x01\x02", 5);
    const auto frame = read_remote_batch(event, bytes, names);
    REQUIRE(frame.has_value());
    REQUIRE_EQ(frame->revision, quint64{4});
    // The event with no kind is left out.
    REQUIRE_EQ(frame->lines.size(), 3);
    REQUIRE_EQ(frame->lines[0].port, QStringLiteral("Lab A"));
    REQUIRE_EQ(frame->lines[0].text,
               QStringLiteral("Received 3 bytes: 48 65 6C"));
    REQUIRE_EQ(frame->lines[1].text, QStringLiteral("engine.not_open"));
    // A port the window has not listed yet is shown by its id.
    REQUIRE_EQ(frame->lines[2].port, QStringLiteral("p_9"));
    REQUIRE_EQ(frame->lines[2].text, QStringLiteral("Sent 2 bytes: 01 02"));

    // More bytes named than the blob holds: the line is shown without them.
    const auto short_blob = read_remote_batch(
        batch(R"([{"kind":"data","port":"p_1","size":9,"stored":9}])"),
        QByteArray("ab"), names);
    REQUIRE(short_blob.has_value());
    REQUIRE_EQ(short_blob->lines[0].text, QStringLiteral("Received 9 bytes"));

    // A frame that is not a batch is ignored.
    REQUIRE(!read_remote_batch(QByteArray(R"({"reply":"done"})"), {}, names)
                 .has_value());
}

TEST_CASE("remote model: every failure has Studio's own sentence, and the "
          "bytes to send are read as hex")
{
    for (const QString& value :
         {QStringLiteral("forbidden"), QStringLiteral("unauthenticated"),
          QStringLiteral("unavailable"), QStringLiteral("plugin_unavailable"),
          QStringLiteral("timeout"), QStringLiteral("refused"),
          QStringLiteral("unsupported"), QStringLiteral("busy"),
          QStringLiteral("not_found"), QStringLiteral("conflict")})
        REQUIRE(!remote_error_text(value).isEmpty());
    // What the other side calls the failure never reaches the sentence.
    REQUIRE_EQ(remote_error_text(QStringLiteral("engine.<script>")),
               QStringLiteral("The request failed."));

    REQUIRE_EQ(hex_of(QStringLiteral("48 65 6c 6C")), QByteArray("Hell"));
    REQUIRE_EQ(hex_of(QStringLiteral("0a:0B,ff")),
               QByteArray("\x0a\x0b\xff", 3));
    REQUIRE(!remote_hex_bytes(QString()).has_value());
    REQUIRE(!remote_hex_bytes(QStringLiteral("123")).has_value());
    REQUIRE(!remote_hex_bytes(QStringLiteral("0x12")).has_value());
    REQUIRE(!remote_hex_bytes(QString(qsizetype{65537} * 2, QLatin1Char('0')))
                 .has_value());
}

TEST_CASE("remote dialog: connecting asks for status, then ports and events, "
          "and shows what the other computer says")
{
    rig env;
    // Before connecting the window says where this computer stands.
    REQUIRE(env.dialog.this_computer_text().contains(
        QStringLiteral("waits for the other one at 127.0.0.1:5000")));
    REQUIRE(env.dialog.this_computer_text().contains(
        QStringLiteral("paired; connects when asked")));
    REQUIRE_EQ(env.dialog.other_computer_text(),
               QStringLiteral("Not connected."));
    REQUIRE(env.dialog.connect_button()->isEnabled());
    REQUIRE(!env.dialog.send_button()->isEnabled());

    env.connect_up();
    REQUIRE(env.dialog.state() == RemoteDialog::link_state::connected);
    REQUIRE(env.dialog.other_computer_text().contains(
        QStringLiteral("Studio 1.0.0")));
    REQUIRE_EQ(env.dialog.port_count(), 2);
    REQUIRE_EQ(env.dialog.port_cell(0, 0), QStringLiteral("Lab A"));
    REQUIRE_EQ(env.dialog.port_cell(0, 3), QStringLiteral("12"));
    REQUIRE_EQ(env.dialog.port_cell(1, 0), QStringLiteral("<b>Lab B</b>"));
    REQUIRE_EQ(env.dialog.connect_button()->text(),
               QStringLiteral("Disconnect"));

    // A report shows in the log with the port's name.
    env.backend.send_remote_event(
        batch(R"([{"kind":"data","port":"p_1","direction":"rx","size":4}])"));
    REQUIRE_EQ(env.dialog.log_count(), 1);
    REQUIRE_EQ(env.dialog.log_cell(0, 1), QStringLiteral("data"));
    REQUIRE_EQ(env.dialog.log_cell(0, 2), QStringLiteral("Lab A"));
    REQUIRE_EQ(env.dialog.log_cell(0, 3), QStringLiteral("Received 4 bytes"));

    // A newer setup of ports on the other computer asks for the list again.
    env.backend.send_remote_event(batch(R"([])", 5));
    REQUIRE(vss_test::wait_until(
        [&env] { return !env.backend.remote_requests().empty(); }));
    REQUIRE_EQ(env.last().call, QStringLiteral("ports.list"));

    // Frames left out by the window or by the other computer are counted.
    env.backend.send_remote_event(batch(R"([])", 4, 3), {}, 2);
    REQUIRE(env.dialog.findChild<QLabel*>(QStringLiteral("remoteLogNote"))
                ->text()
                .contains(QStringLiteral("5 reports were left out")));

    // Disconnecting stops the reports.
    env.backend.clear_remote_requests();
    env.dialog.connect_button()->click();
    REQUIRE_EQ(env.last().call, QStringLiteral("events.unsubscribe"));
    REQUIRE(env.dialog.state() == RemoteDialog::link_state::not_connected);
    REQUIRE_EQ(env.dialog.connect_button()->text(), QStringLiteral("Connect"));
}

TEST_CASE("remote dialog: send, make, remove and link ask the other computer "
          "and say how it went")
{
    rig env;
    env.connect_up();

    // Send needs one port and bytes.
    REQUIRE(!env.dialog.send_button()->isEnabled());
    env.select_rows({0});
    REQUIRE(!env.dialog.send_button()->isEnabled());
    env.dialog.bytes_edit()->setText(QStringLiteral("zz"));
    REQUIRE(!env.dialog.send_button()->isEnabled());
    env.dialog.bytes_edit()->setText(QStringLiteral("48 69"));
    REQUIRE(env.dialog.send_button()->isEnabled());
    env.dialog.send_button()->click();
    REQUIRE_EQ(env.last().call, QStringLiteral("ports.send"));
    REQUIRE_EQ(env.last().data, QByteArray("Hi"));
    REQUIRE_EQ(QJsonDocument::fromJson(env.last().args)
                   .object()
                   .value(QStringLiteral("port"))
                   .toString(),
               QStringLiteral("p_1"));
    env.answer(R"({"reply":"done"})");
    REQUIRE(env.dialog.result_text().contains(QStringLiteral("Sent 2 bytes")));

    // The other computer does not allow it: Studio says so in its own words.
    env.dialog.send_button()->click();
    env.backend.fail_remote(env.last().number, QStringLiteral("forbidden"),
                            QStringLiteral("a refusal in the other's words"));
    settle();
    REQUIRE(env.dialog.result_text().contains(
        QStringLiteral("does not allow this")));
    REQUIRE(
        !env.dialog.result_text().contains(QStringLiteral("other's words")));

    // Make a port.
    env.backend.clear_remote_requests();
    REQUIRE(!env.dialog.create_button()->isEnabled());
    env.dialog.name_edit()->setText(QStringLiteral("  Bench  "));
    REQUIRE(env.dialog.create_button()->isEnabled());
    env.dialog.create_button()->click();
    REQUIRE_EQ(env.last().call, QStringLiteral("ports.create"));
    REQUIRE_EQ(QJsonDocument::fromJson(env.last().args)
                   .object()
                   .value(QStringLiteral("name"))
                   .toString(),
               QStringLiteral("Bench"));
    env.answer(R"({"reply":"created","id":"p_3"})");
    // The list is asked for again.
    REQUIRE_EQ(env.last().call, QStringLiteral("ports.list"));

    // Link needs exactly two.
    env.backend.clear_remote_requests();
    env.select_rows({0});
    REQUIRE(!env.dialog.link_button()->isEnabled());
    env.select_rows({0, 1});
    REQUIRE(env.dialog.link_button()->isEnabled());
    REQUIRE(!env.dialog.remove_button()->isEnabled());
    env.dialog.link_button()->click();
    REQUIRE_EQ(env.last().call, QStringLiteral("links.connect"));
    const QJsonObject link_args =
        QJsonDocument::fromJson(env.last().args).object();
    REQUIRE_EQ(link_args.value(QStringLiteral("first")).toString(),
               QStringLiteral("p_1"));
    REQUIRE_EQ(link_args.value(QStringLiteral("second")).toString(),
               QStringLiteral("p_2"));
    env.answer(R"({"reply":"linked"})");

    // Remove asks first. No answer, nothing is sent.
    env.backend.clear_remote_requests();
    env.select_rows({1});
    env.dialog.set_confirm([](const QString&) { return false; });
    env.dialog.remove_button()->click();
    REQUIRE(env.backend.remote_requests().empty());
    QString asked;
    env.dialog.set_confirm(
        [&asked](const QString& name)
        {
            asked = name;
            return true;
        });
    env.dialog.remove_button()->click();
    REQUIRE_EQ(asked, QStringLiteral("<b>Lab B</b>"));
    REQUIRE_EQ(env.last().call, QStringLiteral("ports.remove"));
    env.answer(R"({"reply":"done"})");
    REQUIRE(env.dialog.result_text().contains(QStringLiteral("Removed")));
}

TEST_CASE("remote dialog: traffic bytes are asked for when the box is ticked")
{
    rig env;
    env.connect_up();
    env.dialog.traffic_check()->setChecked(true);
    REQUIRE_EQ(env.last().call, QStringLiteral("traffic.subscribe"));
    // The other computer does not allow reading bytes: the box goes back.
    env.backend.fail_remote(env.last().number, QStringLiteral("forbidden"));
    settle();
    REQUIRE(!env.dialog.traffic_check()->isChecked());
    REQUIRE(env.dialog.result_text().contains(
        QStringLiteral("does not allow this")));
}

TEST_CASE("remote dialog: a failed connection says why and leaves the window "
          "ready to try again")
{
    rig env;
    env.dialog.connect_button()->click();
    env.backend.fail_remote(env.last().number, QStringLiteral("unavailable"));
    settle();
    REQUIRE(env.dialog.state() == RemoteDialog::link_state::not_connected);
    REQUIRE(env.dialog.result_text().contains(
        QStringLiteral("Studio on the other computer is not running")));
    REQUIRE(env.dialog.connect_button()->isEnabled());

    // The plugin goes while connected: the window drops back.
    env.backend.clear_remote_requests();
    env.connect_up();
    env.backend.set_remote(true, false);
    settle();
    REQUIRE(env.dialog.state() == RemoteDialog::link_state::not_connected);
    REQUIRE(!env.dialog.connect_button()->isEnabled());
    REQUIRE(env.dialog.this_computer_text().contains(
        QStringLiteral("Switch it on in Plugins")));
}

TEST_CASE("remote dialog: a build that cannot relay shows everything off, and "
          "recording is never offered")
{
    FakePluginBackend backend;
    backend.set_plugins({remote_plugin()});
    backend.flush();
    backend.set_remote(false, false);
    RemoteDialog dialog(backend);
    dialog.show();
    settle();
    REQUIRE_EQ(dialog.this_computer_text(),
               QStringLiteral("Not available in this build."));
    REQUIRE(!dialog.connect_button()->isEnabled());
    REQUIRE_EQ(dialog.connect_button()->toolTip(),
               QStringLiteral("Not available in this build"));

    // Recording on the other computer is not built, even where the rest is.
    rig env;
    REQUIRE(!env.dialog.record_button()->isEnabled());
    REQUIRE_EQ(env.dialog.record_button()->toolTip(),
               QStringLiteral("Not available in this build"));
}

TEST_CASE("remote dialog: with no Remote plugin the window says so and asks "
          "for nothing")
{
    FakePluginBackend backend;
    backend.set_plugins({});
    backend.flush();
    RemoteDialog dialog(backend);
    dialog.show();
    settle();
    REQUIRE(
        dialog.this_computer_text().contains(QStringLiteral("not installed")));
    REQUIRE(backend.remote_requests().empty());
    // The button leads to the Plugins page, on the Remote plugin.
    QString asked;
    QObject::connect(&dialog, &RemoteDialog::plugins_requested,
                     [&asked](const QString& id) { asked = id; });
    dialog.plugins_button()->click();
    REQUIRE_EQ(asked, QStringLiteral("com.virtualserialstudio.remote"));
}
