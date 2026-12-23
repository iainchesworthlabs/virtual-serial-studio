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
#include <utility>
#include <vector>

using namespace std::chrono_literals;
using namespace vss;
using vss::testkit::wait_until;
using vss_test_support::start_hub;

namespace
{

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
