//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// How long the engine held data, as `endpoint_stats::worst_delay` says it.
//
// Nothing here fails because the computer is slow: a delay is made and must be
// seen, and no test asks for a short one.
//

#include "support/test_support.hpp"

#include <vss/core/delay_window.hpp>
#include <vss/core/hub.hpp>

#include <boost/asio/post.hpp>

#include <chrono>
#include <optional>
#include <thread>

using namespace vss;
using namespace vss::testkit;
using namespace vss_test_support;

namespace
{
using namespace std::chrono_literals;
}

TEST_CASE("delay window: the longest delay of the last minute, and nothing "
          "once no data passed for that long")
{
    delay_window window;
    const time_point begin{1000s};
    REQUIRE(!window.worst(begin));

    window.record(begin, 0s);
    REQUIRE(window.worst(begin) == std::optional(0us));

    window.record(begin + 1s, 80ms);
    window.record(begin + 20s, 3ms);
    window.record(begin + 21s, 2ms);
    REQUIRE(window.worst(begin + 21s) == std::optional(80'000us));
    REQUIRE(window.worst(begin + 60s) == std::optional(80'000us));

    // The long one is forgotten first.
    REQUIRE(window.worst(begin + 66s) == std::optional(3000us));
    REQUIRE(!window.worst(begin + 90s));

    // The place of an old delay is used again.
    window.record(begin + 66s, 1ms);
    REQUIRE(window.worst(begin + 90s) == std::optional(1000us));
}

TEST_CASE("worst delay: a port says nothing until data passed")
{
    auto hub = start_hub();
    auto from = add_mock(*hub, "from");
    auto to = add_mock(*hub, "to");
    REQUIRE(hub->connect(from.endpoint->id(), to.endpoint->id()));
    REQUIRE(!from.endpoint->stats().worst_delay);
    REQUIRE(!to.endpoint->stats().worst_delay);

    from.inject_read("x");
    REQUIRE(wait_until([&] { return to.endpoint->stats().bytes_tx == 1; },
                       5000ms));
    REQUIRE(from.endpoint->stats().worst_delay.has_value());
    REQUIRE(to.endpoint->stats().worst_delay.has_value());

    to.endpoint->reset_stats();
    REQUIRE(!to.endpoint->stats().worst_delay);
}

TEST_CASE("worst delay: data that waits for the port it goes to")
{
    auto hub = start_hub();
    auto from = add_mock(*hub, "from");
    auto to = add_mock(*hub, "to");
    REQUIRE(hub->connect(from.endpoint->id(), to.endpoint->id()));

    // The strand of the port is busy, so the write cannot start.
    boost::asio::post(to.endpoint->get_executor(),
                      [] { std::this_thread::sleep_for(150ms); });
    from.inject_read("x");
    REQUIRE(wait_until([&] { return to.endpoint->stats().bytes_tx == 1; },
                       5000ms));
    REQUIRE(to.endpoint->stats().worst_delay.value_or(0us) >= 100ms);
}

TEST_CASE("worst delay: the time in which no worker thread got a turn")
{
    auto hub = start_hub(1);
    auto port = add_mock(*hub, "port");
    REQUIRE(hub->worst_wait() == 0us);
    port.inject_read("x");
    REQUIRE(wait_until([&] { return port.endpoint->stats().bytes_rx == 1; },
                       5000ms));

    // The one worker thread is held, as by a computer that gives it no turn.
    boost::asio::post(hub->executor(),
                      [] { std::this_thread::sleep_for(400ms); });
    REQUIRE(wait_until([&] { return hub->worst_wait() >= 100ms; }, 5000ms));
    REQUIRE(port.endpoint->stats().worst_delay.value_or(0us) >= 100ms);
}

TEST_CASE("worst delay: the delay that a link is set to add does not count")
{
    auto hub = start_hub();
    auto from = add_mock(*hub, "from");
    auto to = add_mock(*hub, "to");
    link_options options;
    options.delay_ms = 1500;
    REQUIRE(hub->connect(from.endpoint->id(), to.endpoint->id(), options));

    from.inject_read("x");
    REQUIRE(wait_until([&] { return to.endpoint->stats().bytes_tx == 1; },
                       10000ms));
    REQUIRE(from.endpoint->stats().worst_delay.value_or(0us) < 1500ms);
    REQUIRE(to.endpoint->stats().worst_delay.value_or(0us) < 1500ms);
}
