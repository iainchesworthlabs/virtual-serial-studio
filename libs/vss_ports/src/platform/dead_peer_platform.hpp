//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include <vss/core/error.hpp>

#include <cstdint>

namespace vss::detail
{

/// How long a connection stays quiet before the first probe goes out.
inline constexpr int dead_peer_idle_seconds = 10;
/// How long the other end can leave everything unanswered before the
/// connection is taken for lost.
inline constexpr int dead_peer_limit_seconds = 30;

/// Makes the system fail a connected TCP socket about
/// `dead_peer_limit_seconds` after the other end stops answering, as when it
/// loses its power or its cable. The system's own limit is two hours for a
/// connection that only reads. Implemented once for each operating system in
/// `src/platform/<os>/`.
error_code platform_detect_dead_peer(std::uintptr_t native_handle);

} // namespace vss::detail
