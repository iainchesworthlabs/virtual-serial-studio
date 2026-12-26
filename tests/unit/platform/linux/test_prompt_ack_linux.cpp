//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A network port acknowledges what it receives at once. A device that leaves
// Nagle's algorithm on holds the second part of a message until the first part
// is acknowledged, which took the system up to 40 ms.
//

#include "support/test_support.hpp"

#include <vss/studio/studio.hpp>

#include <boost/asio/buffer.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/write.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <string>
#include <thread>
#include <vector>

using namespace vss;
using namespace vss::testkit;
using namespace vss_test_support;

namespace
{
using namespace std::chrono_literals;
using tcp = boost::asio::ip::tcp;

/// How long the second part of a message takes to arrive, as the time that
/// three quarters of the messages stay within. Without the prompt
/// acknowledgement a third or more of them take 20 to 40 ms, and a pause of
/// the machine reaches only a few.
std::chrono::microseconds second_part_delay(const std::string& scheme)
{
    boost::asio::io_context io;
    tcp::acceptor acceptor(
        io, tcp::endpoint(boost::asio::ip::address_v4::loopback(), 0));
    studio app;
    const auto client = app.attach_serial(
        "device", scheme + "://127.0.0.1:" +
                      std::to_string(acceptor.local_endpoint().port()));
    REQUIRE(client);
    tcp::socket device(io);
    acceptor.accept(device);
    device.set_option(tcp::no_delay(false));
    std::this_thread::sleep_for(100ms);

    std::vector<std::chrono::microseconds> took;
    std::uint64_t expected = 0;
    for (int index = 0; index < 60; ++index)
    {
        boost::asio::write(device, boost::asio::buffer("<000", 4));
        std::this_thread::sleep_for(5ms);
        const auto sent = std::chrono::steady_clock::now();
        boost::asio::write(device, boost::asio::buffer("111>", 4));
        expected += 8;
        while ((*client)->stats().bytes_rx < expected &&
               std::chrono::steady_clock::now() - sent < 5s)
            std::this_thread::sleep_for(200us);
        REQUIRE_EQ((*client)->stats().bytes_rx, expected);
        took.push_back(std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - sent));
        // An answer, as a polled bus has. The system delays acknowledgements
        // on a connection that carries data both ways.
        (*client)->write(as_bytes("ok"));
        std::this_thread::sleep_for(15ms);
    }
    std::sort(took.begin(), took.end());
    return took[took.size() * 3 / 4];
}

} // namespace

TEST_CASE("prompt ack: the second part of a message is not held up on an RFC "
          "2217 client")
{
    REQUIRE(second_part_delay("rfc2217") < 15ms);
}

TEST_CASE("prompt ack: the second part of a message is not held up on a TCP "
          "client")
{
    REQUIRE(second_part_delay("tcp") < 15ms);
}
