//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "../dead_peer_platform.hpp"
#include "../posix/dead_peer_posix.hpp"

namespace vss::detail
{

error_code platform_detect_dead_peer(std::uintptr_t native_handle)
{
    constexpr int every = 5;
    constexpr int probes =
        (dead_peer_limit_seconds - dead_peer_idle_seconds) / every;
    // Probes are not sent while written data waits for an answer, so that case
    // has a limit of its own. It also ends a connection to a server that takes
    // no data for as long.
    return posix_set_socket_options(
        native_handle,
        {{SOL_SOCKET, SO_KEEPALIVE, 1},
         {IPPROTO_TCP, TCP_KEEPIDLE, dead_peer_idle_seconds},
         {IPPROTO_TCP, TCP_KEEPINTVL, every},
         {IPPROTO_TCP, TCP_KEEPCNT, probes},
         {IPPROTO_TCP, TCP_USER_TIMEOUT, dead_peer_limit_seconds * 1000}});
}

} // namespace vss::detail
