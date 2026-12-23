//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include <vss/control/client.hpp>

#include <atomic>
#include <string>
#include <string_view>

namespace vss_cli
{

/// The Model Context Protocol over the control gateway: an assistant that
/// speaks MCP reads this user's ports through it, and changes them when that
/// is allowed.  It takes one JSON-RPC message and gives the one to send back;
/// reading and writing them is `command_mcp`'s work.
///
/// It serves revision 2026-07-28, where every request says its version, and
/// the ones before it that begin with `initialize`.
///
/// Two locks keep an assistant from changing anything.  The tools that change
/// ports are not there unless `allow_changes` is set, and the gateway refuses
/// what the principal of the connection may not do.
class mcp_server
{
public:
    struct options
    {
        /// How to reach the gateway.  Each call of a tool has a connection of
        /// its own, so a gateway that starts later is found.
        vss::control::client_options gateway;
        bool allow_changes = false;
        /// The version of this program, for the client.
        std::string version;
    };

    explicit mcp_server(options wanted);

    /// The answer to `message`, without a line end, or an empty text when the
    /// message is a notification.  A call that waits for bytes looks at
    /// `stopped` several times a second and returns what it has when it is
    /// set.
    std::string answer(std::string_view message,
                       const std::atomic<bool>& stopped) const;

private:
    options options_;
};

} // namespace vss_cli
