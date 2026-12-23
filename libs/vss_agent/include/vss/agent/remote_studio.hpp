//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include <vss/core/error.hpp>
#include <vss/studio/studio_access.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace vss::agent
{

struct remote_studio_options
{
    /// As `client_options::instance`.
    std::string instance;
    /// What this program is, for the agent's log.
    std::string name = "studio";
    /// The longest wait for a call that is quick in the agent.  An agent that
    /// does not answer in this time counts as gone.
    std::chrono::milliseconds quick_timeout{5000};
    /// The same for a call that opens or closes a port or a device.  A COM port
    /// can take Windows more than a minute.
    std::chrono::milliseconds slow_timeout{180000};
    /// The time between two batches of events.
    std::uint32_t event_interval_ms = 50;
    /// Runs once, on a thread of the access, when the agent has gone.  Every
    /// later call fails with `protocol_errc::connection_closed`.
    std::function<void()> on_lost;
    /// Starts an agent.  With it the access looks after its agent: when none
    /// runs, `connect_studio` calls this and waits for one, and an agent that
    /// goes away is started again and connected to again.  It may run on a
    /// thread of the access, more than once, and must not wait.
    std::function<void()> start_agent;
    /// The longest wait of `connect_studio` for the agent it started.
    std::chrono::milliseconds start_timeout{10000};
    /// Runs after `on_lost`, on the same thread, once there is an agent again.
    /// It is a new one, without the ports of the old, when the old one ended.
    std::function<void()> on_back;
};

/// Access to the studio in the user's agent.
///
/// It has three connections: one for quick calls, one for slow ones, so a port
/// that takes a minute to open holds up nothing else, and one for events.  A
/// call waits for its answer on the thread that makes it.
result<std::unique_ptr<studio_access>>
connect_studio(const remote_studio_options& options = {});

} // namespace vss::agent
