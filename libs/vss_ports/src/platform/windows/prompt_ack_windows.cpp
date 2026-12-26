//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "../prompt_ack_platform.hpp"

#include <winsock2.h>

namespace vss::detail
{

namespace
{

/// SIO_TCP_SET_ACK_FREQUENCY, written here as mstcpip.h defines it for newer
/// systems than the one the build targets. A Windows that does not know the
/// request refuses it, and the connection works as it did.
constexpr DWORD set_ack_frequency = _WSAIOW(IOC_VENDOR, 23);

} // namespace

void platform_ack_promptly(std::uintptr_t native_handle) noexcept
{
    int packets = 1; // acknowledge each one
    DWORD returned = 0;
    static_cast<void>(::WSAIoctl(static_cast<SOCKET>(native_handle),
                                 set_ack_frequency, &packets, sizeof(packets),
                                 nullptr, 0, &returned, nullptr, nullptr));
}

// The setting stays for as long as the connection.
void platform_keep_ack_prompt(std::uintptr_t /*native_handle*/) noexcept {}

} // namespace vss::detail
