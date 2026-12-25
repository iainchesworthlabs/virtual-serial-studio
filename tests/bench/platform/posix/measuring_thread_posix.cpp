//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "measuring_thread.hpp"

#include <pthread.h>
#include <sched.h>

namespace vss_bench
{

bool raise_measuring_thread() noexcept
{
    sched_param wanted{};
    wanted.sched_priority = sched_get_priority_min(SCHED_FIFO) + 10;
    return pthread_setschedparam(pthread_self(), SCHED_FIFO, &wanted) == 0;
}

} // namespace vss_bench
