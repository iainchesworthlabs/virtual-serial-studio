//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "platform/io_thread_platform.hpp"

#include <windows.h>

namespace vss::platform
{

void raise_io_thread() noexcept
{
    static_cast<void>(
        ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_HIGHEST));
}

void lower_io_thread() noexcept
{
    static_cast<void>(
        ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_NORMAL));
}

} // namespace vss::platform
