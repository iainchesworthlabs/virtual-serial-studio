//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Received TCP data is acknowledged at once and not up to 40 ms later.
//
// A small serial server often sends a message of the bus in more than one
// packet and leaves Nagle's algorithm on. It then holds the second packet until
// the first is acknowledged. A system that waits before it acknowledges, to
// send the acknowledgement along with other data, adds that wait to the
// message. Implemented once for each operating system in `src/platform/<os>/`.
//

#pragma once

#include <cstdint>

namespace vss::detail
{

/// Call once for a connected TCP socket.
void platform_ack_promptly(std::uintptr_t native_handle) noexcept;

/// Call before each read of such a socket. Some systems go back to the wait by
/// themselves; elsewhere this does nothing.
void platform_keep_ack_prompt(std::uintptr_t native_handle) noexcept;

} // namespace vss::detail
