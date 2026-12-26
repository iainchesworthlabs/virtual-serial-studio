//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Inspector's "Decoding" block: it names the decoder that reads the
// selected port and the plugin that provides it, lets the user change or stop
// it, offers "Decode as..." when nothing decodes the port, and follows the
// host without the port being selected again.
//

#include "test_framework.hpp"

#include "backend/fake_plugin_backend.hpp"
#include "backend/fake_studio_backend.hpp"
#include "panes/inspector_panel.hpp"

#include <QApplication>
#include <QLabel>
#include <QPushButton>

namespace
{

using namespace vss::gui;

constexpr const char* kPluginId = "com.example.protocol";

/// A plugin, available, with one decoder that is set up by naming the place.
plugin_view decoder_plugin(plugin_state state = plugin_state::available)
{
    plugin_view plugin;
    plugin.id = QString::fromLatin1(kPluginId);
    plugin.name = QStringLiteral("Protocol Pack");
    plugin.state = state;
    plugin_addition one;
    one.kind = plugin_addition_kind::link_behaviour;
    one.type_name = QStringLiteral("Modbus RTU");
    one.type_id = QStringLiteral("modbus-rtu");
    one.decoder = true;
    plugin_parameter_ask place;
    place.id = QStringLiteral("place");
    place.label = QStringLiteral("Place");
    place.place_name = true;
    one.asks.push_back(place);
    plugin.adds.push_back(one);
    return plugin;
}

struct decoding_fixture
{
    FakeStudioBackend backend;
    FakePluginBackend plugins;
    InspectorPanel panel{backend};
    vss::endpoint_id port = 0;
    vss::endpoint_id other = 0;

    decoding_fixture()
    {
        port = *backend.create_virtual_port(
            QStringLiteral("bus"), vss::virtual_port_kind::pty, true);
        other = *backend.create_virtual_port(
            QStringLiteral("spare"), vss::virtual_port_kind::pty, true);
        panel.set_plugin_backend(&plugins);
        panel.set_selected_port(port);
        QApplication::processEvents();
    }

    /// Delivers what the fake queued, as the event loop would.
    void settle()
    {
        plugins.flush();
        QApplication::processEvents();
    }

    void decode(const QString& place)
    {
        plugins.add_instance(QString::fromLatin1(kPluginId),
                             QStringLiteral("modbus-rtu"),
                             {{QStringLiteral("place"), place}});
        settle();
    }

    QWidget* block() { return panel.decoding_block(); }

    QPushButton* button(const char* name)
    {
        return panel.findChild<QPushButton*>(QString::fromLatin1(name));
    }

    QStringList texts()
    {
        QStringList out;
        for (QLabel* each : block()->findChildren<QLabel*>(
                 QStringLiteral("inspectorDecodingText")))
            out << each->text();
        return out;
    }
};

} // namespace

TEST_CASE("inspector decoding: nothing is shown where there is no decoder")
{
    decoding_fixture fixture;
    fixture.panel.set_advanced(true);
    REQUIRE(fixture.block()->isHidden());

    // A plugin with no decoder says nothing either.
    plugin_view plain = decoder_plugin();
    plain.adds.clear();
    fixture.plugins.set_plugins({plain});
    fixture.settle();
    REQUIRE(fixture.block()->isHidden());
    REQUIRE(fixture.button("inspectorDecodingStart") == nullptr);
}

TEST_CASE("inspector decoding: Decode as... is offered in Advanced, and asks "
          "for the port")
{
    decoding_fixture fixture;
    fixture.plugins.set_plugins({decoder_plugin()});
    fixture.settle();

    // Simple mode has no decoding, as the port's menu has none.
    REQUIRE(fixture.block()->isHidden());

    fixture.panel.set_advanced(true);
    REQUIRE(!fixture.block()->isHidden());
    QPushButton* start = fixture.button("inspectorDecodingStart");
    REQUIRE(start != nullptr);
    REQUIRE_EQ(start->text(), QStringLiteral("Decode as..."));
    REQUIRE(start->isEnabled());
    REQUIRE(fixture.button("inspectorDecodingChange") == nullptr);
    REQUIRE(fixture.button("inspectorDecodingStop") == nullptr);

    vss::endpoint_id asked = 0;
    QString asked_plugin = QStringLiteral("unset");
    quint64 asked_instance = 99;
    QObject::connect(&fixture.panel, &InspectorPanel::decode_requested,
                     [&](vss::endpoint_id id, const QString& plugin,
                         quint64 instance)
                     {
                         asked = id;
                         asked_plugin = plugin;
                         asked_instance = instance;
                     });
    start->click();
    REQUIRE_EQ(asked, fixture.port);
    REQUIRE(asked_plugin.isEmpty());
    REQUIRE_EQ(asked_instance, quint64{0});
}

TEST_CASE("inspector decoding: Decode as... is disabled with the reason while "
          "no decoder can be used")
{
    decoding_fixture fixture;
    fixture.panel.set_advanced(true);
    fixture.plugins.set_plugins({decoder_plugin(plugin_state::starting)});
    fixture.settle();

    QPushButton* start = fixture.button("inspectorDecodingStart");
    REQUIRE(start != nullptr);
    REQUIRE(!start->isEnabled());
    REQUIRE(start->toolTip().contains(QStringLiteral("starting")));

    // The same reason as the port's menu gives, and it goes when the plugin
    // is ready.
    fixture.plugins.set_plugins({decoder_plugin()});
    fixture.settle();
    start = fixture.button("inspectorDecodingStart");
    REQUIRE(start != nullptr);
    REQUIRE(start->isEnabled());
    REQUIRE(start->toolTip().isEmpty());
}

TEST_CASE("inspector decoding: a decoder that was added shows with its plugin, "
          "with no new selection")
{
    decoding_fixture fixture;
    fixture.panel.set_advanced(true);
    fixture.plugins.set_plugins({decoder_plugin()});
    fixture.settle();
    REQUIRE(fixture.button("inspectorDecodingStart") != nullptr);

    fixture.decode(QStringLiteral("bus"));
    REQUIRE(!fixture.block()->isHidden());
    REQUIRE_EQ(fixture.texts().size(), 1);
    REQUIRE_EQ(fixture.texts().front(), QStringLiteral("Modbus RTU"));
    // Decoding, so "Decode as..." is not what it offers.
    REQUIRE(fixture.button("inspectorDecodingStart") == nullptr);
    REQUIRE(fixture.button("inspectorDecodingChange") != nullptr);
    REQUIRE(fixture.button("inspectorDecodingStop") != nullptr);
    REQUIRE_EQ(fixture.button("inspectorDecodingStop")->text(),
               QStringLiteral("Stop decoding"));
    // It must not read as if it stopped the port, and a screen reader hears
    // the same words.
    REQUIRE(fixture.button("inspectorDecodingStop")
                ->accessibleName()
                .contains(QStringLiteral("Stop decoding")));
}

TEST_CASE("inspector decoding: what reads another port is not shown for this "
          "one")
{
    decoding_fixture fixture;
    fixture.panel.set_advanced(true);
    fixture.plugins.set_plugins({decoder_plugin()});
    fixture.decode(QStringLiteral("spare"));

    // `bus` has none: it is offered "Decode as...".
    REQUIRE(fixture.button("inspectorDecodingChange") == nullptr);
    REQUIRE(fixture.button("inspectorDecodingStart") != nullptr);

    fixture.panel.set_selected_port(fixture.other);
    QApplication::processEvents();
    REQUIRE_EQ(fixture.texts().size(), 1);
    REQUIRE(fixture.button("inspectorDecodingChange") != nullptr);
    REQUIRE(fixture.button("inspectorDecodingStart") == nullptr);

    fixture.panel.set_selected_port(fixture.port);
    QApplication::processEvents();
    REQUIRE(fixture.button("inspectorDecodingChange") == nullptr);
}

TEST_CASE("inspector decoding: what reads a port is shown in Simple mode too, "
          "without Decode as...")
{
    decoding_fixture fixture;
    fixture.plugins.set_plugins({decoder_plugin()});
    fixture.decode(QStringLiteral("bus"));
    REQUIRE(!fixture.block()->isHidden());
    REQUIRE(fixture.button("inspectorDecodingStop") != nullptr);

    fixture.button("inspectorDecodingStop")->click();
    fixture.settle();
    // Simple mode offers no "Decode as...", so nothing is left to say.
    REQUIRE(fixture.block()->isHidden());
}

TEST_CASE("inspector decoding: Stop decoding takes the decoder away and the "
          "block goes back to Decode as...")
{
    decoding_fixture fixture;
    fixture.panel.set_advanced(true);
    fixture.plugins.set_plugins({decoder_plugin()});
    fixture.decode(QStringLiteral("bus"));
    fixture.plugins.clear_requests();

    fixture.button("inspectorDecodingStop")->click();
    REQUIRE_EQ(fixture.plugins.count_of(plugin_request_kind::remove_instance),
               1);
    const auto& requests = fixture.plugins.requests();
    REQUIRE_EQ(requests.back().plugin_id, QString::fromLatin1(kPluginId));
    REQUIRE_EQ(requests.back().number, quint64{1});

    fixture.settle();
    REQUIRE(fixture.button("inspectorDecodingChange") == nullptr);
    REQUIRE(fixture.button("inspectorDecodingStop") == nullptr);
    REQUIRE(fixture.button("inspectorDecodingStart") != nullptr);
}

TEST_CASE("inspector decoding: Change... asks for the decoder it replaces")
{
    decoding_fixture fixture;
    fixture.panel.set_advanced(true);
    fixture.plugins.set_plugins({decoder_plugin()});
    fixture.decode(QStringLiteral("bus"));

    vss::endpoint_id asked = 0;
    QString asked_plugin;
    quint64 asked_instance = 0;
    QObject::connect(&fixture.panel, &InspectorPanel::decode_requested,
                     [&](vss::endpoint_id id, const QString& plugin,
                         quint64 instance)
                     {
                         asked = id;
                         asked_plugin = plugin;
                         asked_instance = instance;
                     });
    fixture.button("inspectorDecodingChange")->click();
    REQUIRE_EQ(asked, fixture.port);
    REQUIRE_EQ(asked_plugin, QString::fromLatin1(kPluginId));
    REQUIRE_EQ(asked_instance, quint64{1});
    // Asking changes nothing by itself: the window does it after the choice.
    REQUIRE(fixture.button("inspectorDecodingStop") != nullptr);
}

TEST_CASE("inspector decoding: a decoder of a plugin that is not running says "
          "so, and a decoder that goes leaves the block")
{
    decoding_fixture fixture;
    fixture.panel.set_advanced(true);
    fixture.plugins.set_plugins({decoder_plugin()});
    fixture.decode(QStringLiteral("bus"));
    REQUIRE(fixture.block()->findChildren<QLabel*>(
                           QStringLiteral("inspectorDecodingState"))
                .isEmpty());

    // The plugin stops: the instance is kept, as the Plugins page keeps it.
    plugin_view stopped = decoder_plugin(plugin_state::stopped);
    stopped.instances = fixture.plugins.snapshot()->plugins.front().instances;
    stopped.instances.front().state = plugin_instance_state::not_running;
    fixture.plugins.set_plugins({stopped});
    fixture.settle();
    const auto states = fixture.block()->findChildren<QLabel*>(
        QStringLiteral("inspectorDecodingState"));
    REQUIRE_EQ(states.size(), 1);
    REQUIRE_EQ(states.front()->text(), QStringLiteral("Not running"));
    REQUIRE(fixture.button("inspectorDecodingStop") != nullptr);

    // The plugin goes altogether: nothing reads the port, and nothing can.
    fixture.plugins.set_plugins({});
    fixture.settle();
    REQUIRE(fixture.block()->isHidden());
}

TEST_CASE("inspector decoding: a network port is told the same way")
{
    decoding_fixture fixture;
    fixture.panel.set_advanced(true);
    const auto network = fixture.backend.create_virtual_port(
        QStringLiteral("probe-net"), vss::virtual_port_kind::loopback, true);
    REQUIRE(network.has_value());
    connection_view connection;
    connection.target = QStringLiteral("tcp://10.0.0.9:9001");
    connection.phase = connect_phase::connected;
    fixture.backend.set_connection(*network, connection);
    fixture.plugins.set_plugins({decoder_plugin()});
    fixture.decode(QStringLiteral("probe-net"));

    fixture.panel.set_selected_port(*network);
    QApplication::processEvents();
    REQUIRE_EQ(fixture.texts().size(), 1);
    REQUIRE(fixture.texts().front().startsWith(QStringLiteral("Modbus RTU")));
    REQUIRE(fixture.button("inspectorDecodingChange") != nullptr);
}

TEST_CASE("inspector decoding: the plugin's own words are plain text")
{
    decoding_fixture fixture;
    fixture.panel.set_advanced(true);
    plugin_view plugin = decoder_plugin();
    plugin.name = QStringLiteral("<b>Bold</b>");
    fixture.plugins.set_plugins({plugin});
    fixture.decode(QStringLiteral("bus"));

    const auto labels = fixture.block()->findChildren<QLabel*>(
        QStringLiteral("inspectorDecodingText"));
    REQUIRE_EQ(labels.size(), 1);
    REQUIRE(labels.front()->textFormat() == Qt::PlainText);
}
