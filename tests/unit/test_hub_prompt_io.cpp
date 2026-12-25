//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The bytes of a link do not wait for what watches them.
//

#include "support/test_support.hpp"

#include <vss/core/hub.hpp>

#include <chrono>
#include <future>
#include <memory>
#include <string>

using namespace vss;
using namespace vss::testkit;
using namespace vss_test_support;

namespace
{
using namespace std::chrono_literals;
}

TEST_CASE(
    "prompt io: a subscriber that does not return holds up no bytes, even "
    "with one worker thread")
{
    auto hub = start_hub(1);
    auto from = add_mock(*hub, "from");
    auto to = add_mock(*hub, "to");
    REQUIRE(hub->connect(from.endpoint->id(), to.endpoint->id()));

    auto entered = std::make_shared<std::promise<void>>();
    auto release = std::make_shared<std::promise<void>>();
    const std::shared_future<void> released = release->get_future().share();
    event_filter filter;
    filter.kind = event_kind::data;
    filter.endpoint = from.endpoint->id();
    const auto id =
        hub->subscribe(filter,
                       [entered, released](const endpoint_event& event)
                       {
                           if (event.data && event.data->size() == 5)
                           {
                               entered->set_value();
                               released.wait_for(20s);
                           }
                       });

    from.inject_read("first");
    REQUIRE(entered->get_future().wait_for(5s) == std::future_status::ready);

    // The subscriber is still in its call, and the next bytes go through.
    from.inject_read("second");
    const bool arrived =
        wait_until([&] { return to.endpoint->stats().bytes_tx == 11; }, 5000ms);
    release->set_value();
    hub->unsubscribe(id);
    REQUIRE(arrived);
    REQUIRE_EQ(to.written(), std::string("firstsecond"));
}

TEST_CASE("prompt io: subscribers get every event in order from a thread of "
          "their own")
{
    auto hub = start_hub(4);
    auto from = add_mock(*hub, "from");
    event_recorder recorder;
    event_filter filter;
    filter.kind = event_kind::data;
    hub->subscribe(filter, [recorder](const endpoint_event& event)
                   { recorder.record(event); });

    std::string expected;
    for (int index = 0; index < 200; ++index)
    {
        const std::string text = std::to_string(index) + ",";
        from.inject_read(text);
        expected += text;
    }
    REQUIRE(wait_until(
        [&] { return recorder.data_ascii(data_direction::rx) == expected; },
        5000ms));
}
