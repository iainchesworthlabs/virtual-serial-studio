//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The triggers of every decoder of this run, in one place, for the plugins
// that ask for them afterwards (`triggers.query`, `trigger_stats`:
// docs/plugins.md, sections 20.4 and 20.8 (b)).
//
// Each decoder instance keeps its own triggers in a `decode_store`, for the
// Plugins page.  A harness adapter asks about all of them, in order, with a
// cursor that stays good, and a store's own sequence numbers do not give
// that.  So the decoder handler also puts each trigger that its store took
// into one `trigger_log`, which gives it a number of its own, from 1, in the
// order the host took them.
//
// The log is bounded (a number of triggers, and the bytes of their texts), and
// keeps the counts of what it has seen, so what was dropped is counted and a
// reader can tell (`gap`).  Any thread may call any function.
//

#pragma once

#include <vss/plugin/host/decode_store.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace vss::plugin::host
{

/// What the log keeps, and at most how much.
struct trigger_log_limits
{
    std::size_t max_triggers = 10'000;
    /// The sum of `trigger_cost` of the triggers kept.
    std::size_t max_bytes = std::size_t{8} * 1024 * 1024;
};

/// One trigger as the log holds it.
struct logged_trigger
{
    std::uint64_t id = 0;
    /// The id of the plugin.
    std::string from;
    /// The plugin's own number of the decoder instance.
    std::uint64_t instance = 0;
    std::uint64_t received_ns = 0;
    decoded_trigger trigger;
};

/// What a reader asks for.
struct trigger_filter
{
    /// The triggers after this id.
    std::uint64_t since = 0;
    /// Only these kinds; none means every kind.
    std::vector<decode_trigger_kind> kinds;
    /// Only these places; none means every place.
    std::vector<std::string> places;
    /// The most triggers to give.
    std::size_t limit = 16;
};

struct trigger_page
{
    /// Oldest first.
    std::vector<std::shared_ptr<const logged_trigger>> triggers;
    /// The id of the newest trigger ever taken, 0 for none.
    std::uint64_t last = 0;
    /// Triggers after `since` were dropped.
    bool gap = false;
    /// More triggers match than `triggers` holds.
    bool more = false;
};

struct trigger_counts
{
    std::uint64_t total = 0;
    std::uint64_t dropped = 0;
    std::uint64_t last = 0;
    /// For each kind that has a count, in the order of the kinds.
    std::vector<std::pair<decode_trigger_kind, std::uint64_t>> kinds;
    /// The places with the most triggers, most first, at most the number
    /// asked for.
    std::vector<std::pair<std::string, std::uint64_t>> places;
    /// The triggers of the places that are not in `places`.
    std::uint64_t other_places = 0;
};

/// What a trigger costs against `max_bytes`.
std::size_t trigger_cost(const decoded_trigger& trigger) noexcept;

class trigger_log
{
public:
    explicit trigger_log(trigger_log_limits limits = {});
    trigger_log(const trigger_log&) = delete;
    trigger_log& operator=(const trigger_log&) = delete;

    /// Takes a trigger.  Returns its id.  The oldest triggers are dropped to
    /// stay within the limits.
    std::uint64_t add(const std::string& from, std::uint64_t instance,
                      const decoded_trigger& trigger,
                      std::uint64_t received_ns);

    trigger_page read(const trigger_filter& filter) const;

    /// `most_places` is at most 64 in the message, and not limited here.
    trigger_counts counts(std::size_t most_places) const;

private:
    const trigger_log_limits limits_;
    mutable std::mutex mutex_;
    std::deque<std::shared_ptr<const logged_trigger>> items_;
    std::size_t bytes_ = 0;
    std::uint64_t next_id_ = 1;
    std::uint64_t dropped_ = 0;
    /// The id of the newest dropped trigger, 0 when none was.
    std::uint64_t last_dropped_ = 0;
    std::map<decode_trigger_kind, std::uint64_t> by_kind_;
    std::map<std::string, std::uint64_t, std::less<>> by_place_;
    /// The triggers of places that came after `by_place_` was full.
    std::uint64_t other_ = 0;
};

} // namespace vss::plugin::host
