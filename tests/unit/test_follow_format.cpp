//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/config/document.hpp>
#include <vss/core/endpoint.hpp>
#include <vss/core/hub.hpp>
#include <vss/core/transport.hpp>

#include <vss/testkit/harness.hpp>

#include "../support/test_support.hpp"
#include "test_framework.hpp"

#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace std::chrono_literals;
using namespace vss;
using vss::testkit::wait_until;
using vss_test_support::start_hub;

namespace
{

control_lines held(bool dtr, bool rts)
{
    control_lines out;
    out.set(control_line::dtr, dtr);
    out.set(control_line::rts, rts);
    return out;
}

/// A port with a program on it, or a device that runs at the program's speed.
/// It keeps, in order, the speeds it was given and the bytes written to it.
class speed_transport final : public transport
{
public:
    speed_transport(boost::asio::any_io_executor executor, bool follows)
        : executor_(std::move(executor)), follows_(follows)
    {
    }

    std::string describe() const override { return "speed transport"; }
    bool is_open() const override { return open_.load(); }
    void async_read_some(boost::asio::mutable_buffer, io_handler) override {}
    void async_write_some(boost::asio::const_buffer buffer,
                          io_handler handler) override
    {
        note(std::string(static_cast<const char*>(buffer.data()),
                         buffer.size()));
        boost::asio::post(executor_,
                          [handler = std::move(handler), size = buffer.size()]
                          { handler({}, size); });
    }
    void close() override { open_ = false; }

    std::optional<line_format> peer_format() const override
    {
        std::lock_guard lock(mutex_);
        return format_;
    }
    bool follows_peer_format() const noexcept override { return follows_; }
    void apply_peer_format(const line_format& format) override
    {
        // As a device, it does nothing when it has that speed.
        const auto label = to_label(format);
        std::lock_guard lock(mutex_);
        if (std::exchange(runs_at_, label) != label)
            seen_.push_back(label);
    }

    bool supports_control_lines() const noexcept override { return true; }
    void set_control_line(control_line line, bool state) override
    {
        std::lock_guard lock(mutex_);
        if (lines_.test(line) == state)
            return;
        lines_.set(line, state);
        if (line == control_line::dtr || line == control_line::rts)
            moved_.push_back((line == control_line::dtr ? "dtr " : "rts ") +
                             std::string(state ? "high" : "low"));
    }
    control_lines lines() const override
    {
        std::lock_guard lock(mutex_);
        return lines_;
    }
    std::optional<control_lines> program_lines() const override
    {
        std::lock_guard lock(mutex_);
        return program_;
    }

    void program_holds(std::optional<control_lines> lines)
    {
        std::lock_guard lock(mutex_);
        program_ = lines;
    }
    /// The moves of DTR and RTS since the port opened with both high.
    std::vector<std::string> moved() const
    {
        std::lock_guard lock(mutex_);
        return moved_;
    }

    void program_sets(unsigned baud)
    {
        std::lock_guard lock(mutex_);
        format_ = line_format{baud};
    }
    std::vector<std::string> seen() const
    {
        std::lock_guard lock(mutex_);
        return seen_;
    }

private:
    void note(std::string what)
    {
        std::lock_guard lock(mutex_);
        seen_.push_back(std::move(what));
    }

    boost::asio::any_io_executor executor_;
    const bool follows_;
    mutable std::mutex mutex_;
    std::optional<line_format> format_;
    std::string runs_at_;
    std::vector<std::string> seen_;
    control_lines lines_ = held(true, true);
    std::optional<control_lines> program_;
    std::vector<std::string> moved_;
    std::atomic<bool> open_{true};
};

struct port
{
    std::shared_ptr<speed_transport> transport;
    endpoint_id id = 0;
};

port add(hub& where, const std::string& name, bool follows = false)
{
    port out;
    out.transport =
        std::make_shared<speed_transport>(where.executor(), follows);
    out.id = vss_test::require_value(
                 where.add_endpoint(name, endpoint_kind::virtual_port,
                                    out.transport))
                 ->id();
    return out;
}

using texts = std::vector<std::string>;

bool sees(const port& device, const texts& wanted)
{
    return wait_until([&] { return device.transport->seen() == wanted; },
                      2000ms);
}

} // namespace

TEST_CASE("follow format: a device runs at the speed of the one port on it")
{
    auto hub = start_hub();
    const auto device = add(*hub, "device", true);
    const auto client = add(*hub, "client");
    client.transport->program_sets(9600);
    REQUIRE(hub->connect(device.id, client.id));
    REQUIRE(sees(device, {"9600 8N1"}));

    client.transport->program_sets(19200);
    hub->route_format(client.id);
    REQUIRE(sees(device, {"9600 8N1", "19200 8N1"}));
}

TEST_CASE("follow format: a shared device keeps its speed, and says so")
{
    auto hub = start_hub();
    std::atomic<int> told{0};
    event_filter filter;
    const auto listening = hub->subscribe(
        filter,
        [&told](const endpoint_event& event)
        {
            if (event.kind == event_kind::log_message &&
                event.message.find("this port keeps its speed") !=
                    std::string::npos)
                ++told;
        });
    const auto device = add(*hub, "device", true);
    const auto first = add(*hub, "first");
    const auto second = add(*hub, "second");
    REQUIRE(hub->connect(device.id, first.id));
    const auto link =
        vss_test::require_value(hub->connect(device.id, second.id));

    first.transport->program_sets(9600);
    hub->route_format(first.id);
    REQUIRE(wait_until([&] { return told.load() == 1; }, 2000ms));
    REQUIRE(device.transport->seen().empty());

    // Alone again, the port that is left decides.
    REQUIRE(hub->disconnect(link));
    REQUIRE(sees(device, {"9600 8N1"}));
    hub->unsubscribe(listening);
}

TEST_CASE("follow format: the owner of a link decides, from its first byte")
{
    auto hub = start_hub();
    const auto device = add(*hub, "device", true);
    const auto first = add(*hub, "first");
    const auto second = add(*hub, "second");
    first.transport->program_sets(9600);
    second.transport->program_sets(38400);
    link_options options;
    options.policy = merge_policy::owner;
    const auto link = vss_test::require_value(
        hub->join({first.id, second.id}, device.id, options));
    REQUIRE(device.transport->seen().empty());

    // The first to write owns the link, and its speed is set before its bytes.
    const std::string text = "hello";
    const byte_buffer bytes(text.begin(), text.end());
    hub->route_data(second.id, bytes);
    REQUIRE(sees(device, {"38400 8N1", "hello"}));

    REQUIRE(hub->set_owner(link, first.id));
    REQUIRE(sees(device, {"38400 8N1", "hello", "9600 8N1"}));
}

TEST_CASE("follow format: a device that opens again is told the speed again")
{
    auto hub = start_hub();
    const auto device = add(*hub, "device", true);
    const auto client = add(*hub, "client");
    client.transport->program_sets(9600);
    REQUIRE(hub->connect(device.id, client.id));
    REQUIRE(sees(device, {"9600 8N1"}));

    port again = device;
    again.transport = std::make_shared<speed_transport>(hub->executor(), true);
    REQUIRE(hub->find_endpoint(device.id)->reopen(again.transport));
    REQUIRE(sees(again, {"9600 8N1"}));
}

TEST_CASE("follow lines: the program's reset sequence reaches the device")
{
    auto hub = start_hub();
    const auto device = add(*hub, "device", true);
    const auto program = add(*hub, "program");
    REQUIRE(hub->connect(device.id, program.id));
    const auto holds =
        [&](std::optional<control_lines> lines, const texts& moved)
    {
        program.transport->program_holds(lines);
        hub->route_program_lines(program.id);
        return wait_until([&] { return device.transport->moved() == moved; },
                          2000ms);
    };

    // Into the bootloader of an ESP32: reset, then the boot pin as the reset
    // ends, then both let go.  Both lines go through "both high" and not
    // through "RTS alone", which is the reset.
    REQUIRE(holds(held(false, true), {"dtr low"}));
    REQUIRE(holds(held(true, false), {"dtr low", "dtr high", "rts low"}));
    REQUIRE(holds(held(false, false),
                  {"dtr low", "dtr high", "rts low", "dtr low"}));
    // The program closed the port.
    REQUIRE(holds(std::nullopt, {"dtr low", "dtr high", "rts low", "dtr low",
                                 "dtr high", "rts high"}));
    REQUIRE(holds(held(false, false),
                  {"dtr low", "dtr high", "rts low", "dtr low", "dtr high",
                   "rts high", "rts low", "dtr low"}));

    // The program does not see its own lines come back.
    const auto inputs = hub->find_endpoint(program.id)->lines();
    REQUIRE(inputs.cts());
    REQUIRE(inputs.dsr());
}

TEST_CASE("follow lines: a slow end of a reset reaches the device in one step")
{
    auto hub = start_hub();
    const auto device = add(*hub, "device", true);
    const auto program = add(*hub, "program");
    REQUIRE(hub->connect(device.id, program.id));
    const auto holds = [&](bool dtr, bool rts)
    {
        program.transport->program_holds(held(dtr, rts));
        hub->route_program_lines(program.id);
    };
    const auto moves_to = [&](const texts& moved)
    {
        return wait_until([&] { return device.transport->moved() == moved; },
                          2000ms);
    };

    // RTS goes low 50 ms after DTR goes high, as over RFC 2217.  The board
    // must not see both high in that time.
    holds(false, true);
    REQUIRE(moves_to({"dtr low"}));
    holds(true, true);
    std::this_thread::sleep_for(50ms);
    REQUIRE(device.transport->moved() == texts{"dtr low"});
    holds(true, false);
    REQUIRE(moves_to({"dtr low", "dtr high", "rts low"}));

    // A program that leaves both high gets that after a short time.
    holds(false, true);
    texts moved{"dtr low", "dtr high", "rts low", "dtr low", "rts high"};
    REQUIRE(wait_until([&] { return device.transport->moved().size() == 5; },
                       2000ms));
    holds(true, true);
    moved = device.transport->moved();
    moved.emplace_back("dtr high");
    REQUIRE(moves_to(moved));

    // Bytes do not go in front of a line that waits.
    holds(false, true);
    moved.emplace_back("dtr low");
    REQUIRE(moves_to(moved));
    holds(true, true);
    hub->find_endpoint(device.id)->write(byte_buffer{'x'});
    REQUIRE(wait_until([&] { return device.transport->seen() == texts{"x"}; },
                       2000ms));
    moved.emplace_back("dtr high");
    REQUIRE(device.transport->moved() == moved);
}

TEST_CASE("follow lines: a program that connects does not reset the device")
{
    auto hub = start_hub();
    const auto device = add(*hub, "device", true);
    const auto program = add(*hub, "program");
    REQUIRE(hub->connect(device.id, program.id));
    const auto holds = [&](std::optional<control_lines> lines)
    {
        program.transport->program_holds(lines);
        hub->route_program_lines(program.id);
    };
    const auto moves_to = [&](const texts& moved)
    {
        return wait_until([&] { return device.transport->moved() == moved; },
                          2000ms);
    };

    // DTR goes low 50 ms before RTS, as over RFC 2217.  In between, the board
    // must not see RTS alone.
    holds(held(false, true));
    std::this_thread::sleep_for(50ms);
    REQUIRE(device.transport->moved().empty());
    holds(held(false, false));
    texts moved{"rts low", "dtr low"};
    REQUIRE(moves_to(moved));

    // A reset that the program does later does not wait.
    holds(held(false, true));
    moved.emplace_back("rts high");
    REQUIRE(moves_to(moved));
    holds(std::nullopt);
    moved.emplace_back("dtr high");
    REQUIRE(moves_to(moved));

    // A reset as the first thing a program does still reaches the board.
    holds(held(false, true));
    holds(held(true, true));
    moved.emplace_back("dtr low");
    REQUIRE(moves_to(moved));
    holds(held(true, false));
    moved.insert(moved.end(), {"dtr high", "rts low"});
    REQUIRE(moves_to(moved));
}

TEST_CASE(
    "follow lines: a device keeps its lines unless it follows one program")
{
    auto hub = start_hub();
    std::atomic<int> told{0};
    const auto listening = hub->subscribe(
        event_filter{},
        [&told](const endpoint_event& event)
        {
            if (event.kind == event_kind::log_message &&
                event.message.find("does not follow them") != std::string::npos)
                ++told;
        });
    const auto plain = add(*hub, "plain");
    const auto shared = add(*hub, "shared", true);
    const auto apart = add(*hub, "apart", true);
    const auto program = add(*hub, "program");
    const auto other = add(*hub, "other");
    REQUIRE(hub->connect(plain.id, program.id));
    const auto link =
        vss_test::require_value(hub->connect(shared.id, program.id));
    REQUIRE(hub->connect(shared.id, other.id));
    // A link that carries no control lines.
    link_options no_lines;
    no_lines.emulate_modem_lines = false;
    REQUIRE(hub->connect(apart.id, program.id, no_lines));

    for (const bool high : {false, true, false})
    {
        program.transport->program_holds(held(high, high));
        hub->route_program_lines(program.id);
    }
    REQUIRE(wait_until([&] { return told.load() == 1; }, 2000ms));

    // The other program is alone on the device once the first is unlinked.
    other.transport->program_holds(held(true, false));
    REQUIRE(hub->disconnect(link));
    REQUIRE(wait_until(
        [&] { return shared.transport->moved() == texts{"rts low"}; }, 2000ms));
    REQUIRE(plain.transport->moved().empty());
    REQUIRE(apart.transport->moved().empty());
    REQUIRE_EQ(told.load(), 1);
    hub->unsubscribe(listening);
}

TEST_CASE("follow lines: a device that opens again gets the program's lines")
{
    auto hub = start_hub();
    const auto device = add(*hub, "device", true);
    const auto program = add(*hub, "program");
    program.transport->program_holds(held(true, false));
    REQUIRE(hub->connect(device.id, program.id));
    REQUIRE(wait_until(
        [&] { return device.transport->moved() == texts{"rts low"}; }, 2000ms));

    const auto again = std::make_shared<speed_transport>(hub->executor(), true);
    REQUIRE(hub->find_endpoint(device.id)->reopen(again));
    REQUIRE(
        wait_until([&] { return again->moved() == texts{"rts low"}; }, 2000ms));
}

TEST_CASE("follow format: the setup file keeps the choice, for a device only")
{
    config::document document;
    config::port_entry entry;
    entry.name = "scale";
    entry.kind = "physical";
    entry.uri = "serial:///dev/ttyUSB0";
    document.ports.push_back(entry);
    REQUIRE(vss_test::require_value(config::to_json(document))
                .find("follow_program") == std::string::npos);

    document.ports[0].serial.follow_program = true;
    const auto read =
        config::from_json(vss_test::require_value(config::to_json(document)));
    REQUIRE(read);
    REQUIRE(read->ports[0].serial.follow_program);

    document.ports[0].kind = "tcp";
    document.ports[0].uri = "tcp://127.0.0.1:1";
    REQUIRE(config::validate(document));
}
