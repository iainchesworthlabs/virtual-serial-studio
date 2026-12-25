//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "measuring_thread.hpp"

#include <windows.h>

namespace vss_bench
{

bool raise_measuring_thread() noexcept
{
    return ::SetThreadPriority(::GetCurrentThread(),
                               THREAD_PRIORITY_TIME_CRITICAL) != FALSE;
}

} // namespace vss_bench
