//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Asking the host for the triggers it has kept: the messages
// `triggers.query` and `trigger_stats` and their answers
// (vss/plugin/api_decoder.hpp).  docs/plugins.md, sections 20.4 and
// 20.8 (b), are the design.  A harness adapter asks afterwards what
// happened ("no triggers", "exactly one `timeout` on bus-1"), as a client of
// the control API does.
//
// - The plugin needs `ports.read`.  Without it the answer is `not_granted`.
// - The triggers come from one `trigger_log`, which every decoder handler
//   of the program feeds.  A plugin may ask about the triggers of any
//   decoder, as it may see the ports.  A trigger holds no bytes of traffic,
//   except `expected`, `actual` and `text`, which can show some.  A plugin
//   without `traffic.tap` is sent the trigger without those three.
// - A list is at most `max_trigger_rows` long and always fits one message:
//   the handler gives fewer when the longest would not, and says `more`.
// - A plugin may ask at most 20 times a second, which is a limit of this
//   handler and not of the API.  The rest are answered `busy`.
//
// Threads.  As for every handler.  The log is read on the service's strand
// and holds its lock for a short time.
//

#pragma once

#include <vss/plugin/host/extension.hpp>
#include <vss/plugin/host/trigger_log.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>

namespace vss::plugin::host
{

/// The most questions one plugin may ask in a second.
inline constexpr std::size_t max_trigger_questions_per_second = 20;

struct trigger_point_counts
{
    std::uint64_t queries = 0;
    std::uint64_t stats = 0;
    std::uint64_t refused = 0;

    friend bool operator==(const trigger_point_counts&,
                           const trigger_point_counts&) = default;
};

class trigger_point : public extension_handler
{
public:
    virtual trigger_point_counts counts() const = 0;
};

/// The extension point for one plugin.  With a null `log` every question is
/// answered with `unsupported`.
std::unique_ptr<trigger_point> make_trigger_point(
    const extension_context& context, std::shared_ptr<const trigger_log> log,
    std::function<std::chrono::steady_clock::time_point()> now = {});

} // namespace vss::plugin::host
