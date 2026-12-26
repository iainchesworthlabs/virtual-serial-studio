//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "../prompt_ack_platform.hpp"

namespace vss::detail
{

// macOS has no such option for one connection.
void platform_ack_promptly(std::uintptr_t /*native_handle*/) noexcept {}

void platform_keep_ack_prompt(std::uintptr_t /*native_handle*/) noexcept {}

} // namespace vss::detail
