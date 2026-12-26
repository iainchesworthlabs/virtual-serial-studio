//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_CORE_DELAY_WINDOW_HPP
#define VSS_CORE_DELAY_WINDOW_HPP

#include <vss/core/stats.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <optional>

namespace vss {

/// The longest delay of the last minute.
///
/// It keeps the longest of each five seconds, so it takes a fixed amount of
/// memory however much data passes, and a delay is forgotten after 60 to 65
/// seconds.  It has no lock of its own.
class delay_window
{
public:
    /// Notes one delay at `now`.  Zero says that data passed and did not wait.
    void record(time_point now, clock_type::duration delay)
    {
        const auto period = period_of(now);
        slot& at = slots_[static_cast<std::size_t>(period) % slots_.size()];
        if (!at.used || at.period != period)
            at = {true, period, clock_type::duration::zero()};
        at.worst = std::max(at.worst, delay);
    }

    /// The longest delay of the minute before `now`; nothing when none was
    /// noted.
    std::optional<std::chrono::microseconds> worst(time_point now) const
    {
        const auto last = period_of(now);
        std::optional<std::chrono::microseconds> out;
        for (const slot& at : slots_)
        {
            if (!at.used || at.period > last ||
                last - at.period >= static_cast<period_type>(slots_.size()))
                continue;
            const auto delay =
                std::chrono::duration_cast<std::chrono::microseconds>(at.worst);
            out = std::max(out.value_or(delay), delay);
        }
        return out;
    }

private:
    using period_type = std::chrono::seconds::rep;
    static constexpr std::chrono::seconds period_length{5};

    struct slot
    {
        bool used = false;
        period_type period = 0;
        clock_type::duration worst{};
    };

    static period_type period_of(time_point now)
    {
        return now.time_since_epoch() / period_length;
    }

    /// Twelve whole periods and the one that has begun.
    std::array<slot, 13> slots_{};
};

} // namespace vss

#endif // VSS_CORE_DELAY_WINDOW_HPP
