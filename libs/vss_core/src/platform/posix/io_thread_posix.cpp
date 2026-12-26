//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "platform/io_thread_platform.hpp"

namespace vss::platform
{

// Linux gives a higher priority only to a program with the right to it, and
// both Linux and macOS already favour a thread that mostly waits.
void raise_io_thread() noexcept {}

void lower_io_thread() noexcept {}

} // namespace vss::platform
