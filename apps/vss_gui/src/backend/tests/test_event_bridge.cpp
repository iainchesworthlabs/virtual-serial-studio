//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "backend/canvas_edit.hpp"
#include "backend/engine_studio_backend.hpp"
#include "backend/event_bridge.hpp"

#include "qt_wait.hpp"
#include "test_framework.hpp"

#include <vss/core/hub.hpp>
#include <vss/ports/loopback_transport.hpp>
#include <vss/ports/peer_open.hpp>
#include <vss/studio/studio.hpp>

#include <QByteArray>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace
{

vss::endpoint_event make_event(int sequence)
{
    vss::endpoint_event event;
    event.kind = vss::event_kind::log_message;
    event.endpoint = 1;
    event.name = "test";
    event.message = "event " + std::to_string(sequence);
    event.when = vss::clock_type::now();
    return event;
}

using vss_test::spin;
using vss_test::wait_until;

vss::hub_options make_hub_options()
{
    vss::hub_options options;
    options.io_threads = 1;
    options.traffic_capacity = 64;
    return options;
}

} // namespace

TEST_CASE("event bridge: batches hub events on the GUI thread")
{
    vss::hub hub{make_hub_options()};
    hub.start();

    vss::gui::EventBridge::options options;
    options.interval_ms = 60000;
    options.max_events = 128;

    {
        vss::gui::EventBridge bridge(hub, options);
        int batches = 0;
        std::size_t last_size = 0;
        QThread* delivery_thread = nullptr;
        QObject::connect(&bridge, &vss::gui::EventBridge::batch_ready, &bridge,
                         [&](const vss::gui::event_batch& events)
                         {
                             ++batches;
                             last_size =
                                 static_cast<std::size_t>(events.size());
                             delivery_thread = QThread::currentThread();
                         });

        bridge.start();
        for (int index = 0; index < 40; ++index)
            hub.publish(make_event(index));

        REQUIRE(wait_until([&bridge] { return bridge.delivered() >= 40; }));

        REQUIRE_EQ(bridge.delivered(), std::uint64_t{40});
        REQUIRE_EQ(batches, 0);

        bridge.flush();
        REQUIRE_EQ(batches, 1);
        REQUIRE_EQ(last_size, std::size_t{40});
        REQUIRE(delivery_thread == QCoreApplication::instance()->thread());
    }

    hub.stop();
    hub.join();
}

TEST_CASE("event bridge: the bytes of a batch share one block")
{
    vss::hub hub{make_hub_options()};
    hub.start();

    vss::gui::EventBridge::options options;
    options.interval_ms = 60000;
    {
        vss::gui::EventBridge bridge(hub, options);
        vss::gui::event_batch seen;
        QObject::connect(&bridge, &vss::gui::EventBridge::batch_ready, &bridge,
                         [&seen](const vss::gui::event_batch& events)
                         { seen = events; });
        bridge.start();

        // Data of three sizes from two ports, and an event with no bytes
        // between them.
        const std::vector<std::string> payloads{"first", std::string(300, 'b'),
                                                "c"};
        for (std::size_t index = 0; index < payloads.size(); ++index)
        {
            vss::endpoint_event event;
            event.kind = vss::event_kind::data;
            event.endpoint = index == 1 ? 2 : 1;
            event.name = index == 1 ? "other" : "port";
            event.direction = vss::data_direction::tx;
            vss::byte_buffer bytes;
            for (const char character : payloads[index])
                bytes.push_back(static_cast<vss::byte>(character));
            event.data =
                std::make_shared<const vss::byte_buffer>(std::move(bytes));
            hub.publish(event);
            if (index == 0)
                hub.publish(make_event(7));
        }
        REQUIRE(wait_until([&bridge] { return bridge.delivered() >= 4; }));
        bridge.flush();

        REQUIRE_EQ(seen.size(), 4);
        REQUIRE_EQ(seen[0].data.to_byte_array(), QByteArray("first"));
        REQUIRE(seen[1].data.empty());
        REQUIRE_EQ(seen[1].message, QStringLiteral("event 7"));
        REQUIRE_EQ(seen[2].data.to_byte_array(), QByteArray(300, 'b'));
        REQUIRE_EQ(seen[2].data.size(), 300);
        REQUIRE_EQ(seen[3].data.to_byte_array(), QByteArray("c"));
        REQUIRE_EQ(seen[3].data.first(256).size(), 1);
        REQUIRE_EQ(seen[0].name, QStringLiteral("port"));
        REQUIRE_EQ(seen[2].name, QStringLiteral("other"));
        REQUIRE_EQ(seen[3].name, QStringLiteral("port"));
        // The parts follow each other in one block.
        REQUIRE(seen[2].data.data() == seen[0].data.data() + 5);
        REQUIRE(seen[3].data.data() == seen[2].data.data() + 300);

        // A port that is renamed gets its new name.
        vss::endpoint_event renamed = make_event(8);
        renamed.name = "renamed";
        hub.publish(renamed);
        REQUIRE(wait_until([&bridge] { return bridge.delivered() >= 5; }));
        bridge.flush();
        REQUIRE_EQ(seen.size(), 1);
        REQUIRE_EQ(seen[0].name, QStringLiteral("renamed"));
    }

    hub.stop();
    hub.join();
}

TEST_CASE("event bridge: caps the queue and counts dropped events")
{
    vss::hub hub{make_hub_options()};
    hub.start();

    vss::gui::EventBridge::options options;
    options.interval_ms = 60000;
    options.max_events = 10;

    {
        vss::gui::EventBridge bridge(hub, options);
        int batches = 0;
        std::size_t last_size = 0;
        QObject::connect(&bridge, &vss::gui::EventBridge::batch_ready, &bridge,
                         [&](const vss::gui::event_batch& events)
                         {
                             ++batches;
                             last_size =
                                 static_cast<std::size_t>(events.size());
                         });

        bridge.start();
        for (int index = 0; index < 50; ++index)
            hub.publish(make_event(index));
        REQUIRE(wait_until([&bridge] { return bridge.delivered() >= 50; }));

        REQUIRE_EQ(bridge.delivered(), std::uint64_t{50});
        REQUIRE_EQ(bridge.dropped(), std::uint64_t{40});
        bridge.flush();
        REQUIRE_EQ(batches, 1);
        REQUIRE_EQ(last_size, std::size_t{10});
        REQUIRE_EQ(bridge.dropped(), std::uint64_t{40});
    }

    hub.stop();
    hub.join();
}

TEST_CASE("event bridge: stop unsubscribes but keeps the shared queue alive")
{
    vss::hub hub{make_hub_options()};
    hub.start();

    vss::gui::EventBridge::options options;
    options.interval_ms = 60000;

    {
        vss::gui::EventBridge bridge(hub, options);
        // A second subscriber sees every event the hub dispatches. Sinks run
        // in publish order on one strand, so once it has seen the last event
        // the hub has finished dispatching all the earlier ones.
        auto seen = std::make_shared<std::atomic<int>>(0);
        const auto probe =
            hub.subscribe({}, [seen](const vss::endpoint_event&)
                          { seen->fetch_add(1, std::memory_order_relaxed); });

        bridge.start();
        for (int index = 0; index < 5; ++index)
            hub.publish(make_event(index));
        REQUIRE(wait_until([&bridge] { return bridge.delivered() >= 5; }));
        REQUIRE_EQ(bridge.delivered(), std::uint64_t{5});

        bridge.stop();
        for (int index = 0; index < 5; ++index)
            hub.publish(make_event(index));
        // Plus one more, so the dispatch of the fifth is also finished.
        hub.publish(make_event(5));
        REQUIRE(wait_until([&seen] { return seen->load() >= 11; }));
        REQUIRE_EQ(bridge.delivered(), std::uint64_t{5});
        hub.unsubscribe(probe);
    }

    hub.stop();
    hub.join();
}

TEST_CASE("event bridge: restart drops events queued before stop")
{
    vss::hub hub{make_hub_options()};
    hub.start();

    vss::gui::EventBridge::options options;
    options.interval_ms = 60000;

    {
        vss::gui::EventBridge bridge(hub, options);
        int batches = 0;
        QObject::connect(&bridge, &vss::gui::EventBridge::batch_ready, &bridge,
                         [&batches](const vss::gui::event_batch&)
                         { ++batches; });

        bridge.start();
        for (int index = 0; index < 3; ++index)
            hub.publish(make_event(index));
        REQUIRE(wait_until([&bridge] { return bridge.delivered() >= 3; }));
        REQUIRE_EQ(bridge.delivered(), std::uint64_t{3});

        bridge.stop();
        bridge.start();
        bridge.flush();
        REQUIRE_EQ(batches, 0);

        hub.publish(make_event(99));
        REQUIRE(wait_until([&bridge] { return bridge.delivered() >= 4; }));
        bridge.flush();
        REQUIRE_EQ(batches, 1);
    }

    hub.stop();
    hub.join();
}

TEST_CASE("event bridge: survives a publisher during shutdown")
{
    vss::hub hub{make_hub_options()};
    hub.start();

    std::atomic<bool> running{true};
    std::atomic<int> published{0};
    std::thread publisher(
        [&hub, &running, &published]
        {
            int sequence = 0;
            while (running.load(std::memory_order_relaxed))
            {
                hub.publish(make_event(sequence++));
                published.fetch_add(1, std::memory_order_relaxed);
                std::this_thread::yield();
            }
        });

    REQUIRE(wait_until([&published] { return published.load() > 0; }));

    vss::gui::EventBridge::options options;
    options.interval_ms = 1;
    {
        vss::gui::EventBridge bridge(hub, options);
        bridge.start();
        for (int index = 0; index < 10; ++index)
            spin(2);
    }

    running.store(false);
    publisher.join();
    hub.stop();
    hub.join();
    REQUIRE(published.load() > 0);
}

TEST_CASE("engine backend: ports, links and sends go through the adapter")
{
    vss::studio studio;
    {
        vss::gui::EngineStudioBackend backend(studio);
        const auto first = backend.create_virtual_port(
            QStringLiteral("a"), vss::virtual_port_kind::loopback, true);
        const auto second = backend.create_virtual_port(
            QStringLiteral("b"), vss::virtual_port_kind::loopback, true);
        REQUIRE(first.has_value());
        REQUIRE(second.has_value());
        REQUIRE_EQ(backend.ports().size(), std::size_t{2});
        // Only a pseudo terminal on a platform that can inspect other
        // processes has a definite answer; a loopback port never does.
        REQUIRE_EQ(backend.caps().peer_open, vss::peer_open_supported());
        REQUIRE(backend.caps().line_format);
        REQUIRE_EQ(vss_test::require_value(backend.port(*first)).peer,
                   vss::gui::peer_state::unknown);

        const auto link =
            backend.connect_ports(*first, *second, vss::link_options{});
        REQUIRE(link.has_value());
        REQUIRE_EQ(backend.links().size(), std::size_t{1});
        REQUIRE_EQ(backend.links()[0].shape, vss::gui::link_shape::two_way);

        REQUIRE(backend.send(*first, QByteArrayLiteral("hello")).has_value());
        // The send is written on the endpoint's own strand, so the counter
        // moves some time later. Poll the view until it does.
        REQUIRE(wait_until(
            [&backend, &first]
            {
                backend.refresh();
                return backend.port(*first)->stats.bytes_tx >= 5;
            }));
    }
}

TEST_CASE("engine backend: the line wiring of a link can be read and changed")
{
    vss::studio studio;
    vss::gui::EngineStudioBackend backend(studio);
    REQUIRE(backend.caps().line_matrix);

    const auto first = backend.create_virtual_port(
        QStringLiteral("a"), vss::virtual_port_kind::loopback, true);
    const auto second = backend.create_virtual_port(
        QStringLiteral("b"), vss::virtual_port_kind::loopback, true);
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    const auto link =
        backend.connect_ports(*first, *second, vss::link_options{});
    REQUIRE(link.has_value());

    // A new link has the null-modem cable.
    const auto standard = backend.link_wiring(*link);
    REQUIRE(standard.has_value());
    REQUIRE(*standard == vss::gui::line_wiring{});

    vss::gui::line_wiring wiring;
    wiring.dtr_to_dsr = false;
    wiring.dtr_to_ri = true;
    wiring.rts_to_cts = false;
    wiring.rts_to_dcd = true;
    REQUIRE(backend.set_link_wiring(*link, wiring).has_value());
    const auto changed = backend.link_wiring(*link);
    REQUIRE(changed.has_value());
    REQUIRE(*changed == wiring);

    REQUIRE(!backend.set_link_wiring(vss::link_id{9999}, wiring).has_value());
    REQUIRE(!backend.link_wiring(vss::link_id{9999}).has_value());
}

TEST_CASE(
    "engine backend: a send from a fixture reaches the far end of its link")
{
    vss::studio studio;
    vss::gui::EngineStudioBackend backend(studio);
    const auto fixture = backend.create_mock_port(QStringLiteral("modem"),
                                                  vss::serial_settings{},
                                                  QStringLiteral("scripted"));
    const auto peer = backend.create_virtual_port(
        QStringLiteral("peer"), vss::virtual_port_kind::loopback, true);
    REQUIRE(fixture.has_value());
    REQUIRE(peer.has_value());
    REQUIRE(backend.connect_ports(*fixture, *peer, vss::link_options{})
                .has_value());

    // The fixture is the device: its bytes arrive on it and the hub writes
    // them to the peer.
    REQUIRE(backend.send(*fixture, QByteArrayLiteral("hello")).has_value());
    REQUIRE(wait_until(
        [&]
        {
            backend.refresh();
            return backend.port(*fixture)->stats.bytes_rx >= 5 &&
                   backend.port(*peer)->stats.bytes_tx >= 5;
        }));
}

TEST_CASE("engine backend: a fixture can echo, and a plain port cannot")
{
    vss::studio studio;
    vss::gui::EngineStudioBackend backend(studio);
    REQUIRE(backend.caps().fixture_echo);
    const auto fixture = backend.create_mock_port(QStringLiteral("modem"),
                                                  vss::serial_settings{},
                                                  QStringLiteral("scripted"));
    const auto plain = backend.create_virtual_port(
        QStringLiteral("plain"), vss::virtual_port_kind::loopback, true);
    REQUIRE(fixture.has_value());
    REQUIRE(plain.has_value());

    REQUIRE(!backend.set_echo(*plain, true).has_value());
    REQUIRE(!backend.echo(*plain));
    REQUIRE(backend.set_echo(*fixture, true).has_value());
    REQUIRE(backend.echo(*fixture));

    // A byte written to the fixture comes back from it.
    studio.engine().find_endpoint(*fixture)->write(vss::as_bytes("ab"));
    REQUIRE(wait_until(
        [&]
        {
            backend.refresh();
            return backend.port(*fixture)->stats.bytes_rx >= 2;
        }));

    REQUIRE(backend.set_echo(*fixture, false).has_value());
    REQUIRE(!backend.echo(*fixture));
}

TEST_CASE("engine backend: a port answers with a script the setup keeps")
{
    vss::studio studio;
    vss::gui::EngineStudioBackend backend(studio);
    REQUIRE(backend.caps().port_scripts);
    const auto fixture = backend.create_mock_port(QStringLiteral("device"), {},
                                                  QStringLiteral("scripted"));
    REQUIRE(fixture.has_value());
    REQUIRE(!backend.port_script_stats(*fixture).has_value());
    const QString script =
        QStringLiteral(R"({"rules":[{"match":"01","reply":"02"}]})");
    REQUIRE(backend.set_port_script(*fixture, script).has_value());
    REQUIRE_EQ(backend.port_script(*fixture), script);
    REQUIRE(backend.port_script_stats(*fixture).has_value());
    REQUIRE_EQ(backend.snapshot().ports.front().script, script.toStdString());
    REQUIRE(
        !backend.set_port_script(*fixture, QStringLiteral("{")).has_value());
    REQUIRE(backend.set_port_script(*fixture, {}).has_value());
    REQUIRE(backend.snapshot().ports.front().script.empty());
}

TEST_CASE("event bridge: a flood is delivered in slices, none of them larger "
          "than the limit")
{
    vss::hub hub{make_hub_options()};
    hub.start();

    vss::gui::EventBridge::options options;
    options.interval_ms = 20;
    options.max_events = 1000;
    options.max_batch = 25;

    {
        vss::gui::EventBridge bridge(hub, options);
        int batches = 0;
        std::size_t largest = 0;
        std::size_t total = 0;
        QObject::connect(
            &bridge, &vss::gui::EventBridge::batch_ready, &bridge,
            [&](const vss::gui::event_batch& events)
            {
                ++batches;
                largest =
                    std::max(largest, static_cast<std::size_t>(events.size()));
                total += static_cast<std::size_t>(events.size());
            });

        bridge.start();
        for (int index = 0; index < 200; ++index)
            hub.publish(make_event(index));
        REQUIRE(wait_until([&bridge] { return bridge.delivered() >= 200; }));

        // Every event arrives, but the timer path never hands the window more
        // than a slice at a time.
        REQUIRE(wait_until([&] { return total == 200; }));
        REQUIRE(largest <= std::size_t{25});
        REQUIRE(batches >= 8);
        REQUIRE_EQ(bridge.pending(), std::size_t{0});
    }

    hub.stop();
    hub.join();
}

TEST_CASE("engine backend: traffic raises stats_changed and leaves "
          "ports_changed alone")
{
    vss::studio studio;
    vss::gui::EngineStudioBackend backend(studio);
    const auto fixture = backend.create_mock_port(QStringLiteral("modem"),
                                                  vss::serial_settings{},
                                                  QStringLiteral("scripted"));
    const auto peer = backend.create_virtual_port(
        QStringLiteral("peer"), vss::virtual_port_kind::loopback, true);
    REQUIRE(fixture.has_value());
    REQUIRE(peer.has_value());
    REQUIRE(backend.connect_ports(*fixture, *peer, vss::link_options{})
                .has_value());
    // Let the setup settle, so the opening of the ports is not counted.
    spin(100);
    backend.refresh();

    int ports_changed = 0;
    int links_changed = 0;
    int stats_changed = 0;
    QObject::connect(&backend, &vss::gui::StudioBackend::ports_changed,
                     [&ports_changed] { ++ports_changed; });
    QObject::connect(&backend, &vss::gui::StudioBackend::links_changed,
                     [&links_changed] { ++links_changed; });
    QObject::connect(&backend, &vss::gui::StudioBackend::stats_changed,
                     [&stats_changed] { ++stats_changed; });

    REQUIRE(backend.send(*fixture, QByteArrayLiteral("hello")).has_value());
    REQUIRE(wait_until(
        [&]
        {
            backend.refresh();
            return backend.port(*peer)->stats.bytes_tx >= 5;
        }));

    // The numbers moved, and only the numbers: nothing is told that a port or
    // a link changed, so no pane rebuilds itself for a byte count.
    REQUIRE(stats_changed > 0);
    REQUIRE_EQ(ports_changed, 0);
    REQUIRE_EQ(links_changed, 0);
}

TEST_CASE("engine backend: traffic arrives several times in a refresh "
          "interval, and the counters once")
{
    vss::studio studio;
    vss::gui::EngineStudioBackend backend(studio);
    backend.set_refresh_interval(1000);
    const auto fixture = backend.create_mock_port(QStringLiteral("modem"),
                                                  vss::serial_settings{},
                                                  QStringLiteral("scripted"));
    const auto peer = backend.create_virtual_port(
        QStringLiteral("peer"), vss::virtual_port_kind::loopback, true);
    REQUIRE(fixture.has_value());
    REQUIRE(peer.has_value());
    REQUIRE(backend.connect_ports(*fixture, *peer, vss::link_options{})
                .has_value());
    spin(300);

    int batches = 0;
    int readings = 0;
    QObject::connect(&backend, &vss::gui::StudioBackend::batch_ready,
                     [&batches](const vss::gui::event_batch&) { ++batches; });
    QObject::connect(&backend, &vss::gui::StudioBackend::stats_changed,
                     [&readings] { ++readings; });

    // Sends until enough batches came, so a slow computer only takes longer.
    QElapsedTimer spent;
    spent.start();
    REQUIRE(wait_until(
        [&]
        {
            static_cast<void>(
                backend.send(*fixture, QByteArrayLiteral("tick")));
            return batches >= 12;
        }));
    // One reading for each interval that passed, and one at either end.
    REQUIRE(readings <= spent.elapsed() / 1000 + 2);
    REQUIRE(readings < batches);
}

namespace
{

vss::config::document two_loopbacks(const char* first, const char* second)
{
    vss::config::document document;
    for (const char* name : {first, second})
    {
        vss::config::port_entry port;
        port.name = name;
        port.kind = "virtual";
        port.virtual_kind = "loopback";
        document.ports.push_back(port);
    }
    vss::config::link_entry link;
    link.mode = "duplex";
    link.sources = {first};
    link.targets = {second};
    document.links.push_back(link);
    return document;
}

std::vector<std::string> port_names(vss::gui::EngineStudioBackend& backend)
{
    std::vector<std::string> names;
    for (const auto& port : backend.ports())
        names.push_back(port.name.toStdString());
    std::sort(names.begin(), names.end());
    return names;
}

} // namespace

TEST_CASE("engine backend: replace leaves only the ports of the document")
{
    vss::studio studio;
    vss::gui::EngineStudioBackend backend(studio);

    // A setup is running.  Opening another file must leave that file's ports
    // and no others, and the running ports that it has too stay as they are.
    REQUIRE(backend.apply(two_loopbacks("a", "b"), true).has_value());
    REQUIRE_EQ(backend.ports().size(), std::size_t{2});
    const auto kept = backend.ports().front();

    vss::config::document other = two_loopbacks("c", "d");
    REQUIRE(backend.replace(other).has_value());
    REQUIRE((port_names(backend) == std::vector<std::string>{"c", "d"}));
    REQUIRE_EQ(backend.links().size(), std::size_t{1});
    REQUIRE(!backend.port(kept.id).has_value());

    // The setup that runs, opened again: nothing is made twice, and the ports
    // are the same ports.
    const auto before = backend.ports();
    REQUIRE(backend.replace(backend.snapshot()).has_value());
    REQUIRE_EQ(backend.ports().size(), before.size());
    for (const auto& port : before)
        REQUIRE(backend.port(port.id).has_value());
    REQUIRE_EQ(backend.links().size(), std::size_t{1});

    // A setup the engine refuses leaves what runs as it was.
    vss::config::document broken = two_loopbacks("x", "y");
    vss::config::port_entry bad;
    bad.name = "bad";
    bad.kind = "physical";
    bad.uri = "serial://no-such-device-for-tests";
    broken.ports.push_back(bad);
    REQUIRE(!backend.replace(broken).has_value());
    REQUIRE((port_names(backend) == std::vector<std::string>{"c", "d"}));
    REQUIRE_EQ(backend.links().size(), std::size_t{1});

    // apply still only adds.
    REQUIRE(backend.apply(two_loopbacks("c", "d"), true).has_value());
    REQUIRE_EQ(backend.ports().size(), std::size_t{4});
}

TEST_CASE("engine backend: new serial settings of a port raise ports_changed")
{
    vss::studio studio;
    vss::gui::EngineStudioBackend backend(studio);
    const auto port = backend.create_virtual_port(
        QStringLiteral("a"), vss::virtual_port_kind::loopback, true);
    REQUIRE(port.has_value());
    spin(100);
    backend.refresh();

    int ports_changed = 0;
    QObject::connect(&backend, &vss::gui::StudioBackend::ports_changed,
                     [&ports_changed] { ++ports_changed; });

    // The window marks the setup changed when this signal arrives, and a
    // loopback keeps nothing but the values: no other part of its view changes
    // with them.
    const auto view = backend.port(*port);
    REQUIRE(view.has_value());
    vss::serial_settings settings = view->serial;
    settings.baud_rate = 9600;
    settings.parity = vss::parity_mode::even;
    REQUIRE(backend.set_port_settings(*port, settings).has_value());
    backend.refresh();
    REQUIRE(ports_changed > 0);
    const auto changed = backend.port(*port);
    REQUIRE(changed.has_value());
    REQUIRE_EQ(changed->serial.baud_rate, 9600u);
}

TEST_CASE("engine backend: two replaces at once leave one document")
{
    vss::studio studio;
    vss::gui::EngineStudioBackend backend(studio);
    const auto first = two_loopbacks("a", "b");
    const auto second = two_loopbacks("c", "d");
    for (int round = 0; round < 10; ++round)
    {
        vss::result<void> left = vss::make_error_code(vss::errc::internal);
        vss::result<void> right = vss::make_error_code(vss::errc::internal);
        std::thread one([&] { left = backend.replace(first); });
        std::thread other([&] { right = backend.replace(second); });
        one.join();
        other.join();
        REQUIRE(left.has_value());
        REQUIRE(right.has_value());
        const auto names = port_names(backend);
        REQUIRE((names == std::vector<std::string>{"a", "b"} ||
                 names == std::vector<std::string>{"c", "d"}));
        REQUIRE_EQ(backend.links().size(), std::size_t{1});
    }
}

TEST_CASE("engine backend: an older look does not undo a newer one")
{
    vss::studio studio;
    vss::gui::EngineStudioBackend backend(studio);
    const auto first = two_loopbacks("a", "b");
    const auto second = two_loopbacks("c", "d");

    // Other threads look at the engine all the time.  A look that began before
    // a change and ends after it must not bring the old ports back.
    std::atomic<bool> done{false};
    constexpr std::size_t kLookers = 3;
    std::vector<std::thread> lookers;
    lookers.reserve(kLookers);
    for (std::size_t looker = 0; looker < kLookers; ++looker)
        lookers.emplace_back(
            [&]
            {
                while (!done.load())
                    backend.refresh();
            });

    bool replaced = true;
    int stale = 0;
    for (int round = 0; round < 300; ++round)
    {
        const bool even = round % 2 == 0;
        replaced = backend.replace(even ? first : second) && replaced;
        const auto wanted = even ? std::vector<std::string>{"a", "b"}
                                 : std::vector<std::string>{"c", "d"};
        for (int look = 0; look < 20; ++look)
        {
            if (port_names(backend) != wanted)
                ++stale;
        }
    }
    done.store(true);
    for (auto& looker : lookers)
        looker.join();
    REQUIRE(replaced);
    REQUIRE_EQ(stale, 0);
}

TEST_CASE("engine backend: network ports are made while the window looks on")
{
    // A dialog makes ports on a worker thread, and the window looks at the
    // engine meanwhile.  Both keep the history of each network client.
    vss::studio_options options;
    options.make_transport =
        [](const vss::transport::executor_type&, const std::string&,
           const vss::serial_settings*,
           vss::error_code& ec) -> std::shared_ptr<vss::transport>
    {
        ec = vss::make_error_code(vss::errc::timeout);
        return nullptr;
    };
    vss::studio studio(options);
    vss::gui::EngineStudioBackend backend(studio);

    constexpr int kPorts = 60;
    std::atomic<bool> done{false};
    bool made = true;
    std::thread worker(
        [&]
        {
            for (int index = 0; index < kPorts; ++index)
            {
                const auto port = backend.attach_network_alone(
                    QStringLiteral("client"),
                    QStringLiteral("tcp://127.0.0.1:4001"), {}, true);
                made = made && port.has_value();
            }
            done.store(true);
        });
    while (!done.load())
    {
        backend.refresh();
        QCoreApplication::processEvents();
    }
    worker.join();
    REQUIRE(made);

    backend.refresh();
    const auto ports = backend.ports();
    REQUIRE_EQ(ports.size(), static_cast<std::size_t>(kPorts));
    for (const auto& port : ports)
        REQUIRE(port.connection.has_value());
}

TEST_CASE("engine backend: a monitor is added to a device and to a new port")
{
    vss::studio studio;
    vss::gui::EngineStudioBackend backend(studio);

    // A device with its own line settings, which the new port copies.
    vss::serial_settings settings;
    settings.baud_rate = 9600;
    const auto device = backend.create_mock_port(QStringLiteral("port 1"),
                                                 settings,
                                                 QStringLiteral("scripted"));
    REQUIRE(device.has_value());

    vss::gui::bundle_request request =
        vss::gui::default_request(vss::gui::canvas_item::monitor,
                                  backend.ports());
    request.slots[0] = {vss::gui::slot_kind::existing, QStringLiteral("port 1")};
    const auto made = vss::gui::build_bundle(backend, request);
    REQUIRE(made.has_value());
    REQUIRE_EQ(backend.links().size(), std::size_t{1});
    REQUIRE(backend.links().front().shape == vss::gui::link_shape::monitor);

    // A new port from the canvas, then a monitor wired to another new port.
    const auto fresh = backend.create_virtual_port(
        QStringLiteral("fresh"), vss::virtual_port_kind::loopback, true);
    REQUIRE(fresh.has_value());
    const auto wired = vss::gui::make_wire(
        backend, *fresh, *device, vss::gui::wire_kind::monitor);
    REQUIRE(wired.has_value());
}

TEST_CASE("engine backend: a setup with another arrangement says it changed")
{
    vss::studio studio;
    vss::gui::EngineStudioBackend backend(studio);
    REQUIRE(backend.create_virtual_port(
        QStringLiteral("a"), vss::virtual_port_kind::loopback, true));

    auto document = backend.snapshot();
    REQUIRE(document.window.empty());
    document.window.diagram = {{"a", 40, 60}};
    int told = 0;
    QObject::connect(&backend, &vss::gui::StudioBackend::ports_changed,
                     [&told] { ++told; });
    REQUIRE(backend.replace(document));
    REQUIRE(told >= 1);
    REQUIRE(backend.window_notes() == document.window);

    // The same setup again is no change.
    told = 0;
    REQUIRE(backend.replace(document));
    REQUIRE_EQ(told, 0);
}

TEST_CASE("engine backend: a port says that it waits for its device")
{
    std::mutex mutex;
    std::vector<vss::serial_device_info> devices(1);
    devices.front().path = "/dev/ttyUSB0";
    devices.front().identity = "usb:a";

    // Only the device is made up: a loopback stands in for the open port.
    vss::studio_options options;
    options.device_wait_step = std::chrono::milliseconds(20);
    options.list_devices = [&]
    {
        const std::lock_guard lock(mutex);
        return devices;
    };
    options.make_transport = [](const vss::transport::executor_type& executor,
                                const std::string&, const vss::serial_settings*,
                                vss::error_code&)
    { return vss::loopback_transport::create(executor); };
    vss::studio studio(options);
    studio.set_device_reconnect(true);
    vss::gui::EngineStudioBackend backend(studio);
    const auto id = backend.attach_serial(
        QStringLiteral("device"), QStringLiteral("serial:///dev/ttyUSB0"), {},
        true);
    REQUIRE(id.has_value());
    const auto before = backend.port(*id);
    REQUIRE(before.has_value());
    REQUIRE(!before->waiting_for_device);

    {
        const std::lock_guard lock(mutex);
        devices.clear();
    }
    studio.find("device")->close();
    REQUIRE(wait_until([&] { return backend.port(*id)->waiting_for_device; }));

    {
        const std::lock_guard lock(mutex);
        devices.resize(1);
        devices.front().path = "/dev/ttyUSB1";
        devices.front().identity = "usb:a";
    }
    REQUIRE(wait_until(
        [&]
        {
            return !backend.port(*id)->waiting_for_device &&
                   backend.port(*id)->open;
        }));
}
