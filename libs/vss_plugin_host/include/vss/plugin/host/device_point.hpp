//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Device sessions for plugins: the messages `device.*`
// (vss/plugin/api_device.hpp).  docs/plugins.md, section 7.11, is the design.
//
// The program that owns the ports makes one `device_hub` and asks it for a
// handler for each plugin that starts.  The hub gives each open device a
// thread of its own, because opening a device, its lines and its speed are
// calls into a driver that can take long, and because the steps of a reset
// must keep their time whatever the other plugins do.
//
// - Only a device of `device_owner::list` can be opened, by its path, and a
//   device has one session at a time.
// - A device that a port of the program uses is refused, unless the plugin
//   says `take_over`: then the program stops the port and starts it again when
//   the session ends, however it ends.
// - The session of a device that went away waits `device_grace` for a
//   `device.reopen` before the plugin is told `device.closed`, because a board
//   with a USB port of its own goes away when it restarts.
//
// Threads.  The handlers are on the service's strand.  The functions of
// `device_owner` are called on the hub's own threads, several at once, and may
// block.  Destroying the hub ends every session and waits for its thread, so
// destroy it while the service's executor and the owner's ports are still
// there, and not on a thread that one of the owner's functions waits for.
//

#pragma once

#include <vss/core/error.hpp>
#include <vss/core/transport.hpp>
#include <vss/plugin/api_device.hpp>
#include <vss/plugin/host/extension.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace vss::plugin::host
{

inline constexpr std::chrono::milliseconds device_grace{2000};

struct device_owner
{
    /// The devices now, with the port that holds each.
    std::function<std::vector<listed_device>()> list;
    /// Opens a device.  The transport must take `apply_peer_format`.
    std::function<result<std::shared_ptr<transport>>(
        const transport::executor_type& executor, const std::string& path,
        std::uint32_t baud)>
        open;
    /// Stops the named port of the program and lets go of its device.
    std::function<result<void>(const std::string& port)> stop_port;
    /// Starts it again.  It is called once for each `stop_port` that worked.
    std::function<void(const std::string& port)> start_port;
};

class device_hub
{
public:
    static std::shared_ptr<device_hub> create(device_owner owner);
    ~device_hub();
    device_hub(const device_hub&) = delete;
    device_hub& operator=(const device_hub&) = delete;

    /// The handler of one plugin.  Call it on the service's strand.
    std::unique_ptr<extension_handler>
    make_point(const extension_context& context);

    /// The person takes a device back: its session ends with `taken_back`.
    /// Any thread.  False when no session has the device.
    bool take_back(const std::string& path);

    struct shared;

private:
    explicit device_hub(std::shared_ptr<shared> state);
    std::shared_ptr<shared> state_;
};

} // namespace vss::plugin::host
