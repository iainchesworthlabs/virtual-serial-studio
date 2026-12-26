//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "../prompt_ack_platform.hpp"

#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>

namespace vss::detail
{

void platform_ack_promptly(std::uintptr_t native_handle) noexcept
{
    platform_keep_ack_prompt(native_handle);
}

// Linux leaves this mode when it likes, so it is asked for again. Asking also
// sends the acknowledgement that waits.
void platform_keep_ack_prompt(std::uintptr_t native_handle) noexcept
{
    const int on = 1;
    static_cast<void>(::setsockopt(static_cast<int>(native_handle), IPPROTO_TCP,
                                   TCP_QUICKACK, &on, sizeof(on)));
}

} // namespace vss::detail
