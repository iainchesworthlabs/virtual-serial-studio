//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The threads that move the bytes run above normal priority on Windows
// (hub_options::prompt_io), and the one that calls the subscribers does not.
//

#include "support/test_support.hpp"

#include <vss/core/hub.hpp>

#include <boost/asio/post.hpp>

#include <atomic>
#include <chrono>
#include <future>
#include <memory>

#include <windows.h>

using namespace vss;
using namespace vss::testkit;
using namespace vss_test_support;

namespace
{
using namespace std::chrono_literals;

/// The priority of the thread that runs the hub's work.
int worker_priority(vss::hub& hub)
{
    auto told = std::make_shared<std::promise<int>>();
    boost::asio::post(
        hub.executor(),
        [told] { told->set_value(::GetThreadPriority(::GetCurrentThread())); });
    auto answer = told->get_future();
    REQUIRE(answer.wait_for(5s) == std::future_status::ready);
    return answer.get();
}

} // namespace

TEST_CASE(
    "prompt io: the worker threads of a hub run above normal priority and "
    "its subscribers do not")
{
    const auto hub = start_hub();
    REQUIRE(worker_priority(*hub) > THREAD_PRIORITY_NORMAL);

    auto told = std::make_shared<std::promise<int>>();
    auto answer = told->get_future();
    event_filter filter;
    filter.kind = event_kind::data;
    hub->subscribe(
        filter, [told](const endpoint_event&)
        { told->set_value(::GetThreadPriority(::GetCurrentThread())); });
    add_mock(*hub, "device").inject_read("x");
    REQUIRE(answer.wait_for(5s) == std::future_status::ready);
    REQUIRE_EQ(answer.get(), THREAD_PRIORITY_NORMAL);
}

TEST_CASE("prompt io: a hub leaves its threads at normal priority when told to")
{
    hub_options options;
    options.io_threads = 2;
    options.prompt_io = false;
    const auto hub = std::make_shared<vss::hub>(options);
    hub->start();
    REQUIRE_EQ(worker_priority(*hub), THREAD_PRIORITY_NORMAL);
}

TEST_CASE("prompt io: the subscribers get the priority of the worker threads "
          "while they are far behind, and lose it again")
{
    const auto hub = start_hub();
    const auto device = add_mock(*hub, "device");

    auto entered = std::make_shared<std::promise<void>>();
    auto release = std::make_shared<std::promise<void>>();
    const std::shared_future<void> released = release->get_future().share();
    auto calls = std::make_shared<std::atomic<int>>(0);
    auto highest = std::make_shared<std::atomic<int>>(THREAD_PRIORITY_IDLE);
    auto last = std::make_shared<std::atomic<int>>(THREAD_PRIORITY_IDLE);
    event_filter filter;
    filter.kind = event_kind::data;
    hub->subscribe(filter,
                   [=](const endpoint_event&)
                   {
                       if (calls->load() == 0)
                       {
                           entered->set_value();
                           released.wait_for(20s);
                       }
                       const int now =
                           ::GetThreadPriority(::GetCurrentThread());
                       if (now > highest->load())
                           highest->store(now);
                       last->store(now);
                       calls->fetch_add(1);
                   });

    // The subscriber is held in its first call while events collect.
    device.inject_read("x");
    REQUIRE(entered->get_future().wait_for(5s) == std::future_status::ready);
    for (int index = 0; index < 1500; ++index)
        device.inject_read("x");
    const bool collected =
        wait_until([&] { return hub->dispatch_queue_depth() >= 1100; }, 5000ms);
    release->set_value();
    REQUIRE(collected);
    REQUIRE(
        wait_until([&] { return hub->dispatch_queue_depth() == 0; }, 5000ms));
    REQUIRE(highest->load() > THREAD_PRIORITY_NORMAL);

    const int before = calls->load();
    device.inject_read("x");
    REQUIRE(wait_until([&] { return calls->load() > before; }, 5000ms));
    REQUIRE_EQ(last->load(), THREAD_PRIORITY_NORMAL);
}
