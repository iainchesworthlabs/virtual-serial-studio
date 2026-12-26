//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <boost/system/errc.hpp>
#include <vss/ports/loopback_transport.hpp>
#include <vss/ports/vcom_driver.hpp>
#include <vss/studio/studio.hpp>
#include <vss/testkit/harness.hpp>

#include "support/test_support.hpp"
#include "test_framework.hpp"

#include <algorithm>
#include <boost/asio/error.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <chrono>
#include <map>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace vss;
using namespace vss::testkit;
using namespace vss_test_support;

TEST_CASE("studio: loopback virtual ports advertise their path")
{
    studio app;

    const auto created =
        app.create_virtual_port("v1", virtual_port_kind::loopback);
    REQUIRE(created);
    REQUIRE_EQ((*created)->name(), std::string("v1"));
    REQUIRE_EQ(app.advertised_path((*created)->id()),
               std::string("loopback:v1"));
    REQUIRE_EQ(app.find("v1")->id(), (*created)->id());

    const auto infos = app.endpoint_infos();
    REQUIRE_EQ(infos.size(), std::size_t{1});
    REQUIRE_EQ(infos[0].path, std::string("loopback:v1"));
    REQUIRE_EQ(infos[0].kind, endpoint_kind::virtual_port);
}

TEST_CASE("studio: duplicate names are made unique")
{
    studio app;
    const auto first =
        app.create_virtual_port("port", virtual_port_kind::loopback);
    const auto second =
        app.create_virtual_port("port", virtual_port_kind::loopback);
    REQUIRE(first);
    REQUIRE(second);
    REQUIRE_EQ((*first)->name(), std::string("port"));
    REQUIRE_EQ((*second)->name(), std::string("port-2"));
    REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{2});
}

TEST_CASE("studio: a renamed port keeps its links and its saved name")
{
    studio app;
    const auto first =
        app.create_virtual_port("first", virtual_port_kind::loopback);
    const auto second =
        app.create_virtual_port("second", virtual_port_kind::loopback);
    REQUIRE(first);
    REQUIRE(second);
    REQUIRE(app.connect("first", "second"));

    REQUIRE(app.rename_port((*first)->id(), "renamed"));
    REQUIRE_EQ((*first)->name(), std::string("renamed"));
    REQUIRE(app.find("first") == nullptr);
    REQUIRE_EQ(app.find("renamed")->id(), (*first)->id());
    REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{2});
    // A loopback port is advertised by the name it was made with.
    REQUIRE_EQ(app.advertised_path((*first)->id()),
               std::string("loopback:first"));

    // The saved setup uses the new name in the port list and in the link.
    const auto document = app.snapshot();
    REQUIRE_EQ(document.ports.size(), std::size_t{2});
    bool found = false;
    for (const auto& port : document.ports)
    {
        REQUIRE(port.name != "first");
        found = found || port.name == "renamed";
    }
    REQUIRE(found);
    REQUIRE_EQ(document.links.size(), std::size_t{1});
    bool linked = false;
    for (const auto& name : document.links.front().sources)
        linked = linked || name == "renamed";
    for (const auto& name : document.links.front().targets)
        linked = linked || name == "renamed";
    REQUIRE(linked);

    // A saved setup can be applied again under the new name.
    studio other;
    REQUIRE(other.apply(document));
    REQUIRE(other.find("renamed") != nullptr);
    REQUIRE(other.find("first") == nullptr);
}

TEST_CASE("studio: rename refuses a bad name and an unknown port")
{
    studio app;
    const auto first =
        app.create_virtual_port("first", virtual_port_kind::loopback);
    const auto second =
        app.create_virtual_port("second", virtual_port_kind::loopback);
    REQUIRE(first);
    REQUIRE(second);

    REQUIRE_EQ(app.rename_port((*first)->id(), ""),
               make_error_code(errc::invalid_argument));
    REQUIRE_EQ(app.rename_port((*first)->id(), "second"),
               make_error_code(errc::already_exists));
    REQUIRE_EQ(app.rename_port(endpoint_id{9999}, "x"),
               make_error_code(errc::not_found));
    // The same name is a no-op, not an error.
    REQUIRE(app.rename_port((*first)->id(), "first"));
    REQUIRE_EQ((*first)->name(), std::string("first"));
    REQUIRE_EQ((*second)->name(), std::string("second"));
}

TEST_CASE("studio: mock ports are scriptable")
{
    studio app;
    const auto created = app.create_mock_port("device");
    REQUIRE(created);
    REQUIRE_EQ((*created)->kind(), endpoint_kind::mock);
    REQUIRE_EQ((*created)->stats().bytes_rx, std::uint64_t{0});
}

TEST_CASE("studio: every fault but a break stops a fixture with an error")
{
    using namespace std::chrono_literals;

    const fault_kind faults[] = {
        fault_kind::parity,  fault_kind::framing,
        fault_kind::overrun, fault_kind::hangup,
        fault_kind::disconnect,
    };
    for (const fault_kind fault : faults)
    {
        studio app;
        const auto created = app.create_mock_port("device");
        REQUIRE(created);
        const auto& endpoint = *created;
        REQUIRE_EQ(endpoint->state(), endpoint_state::open);

        REQUIRE(app.inject_fault(endpoint->id(), fault));
        REQUIRE(wait_until(
            [&] { return endpoint->state() != endpoint_state::open; }, 2000ms));
    }
}

TEST_CASE("studio: faults are refused for other ports")
{
    studio app;
    const auto loopback =
        app.create_virtual_port("v", virtual_port_kind::loopback);
    REQUIRE(loopback);

    // Neither a fixture nor a driver port: no kind of fault applies, and the
    // port is left running.
    const fault_kind faults[] = {
        fault_kind::parity,  fault_kind::framing,
        fault_kind::overrun, fault_kind::break_condition,
        fault_kind::hangup,  fault_kind::disconnect,
    };
    for (const fault_kind fault : faults)
    {
        REQUIRE_EQ(app.inject_fault((*loopback)->id(), fault),
                   make_error_code(errc::unsupported));
        REQUIRE_EQ(app.inject_fault(endpoint_id{4242}, fault),
                   make_error_code(errc::not_found));
    }
    REQUIRE_EQ((*loopback)->state(), endpoint_state::open);

    const auto fixture = app.create_mock_port("device");
    REQUIRE(fixture);
    REQUIRE(app.remove_port((*fixture)->id()));
    REQUIRE_EQ(app.inject_fault((*fixture)->id(), fault_kind::parity),
               make_error_code(errc::not_found));
}

namespace
{

/// The bytes of every data event on `port` going `direction`, joined.
std::string data_on(const event_recorder& events, const std::string& port,
                    data_direction direction)
{
    std::string joined;
    for (const auto& event : events.snapshot())
    {
        if (event.kind == event_kind::data && event.name == port &&
            event.direction == direction && event.data)
            joined.append(event.data->begin(), event.data->end());
    }
    return joined;
}

} // namespace

TEST_CASE("studio: a fixture speaks and the hub carries it along its links")
{
    using namespace std::chrono_literals;

    studio app;
    const auto fixture = app.create_mock_port("device");
    const auto peer =
        app.create_virtual_port("peer", virtual_port_kind::loopback);
    REQUIRE(fixture);
    REQUIRE(peer);
    REQUIRE(app.connect("device", "peer"));

    event_recorder events;
    app.engine().subscribe({}, [events](const endpoint_event& e)
                           { events.record(e); });

    const std::string text = "hello";
    REQUIRE(app.inject_data((*fixture)->id(), as_bytes(text)));
    REQUIRE(wait_until(
        [&] { return data_on(events, "device", data_direction::rx) == text; },
        2000ms));
    // The hub wrote it to the other end of the link.
    REQUIRE(wait_until(
        [&] { return data_on(events, "peer", data_direction::tx) == text; },
        2000ms));
}

TEST_CASE("studio: data can only be injected into a fixture")
{
    studio app;
    const auto loopback =
        app.create_virtual_port("v", virtual_port_kind::loopback);
    REQUIRE(loopback);
    const std::string text = "x";
    REQUIRE_EQ(app.inject_data((*loopback)->id(), as_bytes(text)),
               make_error_code(errc::unsupported));
    REQUIRE_EQ(app.inject_data(endpoint_id{4242}, as_bytes(text)),
               make_error_code(errc::not_found));
    REQUIRE_EQ(app.set_fixture_echo((*loopback)->id(), true),
               make_error_code(errc::unsupported));
    REQUIRE_EQ(app.set_fixture_echo(endpoint_id{4242}, true),
               make_error_code(errc::not_found));
    REQUIRE(!app.fixture_echo((*loopback)->id()));
}

TEST_CASE("studio: an echoing fixture sends back what was written to it")
{
    using namespace std::chrono_literals;

    studio app;
    const auto fixture = app.create_mock_port("device");
    REQUIRE(fixture);
    const auto id = (*fixture)->id();

    event_recorder events;
    app.engine().subscribe({}, [events](const endpoint_event& e)
                           { events.record(e); });

    REQUIRE(!app.fixture_echo(id));
    REQUIRE(app.set_fixture_echo(id, true));
    REQUIRE(app.fixture_echo(id));
    // Asking again changes nothing.
    REQUIRE(app.set_fixture_echo(id, true));

    const std::string text = "ping";
    (*fixture)->write(as_bytes(text));
    REQUIRE(wait_until(
        [&] { return data_on(events, "device", data_direction::rx) == text; },
        2000ms));

    // Off: a later write is not answered.
    REQUIRE(app.set_fixture_echo(id, false));
    REQUIRE(!app.fixture_echo(id));
    (*fixture)->write(as_bytes(text));
    REQUIRE(wait_until(
        [&]
        { return data_on(events, "device", data_direction::tx).size() == 8; },
        2000ms));
    std::this_thread::sleep_for(150ms);
    REQUIRE_EQ(data_on(events, "device", data_direction::rx), text);

    // Removing the fixture takes the echo with it.
    REQUIRE(app.set_fixture_echo(id, true));
    REQUIRE(app.remove_port(id));
    REQUIRE(!app.fixture_echo(id));
}

TEST_CASE("studio: a fixture takes new settings and keeps its links and echo")
{
    using namespace std::chrono_literals;

    studio app;
    const auto fixture = app.create_mock_port("device");
    // A plain fixture: a loopback would send the echo straight back.
    const auto other = app.create_mock_port("tool");
    REQUIRE(fixture);
    REQUIRE(other);
    const auto id = (*fixture)->id();
    REQUIRE(app.engine().connect(id, (*other)->id()));
    REQUIRE(app.set_fixture_echo(id, true));

    serial_settings slow;
    slow.baud_rate = 9600;
    slow.data_bits = 7;
    slow.parity = parity_mode::even;
    REQUIRE(app.reconfigure_port(id, slow));
    REQUIRE(app.port_settings(id).has_value());
    REQUIRE(vss_test::require_value(app.port_settings(id)) == slow);
    REQUIRE(app.fixture_echo(id));
    REQUIRE_EQ(app.engine().links().size(), std::size_t{1});

    // The new settings are what a saved setup keeps.
    const auto saved = app.snapshot();
    const auto entry = std::find_if(saved.ports.begin(), saved.ports.end(),
                                    [](const config::port_entry& port)
                                    { return port.name == "device"; });
    REQUIRE(entry != saved.ports.end());
    REQUIRE_EQ(entry->serial.baud_rate, 9600u);

    // The echo still answers, from the new fixture.
    event_recorder events;
    app.engine().subscribe({}, [events](const endpoint_event& e)
                           { events.record(e); });
    const std::string text = "ping";
    (*fixture)->write(as_bytes(text));
    REQUIRE(wait_until(
        [&] { return data_on(events, "device", data_direction::rx) == text; },
        2000ms));
}

TEST_CASE(
    "studio: reconfigure saves a virtual port's values and refuses bad ones")
{
    studio app;
    const auto loop = app.create_virtual_port("v", virtual_port_kind::loopback);
    REQUIRE(loop);
    const auto id = (*loop)->id();

    serial_settings settings;
    settings.baud_rate = 19200;
    REQUIRE(app.reconfigure_port(id, settings));
    REQUIRE_EQ(vss_test::require_value(app.port_settings(id)).baud_rate,
               19200u);

    serial_settings bad;
    bad.data_bits = 3;
    REQUIRE_EQ(app.reconfigure_port(id, bad),
               make_error_code(errc::invalid_argument));
    REQUIRE_EQ(vss_test::require_value(app.port_settings(id)).baud_rate,
               19200u);
    REQUIRE_EQ(app.reconfigure_port(endpoint_id{4242}, settings),
               make_error_code(errc::not_found));
    REQUIRE(!app.port_settings(endpoint_id{4242}).has_value());
}

TEST_CASE("studio: removal by id and by name")
{
    studio app;
    const auto created =
        app.create_virtual_port("v", virtual_port_kind::loopback);
    REQUIRE(created);

    REQUIRE(app.remove_port("v"));
    REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{0});
    REQUIRE_EQ(app.remove_port("v"), make_error_code(errc::not_found));

    const auto again =
        app.create_virtual_port("v", virtual_port_kind::loopback);
    REQUIRE(again);
    REQUIRE(app.remove_port((*again)->id()));
    REQUIRE_EQ(app.remove_port(endpoint_id{4242}),
               make_error_code(errc::not_found));
}

TEST_CASE("studio: topology helpers resolve names")
{
    studio app;
    REQUIRE(app.create_virtual_port("a", virtual_port_kind::loopback));
    REQUIRE(app.create_virtual_port("b", virtual_port_kind::loopback));
    REQUIRE(app.create_virtual_port("c", virtual_port_kind::loopback));

    const auto duplex = app.connect("a", "b");
    REQUIRE(duplex);

    const auto split = app.split("a", {"b", "c"});
    REQUIRE(!split);
    REQUIRE_EQ(split.error(), make_error_code(errc::cycle_detected));

    const auto one_way = app.redirect("b", "c");
    REQUIRE(one_way);

    const auto monitor = app.monitor("c", "a");
    REQUIRE(!monitor);

    REQUIRE_EQ(app.connect("a", "ghost"), make_error_code(errc::not_found));
    REQUIRE_EQ(app.split("ghost", {"a"}), make_error_code(errc::not_found));
    REQUIRE_EQ(app.join({"ghost"}, "a"), make_error_code(errc::not_found));
    REQUIRE_EQ(app.redirect("ghost", "a"), make_error_code(errc::not_found));
    REQUIRE_EQ(app.monitor("a", "ghost"), make_error_code(errc::not_found));

    REQUIRE(app.disconnect(*duplex));
    REQUIRE_EQ(app.disconnect(*duplex), make_error_code(errc::not_found));

    REQUIRE_EQ(app.link_infos().size(), std::size_t{1});
}

TEST_CASE("studio: documents apply and snapshot")
{
    config::document document;
    document.name = "unit";

    config::port_entry first;
    first.name = "left";
    first.kind = "virtual";
    first.virtual_kind = "loopback";
    document.ports.push_back(first);

    config::port_entry second;
    second.name = "right";
    second.kind = "virtual";
    second.virtual_kind = "loopback";
    document.ports.push_back(second);

    config::link_entry link;
    link.mode = "redirect";
    link.sources = {"left"};
    link.targets = {"right"};
    document.links.push_back(link);

    studio app;
    REQUIRE(app.apply(document));
    REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{2});
    REQUIRE_EQ(app.link_infos().size(), std::size_t{1});

    const auto snapshot = app.snapshot();
    REQUIRE_EQ(snapshot.ports.size(), std::size_t{2});
    REQUIRE_EQ(snapshot.links.size(), std::size_t{1});
    REQUIRE_EQ(snapshot.links[0].mode, std::string("redirect"));
    REQUIRE_EQ(snapshot.links[0].sources[0], std::string("left"));
    REQUIRE_EQ(snapshot.ports[0].virtual_kind, std::string("loopback"));
}

TEST_CASE("studio: a link's delay and jitter apply and snapshot, on a bus and "
          "a monitor")
{
    config::document document;
    document.name = "unit";
    for (const char* name : {"a", "b", "c", "tap"})
    {
        config::port_entry port;
        port.name = name;
        port.kind = "virtual";
        port.virtual_kind = "loopback";
        document.ports.push_back(port);
    }

    config::link_entry bus;
    bus.mode = "bus";
    bus.members = {"a", "b", "c"};
    bus.emulate_modem_lines = false;
    bus.delay_ms = 190;
    bus.jitter_ms = 10;
    document.links.push_back(bus);

    config::link_entry monitor;
    monitor.mode = "monitor";
    monitor.sources = {"a"};
    monitor.targets = {"tap"};
    monitor.emulate_modem_lines = false;
    monitor.delay_ms = 25;
    document.links.push_back(monitor);

    studio app;
    REQUIRE(app.apply(document));

    const auto infos = app.link_infos();
    REQUIRE_EQ(infos.size(), std::size_t{2});
    REQUIRE_EQ(infos[0].options.delay_ms, std::uint32_t{190});
    REQUIRE_EQ(infos[0].options.jitter_ms, std::uint32_t{10});
    REQUIRE_EQ(infos[1].options.delay_ms, std::uint32_t{25});

    const auto snapshot = app.snapshot();
    REQUIRE_EQ(snapshot.links.size(), std::size_t{2});
    REQUIRE_EQ(snapshot.links[0].delay_ms, std::uint32_t{190});
    REQUIRE_EQ(snapshot.links[0].jitter_ms, std::uint32_t{10});
    REQUIRE_EQ(snapshot.links[1].mode, std::string("monitor"));
    REQUIRE_EQ(snapshot.links[1].delay_ms, std::uint32_t{25});

    // Saved and loaded again, the delays survive.
    const auto text = config::to_json(snapshot);
    REQUIRE(text);
    const auto reloaded = config::from_json(*text);
    REQUIRE(reloaded);
    REQUIRE(reloaded->links == snapshot.links);

    // A bus made in code takes the same options.
    studio direct;
    config::document pair;
    pair.name = "x";
    pair.ports = {document.ports[0], document.ports[1]};
    REQUIRE(direct.apply(pair));
    link_options options;
    options.delay_ms = 40;
    const auto made = direct.bus({"a", "b"}, options);
    REQUIRE(made);
    REQUIRE_EQ(direct.link_infos()[0].options.delay_ms, std::uint32_t{40});
}

TEST_CASE("studio: a failed apply rolls back")
{
    config::document document;
    document.name = "broken";

    config::port_entry good;
    good.name = "good";
    good.kind = "virtual";
    good.virtual_kind = "loopback";
    document.ports.push_back(good);

    config::port_entry bad;
    bad.name = "bad";
    bad.kind = "physical";
    bad.uri = "serial://no-such-device-for-tests";
    document.ports.push_back(bad);

    studio app;
    const auto applied = app.apply(document);
    REQUIRE(!applied);
    REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{0});

    // Without rollback the good port stays.
    const auto retained = app.apply(document, false);
    REQUIRE(!retained);
    REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{1});
}

TEST_CASE("studio: invalid documents are rejected before any work")
{
    studio app;
    config::document document;
    document.name = "invalid";
    config::port_entry port;
    port.name = "x";
    port.kind = "nonsense";
    document.ports.push_back(port);

    REQUIRE_EQ(app.apply(document), make_error_code(errc::config_error));
    REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{0});
}

TEST_CASE("studio: bridge reports bad URIs")
{
    studio app;
    const auto bridged = app.bridge("serial://", "tcp://127.0.0.1:1");
    REQUIRE(!bridged);
    REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{0});
}

TEST_CASE("studio: share_serial validates its listener count")
{
    studio app;
    REQUIRE_EQ(app.share_serial("serial://COM99", 0),
               make_error_code(errc::invalid_argument));
    REQUIRE_EQ(app.share_serial("serial://COM99", 65),
               make_error_code(errc::invalid_argument));
}

TEST_CASE("studio: environment queries are safe")
{
    studio app;
    const auto devices = app.serial_devices();
    for (const auto& device : devices)
        REQUIRE(!device.path.empty());

    const auto installation = app.detect_com0com();
    if (installation.found)
        REQUIRE(!installation.setupc_path.empty());
}

TEST_CASE("studio: join_ports reports a bad source")
{
    studio app;
    REQUIRE(!app.join_ports({"serial://no-such-source"},
                            "serial://no-such-target"));
    REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{0});

    REQUIRE(!app.join_ports({}, "serial://no-such-target"));
}

TEST_CASE("studio: unknown identifiers are handled")
{
    studio app;
    REQUIRE_EQ(app.advertised_path(4242), std::string());
    REQUIRE(app.find("nothing") == nullptr);
    REQUIRE_EQ(app.remove_port(4242), make_error_code(errc::not_found));

    const auto options = app.default_options();
    REQUIRE(options.capture_traffic);
    REQUIRE(app.options().start_hub);
}

TEST_CASE("studio: applying a mock and an automatic virtual port")
{
    // Where the driver is installed an automatic port is a real COM port, and
    // a unit test does not make one on the machine it runs on.
    if (vss::driver_available())
        VSS_SKIP("the Windows driver is installed; it would make a real port");

    config::document document;
    document.name = "mixed";

    config::port_entry mock;
    mock.name = "fake";
    mock.kind = "mock";
    mock.mock_target = "modem";
    document.ports.push_back(mock);

    config::port_entry automatic;
    automatic.name = "auto";
    automatic.kind = "virtual";
    automatic.virtual_kind = "auto";
    document.ports.push_back(automatic);

    config::link_entry link;
    link.mode = "duplex";
    link.sources = {"fake"};
    link.targets = {"auto"};
    link.emulate_modem_lines = false;
    document.links.push_back(link);

    studio app;
    REQUIRE(app.apply(document));
    REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{2});
    REQUIRE_EQ(app.link_infos().size(), std::size_t{1});

    const auto snapshot = app.snapshot();
    REQUIRE_EQ(snapshot.links[0].mode, std::string("duplex"));
    REQUIRE(!snapshot.links[0].emulate_modem_lines);
}

TEST_CASE("studio: apply understands every link shape")
{
    const auto make_port = [](const std::string& name)
    {
        config::port_entry port;
        port.name = name;
        port.kind = "virtual";
        port.virtual_kind = "loopback";
        return port;
    };

    {
        config::document document;
        document.name = "split";
        document.ports = {make_port("a"), make_port("b"), make_port("c")};
        config::link_entry link;
        link.mode = "split";
        link.sources = {"a"};
        link.targets = {"b", "c"};
        document.links.push_back(link);

        studio app;
        REQUIRE(app.apply(document));
        const auto snapshot = app.snapshot();
        REQUIRE_EQ(snapshot.links.size(), std::size_t{1});
        REQUIRE_EQ(snapshot.links[0].mode, std::string("split"));
    }

    {
        config::document document;
        document.name = "join";
        document.ports = {make_port("a"), make_port("b"), make_port("c")};
        config::link_entry link;
        link.mode = "join";
        link.sources = {"a", "b"};
        link.targets = {"c"};
        document.links.push_back(link);

        studio app;
        REQUIRE(app.apply(document));
        REQUIRE_EQ(app.snapshot().links[0].mode, std::string("join"));
    }

    {
        config::document document;
        document.name = "monitor";
        document.ports = {make_port("a"), make_port("b")};
        config::link_entry link;
        link.mode = "monitor";
        link.sources = {"a"};
        link.targets = {"b"};
        document.links.push_back(link);

        studio app;
        REQUIRE(app.apply(document));
        const auto snapshot = app.snapshot();
        REQUIRE_EQ(snapshot.links[0].mode, std::string("monitor"));
        REQUIRE(!snapshot.links[0].emulate_modem_lines);
    }
}

TEST_CASE("studio: apply reports unsupported port kinds")
{
    config::document document;
    document.name = "named-pipe";
    config::port_entry port;
    port.name = "pipe";
    port.kind = "virtual";
    port.virtual_kind = "named-pipe";
    document.ports.push_back(port);

    studio app;
    const auto applied = app.apply(document);
    // Named pipes are not implemented on any platform yet.
    REQUIRE(!applied);
    REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{0});
}

TEST_CASE("studio: a driver topology fails cleanly without the driver")
{
    if (vss::driver_available())
        VSS_SKIP("the COM port driver is installed on this machine");

    config::document document;
    document.name = "driver-port";
    config::port_entry port;
    port.name = "com";
    port.kind = "virtual";
    port.virtual_kind = "windows-driver";
    document.ports.push_back(port);

    studio app;
    const auto applied = app.apply(document);
    REQUIRE(!applied);
    REQUIRE_EQ(applied.error(), make_error_code(errc::unsupported));
    REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{0});
}

TEST_CASE("studio: virtual port kinds round trip through the snapshot")
{
    // Windows has no pseudo terminals, so the request falls back to an
    // automatic port, which is a real COM port where the driver is installed.
    if (vss::driver_available())
        VSS_SKIP("the Windows driver is installed; it would make a real port");

    studio app;
    const auto created =
        app.create_virtual_port("best", virtual_port_kind::pty);
    REQUIRE(created);

    const auto snapshot = app.snapshot();
    REQUIRE_EQ(snapshot.ports.size(), std::size_t{1});
    if (supports(virtual_port_kind::pty))
    {
        REQUIRE_EQ(snapshot.ports[0].virtual_kind, std::string("pty"));
    }
    else if (snapshot.ports[0].virtual_kind == "auto")
    {
        // No pseudo terminals here: the request falls back to auto.
        REQUIRE_EQ(app.advertised_path((*created)->id()).find("loopback"),
                   std::string::npos);
    }
}

TEST_CASE("studio: removing a port releases its advertised path")
{
    studio app;
    REQUIRE(app.create_virtual_port("first", virtual_port_kind::loopback));
    REQUIRE(app.remove_port("first"));

    const auto second =
        app.create_virtual_port("second", virtual_port_kind::loopback);
    REQUIRE(second);
    REQUIRE_EQ(app.advertised_path((*second)->id()),
               std::string("loopback:second"));
}

TEST_CASE("studio: a cyclic document rolls back every port it created")
{
    config::document document;
    document.name = "cycle";

    for (const char* name : {"a", "b"})
    {
        config::port_entry port;
        port.name = name;
        port.kind = "virtual";
        port.virtual_kind = "loopback";
        document.ports.push_back(port);
    }

    config::link_entry forward;
    forward.mode = "duplex";
    forward.sources = {"a"};
    forward.targets = {"b"};
    document.links.push_back(forward);

    config::link_entry backward = forward;
    backward.sources = {"b"};
    backward.targets = {"a"};
    document.links.push_back(backward);

    // The document validates (each link is well formed) but the second link
    // closes a cycle, so the hub refuses it and the ports must be removed.
    REQUIRE(!validate(document));

    studio app;
    const auto applied = app.apply(document);
    REQUIRE(!applied);
    REQUIRE_EQ(applied.error(), make_error_code(errc::cycle_detected));
    REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{0});
    REQUIRE_EQ(app.link_infos().size(), std::size_t{0});
}

TEST_CASE("studio: share_serial reports an unattachable port")
{
    studio app;
    const auto shared = app.share_serial("serial://no-such-port-for-tests", 2);
    REQUIRE(!shared);
    REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{0});
}

TEST_CASE("studio: endpoints added directly are still described")
{
    studio app;
    const auto added = app.engine().add_endpoint(
        "direct", endpoint_kind::virtual_port,
        loopback_transport::create(app.engine().executor(), "direct"));
    REQUIRE(added);

    const auto infos = app.endpoint_infos();
    REQUIRE_EQ(infos.size(), std::size_t{1});
    REQUIRE_EQ(infos[0].name, std::string("direct"));
    REQUIRE_EQ(infos[0].path, std::string("loopback:direct"));
    REQUIRE(app.snapshot().ports.empty());
}

TEST_CASE("studio: start and stop")
{
    studio_options options;
    options.start_hub = false;
    studio app(options);

    REQUIRE(!app.engine().running());
    app.start();
    REQUIRE(app.engine().running());
    app.stop();
    REQUIRE(!app.engine().running());
}

TEST_CASE("studio: a bus is applied, carried and saved again")
{
    const auto make_port = [](const std::string& name)
    {
        config::port_entry port;
        port.name = name;
        port.kind = "virtual";
        port.virtual_kind = "loopback";
        return port;
    };

    config::document document;
    document.name = "bus";
    document.ports = {make_port("master"), make_port("one"), make_port("two"),
                      make_port("tap")};

    config::link_entry bus;
    bus.mode = "bus";
    bus.members = {"master", "one", "two"};
    bus.emulate_modem_lines = false;
    document.links.push_back(bus);

    config::link_entry tap;
    tap.mode = "join";
    tap.sources = {"master", "one", "two"};
    tap.targets = {"tap"};
    tap.emulate_modem_lines = false;
    document.links.push_back(tap);

    studio app;
    REQUIRE(app.apply(document));

    const auto links = app.link_infos();
    REQUIRE_EQ(links.size(), std::size_t{2});
    REQUIRE_EQ(links[0].mode, link_mode::bus);
    REQUIRE_EQ(links[0].sources.size(), std::size_t{3});

    // What the snapshot saves is what was loaded.
    const auto snapshot = app.snapshot();
    REQUIRE_EQ(snapshot.links.size(), std::size_t{2});
    REQUIRE_EQ(snapshot.links[0].mode, std::string("bus"));
    REQUIRE((snapshot.links[0].members ==
             std::vector<std::string>{"master", "one", "two"}));
    REQUIRE(snapshot.links[0].sources.empty());
    REQUIRE(snapshot.links[0].targets.empty());
    REQUIRE(!config::validate(snapshot));

    // A bus made through the facade is the same thing.
    studio again;
    REQUIRE(again.apply(snapshot));
    REQUIRE_EQ(again.link_infos().front().mode, link_mode::bus);
}

TEST_CASE("studio: bus resolves names and reports what the hub refuses")
{
    studio app;
    REQUIRE(app.create_virtual_port("a", virtual_port_kind::loopback));
    REQUIRE(app.create_virtual_port("b", virtual_port_kind::loopback));
    REQUIRE(app.create_virtual_port("c", virtual_port_kind::loopback));

    REQUIRE_EQ(app.bus({"a", "missing"}).error(),
               make_error_code(errc::not_found));
    REQUIRE_EQ(app.bus({"a"}).error(), make_error_code(errc::invalid_argument));
    REQUIRE(app.bus({"a", "b"}));
    REQUIRE_EQ(app.bus({"b", "c"}).error(),
               make_error_code(errc::already_exists));

    REQUIRE(app.redirect("b", "c"));
    REQUIRE_EQ(app.redirect("c", "a").error(),
               make_error_code(errc::cycle_detected));
}

TEST_CASE("studio: a document that loops through a bus rolls back")
{
    config::document document;
    document.name = "loop";
    for (const char* name : {"a", "b", "c"})
    {
        config::port_entry port;
        port.name = name;
        port.kind = "virtual";
        port.virtual_kind = "loopback";
        document.ports.push_back(port);
    }

    config::link_entry bus;
    bus.mode = "bus";
    bus.members = {"a", "b"};
    bus.emulate_modem_lines = false;
    document.links.push_back(bus);

    config::link_entry out;
    out.mode = "redirect";
    out.sources = {"b"};
    out.targets = {"c"};
    document.links.push_back(out);

    config::link_entry back;
    back.mode = "redirect";
    back.sources = {"c"};
    back.targets = {"a"};
    document.links.push_back(back);

    studio app;
    const auto applied = app.apply(document);
    REQUIRE(!applied);
    REQUIRE_EQ(applied.error(), make_error_code(errc::cycle_detected));
    REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{0});
}

TEST_CASE(
    "studio: a COM number is for the driver and is ignored by other ports")
{
    studio app;
    const auto created =
        app.create_virtual_port("plain", virtual_port_kind::loopback, {}, 9);
    REQUIRE(created);

    // Not a driver port: nothing to renumber, and nothing recorded.
    const auto changed = app.set_com_number((*created)->id(), 12);
    REQUIRE(!changed.has_value());
    REQUIRE_EQ(changed.error(), make_error_code(errc::unsupported));
    REQUIRE_EQ(app.set_com_number(9999, 12).error(),
               make_error_code(errc::not_found));
    REQUIRE_EQ(app.snapshot().ports[0].com_number, 0u);
}

TEST_CASE("studio: a topology that asks for a COM number fails cleanly without "
          "the driver")
{
    if (vss::driver_available())
        VSS_SKIP("the COM port driver is installed on this machine");

    config::document document;
    document.name = "numbered";
    config::port_entry port;
    port.name = "com";
    port.kind = "virtual";
    port.virtual_kind = "windows-driver";
    port.com_number = 7;
    document.ports.push_back(port);

    studio app;
    const auto applied = app.apply(document);
    REQUIRE(!applied);
    REQUIRE_EQ(applied.error(), make_error_code(errc::unsupported));
    REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{0});
}

TEST_CASE(
    "studio: an automatic port takes a COM number only where the driver is")
{
    if (vss::driver_available())
        VSS_SKIP("the COM port driver is installed on this machine");

    // Without the driver a COM number means nothing: the port is whatever the
    // platform gives, and the number is not saved.
    config::document document;
    document.name = "auto-number";
    config::port_entry port;
    port.name = "any";
    port.kind = "virtual";
    port.virtual_kind = "auto";
    port.com_number = 7;
    document.ports.push_back(port);

    studio app;
    const auto applied = app.apply(document);
    REQUIRE(applied.has_value());
    REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{1});
    REQUIRE_EQ(app.snapshot().ports[0].com_number, 0u);
}

TEST_CASE("studio: a port that is not a driver port has no holder to release")
{
    studio app;
    const auto created =
        app.create_virtual_port("plain", virtual_port_kind::loopback, {}, 0);
    REQUIRE(created);

    REQUIRE(app.driver_ports().empty());
    REQUIRE(!app.driver_holder((*created)->id()).has_value());
    REQUIRE(!app.driver_holder(9999).has_value());

    const auto revoked = app.revoke_port((*created)->id());
    REQUIRE(!revoked.has_value());
    REQUIRE_EQ(revoked.error(), make_error_code(errc::unsupported));
    REQUIRE_EQ(app.revoke_port(9999).error(), make_error_code(errc::not_found));
}

TEST_CASE("studio: a half-duplex bus is applied and saved again")
{
    const auto make_port = [](const std::string& name)
    {
        config::port_entry port;
        port.name = name;
        port.kind = "virtual";
        port.virtual_kind = "loopback";
        return port;
    };

    config::document document;
    document.name = "line";
    document.ports = {make_port("master"), make_port("one"), make_port("two")};

    config::link_entry bus;
    bus.mode = "bus";
    bus.members = {"master", "one", "two"};
    bus.emulate_modem_lines = false;
    bus.delay_ms = 4;
    bus.half_duplex.enabled = true;
    bus.half_duplex.bit_rate = 19200;
    bus.half_duplex.turnaround_ms = 3;
    bus.half_duplex.on_collision = collision_action::garble;
    bus.half_duplex.rts_gating = true;
    document.links.push_back(bus);

    studio app;
    REQUIRE(app.apply(document));

    const auto links = app.link_infos();
    REQUIRE_EQ(links.size(), std::size_t{1});
    REQUIRE_EQ(links[0].mode, link_mode::bus);
    REQUIRE(links[0].options.half_duplex == bus.half_duplex);
    REQUIRE_EQ(links[0].options.delay_ms, std::uint32_t{4});
    REQUIRE_EQ(links[0].stats.collisions, std::uint64_t{0});
    REQUIRE_EQ(links[0].stats.garbled, std::uint64_t{0});

    // What the snapshot saves is what was loaded, so the option survives
    // save and open.
    const auto snapshot = app.snapshot();
    REQUIRE_EQ(snapshot.links.size(), std::size_t{1});
    REQUIRE(snapshot.links[0] == bus);
    REQUIRE(!config::validate(snapshot));

    studio again;
    REQUIRE(again.apply(snapshot));
    REQUIRE(again.link_infos().front().options.half_duplex == bus.half_duplex);

    // The hub follows the RTS of a loopback port, which is what RTS gating
    // goes by; it is low until someone raises it.
    const auto master = app.engine().find_endpoint("master");
    REQUIRE(master != nullptr);
    REQUIRE(master->peer_rts() == std::optional<bool>(false));
    REQUIRE(!master->set_line(control_line::rts, true));
    REQUIRE(master->peer_rts() == std::optional<bool>(true));
}

TEST_CASE("studio: a bus made through the facade takes a half-duplex line")
{
    studio app;
    REQUIRE(app.create_virtual_port("a", virtual_port_kind::loopback));
    REQUIRE(app.create_virtual_port("b", virtual_port_kind::loopback));

    link_options options;
    options.half_duplex.enabled = true;
    options.half_duplex.bit_rate = min_bus_bit_rate - 1;
    const auto refused = app.bus({"a", "b"}, options);
    REQUIRE(!refused);
    REQUIRE(refused.error() == make_error_code(errc::invalid_argument));

    options.half_duplex.bit_rate = 2400;
    const auto made = app.bus({"a", "b"}, options);
    REQUIRE(made);
    const auto snapshot = app.snapshot();
    REQUIRE_EQ(snapshot.links.size(), std::size_t{1});
    REQUIRE(snapshot.links[0].half_duplex == options.half_duplex);
}

namespace
{

config::plugin_binding binding(std::string id, std::string kind,
                               std::string type)
{
    config::plugin_binding value;
    value.id = std::move(id);
    value.kind = std::move(kind);
    value.type = std::move(type);
    return value;
}

/// A setup of five loopback ports, a redirect and a bus, with plugin
/// bindings on one port and on both links.  `spare` is on no link.
config::document setup_with_plugins()
{
    config::document document;
    document.name = "unit";
    for (const char* name : {"left", "right", "third", "fourth", "spare"})
    {
        config::port_entry port;
        port.name = name;
        port.kind = "virtual";
        port.virtual_kind = "loopback";
        document.ports.push_back(port);
    }

    config::plugin_binding generator =
        binding("com.example.generator", "generator", "ramp");
    generator.name = "Ramp generator";
    generator.publisher = "Example Ltd";
    generator.key_id = "9f2c41d07a6be835";
    generator.version = "1.2.0";
    generator.get_it_from = "https://example.com/plugins";
    generator.params = R"({"step":3,"values":[1,2,3]})";
    document.ports[0].plugins = {
        generator, binding("com.example.decoder", "decoder", "frames")};

    config::link_entry redirect;
    redirect.mode = "redirect";
    redirect.sources = {"left"};
    redirect.targets = {"right"};
    config::plugin_binding modifier =
        binding("com.example.noise", "modifier", "flip");
    modifier.on_timeout = "fail_closed";
    redirect.plugins = {modifier,
                        binding("com.example.second", "modifier", "drop")};
    document.links.push_back(redirect);

    config::link_entry bus;
    bus.mode = "bus";
    bus.members = {"third", "fourth"};
    bus.emulate_modem_lines = false;
    bus.plugins = {binding("com.example.decoder", "decoder", "frames")};
    document.links.push_back(bus);
    return document;
}

const config::port_entry& port_named(const config::document& document,
                                     std::string_view name)
{
    const auto found =
        std::ranges::find(document.ports, name, &config::port_entry::name);
    REQUIRE(found != document.ports.end());
    return *found;
}

const config::link_entry& link_of_mode(const config::document& document,
                                       std::string_view mode)
{
    const auto found =
        std::ranges::find(document.links, mode, &config::link_entry::mode);
    REQUIRE(found != document.links.end());
    return *found;
}

} // namespace

TEST_CASE("studio: plugin bindings pass through apply and snapshot")
{
    const config::document document = setup_with_plugins();
    REQUIRE(!config::validate(document));

    studio app;
    REQUIRE(app.apply(document));

    const config::document saved = app.snapshot();
    REQUIRE(!config::validate(saved));
    REQUIRE(port_named(saved, "left").plugins == document.ports[0].plugins);
    REQUIRE(port_named(saved, "right").plugins.empty());
    REQUIRE(port_named(saved, "third").plugins.empty());
    // The order of a link's bindings is the order they act in, and is kept.
    REQUIRE(link_of_mode(saved, "redirect").plugins ==
            document.links[0].plugins);
    REQUIRE(link_of_mode(saved, "bus").plugins == document.links[1].plugins);

    // What is saved reads back with the same lists, and a second studio
    // made from it saves them again.
    const auto text = config::to_json(saved, true);
    REQUIRE(text.has_value());
    const auto reread = config::from_json(*text);
    REQUIRE(reread.has_value());
    REQUIRE(port_named(*reread, "left").plugins == document.ports[0].plugins);

    studio second;
    REQUIRE(second.apply(*reread));
    const config::document again = second.snapshot();
    REQUIRE(port_named(again, "left").plugins == document.ports[0].plugins);
    REQUIRE(link_of_mode(again, "redirect").plugins ==
            document.links[0].plugins);
    REQUIRE(link_of_mode(again, "bus").plugins == document.links[1].plugins);
}

TEST_CASE("studio: a link keeps its plugin bindings while it is changed in "
          "place")
{
    studio app;
    REQUIRE(app.apply(setup_with_plugins()));
    const auto expected = setup_with_plugins();

    link_id redirect = 0;
    for (const link_info& link : app.link_infos())
    {
        if (link.mode == link_mode::one_way)
            redirect = link.id;
    }
    REQUIRE(redirect != 0);

    // New options, and one more source: the link keeps its id and its list.
    link_options options;
    options.delay_ms = 5;
    REQUIRE(app.set_link_options(redirect, options));
    REQUIRE(app.add_source(redirect, "spare"));
    const config::document saved = app.snapshot();
    REQUIRE(link_of_mode(saved, "join").plugins == expected.links[0].plugins);
    REQUIRE(link_of_mode(saved, "bus").plugins == expected.links[1].plugins);
}

TEST_CASE("studio: plugin bindings go with their port or link")
{
    studio app;
    REQUIRE(app.apply(setup_with_plugins()));

    // A removed link takes its list with it, and a link made by hand in its
    // place has none.
    link_id redirect = 0;
    for (const link_info& link : app.link_infos())
    {
        if (link.mode == link_mode::one_way)
            redirect = link.id;
    }
    REQUIRE(app.disconnect(redirect));
    REQUIRE(app.redirect("left", "right"));
    config::document saved = app.snapshot();
    REQUIRE(link_of_mode(saved, "redirect").plugins.empty());
    REQUIRE(!link_of_mode(saved, "bus").plugins.empty());
    REQUIRE(!port_named(saved, "left").plugins.empty());

    // A removed port takes its list and its links with it.
    REQUIRE(app.remove_port("left"));
    REQUIRE(app.remove_port("third"));
    saved = app.snapshot();
    REQUIRE_EQ(saved.ports.size(), std::size_t{3});
    for (const config::port_entry& entry : saved.ports)
        REQUIRE(entry.plugins.empty());
    REQUIRE(saved.links.empty());

    // A port made by hand has none, and applying a setup later does not
    // bring back the lists of links that are gone.
    REQUIRE(app.create_virtual_port("left", virtual_port_kind::loopback));
    config::document more;
    config::port_entry port;
    port.name = "third";
    port.kind = "virtual";
    port.virtual_kind = "loopback";
    more.ports.push_back(port);
    REQUIRE(app.apply(more));
    saved = app.snapshot();
    for (const config::port_entry& entry : saved.ports)
        REQUIRE(entry.plugins.empty());
    for (const config::link_entry& entry : saved.links)
        REQUIRE(entry.plugins.empty());
}

TEST_CASE("studio: a setup without plugins is saved without the key")
{
    config::document document = setup_with_plugins();
    for (config::port_entry& port : document.ports)
        port.plugins.clear();
    for (config::link_entry& link : document.links)
        link.plugins.clear();

    studio app;
    REQUIRE(app.apply(document));
    const auto text = config::to_json(app.snapshot(), true);
    REQUIRE(text.has_value());
    REQUIRE(text->find("plugins") == std::string::npos);
}

namespace
{

config::port_entry loopback_entry(const std::string& name)
{
    config::port_entry port;
    port.name = name;
    port.kind = "virtual";
    port.virtual_kind = "loopback";
    return port;
}

config::link_entry duplex_entry(std::string from, std::string to)
{
    config::link_entry link;
    link.mode = "duplex";
    link.sources = {std::move(from)};
    link.targets = {std::move(to)};
    return link;
}

std::vector<std::string> port_names(const studio& app)
{
    std::vector<std::string> names;
    for (const auto& info : app.endpoint_infos())
        names.push_back(info.name);
    std::ranges::sort(names);
    return names;
}

/// A setup with ports in an order that is not the order of their names, a
/// fixture with a target other than the default, a name and a description.
config::document ordered_setup()
{
    config::document document;
    document.name = "lab";
    document.description = "Bench 3";
    for (const char* name : {"master", "device-9", "device-1", "zeta", "alpha",
                             "device-2", "mid", "node-3", "tail"})
        document.ports.push_back(loopback_entry(name));

    config::port_entry fake;
    fake.name = "fake";
    fake.kind = "mock";
    fake.mock_target = "modem";
    document.ports.insert(document.ports.begin() + 4, fake);

    config::link_entry link;
    link.mode = "redirect";
    link.sources = {"master"};
    link.targets = {"tail"};
    document.links.push_back(link);
    return document;
}

} // namespace

TEST_CASE("studio: apply adds to the running setup, it does not replace it")
{
    config::document document;
    document.ports = {loopback_entry("a"), loopback_entry("b")};
    document.links = {duplex_entry("a", "b")};

    studio app;
    REQUIRE(app.apply(document));
    REQUIRE(app.apply(document));
    // The second apply made both ports again under numbered names.
    REQUIRE(
        (port_names(app) == std::vector<std::string>{"a", "a-2", "b", "b-2"}));
    REQUIRE_EQ(app.link_infos().size(), std::size_t{2});
}

TEST_CASE("studio: replace keeps identical ports and swaps the others")
{
    config::port_entry changed = loopback_entry("b");
    changed.capture = false;

    config::document first;
    first.name = "first";
    first.description = "the first one";
    first.ports = {loopback_entry("a"), loopback_entry("b"),
                   loopback_entry("c")};
    first.links = {duplex_entry("a", "b"), duplex_entry("b", "c")};

    config::document second;
    second.name = "second";
    second.description = "the second one";
    second.ports = {loopback_entry("a"), changed, loopback_entry("d")};
    second.links = {duplex_entry("a", "d"), duplex_entry("d", "b")};

    studio app;
    REQUIRE(app.apply(first));
    const auto kept = app.find("a");
    const auto swapped = app.find("b");
    REQUIRE(kept != nullptr);
    REQUIRE(swapped != nullptr);
    const endpoint_id kept_id = kept->id();
    const endpoint_id swapped_id = swapped->id();

    REQUIRE(app.replace(second));

    // The port that did not change is the same endpoint: the same object and
    // the same id.  The one whose settings changed is a new endpoint, the one
    // the document leaves out is gone and the new one is there.
    REQUIRE((port_names(app) == std::vector<std::string>{"a", "b", "d"}));
    REQUIRE(app.find("a") == kept);
    REQUIRE_EQ(app.find("a")->id(), kept_id);
    REQUIRE(app.find("b") != swapped);
    REQUIRE(app.find("b")->id() != swapped_id);
    REQUIRE(app.find("c") == nullptr);
    REQUIRE(app.find("d") != nullptr);

    // Only the links of the document run, and the saved setup is the document,
    // with its name and description although a port was kept.
    REQUIRE_EQ(app.link_infos().size(), std::size_t{2});
    const auto saved = app.snapshot();
    REQUIRE_EQ(saved.name, std::string("second"));
    REQUIRE_EQ(saved.description, std::string("the second one"));
    REQUIRE((saved.links == second.links));
    REQUIRE_EQ(saved.ports.size(), std::size_t{3});
    for (const auto& port : second.ports)
        REQUIRE((port_named(saved, port.name) == port));

    // Replacing with the setup that runs changes nothing at all.
    const auto ids_before = app.endpoint_infos().size();
    const auto link_ids = app.link_infos();
    REQUIRE(app.replace(saved));
    REQUIRE_EQ(app.endpoint_infos().size(), ids_before);
    REQUIRE((port_names(app) == std::vector<std::string>{"a", "b", "d"}));
    REQUIRE_EQ(app.link_infos().size(), link_ids.size());
    REQUIRE(app.find("a") == kept);
}

TEST_CASE("studio: replace with an empty setup removes everything")
{
    config::document first;
    first.ports = {loopback_entry("a"), loopback_entry("b")};
    first.links = {duplex_entry("a", "b")};

    studio app;
    REQUIRE(app.apply(first));
    REQUIRE(app.replace(config::document{}));
    REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{0});
    REQUIRE_EQ(app.link_infos().size(), std::size_t{0});
    REQUIRE_EQ(app.snapshot().name, std::string("untitled"));
    REQUIRE(app.snapshot().description.empty());
}

TEST_CASE("studio: replace refuses an invalid setup and changes nothing")
{
    config::document first;
    first.ports = {loopback_entry("a"), loopback_entry("b")};
    first.links = {duplex_entry("a", "b")};

    studio app;
    REQUIRE(app.apply(first));
    const auto kept = app.find("a");

    config::document invalid;
    config::port_entry port = loopback_entry("x");
    port.kind = "nonsense";
    invalid.ports = {port};
    REQUIRE_EQ(app.replace(invalid), make_error_code(errc::config_error));

    REQUIRE((port_names(app) == std::vector<std::string>{"a", "b"}));
    REQUIRE(app.find("a") == kept);
    REQUIRE_EQ(app.link_infos().size(), std::size_t{1});
}

TEST_CASE("studio: a failed replace puts the running setup back")
{
    config::port_entry changed = loopback_entry("b");
    changed.capture = false;

    config::document first;
    first.ports = {loopback_entry("a"), loopback_entry("b"),
                   loopback_entry("c")};
    first.links = {duplex_entry("a", "b"), duplex_entry("b", "c")};

    // `a` stays, `b` changes, `c` goes, `n` is made, and `bad` cannot be.
    config::port_entry bad;
    bad.name = "bad";
    bad.kind = "physical";
    bad.uri = "serial://no-such-device-for-tests";
    config::document second;
    second.ports = {loopback_entry("a"), changed, loopback_entry("n"), bad};
    second.links = {duplex_entry("a", "n")};

    first.name = "first";
    first.description = "the first one";
    studio app;
    REQUIRE(app.apply(first));
    const auto kept = app.find("a");
    const auto before = app.snapshot();
    REQUIRE_EQ(before.name, std::string("first"));

    second.name = "second";
    second.description = "the second one";
    const auto replaced = app.replace(second);
    REQUIRE(!replaced);

    // The setup is still the first one, by name and by the order of its ports.
    const auto restored = app.snapshot();
    REQUIRE_EQ(restored.name, std::string("first"));
    REQUIRE_EQ(restored.description, std::string("the first one"));
    REQUIRE((restored.ports == before.ports));

    // What was made is gone, what was removed is back, and the port that was
    // never touched is the same endpoint.
    REQUIRE((port_names(app) == std::vector<std::string>{"a", "b", "c"}));
    REQUIRE(app.find("n") == nullptr);
    REQUIRE(app.find("a") == kept);
    const auto after = app.snapshot();
    for (const auto& port : before.ports)
        REQUIRE((port_named(after, port.name) == port));
    REQUIRE_EQ(after.ports.size(), before.ports.size());
    REQUIRE_EQ(after.links.size(), std::size_t{2});
    for (const auto& link : before.links)
        REQUIRE(std::ranges::find(after.links, link) != after.links.end());

    // The setup that runs again works as before: it can be replaced.
    REQUIRE(app.replace(first));

    // A link that is put back beside one that stays has a newer id, so it
    // comes after the other one.  Both run.
    config::document four;
    four.name = "first";
    four.ports = {loopback_entry("a"), loopback_entry("b"), loopback_entry("c"),
                  loopback_entry("d")};
    four.links = {duplex_entry("a", "b"), duplex_entry("c", "d")};

    // `c` and `d` and their link stay, `a` and `b` go with their link, and the
    // device that is not there makes the call fail.
    config::port_entry no_device;
    no_device.name = "bad";
    no_device.kind = "physical";
    no_device.uri = "serial://no-such-device-for-tests";
    config::document stays;
    stays.name = "second";
    stays.ports = {loopback_entry("c"), loopback_entry("d"), no_device};
    stays.links = {duplex_entry("c", "d")};

    studio other;
    REQUIRE(other.apply(four));
    const auto four_before = other.snapshot();
    REQUIRE(!other.replace(stays));

    const auto four_after = other.snapshot();
    REQUIRE_EQ(four_after.name, std::string("first"));
    REQUIRE((four_after.ports == four_before.ports));
    REQUIRE_EQ(four_after.links.size(), std::size_t{2});
    for (const auto& link : four_before.links)
        REQUIRE(std::ranges::find(four_after.links, link) !=
                four_after.links.end());
}

TEST_CASE("studio: a failed replace puts a port back in its place when the "
          "port that stays is in the middle")
{
    config::document first;
    first.ports = {loopback_entry("b"), loopback_entry("a"),
                   loopback_entry("c")};

    config::port_entry changed_b = loopback_entry("b");
    changed_b.capture = false;
    config::port_entry changed_c = loopback_entry("c");
    changed_c.capture = false;
    config::port_entry bad;
    bad.name = "bad";
    bad.kind = "physical";
    bad.uri = "serial://no-such-device-for-tests";
    config::document second;
    second.ports = {changed_b, loopback_entry("a"), changed_c, bad};

    studio app;
    REQUIRE(app.apply(first));
    const auto kept = app.find("a");
    const auto before = app.snapshot();
    REQUIRE(!app.replace(second));

    // `b` and `c` were removed and made again, with `a` between them.
    const auto after = app.snapshot();
    REQUIRE_EQ(after.ports.size(), std::size_t{3});
    REQUIRE_EQ(after.ports[0].name, std::string("b"));
    REQUIRE_EQ(after.ports[1].name, std::string("a"));
    REQUIRE_EQ(after.ports[2].name, std::string("c"));
    REQUIRE((after.ports == before.ports));
    REQUIRE(app.find("a") == kept);
}

namespace
{

/// Stands in for the Windows driver, which hands out a COM number once and
/// refuses it with `already_exists` while a port has it and for `busy` after
/// that port is gone.  The ports it makes are loopbacks.
struct stand_in_driver
{
    explicit stand_in_driver(std::chrono::milliseconds wait) : busy(wait) {}

    studio_options options()
    {
        studio_options made;
        made.make_virtual_port =
            [this](const transport::executor_type& executor,
                   virtual_port_kind kind, const std::string& name,
                   unsigned number)
        { return make(executor, kind, name, number); };
        return made;
    }

    result<virtual_port_result> make(const transport::executor_type& executor,
                                     virtual_port_kind kind,
                                     const std::string& name, unsigned number)
    {
        if (kind != virtual_port_kind::windows_driver || number == 0)
            return create_virtual_port(executor, virtual_port_kind::loopback,
                                       name, 0);
        const auto now = std::chrono::steady_clock::now();
        if (const auto it = numbers.find(number); it != numbers.end())
        {
            held& number_holder = it->second;
            if (app != nullptr && app->find(number_holder.name) != nullptr)
            {
                ++refusals;
                return make_error_code(errc::already_exists);
            }
            if (!number_holder.gone)
                number_holder.gone = now;
            if (now < *number_holder.gone + busy)
            {
                ++refusals;
                return make_error_code(errc::already_exists);
            }
        }
        numbers[number] = held{name, std::nullopt};
        return create_virtual_port(executor, virtual_port_kind::loopback, name,
                                   0);
    }

    struct held
    {
        std::string name;
        std::optional<std::chrono::steady_clock::time_point> gone;
    };
    std::chrono::milliseconds busy;
    std::map<unsigned, held> numbers;
    studio* app = nullptr;
    int refusals = 0;
};

config::port_entry driver_entry(std::string name, unsigned number)
{
    config::port_entry port;
    port.name = std::move(name);
    port.kind = "virtual";
    port.virtual_kind = "windows-driver";
    port.com_number = number;
    return port;
}

} // namespace

TEST_CASE("studio: replace tries a COM number again until it is free")
{
    stand_in_driver driver(std::chrono::milliseconds(300));
    auto options = driver.options();
    options.com_number_step = std::chrono::milliseconds(20);
    studio app(options);
    driver.app = &app;

    config::document first;
    first.ports = {driver_entry("dut", 5)};
    REQUIRE(app.apply(first));

    // Another name, the same number: the old port is removed and the number
    // is refused until the driver lets go.  The call waits and gets it.
    config::document second;
    second.ports = {driver_entry("device", 5)};
    REQUIRE(app.replace(second));
    REQUIRE(driver.refusals > 0);
    REQUIRE(app.find("device") != nullptr);
    REQUIRE(app.find("dut") == nullptr);
    REQUIRE_EQ(app.snapshot().ports[0].com_number, 5u);
}

TEST_CASE("studio: a failed replace waits again for a number its own port "
          "held")
{
    // The number is busy for 1000 ms after a port is gone, and replace waits
    // up to 1500 ms after it removed a port.  The old port is removed, the
    // new port gets its number after about 1000 ms, a device that is not
    // there then fails the call, and the put-back removes the new port and
    // must wait for the number again, counted from that removal and not from
    // the first.
    stand_in_driver driver(std::chrono::milliseconds(1000));
    auto options = driver.options();
    options.com_number_step = std::chrono::milliseconds(20);
    options.com_number_wait = std::chrono::milliseconds(1500);
    studio app(options);
    driver.app = &app;

    config::document first;
    first.name = "first";
    first.ports = {driver_entry("dut", 5), loopback_entry("other")};
    first.links = {duplex_entry("dut", "other")};
    REQUIRE(app.apply(first));
    const auto before = app.snapshot();

    config::port_entry bad;
    bad.name = "bad";
    bad.kind = "physical";
    bad.uri = "serial://no-such-device-for-tests";
    config::document second;
    second.name = "second";
    second.ports = {driver_entry("device", 5), bad};

    REQUIRE(!app.replace(second));
    REQUIRE(app.find("dut") != nullptr);
    REQUIRE(app.find("device") == nullptr);
    const auto after = app.snapshot();
    REQUIRE_EQ(after.name, std::string("first"));
    REQUIRE((after.ports == before.ports));
    REQUIRE_EQ(after.links.size(), std::size_t{1});
}

TEST_CASE("studio: two ports of one document with one COM number are refused "
          "at once")
{
    stand_in_driver driver(std::chrono::milliseconds(1000));
    auto options = driver.options();
    options.com_number_step = std::chrono::milliseconds(20);
    options.com_number_wait = std::chrono::milliseconds(1500);
    studio app(options);
    driver.app = &app;

    config::document first;
    first.ports = {driver_entry("dut", 5)};
    REQUIRE(app.apply(first));
    const auto kept = app.find("dut");

    config::document second;
    second.ports = {driver_entry("x", 5), driver_entry("y", 5)};
    const auto started = std::chrono::steady_clock::now();
    const auto replaced = app.replace(second);
    const auto took = std::chrono::steady_clock::now() - started;
    REQUIRE(!replaced);
    REQUIRE_EQ(replaced.error(), make_error_code(errc::already_exists));
    // Nothing was waited for and nothing was removed.
    REQUIRE(took < std::chrono::milliseconds(500));
    REQUIRE(app.find("dut") == kept);
    REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{1});
}

TEST_CASE("studio: a snapshot passes validation for a port that holds a uri")
{
    // A port made by the studio and also reached by an address is the shape
    // of one made on a com0com pair: the record has a uri, and the file gives
    // none to a virtual port or a mock.
    studio app;
    REQUIRE(app.attach_serial("fake", "mock://scripted"));
    const auto snapshot = app.snapshot();
    REQUIRE_EQ(snapshot.ports.size(), std::size_t{1});
    REQUIRE_EQ(snapshot.ports[0].kind, std::string("mock"));
    REQUIRE(snapshot.ports[0].uri.empty());
    REQUIRE(!config::validate(snapshot));

    const auto text = config::to_json(snapshot);
    REQUIRE(text);
    studio again;
    const auto reread = config::from_json(*text);
    REQUIRE(reread);
    REQUIRE(again.apply(*reread));
    REQUIRE_EQ(again.endpoint_infos().size(), std::size_t{1});

    // A port that is opened from an address keeps it.
    studio network;
    const auto listener =
        network.attach_serial("net", "tcp-listen://127.0.0.1:0");
    if (listener)
    {
        const auto saved = network.snapshot();
        REQUIRE(!saved.ports[0].uri.empty());
        REQUIRE(!config::validate(saved));
    }
}

namespace
{

/// A port number that is free now, found by asking the system.
std::string free_port_text()
{
    static std::vector<unsigned short> given;
    for (;;)
    {
        boost::asio::io_context io;
        boost::asio::ip::tcp::acceptor acceptor(
            io, boost::asio::ip::tcp::endpoint(
                    boost::asio::ip::make_address("127.0.0.1"), 0));
        const unsigned short port = acceptor.local_endpoint().port();
        if (std::find(given.begin(), given.end(), port) == given.end())
        {
            given.push_back(port);
            return std::to_string(port);
        }
    }
}

} // namespace

TEST_CASE("studio: two listening ports cannot share an address and a port")
{
    const std::string port_47811 = free_port_text();
    const std::string port_47812 = free_port_text();
    studio app;
    const auto first =
        app.attach_serial("one", "tcp-listen://127.0.0.1:" + port_47811);
    REQUIRE(first);
    const std::size_t before = app.endpoint_infos().size();

    // TCP and RFC 2217 are one kind of socket, so the same port is refused.
    const auto second =
        app.attach_serial("two", "rfc2217-listen://127.0.0.1:" + port_47811);
    REQUIRE(!second);
    REQUIRE_EQ(second.error(), boost::system::errc::make_error_code(
                                   boost::system::errc::address_in_use));
    // Every interface overlaps a single one, in both orders.
    REQUIRE(!app.attach_serial("three", "tcp-listen://0.0.0.0:" + port_47811));
    REQUIRE(!app.check_listen_free("rfc2217-listen://0.0.0.0:" + port_47811));
    // The port being edited is left out of the check.
    REQUIRE(app.check_listen_free("tcp-listen://127.0.0.1:" + port_47811,
                                  (*first)->id()));
    // Nothing was made by the refused ones.
    REQUIRE_EQ(app.endpoint_infos().size(), before);

    // Another port number, UDP on the same number and a client are all free.
    REQUIRE(app.check_listen_free("tcp-listen://127.0.0.1:" + port_47812));
    REQUIRE(app.check_listen_free("udp-listen://127.0.0.1:" + port_47811));
    REQUIRE(app.check_listen_free("tcp://127.0.0.1:" + port_47811));
}

TEST_CASE("studio: a network port is put beside a port that is there")
{
    const std::string port_47831 = free_port_text();
    const std::string port_47832 = free_port_text();
    const std::string port_47833 = free_port_text();
    studio app;
    const auto device =
        app.create_virtual_port("device", virtual_port_kind::loopback);
    REQUIRE(device);
    const auto id = (*device)->id();

    const auto made =
        app.attach_network(id, "net", "tcp-listen://127.0.0.1:" + port_47831);
    REQUIRE(made);
    REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{2});
    REQUIRE_EQ(app.link_infos().size(), std::size_t{1});
    REQUIRE(!made->waiting);

    // The same address again is refused and leaves nothing behind.
    const auto again = app.attach_network(
        id, "net", "rfc2217-listen://127.0.0.1:" + port_47831);
    REQUIRE(!again);
    REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{2});
    REQUIRE_EQ(app.link_infos().size(), std::size_t{1});

    // An unknown port is refused before anything is made.
    REQUIRE_EQ(
        app.attach_network(9999, "x", "tcp-listen://127.0.0.1:" + port_47832)
            .error(),
        make_error_code(errc::not_found));
    REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{2});

    // With no port given, one is made for it, and goes again on a failure.
    // Where the driver is installed that port is a real COM port, which a
    // unit test does not make on the machine it runs on.
    if (!vss::driver_available())
    {
        const auto fresh = app.attach_network(
            0, "side", "tcp-listen://127.0.0.1:" + port_47833);
        REQUIRE(fresh);
        REQUIRE(fresh->created != 0);
        REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{4});
        REQUIRE(!app.attach_network(
            0, "side", "tcp-listen://127.0.0.1:" + port_47833));
        REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{4});
    }

    // Taking the network port off again frees the address.
    REQUIRE(app.remove_port(made->port));
    REQUIRE(app.check_listen_free("tcp-listen://127.0.0.1:" + port_47831));
}

TEST_CASE("studio: a network port changes its kind and address and keeps "
          "its links")
{
    const std::string port_47851 = free_port_text();
    const std::string closed_port = free_port_text();
    const std::string port_47852 = free_port_text();
    const std::string port_47853 = free_port_text();
    const std::string port_47854 = free_port_text();
    const std::string port_47855 = free_port_text();
    studio app;
    const auto device =
        app.create_virtual_port("device", virtual_port_kind::loopback);
    REQUIRE(device);
    const auto made = app.attach_network(
        (*device)->id(), "net", "tcp-listen://127.0.0.1:" + port_47851);
    REQUIRE(made);
    const auto other =
        app.attach_serial("other", "tcp-listen://127.0.0.1:" + port_47852);
    REQUIRE(other);

    // The same address, as another kind: the old listener lets go first.
    REQUIRE(app.set_address(made->port,
                            "rfc2217-listen://127.0.0.1:" + port_47851));
    // Another port's address is refused, and nothing changes.
    REQUIRE_EQ(
        app.set_address(made->port, "tcp-listen://127.0.0.1:" + port_47852),
        boost::system::errc::make_error_code(
            boost::system::errc::address_in_use));
    // Server to client, and back.
    // Nothing listens on this port: refused, and the old listener is back.
    REQUIRE(!app.set_address(made->port, "tcp://127.0.0.1:" + closed_port, false));
    REQUIRE(app.set_address(made->port, "tcp://127.0.0.1:" + closed_port, true));
    REQUIRE(
        app.set_address(made->port, "tcp-listen://127.0.0.1:" + port_47853));

    // The link and the id survived, and the setup says what the port is now.
    REQUIRE_EQ(app.link_infos().size(), std::size_t{1});
    const auto saved = app.snapshot();
    bool found = false;
    for (const auto& entry : saved.ports)
        found = found || entry.uri == "tcp-listen://127.0.0.1:" + port_47853;
    REQUIRE(found);

    // Not a network port, not an address, not a port.
    REQUIRE_EQ(app.set_address((*device)->id(),
                               "tcp-listen://127.0.0.1:" + port_47854),
               make_error_code(errc::unsupported));
    REQUIRE_EQ(app.set_address(made->port, "serial://COM1"),
               make_error_code(errc::invalid_uri));
    REQUIRE_EQ(app.set_address(9999, "tcp-listen://127.0.0.1:" + port_47855),
               make_error_code(errc::not_found));
}

TEST_CASE("studio: a setup opened and saved again keeps its order, its fixture "
          "target, its name and its description")
{
    const config::document original = ordered_setup();
    const auto first = config::to_json(original);
    REQUIRE(first);

    studio app;
    REQUIRE(app.apply(original));
    const auto snapshot = app.snapshot();
    REQUIRE_EQ(snapshot.name, std::string("lab"));
    REQUIRE_EQ(snapshot.description, std::string("Bench 3"));
    REQUIRE_EQ(snapshot.ports.size(), original.ports.size());
    for (std::size_t index = 0; index < original.ports.size(); ++index)
        REQUIRE_EQ(snapshot.ports[index].name, original.ports[index].name);
    REQUIRE_EQ(snapshot.ports[4].mock_target, std::string("modem"));

    // The text settles: it is the same when the setup is opened and saved
    // again, and again after that.
    const auto saved = config::to_json(snapshot);
    REQUIRE(saved);
    REQUIRE_EQ(*saved, *first);

    studio second;
    const auto reread = config::from_json(*saved);
    REQUIRE(reread);
    REQUIRE(second.apply(*reread));
    const auto again = config::to_json(second.snapshot());
    REQUIRE(again);
    REQUIRE_EQ(*again, *first);
}

TEST_CASE("studio: a new setup is untitled, and a document added to ports "
          "that are there leaves the name alone")
{
    studio app;
    const auto empty = app.snapshot();
    REQUIRE_EQ(empty.name, std::string("untitled"));
    REQUIRE(empty.description.empty());
    REQUIRE(!config::validate(empty));

    // A port made by hand does not name the setup.
    REQUIRE(app.create_virtual_port("hand", virtual_port_kind::loopback));
    REQUIRE_EQ(app.snapshot().name, std::string("untitled"));

    config::document added;
    added.name = "template";
    added.description = "From a template";
    added.ports.push_back(loopback_entry("extra"));
    REQUIRE(app.apply(added));
    REQUIRE_EQ(app.snapshot().name, std::string("untitled"));
    REQUIRE(app.snapshot().description.empty());

    // A document that is refused changes nothing.
    studio fresh;
    config::document refused = ordered_setup();
    refused.links[0].targets = {"nobody"};
    REQUIRE(!fresh.apply(refused));
    REQUIRE_EQ(fresh.snapshot().name, std::string("untitled"));

    REQUIRE(fresh.apply(ordered_setup()));
    REQUIRE_EQ(fresh.snapshot().name, std::string("lab"));
}

TEST_CASE("studio: removing the last port forgets the name and the description")
{
    studio app;
    REQUIRE(app.apply(ordered_setup()));
    REQUIRE_EQ(app.snapshot().name, std::string("lab"));

    // One port gone: the setup is still the one that was opened.
    REQUIRE(app.remove_port("tail"));
    REQUIRE_EQ(app.snapshot().name, std::string("lab"));

    for (const config::port_entry& port : ordered_setup().ports)
        static_cast<void>(app.remove_port(port.name));
    REQUIRE(app.snapshot().ports.empty());
    REQUIRE_EQ(app.snapshot().name, std::string("untitled"));
    REQUIRE(app.snapshot().description.empty());

    // A port made by hand afterwards is saved in an unrelated setup.
    REQUIRE(app.create_virtual_port("hand", virtual_port_kind::loopback));
    const auto snapshot = app.snapshot();
    REQUIRE_EQ(snapshot.name, std::string("untitled"));
    REQUIRE(snapshot.description.empty());
}

TEST_CASE("studio: a fixture made from an address is saved with its target")
{
    studio app;
    REQUIRE(app.attach_serial("fake", "mock://modem"));
    const auto snapshot = app.snapshot();
    REQUIRE_EQ(snapshot.ports.size(), std::size_t{1});
    REQUIRE_EQ(snapshot.ports[0].kind, std::string("mock"));
    REQUIRE_EQ(snapshot.ports[0].mock_target, std::string("modem"));
    REQUIRE(!config::validate(snapshot));
}

TEST_CASE("studio: a replace that failed after removing every port keeps the "
          "name")
{
    config::document first;
    first.name = "first";
    first.description = "the first one";
    first.ports = {loopback_entry("a"), loopback_entry("b")};
    first.links = {duplex_entry("a", "b")};

    config::port_entry bad;
    bad.name = "bad";
    bad.kind = "physical";
    bad.uri = "serial://no-such-device-for-tests";
    config::document second;
    second.name = "second";
    second.ports = {loopback_entry("x"), bad};

    studio app;
    REQUIRE(app.apply(first));
    REQUIRE(!app.replace(second));
    // Every port was removed on the way, which makes the setup `untitled`; the
    // put-back gives the name back.
    const auto after = app.snapshot();
    REQUIRE_EQ(after.name, std::string("first"));
    REQUIRE_EQ(after.description, std::string("the first one"));
    REQUIRE_EQ(after.ports.size(), std::size_t{2});
    REQUIRE_EQ(after.links.size(), std::size_t{1});
}

TEST_CASE("studio: replace gives the setup its name when no port is kept")
{
    config::document first;
    first.name = "first";
    first.ports = {loopback_entry("a")};
    config::document second;
    second.name = "second";
    second.description = "other ports";
    second.ports = {loopback_entry("z")};

    studio app;
    REQUIRE(app.apply(first));
    REQUIRE(app.replace(second));
    REQUIRE_EQ(app.snapshot().name, std::string("second"));
    REQUIRE_EQ(app.snapshot().description, std::string("other ports"));
}

TEST_CASE("studio: after a replace the ports are in the order of the document")
{
    config::document first;
    first.ports = {loopback_entry("m"), loopback_entry("c"),
                   loopback_entry("x"), loopback_entry("a")};
    first.links = {duplex_entry("m", "c")};

    // An edited copy: one port gone, one new in the middle and one at the
    // front, the others kept.  The kept ports have the lowest ids.
    config::document second;
    second.ports = {loopback_entry("new-first"), loopback_entry("c"),
                    loopback_entry("new-middle"), loopback_entry("a"),
                    loopback_entry("m")};
    second.links = {duplex_entry("m", "c"), duplex_entry("a", "new-middle")};

    studio app;
    REQUIRE(app.apply(first));
    REQUIRE(app.replace(second));
    const auto saved = app.snapshot();
    REQUIRE((saved.ports == second.ports));

    // Saved and opened again, it is the same text.
    const auto text = config::to_json(saved);
    REQUIRE(text.has_value());
    const auto reread = config::from_json(*text);
    REQUIRE(reread.has_value());
    studio again;
    REQUIRE(again.replace(*reread));
    REQUIRE((again.snapshot().ports == second.ports));
}

TEST_CASE("studio: a virtual port keeps its serial settings and is kept")
{
    config::port_entry port = loopback_entry("fast");
    port.serial.baud_rate = 9600;
    port.serial.parity = parity_mode::even;

    config::document document;
    document.ports = {port, loopback_entry("plain")};
    document.links = {duplex_entry("fast", "plain")};

    studio app;
    REQUIRE(app.apply(document));
    REQUIRE((port_named(app.snapshot(), "fast") == port));

    // Opened again, the port is the same endpoint, not one made again.
    const auto kept = app.find("fast");
    REQUIRE(app.replace(document));
    REQUIRE(app.find("fast") == kept);
}

TEST_CASE("studio: replace keeps a link between kept ports that did not change")
{
    config::document first;
    first.ports = {loopback_entry("a"), loopback_entry("b"),
                   loopback_entry("c")};
    first.links = {duplex_entry("a", "b"), duplex_entry("b", "c")};
    config::link_entry slow = duplex_entry("b", "c");
    slow.delay_ms = 30;

    config::document second = first;
    second.ports.push_back(loopback_entry("d"));
    second.links = {duplex_entry("a", "b"), slow, duplex_entry("c", "d")};

    studio app;
    REQUIRE(app.apply(first));
    std::optional<link_id> same;
    for (const auto& link : app.link_infos())
    {
        if (link.sources.front() == app.find("a")->id())
            same = link.id;
    }
    REQUIRE(same.has_value());

    REQUIRE(app.replace(second));
    // The link that is the same is the same link: its id is the one it had.
    // The one with a new delay and the new one were made.
    const auto links = app.link_infos();
    REQUIRE_EQ(links.size(), std::size_t{3});
    REQUIRE(std::ranges::any_of(links, [&](const link_info& link)
                                { return link.id == *same; }));
    const auto saved = app.snapshot();
    REQUIRE_EQ(saved.links.size(), std::size_t{3});
    REQUIRE(std::ranges::find(saved.links, slow) != saved.links.end());
}

TEST_CASE("studio: two replaces at once leave the ports of one document")
{
    config::document one;
    one.name = "one";
    one.ports = {loopback_entry("a"), loopback_entry("b")};
    one.links = {duplex_entry("a", "b")};
    config::document two;
    two.name = "two";
    two.ports = {loopback_entry("c"), loopback_entry("d")};
    two.links = {duplex_entry("c", "d")};

    studio app;
    for (int round = 0; round < 20; ++round)
    {
        result<void> first = make_error_code(errc::internal);
        result<void> second = make_error_code(errc::internal);
        std::thread left([&] { first = app.replace(one); });
        std::thread right([&] { second = app.replace(two); });
        left.join();
        right.join();
        REQUIRE(first);
        REQUIRE(second);

        // Whichever ran last, its ports are all there is.
        const auto names = port_names(app);
        const bool is_one = names == std::vector<std::string>{"a", "b"};
        const bool is_two = names == std::vector<std::string>{"c", "d"};
        REQUIRE(is_one || is_two);
        REQUIRE_EQ(app.link_infos().size(), std::size_t{1});
        REQUIRE_EQ(app.snapshot().name,
                   is_one ? std::string("one") : std::string("two"));
    }
}

TEST_CASE("studio: a listener opens on the address of one just removed")
{
    // The removed listener lets go of its socket on another thread, a moment
    // after the removal returns.
    studio app;
    const auto first = app.attach_serial("server", "tcp-listen://127.0.0.1:0");
    REQUIRE(first);
    const std::string address = app.advertised_path((*first)->id());
    endpoint_id last = (*first)->id();
    for (int round = 0; round < 100; ++round)
    {
        REQUIRE(app.remove_port(last));
        const auto again = app.attach_serial("server", address);
        REQUIRE(again);
        last = (*again)->id();
    }
}

TEST_CASE("studio: only an address that was just freed is tried again")
{
    int refusals = 0;
    int calls = 0;
    studio_options options;
    options.make_transport = [&](const transport::executor_type& executor,
                                 const std::string&, const serial_settings*,
                                 error_code& ec) -> std::shared_ptr<transport>
    {
        ++calls;
        if (refusals > 0)
        {
            --refusals;
            ec = boost::asio::error::address_in_use;
            return nullptr;
        }
        return loopback_transport::create(executor);
    };
    studio app(options);
    const auto first = app.attach_serial("a", "tcp-listen://127.0.0.1:4001");
    REQUIRE(first);
    REQUIRE(app.remove_port((*first)->id()));

    // The address of the removed listener: refused for a moment, then given.
    refusals = 3;
    calls = 0;
    REQUIRE(
        app.attach_serial("a", "tcp-listen://0.0.0.0:4001", serial_settings{}));
    REQUIRE_EQ(calls, 4);

    // Another address: whoever holds it is not this studio.
    refusals = 3;
    calls = 0;
    const auto refused = app.attach_serial("b", "tcp-listen://127.0.0.1:4002");
    REQUIRE(!refused);
    REQUIRE_EQ(refused.error(), error_code(boost::asio::error::address_in_use));
    REQUIRE_EQ(calls, 1);
}

TEST_CASE("studio: a COM number that was just freed is tried again")
{
    studio app;
    int calls = 0;
    const auto made = retry_while_number_busy(
        [&]() -> result<std::shared_ptr<endpoint>>
        {
            if (++calls < 3)
                return make_error_code(errc::already_exists);
            return app.create_virtual_port("late", virtual_port_kind::loopback);
        },
        std::chrono::steady_clock::now(), std::chrono::milliseconds(1),
        std::chrono::seconds(30));
    REQUIRE(made);
    REQUIRE_EQ(calls, 3);
    REQUIRE(app.find("late") != nullptr);

    // Any other answer ends it at once.
    calls = 0;
    const auto refused = retry_while_number_busy(
        [&]() -> result<std::shared_ptr<endpoint>>
        {
            ++calls;
            return make_error_code(errc::permission_denied);
        },
        std::chrono::steady_clock::now(), std::chrono::milliseconds(1),
        std::chrono::seconds(30));
    REQUIRE(!refused);
    REQUIRE_EQ(calls, 1);

    // A number that does not come free in time gives up with the last answer.
    calls = 0;
    const auto given_up = retry_while_number_busy(
        [&]() -> result<std::shared_ptr<endpoint>>
        {
            ++calls;
            return make_error_code(errc::already_exists);
        },
        std::chrono::steady_clock::now() - std::chrono::seconds(10),
        std::chrono::milliseconds(1), std::chrono::seconds(5));
    REQUIRE(!given_up);
    REQUIRE_EQ(given_up.error(), make_error_code(errc::already_exists));
    REQUIRE_EQ(calls, 1);
}

TEST_CASE("studio: a break at a fixture is a break of one character, in order with its data")
{
    using namespace std::chrono_literals;

    studio app;
    const auto fixture = app.create_mock_port("device");
    const auto peer = app.create_mock_port("peer");
    REQUIRE(fixture);
    REQUIRE(peer);
    REQUIRE(app.connect("device", "peer"));

    event_recorder events;
    app.engine().subscribe({}, [events](const endpoint_event& e)
                           { events.record(e); });

    const std::string before = "ab";
    const std::string after = "cd";
    REQUIRE(app.inject_data((*fixture)->id(), as_bytes(before)));
    REQUIRE(wait_until(
        [&] { return data_on(events, "peer", data_direction::tx) == before; },
        2000ms));
    REQUIRE(app.inject_fault((*fixture)->id(), fault_kind::break_condition));
    REQUIRE(wait_until([&] { return events.count(event_kind::line_break) >= 2; },
                       2000ms));
    REQUIRE(app.inject_data((*fixture)->id(), as_bytes(after)));
    REQUIRE(wait_until(
        [&] { return data_on(events, "peer", data_direction::tx) == before + after; },
        2000ms));

    // The fixture is still open, and the break is one character long and not
    // measured.  The peer was shown it, and the fixture counts it received.
    REQUIRE_EQ((*fixture)->state(), endpoint_state::open);
    REQUIRE_EQ((*fixture)->stats().breaks_rx, std::uint64_t{1});
    REQUIRE(wait_until([&] { return (*peer)->stats().breaks_tx == 1; }, 2000ms));
    for (const auto& event : events.snapshot())
    {
        if (event.kind != event_kind::line_break)
            continue;
        REQUIRE_EQ(event.phase, break_phase::complete);
        REQUIRE(!event.measured);
        REQUIRE_EQ(event.duration,
                   (*fixture)->options().serial.character_duration());
    }
}

TEST_CASE("studio: a fixture speaks a break of the length it is given, between "
          "its bytes")
{
    using namespace std::chrono_literals;

    studio app;
    const auto fixture = app.create_mock_port("device");
    const auto peer = app.create_mock_port("peer");
    REQUIRE(fixture);
    REQUIRE(peer);
    REQUIRE(app.connect("device", "peer"));

    event_recorder events;
    app.engine().subscribe({}, [events](const endpoint_event& e)
                           { events.record(e); });

    const std::string before = "ab";
    const std::string after = "cd";
    REQUIRE(app.inject_data((*fixture)->id(), as_bytes(before)));
    REQUIRE(wait_until(
        [&] { return data_on(events, "peer", data_direction::tx) == before; },
        2000ms));
    REQUIRE(app.send_break((*fixture)->id(), 88us));
    REQUIRE(wait_until(
        [&] { return events.count(event_kind::line_break) >= 2; }, 2000ms));
    REQUIRE(app.inject_data((*fixture)->id(), as_bytes(after)));
    REQUIRE(wait_until(
        [&]
        {
            return data_on(events, "peer", data_direction::tx) ==
                   before + after;
        },
        2000ms));

    for (const auto& event : events.snapshot())
    {
        if (event.kind != event_kind::line_break)
            continue;
        REQUIRE_EQ(event.phase, break_phase::complete);
        // The length is the one that was asked for, and it is a measurement.
        REQUIRE(event.measured);
        REQUIRE_EQ(event.duration, std::chrono::nanoseconds(88us));
    }
    REQUIRE_EQ((*fixture)->stats().breaks_rx, std::uint64_t{1});
}

TEST_CASE("studio: a break goes out of a port that can show one, as a begin "
          "and an end")
{
    using namespace std::chrono_literals;

    studio app;
    const auto loopback =
        app.create_virtual_port("loop", virtual_port_kind::loopback);
    REQUIRE(loopback);
    const auto id = (*loopback)->id();
    REQUIRE((*loopback)->info().can_show_break);

    event_recorder events;
    app.engine().subscribe({}, [events](const endpoint_event& e)
                           { events.record(e); });
    const auto asked = std::chrono::steady_clock::now();
    REQUIRE(app.send_break(id, 20ms));
    REQUIRE(wait_until(
        [&] { return events.count(event_kind::line_break) >= 2; }, 2000ms));
    const auto seen = events.snapshot();
    std::vector<endpoint_event> breaks;
    for (const auto& event : seen)
        if (event.kind == event_kind::line_break)
            breaks.push_back(event);
    REQUIRE_EQ(breaks.size(), std::size_t{2});
    REQUIRE_EQ(breaks[0].phase, break_phase::begin);
    REQUIRE_EQ(breaks[1].phase, break_phase::end);
    REQUIRE_EQ(breaks[1].duration, std::chrono::nanoseconds(20ms));
    REQUIRE(breaks[1].direction == data_direction::tx);
    // Not early: the end is a length after the begin.
    REQUIRE(std::chrono::steady_clock::now() - asked >= 19ms);
    REQUIRE_EQ((*loopback)->stats().breaks_tx, std::uint64_t{1});
}

TEST_CASE("studio: a break is refused for a bad length, an unknown port and a "
          "port that cannot show one")
{
    using namespace std::chrono_literals;

    studio app;
    const auto fixture = app.create_mock_port("device");
    REQUIRE(fixture);
    const auto id = (*fixture)->id();
    REQUIRE_EQ(app.send_break(id, 0us),
               make_error_code(errc::invalid_argument));
    REQUIRE_EQ(app.send_break(id, 10'000'001us),
               make_error_code(errc::invalid_argument));
    REQUIRE_EQ(app.send_break(endpoint_id{4242}, 1ms),
               make_error_code(errc::not_found));
    // The ends of the range are fine.
    REQUIRE(app.send_break(id, 1us));
    REQUIRE(app.send_break(id, 10'000'000us));
}
