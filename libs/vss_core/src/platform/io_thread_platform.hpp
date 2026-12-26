//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The priority of the threads that move the bytes. One implementation per
// platform family in src/platform/<windows|posix>; CMake picks the file.
//

#pragma once

namespace vss::platform
{

/// Puts the calling thread above the threads of normal priority, where the
/// system lets an ordinary program do so.
void raise_io_thread() noexcept;

/// Puts the calling thread back to normal priority.
void lower_io_thread() noexcept;

} // namespace vss::platform
