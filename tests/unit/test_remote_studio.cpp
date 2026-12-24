//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The studio in the agent, used through `studio_access` as the window uses it
// (docs/agent.md).  A real server and a real pipe or socket are between the two
// ends, and each test has an agent of its own.
//

#include <vss/agent/client.hpp>
#include <vss/agent/remote_studio.hpp>
#include <vss/agent/server.hpp>
#include <vss/core/bytes.hpp>
#include <vss/ports/loopback_transport.hpp>
#include <vss/studio/studio.hpp>
#include <vss/studio/studio_access.hpp>
#include <vss/testkit/harness.hpp>

#include "test_framework.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <vector>

namespace agent = vss::agent;
using namespace std::chrono_literals;

namespace
{

constexpr std::chrono::milliseconds long_wait{20000};

std::string instance_name()
{
    static const unsigned random = std::random_device{}();
    static std::atomic<unsigned> counter{0};
    std::ostringstream out;
    out << "rs-" << std::hex << random << '-' << counter.fetch_add(1);
    return out.str();
}

struct fixture
{
    std::string instance = instance_name();
    vss::studio app;
    agent::server server;
    std::atomic<int> lost{0};
    std::unique_ptr<vss::studio_access> remote;

    explicit fixture(vss::studio_options studio = {})
        : app(std::move(studio)), server(app, options_for(instance))
    {
        REQUIRE(server.start());
        agent::remote_studio_options options;
        options.instance = instance;
        options.event_interval_ms = 10;
        options.quick_timeout = long_wait;
        options.on_lost = [this] { lost.fetch_add(1); };
        auto connected = agent::connect_studio(options);
        REQUIRE(connected);
        remote = std::move(*connected);
    }

    static agent::server_options options_for(const std::string& name)
    {
        agent::server_options options;
        options.instance = name;
        return options;
    }

    vss::endpoint_id loopback(const std::string& name) const
    {
        const auto made = remote->create_virtual_port(
            name, vss::virtual_port_kind::loopback, true, 0);
        REQUIRE(made);
        return *made;
    }

    vss::endpoint_id mock(const std::string& name) const
    {
        const auto made = remote->create_mock_port(name, {}, "scripted");
        REQUIRE(made);
        return *made;
    }

    vss::port_status port(vss::endpoint_id id) const
    {
        const auto status = remote->status();
        REQUIRE(status);
        const auto found = std::ranges::find_if(
            status->ports,
            [id](const vss::port_status& each) { return each.info.id == id; });
        REQUIRE(found != status->ports.end());
        return *found;
    }

    vss::link_info link(vss::link_id id) const
    {
        const auto status = remote->status();
        REQUIRE(status);
        const auto found =
            std::ranges::find(status->links, id, &vss::link_info::id);
        REQUIRE(found != status->links.end());
        return *found;
    }
};

vss::error_code code(vss::errc value)
{
    return vss::make_error_code(value);
}

vss::error_code code(agent::protocol_errc value)
{
    return agent::make_error_code(value);
}

} // namespace

TEST_CASE("remote studio: a port made through it is a port of the agent")
{
    const fixture env;
    REQUIRE(env.remote->running());
    REQUIRE(env.remote->local() == nullptr);

    const vss::endpoint_id id = env.loopback("alpha");
    REQUIRE(env.app.find("alpha") != nullptr);
    const vss::port_status seen = env.port(id);
    REQUIRE_EQ(seen.info.name, std::string("alpha"));
    REQUIRE(seen.info.kind == vss::endpoint_kind::virtual_port);
    REQUIRE(seen.info.open);
    REQUIRE_EQ(seen.info.path, env.app.endpoint_infos().front().path);

    REQUIRE(env.remote->rename_port(id, "beta"));
    REQUIRE_EQ(env.port(id).info.name, std::string("beta"));
    REQUIRE(env.remote->remove_port(id));
    REQUIRE(env.app.endpoint_infos().empty());
}

TEST_CASE("remote studio: settings and link options arrive whole")
{
    const fixture env;
    vss::serial_settings settings;
    settings.baud_rate = 19200;
    settings.data_bits = 7;
    settings.parity = vss::parity_mode::even;
    settings.stop_bits = vss::stop_bits_mode::two;
    settings.flow_control = vss::flow_control_mode::hardware;
    settings.read_timeout = 25ms;
    settings.follow_program = true;
    const auto device = env.remote->create_mock_port("m", settings, "sensor");
    REQUIRE(device);
    REQUIRE(env.port(*device).settings == settings);

    vss::link_options options;
    options.emulate_modem_lines = false;
    options.delay_ms = 40;
    options.jitter_ms = 7;
    options.wiring.dtr_to_ri = true;
    const auto linked =
        env.remote->redirect(*device, env.loopback("p"), options);
    REQUIRE(linked);
    vss::link_info seen = env.link(*linked);
    REQUIRE(seen.mode == vss::link_mode::one_way);
    REQUIRE(!seen.options.emulate_modem_lines);
    REQUIRE_EQ(seen.options.delay_ms, 40U);
    REQUIRE_EQ(seen.options.jitter_ms, 7U);
    REQUIRE(seen.options.wiring == options.wiring);

    vss::link_options bus;
    bus.half_duplex.enabled = true;
    bus.half_duplex.bit_rate = 57600;
    bus.half_duplex.turnaround_ms = 3;
    bus.half_duplex.on_collision = vss::collision_action::garble;
    const std::vector<vss::endpoint_id> members{env.mock("a"), env.mock("b")};
    const auto shared = env.remote->bus(members, bus);
    REQUIRE(shared);
    seen = env.link(*shared);
    REQUIRE(seen.mode == vss::link_mode::bus);
    REQUIRE(seen.sources == members);
    REQUIRE(seen.options.half_duplex == bus.half_duplex);

    REQUIRE(env.remote->add_member(*shared, env.mock("c")));
    REQUIRE_EQ(env.link(*shared).sources.size(), std::size_t{3});
    REQUIRE(env.remote->disconnect(*shared));
}

TEST_CASE("remote studio: traffic arrives as events and as history")
{
    const fixture env;
    const vss::endpoint_id from = env.mock("from");
    const vss::endpoint_id to = env.loopback("to");
    REQUIRE(env.remote->redirect(from, to, {}));

    std::mutex mutex;
    std::string heard;
    vss::time_point when{};
    const vss::subscriber_id sink = env.remote->subscribe(
        [&](const vss::endpoint_event& event)
        {
            if (event.kind != vss::event_kind::data || event.endpoint != to ||
                event.direction != vss::data_direction::tx || !event.data)
                return;
            const std::lock_guard lock(mutex);
            heard += vss::to_string(vss::bytes_view(*event.data));
            when = event.when;
        });

    // Bytes that no JSON text could hold.
    std::string sent("a\0\xff\x80z", 5);
    const vss::time_point before = vss::clock_type::now();
    REQUIRE(env.remote->send(from, vss::as_bytes(sent)));
    REQUIRE(vss::testkit::wait_until(
        [&]
        {
            const std::lock_guard lock(mutex);
            return heard == sent;
        },
        long_wait));
    {
        // The two processes share a clock, so a time means the same in both.
        const std::lock_guard lock(mutex);
        REQUIRE(when >= before);
        REQUIRE(when <= vss::clock_type::now());
    }

    const auto history = env.remote->traffic(100);
    REQUIRE(history);
    REQUIRE(std::ranges::any_of(
        *history,
        [&](const vss::traffic_record& record)
        {
            return record.endpoint == to && record.data &&
                   vss::to_string(vss::bytes_view(*record.data)) == sent;
        }));
    const auto newest = env.remote->traffic(1);
    REQUIRE(newest);
    REQUIRE_EQ(newest->size(), std::size_t{1});
    env.remote->unsubscribe(sink);
}

TEST_CASE("remote studio: a history that is too long for one answer is cut")
{
    const fixture env;
    const vss::endpoint_id port = env.mock("big");
    const std::string block(200000, 'x');
    for (int each = 0; each < 8; ++each)
        REQUIRE(env.remote->send(port, vss::as_bytes(block)));
    REQUIRE(vss::testkit::wait_until(
        [&] { return env.port(port).info.stats.bytes_rx == 8 * block.size(); },
        long_wait));
    const auto history = env.remote->traffic(0);
    REQUIRE(history);
    REQUIRE(!history->empty());
    std::size_t size = 0;
    for (const auto& record : *history)
        size += record.data->size();
    REQUIRE(size < agent::max_frame_size);
    REQUIRE(env.remote->running());
}

TEST_CASE("remote studio: a setup goes both ways")
{
    const fixture env;
    const vss::endpoint_id first = env.loopback("one");
    REQUIRE(env.remote->monitor(first, env.loopback("two")));
    const auto saved = env.remote->snapshot();
    REQUIRE(saved);
    REQUIRE(*saved == env.app.snapshot());

    REQUIRE(env.remote->replace({}));
    REQUIRE(env.app.endpoint_infos().empty());
    REQUIRE(env.remote->apply(*saved, true));
    REQUIRE_EQ(env.app.endpoint_infos().size(), std::size_t{2});
    REQUIRE_EQ(env.app.link_infos().size(), std::size_t{1});

    // One that is refused keeps the reason.
    vss::config::document bad = *saved;
    bad.ports.front().name = bad.ports.back().name;
    const auto refused = env.remote->apply(bad, true);
    REQUIRE(!refused);
    REQUIRE_EQ(refused.error(), vss::config::validate(bad));
}

TEST_CASE("remote studio: a port script and the window's notes go both ways")
{
    const fixture env;
    const vss::endpoint_id port = env.loopback("p");
    const std::string script = R"({"rules":[{"match":"01","reply":"02"}]})";
    REQUIRE(env.remote->set_port_script(port, vss::as_bytes(script)));
    REQUIRE(!env.app.port_script(port).empty());
    REQUIRE_EQ(vss::to_string(env.remote->port_script(port)),
               env.app.port_script(port));
    const auto counts = env.remote->port_script_stats(port);
    REQUIRE(counts.has_value());
    REQUIRE_EQ(counts->matches, std::uint64_t{0});
    REQUIRE(env.remote->set_port_script(port, {}));
    REQUIRE(env.remote->port_script(port).empty());

    vss::config::window_notes notes;
    notes.diagram = {{"p", -40, 60}};
    notes.jobs = {{"p", "Z\u00e4hler", true, false}};
    REQUIRE(env.remote->set_window_notes(notes));
    REQUIRE(env.app.window_notes() == notes);
    REQUIRE(env.remote->window_notes() == notes);
}

TEST_CASE("remote studio: the agent opens an unplugged device again")
{
    std::mutex mutex;
    std::vector<vss::serial_device_info> devices(1);
    devices.front().path = "/dev/ttyUSB0";
    devices.front().identity = "usb:a";

    // Only the device is made up: a loopback stands in for the open port.
    vss::studio_options options;
    options.device_wait_step = 20ms;
    options.list_devices = [&]
    {
        const std::lock_guard lock(mutex);
        return devices;
    };
    options.make_transport = [](const vss::transport::executor_type& executor,
                                const std::string&, const vss::serial_settings*,
                                vss::error_code&)
    { return vss::loopback_transport::create(executor); };
    fixture env(options);
    REQUIRE(env.remote->set_device_reconnect(true));
    const auto id = env.remote->attach_serial("device", "serial:///dev/ttyUSB0",
                                              vss::serial_settings{}, false);
    REQUIRE(id);
    REQUIRE(env.port(*id).info.state == vss::endpoint_state::open);

    {
        const std::lock_guard lock(mutex);
        devices.clear();
    }
    env.app.find("device")->close();
    REQUIRE(vss::testkit::wait_until(
        [&]
        {
            const vss::port_status now = env.port(*id);
            return now.connection && now.connection->retrying;
        },
        long_wait));

    {
        const std::lock_guard lock(mutex);
        devices.resize(1);
        devices.front().path = "/dev/ttyUSB1";
        devices.front().identity = "usb:a";
    }
    REQUIRE(vss::testkit::wait_until(
        [&] { return env.port(*id).info.state == vss::endpoint_state::open; },
        long_wait));
}

TEST_CASE("remote studio: a refusal keeps its code")
{
    fixture env;
    REQUIRE_EQ(env.remote->remove_port(999).error(),
               code(vss::errc::not_found));
    REQUIRE_EQ(env.remote->send(999, vss::as_bytes("x")).error(),
               code(vss::errc::not_found));
    const vss::endpoint_id port = env.loopback("one");
    env.loopback("two");
    REQUIRE_EQ(env.remote->rename_port(port, "two").error(),
               code(vss::errc::already_exists));

    // A connection that nothing answers: an error of the network.
    const auto refused =
        env.remote->attach_serial("net", "tcp://127.0.0.1:1", {}, true);
    REQUIRE(!refused);
    const auto here = env.app.attach_serial("net", "tcp://127.0.0.1:1",
                                            vss::serial_settings{});
    REQUIRE(!here);
    REQUIRE_EQ(refused.error(), here.error());

    REQUIRE_EQ(env.remote->run_benchmark(port, port, {}, {}, nullptr).error(),
               code(vss::errc::unsupported));
    REQUIRE(!env.remote->can_benchmark());
}

TEST_CASE("remote studio: every function has an answer in the agent")
{
    const fixture env;
    vss::studio_access& studio = *env.remote;
    const vss::endpoint_id none = 12345;
    std::vector<vss::error_code> refusals;
    const auto note = [&](const auto& answer)
    {
        if (!answer)
            refusals.push_back(answer.error());
    };
    note(studio.attach_waiting("w", "", {}));
    note(studio.attach_network(none, "n", "", false));
    note(studio.set_com_number(none, 9));
    note(studio.reconfigure_port(none, {}));
    note(studio.set_address(none, "tcp://127.0.0.1:1", false));
    note(studio.check_listen_free("", 0, false));
    note(studio.start_port(none));
    note(studio.stop_port(none));
    note(studio.pause_port(none));
    note(studio.resume_port(none));
    note(studio.revoke_port(none));
    note(studio.recreate_lost_ports());
    note(studio.connect(none, none, {}));
    note(studio.split(none, {none}, {}));
    note(studio.join({none}, none, {}));
    note(studio.add_target(none, none));
    note(studio.remove_target(none, none));
    note(studio.add_source(none, none));
    note(studio.remove_source(none, none));
    note(studio.remove_member(none, none));
    note(studio.set_link_options(none, {}));
    note(studio.set_link_wiring(none, {}));
    note(studio.set_owner(none, none));
    note(studio.release_owner(none));
    note(studio.send_break(none, 500us));
    note(studio.set_line(none, vss::control_line::rts, true));
    note(studio.refresh_lines(none));
    note(studio.inject_fault(none, vss::fault_kind::hangup));
    note(studio.set_fixture_echo(none, true));
    note(studio.share_serial("", 1));
    note(studio.bridge("", "", false));
    note(studio.set_port_script(none, vss::as_bytes("{}")));
    REQUIRE(refusals.size() > 20);
    for (const vss::error_code& refusal : refusals)
        REQUIRE(refusal.category() != agent::protocol_category());
    REQUIRE(!studio.fixture_echo(none));
    REQUIRE(studio.port_script(none).empty());
    REQUIRE(!studio.port_script_stats(none));
    REQUIRE_EQ(studio.queued_bytes(none), std::uint64_t{0});
    REQUIRE(!studio.driver_holder(none));
    REQUIRE(studio.lost_ports().empty());
    REQUIRE(studio.running());
}

TEST_CASE("remote studio: a call that makes no sense costs an error only")
{
    fixture env;
    agent::client_options options;
    options.instance = env.instance;
    const auto connected = agent::client::connect(options);
    REQUIRE(connected);
    agent::client& raw = **connected;

    REQUIRE_EQ(raw.call_studio({"format_disk", "[]", {}}).error(),
               code(agent::protocol_errc::unknown_operation));
    const std::vector<agent::call_request> wrong{
        {"remove_port", "", {}},
        {"remove_port", "{}", {}},
        {"remove_port", "[]", {}},
        {"remove_port", "[1,2]", {}},
        {"remove_port", "[-1]", {}},
        {"remove_port", "[1.5]", {}},
        {"remove_port", "[\"1\"]", {}},
        {"remove_port", "[[[[[[[[[[1]]]]]]]]]]", {}},
        // Bytes that no argument names, and an argument that names more than
        // there are.
        {"remove_port", "[1]", {0x00}},
        {"send", "[1,2]", {0x00}},
        // An enumeration has no such value.
        {"inject_fault", "[1,6]", {}},
        {"set_line", "[1,7,true]", {}},
        {"set_line", "[1,1,1]", {}},
        {"set_link_options", "[1,{}]", {}},
        {"split", "[1,2,{}]", {}},
    };
    for (const agent::call_request& each : wrong)
        REQUIRE_EQ(raw.call_studio(each).error(),
                   code(agent::protocol_errc::malformed_message));
    // A setup that is no setup says so, not that the message was bad.
    REQUIRE_EQ(raw.call_studio({"apply", "[2,true]", {'{', '}'}}).error(),
               code(vss::errc::config_error));
    REQUIRE(raw.list());
}

TEST_CASE("remote studio: a connection that only looks may not call")
{
    const fixture env;
    agent::client_options options;
    options.instance = env.instance;
    options.read_only = true;
    const auto connected = agent::client::connect(options);
    REQUIRE(connected);
    REQUIRE_EQ((*connected)->call_studio({"status", "[]", {}}).error(),
               code(vss::errc::permission_denied));
}

TEST_CASE("remote studio: another client sees that a call changed the ports")
{
    const fixture env;
    agent::client_options options;
    options.instance = env.instance;
    const auto connected = agent::client::connect(options);
    REQUIRE(connected);
    const auto before = (*connected)->list();
    REQUIRE(before);
    env.loopback("new");
    const auto after = (*connected)->list();
    REQUIRE(after);
    REQUIRE(after->revision > before->revision);
    // Looking changes nothing.
    REQUIRE(env.remote->status());
    const auto still = (*connected)->list();
    REQUIRE(still);
    REQUIRE_EQ(still->revision, after->revision);
}

TEST_CASE("remote studio: an agent that goes is told once, and calls fail")
{
    fixture env;
    env.loopback("p");
    env.server.stop();
    REQUIRE(vss::testkit::wait_until([&] { return env.lost.load() == 1; },
                                     long_wait));
    REQUIRE(!env.remote->running());
    REQUIRE_EQ(env.remote->status().error(),
               code(agent::protocol_errc::connection_closed));
    REQUIRE(!env.remote->snapshot());
    REQUIRE_EQ(env.lost.load(), 1);
}

TEST_CASE("remote studio: no agent is an error to connect")
{
    agent::remote_studio_options options;
    options.instance = instance_name();
    const auto connected = agent::connect_studio(options);
    REQUIRE(!connected);
    REQUIRE_EQ(connected.error(), code(agent::protocol_errc::not_running));
}
