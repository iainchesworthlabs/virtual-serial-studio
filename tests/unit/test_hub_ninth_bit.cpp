//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

// The ninth bit of a chunk (mark or space parity) goes with its bytes through
// links, delay lines, monitors and buses (docs/nine-bit-serial.md).

#include "support/test_support.hpp"

#include <vss/core/hub.hpp>
#include <vss/core/ninth_bit.hpp>
#include <vss/ports/loopback_transport.hpp>
#include <vss/testkit/harness.hpp>

#include <boost/asio/post.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace vss;
using namespace vss::testkit;
using namespace vss_test_support;
using namespace std::chrono_literals;

namespace
{

/// A port that the test sends from, as the program on its far side.
struct sender
{
    std::shared_ptr<vss::endpoint> endpoint;
    std::shared_ptr<loopback_transport> transport;

    void send(std::string_view text, ninth_bit ninth) const
    {
        transport->inject(as_bytes(text), ninth);
    }
};

sender add_sender(vss::hub& hub, const std::string& name)
{
    auto transport = loopback_transport::create(hub.executor(), name);
    auto added = hub.add_endpoint(name, endpoint_kind::virtual_port, transport);
    REQUIRE(added);
    return {*added, std::move(transport)};
}

/// A device whose program the test plays.  It takes what it is sent and does
/// not give it back.  `plain` ones have no way to show a ninth bit.
class device_transport final : public transport
{
public:
    device_transport(const executor_type& executor,
                     std::shared_ptr<loopback_transport> inner, bool plain)
        : executor_(executor), inner_(std::move(inner)), plain_(plain)
    {
    }

    std::string describe() const override { return "device"; }
    bool is_open() const override { return inner_->is_open(); }

    void async_read_some(boost::asio::mutable_buffer buffer,
                         io_handler handler) override
    {
        inner_->async_read_some(buffer, std::move(handler));
    }

    void async_write_some(boost::asio::const_buffer buffer,
                          io_handler handler) override
    {
        boost::asio::post(executor_, [size = buffer.size(), handler]
                          { handler({}, size); });
    }

    ninth_bit read_ninth_bit() const noexcept override
    {
        return inner_->read_ninth_bit();
    }

    bool carries_ninth_bit() const noexcept override { return !plain_; }

    void async_write_ninth(boost::asio::const_buffer buffer, ninth_bit,
                           io_handler handler) override
    {
        async_write_some(buffer, std::move(handler));
    }

    void close() override { inner_->close(); }
    void cancel() override { inner_->cancel(); }

private:
    executor_type executor_;
    std::shared_ptr<loopback_transport> inner_;
    bool plain_;
};

bool eventually(const std::function<bool()>& done)
{
    return wait_until(done, std::chrono::seconds(10));
}

struct watch
{
    event_recorder events;
    subscription_guard guard;

    explicit watch(vss::hub& hub)
        : guard(hub, event_filter{},
                [recorder = events](const endpoint_event& event)
                { recorder.record(event); })
    {
    }

    /// The chunks of `id` in one direction: `1` in front of the bytes whose
    /// ninth bit is set, `0` of those where it is clear, `?` when unknown.
    std::string chunks(endpoint_id id, data_direction direction) const
    {
        std::string out;
        char last = 0;
        for (const auto& event : events.snapshot())
        {
            if (event.endpoint != id || event.direction != direction ||
                event.kind != event_kind::data || !event.data)
                continue;
            const char mark = event.ninth == ninth_bit::set     ? '1'
                              : event.ninth == ninth_bit::clear ? '0'
                                                                : '?';
            if (mark != last)
                out += mark;
            last = mark;
            out += to_string(bytes_view(*event.data));
        }
        return out;
    }

    std::size_t logged(endpoint_id id, std::string_view text) const
    {
        std::size_t count = 0;
        for (const auto& event : events.snapshot())
        {
            if (event.endpoint == id && event.kind == event_kind::log_message &&
                event.message.find(text) != std::string::npos)
                ++count;
        }
        return count;
    }
};

/// An address, its data, and a chunk of a sender that has no ninth bit.
void send_frame(const sender& from)
{
    from.send("A", ninth_bit::set);
    from.send("bc", ninth_bit::clear);
    from.send("d", ninth_bit::unknown);
}

constexpr std::string_view frame = "1A0bc?d";

} // namespace

TEST_CASE("ninth bit: mark parity sets it, space clears it, no other has one")
{
    REQUIRE(ninth_bit_of(parity_mode::mark) == ninth_bit::set);
    REQUIRE(ninth_bit_of(parity_mode::space) == ninth_bit::clear);
    REQUIRE(ninth_bit_of(parity_mode::none) == ninth_bit::unknown);
    REQUIRE(ninth_bit_of(parity_mode::odd) == ninth_bit::unknown);
    REQUIRE(ninth_bit_of(parity_mode::even) == ninth_bit::unknown);
    REQUIRE(differs(ninth_bit::set, ninth_bit::clear));
    REQUIRE(!differs(ninth_bit::set, ninth_bit::set));
    REQUIRE(!differs(ninth_bit::unknown, ninth_bit::set));
}

TEST_CASE("ninth bit: it goes with the bytes over a link and to a monitor")
{
    vss::hub hub;
    hub.start();
    const watch seen(hub);
    const sender from = add_sender(hub, "from");
    const sender to = add_sender(hub, "to");
    REQUIRE(hub.redirect(from.endpoint->id(), to.endpoint->id()));

    send_frame(from);
    REQUIRE(eventually(
        [&]
        {
            return seen.chunks(to.endpoint->id(), data_direction::tx) == frame;
        }));
    REQUIRE_EQ(seen.chunks(from.endpoint->id(), data_direction::rx), frame);
    // The loopback port gives back what it got, bit and all.
    REQUIRE(eventually(
        [&]
        {
            return seen.chunks(to.endpoint->id(), data_direction::rx) == frame;
        }));

    std::string logged;
    char last = 0;
    for (const auto& record : hub.traffic())
    {
        if (record.endpoint != from.endpoint->id())
            continue;
        const char mark = record.ninth == ninth_bit::set     ? '1'
                          : record.ninth == ninth_bit::clear ? '0'
                                                             : '?';
        if (mark != last)
            logged += mark;
        last = mark;
        logged += to_string(bytes_view(*record.data));
    }
    REQUIRE_EQ(logged, frame);
}

TEST_CASE("ninth bit: a link with a delay keeps it")
{
    vss::hub hub;
    hub.start();
    const watch seen(hub);
    const sender from = add_sender(hub, "from");
    const sender to = add_sender(hub, "to");
    link_options options;
    options.delay_ms = 5;
    REQUIRE(hub.redirect(from.endpoint->id(), to.endpoint->id(), options));
    send_frame(from);
    REQUIRE(eventually(
        [&]
        {
            return seen.chunks(to.endpoint->id(), data_direction::tx) == frame;
        }));
}

TEST_CASE("ninth bit: a port that cannot carry it gets the bytes and says so")
{
    vss::hub hub;
    hub.start();
    const watch seen(hub);
    const sender from = add_sender(hub, "from");
    auto device = std::make_shared<device_transport>(
        hub.executor(), loopback_transport::create(hub.executor(), "device"),
        true);
    auto to = hub.add_endpoint("to", endpoint_kind::virtual_port, device);
    REQUIRE(to);
    REQUIRE(hub.redirect(from.endpoint->id(), (*to)->id()));

    // Mark parity that never changes is a setting and no address.
    from.send("A", ninth_bit::set);
    from.send("B", ninth_bit::set);
    REQUIRE(eventually([&] { return (*to)->stats().bytes_tx == 2; }));
    REQUIRE_EQ(seen.logged((*to)->id(), "ninth bit"), std::size_t{0});

    from.send("c", ninth_bit::clear);
    from.send("D", ninth_bit::set);
    from.send("e", ninth_bit::clear);
    REQUIRE(eventually([&] { return (*to)->stats().bytes_tx == 5; }));
    REQUIRE(
        eventually([&] { return seen.logged((*to)->id(), "ninth bit") == 1; }));
    // What went out had no ninth bit, and the event does not claim one.
    REQUIRE(eventually(
        [&]
        { return seen.chunks((*to)->id(), data_direction::tx) == "?ABcDe"; }));
    REQUIRE_EQ(seen.logged((*to)->id(), "ninth bit"), std::size_t{1});
}

TEST_CASE("ninth bit: it goes over a half-duplex bus, and garble inverts it")
{
    // The test moves the clock, so chunks collide only when it says.
    const auto now = std::make_shared<std::atomic<std::int64_t>>(0);
    vss::hub_options settings;
    settings.clock = [now]
    { return time_point{} + 1h + std::chrono::milliseconds(now->load()); };
    vss::hub hub(settings);
    hub.start();
    const watch seen(hub);

    std::vector<std::shared_ptr<loopback_transport>> ports;
    std::vector<endpoint_id> ids;
    for (const char* name : {"p0", "p1", "p2"})
    {
        ports.push_back(loopback_transport::create(hub.executor(), name));
        auto added = hub.add_endpoint(name, endpoint_kind::virtual_port,
                                      std::make_shared<device_transport>(
                                          hub.executor(), ports.back(), false));
        REQUIRE(added);
        ids.push_back((*added)->id());
    }
    link_options options;
    options.half_duplex.enabled = true;
    options.half_duplex.bit_rate = 1000; // a byte takes 10 ms
    options.half_duplex.on_collision = collision_action::garble;
    const auto bus = hub.bus(ids, options);
    REQUIRE(bus);

    std::uint64_t sent = 0;
    const auto send = [&](std::size_t from, ninth_bit ninth)
    {
        ports[from]->inject(as_bytes("U"), ninth);
        sent += 2; // each of the two other members is to hear it
        REQUIRE(eventually(
            [&]
            {
                const auto info = hub.find_link(*bus);
                return info && info->stats.bytes == sent;
            }));
    };
    const auto heard = [&](const std::string& expected)
    {
        return eventually(
            [&]
            { return seen.chunks(ids[2], data_direction::tx) == expected; });
    };

    send(0, ninth_bit::set);
    now->fetch_add(20);
    REQUIRE(heard("1U"));
    send(0, ninth_bit::clear);
    now->fetch_add(20);
    REQUIRE(heard("1U0U"));

    // Two at once: U is 0x55, and inverted it is 0xAA.
    send(0, ninth_bit::set);
    send(1, ninth_bit::set);
    now->fetch_add(40);
    REQUIRE(heard("1U0U\xAA\xAA"));
}

TEST_CASE("ninth bit: a loopback port keeps what waits for a reader apart")
{
    boost::asio::io_context io;
    const auto port = loopback_transport::create(io.get_executor());
    port->inject(as_bytes("AB"), ninth_bit::set);
    port->inject(as_bytes("CD"), ninth_bit::set);
    port->inject(as_bytes("ef"), ninth_bit::clear);

    std::string out;
    std::string buffer(16, '\0');
    for (int turn = 0; turn < 2; ++turn)
    {
        port->async_read_some(
            boost::asio::buffer(buffer),
            [&](const boost::system::error_code& ec, std::size_t count)
            {
                REQUIRE(!ec);
                out += port->read_ninth_bit() == ninth_bit::set ? '1' : '0';
                out += buffer.substr(0, count);
            });
        io.run();
        io.restart();
    }
    REQUIRE_EQ(out, std::string("1ABCD0ef"));
}
