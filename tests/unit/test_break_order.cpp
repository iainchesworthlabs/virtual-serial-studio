//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

// An endpoint reads a break between the bytes around it, whichever thread of
// the hub gets to which part first. A transport reports a break with a call of
// its own beside the read completion, and the hub runs on several threads, so
// here that call is made slow: the rest of the hub has all the time it needs to
// read what is behind the break.

#include "support/test_support.hpp"

#include <vss/core/hub.hpp>
#include <vss/core/line_break.hpp>
#include <vss/ports/listen_transport.hpp>
#include <vss/ports/loopback_transport.hpp>
#include <vss/ports/rfc2217_client.hpp>

#include <boost/asio/buffer.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/write.hpp>

#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <utility>

using namespace vss;
using namespace vss::testkit;
using namespace vss_test_support;
namespace asio = boost::asio;

namespace
{
using namespace std::chrono_literals;

/// A transport whose reports of a break take a while to arrive.
class slow_break_transport final : public transport
{
public:
    explicit slow_break_transport(std::shared_ptr<transport> inner)
        : inner_(std::move(inner))
    {
    }

    std::string describe() const override { return inner_->describe(); }
    bool is_open() const override { return inner_->is_open(); }

    void async_read_some(asio::mutable_buffer buffer,
                         io_handler handler) override
    {
        inner_->async_read_some(buffer, std::move(handler));
    }

    void async_write_some(asio::const_buffer buffer,
                          io_handler handler) override
    {
        inner_->async_write_some(buffer, std::move(handler));
    }

    void set_break_sink(break_sink sink) override
    {
        inner_->set_break_sink(
            [sink = std::move(sink)](const line_break& item)
            {
                std::this_thread::sleep_for(100ms);
                sink(item);
            });
    }

    void close() override { inner_->close(); }
    void cancel() override { inner_->cancel(); }

private:
    std::shared_ptr<transport> inner_;
};

/// What an endpoint read, in order: bytes as they are, a whole break as
/// `[break]` and the halves of one as `[begin]` and `[end]`.
std::string read_by(const event_recorder& events, endpoint_id id)
{
    std::string out;
    for (const auto& event : events.snapshot())
    {
        if (event.endpoint != id || event.direction != data_direction::rx)
            continue;
        if (event.kind == event_kind::data && event.data)
            out += to_string(bytes_view(*event.data));
        else if (event.kind == event_kind::line_break)
            out += std::string("[") +
                   (event.phase == break_phase::complete
                        ? "break"
                        : to_string(event.phase)) +
                   "]";
    }
    return out;
}

/// A hub with one endpoint on `inner`, made slow to report a break, and every
/// event it published.
struct reader
{
    std::shared_ptr<vss::hub> hub;
    event_recorder events;
    subscription_guard guard;
    endpoint_id id{};

    explicit reader(std::shared_ptr<vss::hub> running)
        : hub(std::move(running)),
          guard(*hub, event_filter{},
                [recorder = events](const endpoint_event& event)
                { recorder.record(event); })
    {
    }

    void attach(std::shared_ptr<transport> inner)
    {
        auto added = hub->add_endpoint(
            "port", endpoint_kind::virtual_port,
            std::make_shared<slow_break_transport>(std::move(inner)),
            test_options());
        REQUIRE(added);
        id = (*added)->id();
    }

    /// Waits for as much as `expected` is long, then requires it in order.
    void require_read(const std::string& expected) const
    {
        REQUIRE(wait_until(
            [&] { return read_by(events, id).size() >= expected.size(); },
            5000ms));
        REQUIRE_EQ(read_by(events, id), expected);
    }
};

/// IAC SB COM-PORT code value IAC SE.
std::string com_port_command(char code, char value)
{
    return std::string{
        static_cast<char>(255), static_cast<char>(250), 44, code, value,
        static_cast<char>(255), static_cast<char>(240)};
}

} // namespace

TEST_CASE("break order: bytes behind a break are not read before it")
{
    reader port(start_hub());
    auto cable = loopback_transport::create(port.hub->executor(), "cable");
    line_break item;
    item.phase = break_phase::complete;
    item.start = clock_type::now();
    item.duration = 1ms;
    item.measured = true;
    // All of it is waiting when the first read is made.
    const std::string before = "ab";
    const std::string after = "cd";
    cable->inject(bytes_view(reinterpret_cast<const byte*>(before.data()),
                             before.size()));
    cable->inject_break(item);
    cable->inject(
        bytes_view(reinterpret_cast<const byte*>(after.data()), after.size()));

    port.attach(cable);

    port.require_read("ab[break]cd");
}

TEST_CASE("break order: an RFC 2217 server's break and the bytes around it, "
          "all in one packet, are read in the order it sent them")
{
    asio::io_context io;
    asio::ip::tcp::acceptor acceptor(io,
                                     {asio::ip::make_address("127.0.0.1"), 0});
    reader port(start_hub());
    error_code ec;
    auto client = std::make_shared<rfc2217_client_transport>(
        port.hub->executor(),
        "rfc2217://127.0.0.1:" +
            std::to_string(acceptor.local_endpoint().port()),
        ec);
    REQUIRE(!ec);
    port.attach(client);
    asio::ip::tcp::socket server(io);
    acceptor.accept(server);

    // NOTIFY-LINESTATE (106) with the break bit.
    asio::write(server,
                asio::buffer("ab" + com_port_command(106, 0x10) + "cd"));

    port.require_read("ab[break]cd");
}

TEST_CASE("break order: an RFC 2217 client's break and the bytes around it, "
          "all in one packet, are read in the order it sent them")
{
    reader port(start_hub());
    listen_address address;
    address.protocol = listen_protocol::rfc2217;
    address.host = "127.0.0.1";
    error_code ec;
    auto listener =
        std::make_shared<listen_transport>(port.hub->executor(), address, ec);
    REQUIRE(!ec);
    const std::uint16_t number = listener->local_port();
    port.attach(listener);
    asio::io_context io;
    asio::ip::tcp::socket client(io);
    client.connect({asio::ip::make_address("127.0.0.1"), number});

    // SET-CONTROL (5): break on, then break off.
    asio::write(client, asio::buffer("ab" + com_port_command(5, 5) +
                                     com_port_command(5, 6) + "cd"));

    port.require_read("ab[begin][end]cd");
}
