//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "../dead_peer_platform.hpp"

#include <winsock2.h>

#include <mstcpip.h>

namespace vss::detail
{

error_code platform_detect_dead_peer(std::uintptr_t native_handle)
{
    // Windows sends ten probes and offers no choice of the number here.
    constexpr int probes = 10;
    tcp_keepalive wanted{};
    wanted.onoff = 1;
    wanted.keepalivetime = dead_peer_idle_seconds * 1000;
    wanted.keepaliveinterval =
        (dead_peer_limit_seconds - dead_peer_idle_seconds) * 1000 / probes;
    // Written data that is not answered needs no limit of its own: Windows
    // gives up on it after about 20 seconds.
    DWORD returned = 0;
    if (::WSAIoctl(static_cast<SOCKET>(native_handle), SIO_KEEPALIVE_VALS,
                   &wanted, sizeof(wanted), nullptr, 0, &returned, nullptr,
                   nullptr) != 0)
    {
        return error_code(::WSAGetLastError(),
                          boost::system::system_category());
    }
    return {};
}

} // namespace vss::detail
