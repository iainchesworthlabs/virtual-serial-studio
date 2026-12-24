//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include <vss/core/error.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>

namespace vss::detail
{

/// Connects an open TCP socket to `address` (a `sockaddr` of `size` bytes) and
/// waits at most `limit` for the answer; `timed_out` when none came. The
/// system's own limit is 21 seconds to two minutes and cannot be chosen. The
/// socket is blocking before and after. Implemented once for each operating
/// system in `src/platform/<os>/`.
error_code platform_timed_connect(std::uintptr_t native_handle,
                                  const void* address, std::size_t size,
                                  std::chrono::milliseconds limit);

} // namespace vss::detail
