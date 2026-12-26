//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_CORE_STATS_HPP
#define VSS_CORE_STATS_HPP

#include <cstdint>
#include <chrono>
#include <optional>

namespace vss {

using clock_type = std::chrono::steady_clock;
using time_point = clock_type::time_point;

/// Traffic counters for one endpoint.
struct endpoint_stats
{
    std::uint64_t bytes_rx = 0;
    std::uint64_t bytes_tx = 0;
    std::uint64_t read_ops = 0;
    std::uint64_t write_ops = 0;
    std::uint64_t errors = 0;
    std::uint64_t dropped = 0;
    /// Breaks received and sent (an end or a complete counts; a begin does
    /// not, so a break is counted once).
    std::uint64_t breaks_rx = 0;
    std::uint64_t breaks_tx = 0;
    time_point started{};
    time_point last_activity{};
    /// The longest time in the last minute that data for this port waited in
    /// the engine: from the read at the other port until the bytes went to the
    /// system here, or for a turn of a worker thread (see #hub::worst_wait).
    /// A delay that a link is set to add does not count.  Nothing when no data
    /// passed in the last minute.
    std::optional<std::chrono::microseconds> worst_delay;

    std::uint64_t total_bytes() const noexcept { return bytes_rx + bytes_tx; }
};

/// Traffic counters for one link.
struct link_stats
{
    std::uint64_t bytes = 0;
    std::uint64_t messages = 0;
    std::uint64_t dropped = 0;
    /// Half-duplex bus only: the chunks that began while the line was not
    /// free (another member was sending, had only just stopped, or held RTS).
    std::uint64_t collisions = 0;
    /// Half-duplex bus only: the bytes delivered inverted because they
    /// collided, counted once for each receiving member, as `bytes` is.
    std::uint64_t garbled = 0;
    /// Breaks carried, counted once for each receiving port, as `messages`
    /// is.
    std::uint64_t breaks = 0;
    /// Wire timing only: the releases the link paced, the ones that left
    /// more than 250 microseconds after their time, the longest of those
    /// delays in microseconds, and the releases that wanted to spin for
    /// the last part of a gap and were refused because the spin budget was
    /// used up (they were released from the timer instead).
    std::uint64_t paced_releases = 0;
    std::uint64_t late_releases = 0;
    std::uint64_t max_late_us = 0;
    std::uint64_t spin_refused = 0;
};

} // namespace vss

#endif // VSS_CORE_STATS_HPP
