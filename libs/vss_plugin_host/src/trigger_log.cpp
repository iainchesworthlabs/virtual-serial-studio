//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/plugin/host/trigger_log.hpp>

#include <vss/core/profile.hpp>

#include <algorithm>
#include <utility>

namespace vss::plugin::host
{

namespace
{

/// The most places the counts keep one by one.  A place that comes after
/// them is counted with `other_places`.
constexpr std::size_t most_counted_places = 4096;

} // namespace

std::size_t trigger_cost(const decoded_trigger& trigger) noexcept
{
    std::size_t cost = sizeof(decoded_trigger) + sizeof(logged_trigger);
    cost += trigger.code.size() + trigger.place.size() + trigger.sender.size() +
            trigger.expected.size() + trigger.actual.size() +
            trigger.text.size();
    if (trigger.protocol.has_value())
        cost += trigger.protocol->id.size() + trigger.protocol->version.size();
    if (trigger.frame.has_value())
        cost += trigger.frame->message.size();
    if (trigger.field.has_value())
        cost += trigger.field->name.size();
    return cost;
}

trigger_log::trigger_log(trigger_log_limits limits) : limits_(limits) {}

std::uint64_t trigger_log::add(const std::string& from, std::uint64_t instance,
                               const decoded_trigger& trigger,
                               std::uint64_t received_ns)
{
    VSS_PROFILE_ZONE("plugin.trigger_add");

    auto item = std::make_shared<logged_trigger>();
    item->from = from;
    item->instance = instance;
    item->received_ns = received_ns;
    item->trigger = trigger;
    const std::size_t cost = trigger_cost(trigger);

    const std::scoped_lock lock(mutex_);
    item->id = next_id_++;
    ++by_kind_[trigger.kind];
    if (const auto found = by_place_.find(trigger.place);
        found != by_place_.end())
        ++found->second;
    else if (by_place_.size() < most_counted_places)
        by_place_.emplace(trigger.place, 1);
    else
        ++other_;
    const std::uint64_t id = item->id;
    items_.push_back(std::move(item));
    bytes_ += cost;
    while (!items_.empty() &&
           (items_.size() > limits_.max_triggers || bytes_ > limits_.max_bytes))
    {
        bytes_ -= std::min(bytes_, trigger_cost(items_.front()->trigger));
        last_dropped_ = items_.front()->id;
        items_.pop_front();
        ++dropped_;
    }
    return id;
}

trigger_page trigger_log::read(const trigger_filter& filter) const
{
    VSS_PROFILE_ZONE("plugin.trigger_read");

    trigger_page page;
    const std::scoped_lock lock(mutex_);
    page.last = next_id_ - 1;
    page.gap = last_dropped_ > filter.since;
    const auto wanted = [&filter](const logged_trigger& item)
    {
        if (!filter.kinds.empty() &&
            std::ranges::find(filter.kinds, item.trigger.kind) ==
                filter.kinds.end())
            return false;
        if (!filter.places.empty() &&
            std::ranges::find(filter.places, item.trigger.place) ==
                filter.places.end())
            return false;
        return true;
    };
    // The deque is in order of id, so the first after `since` is found by
    // a search.
    auto at = std::ranges::upper_bound(
        items_, filter.since, {},
        [](const std::shared_ptr<const logged_trigger>& item)
        { return item->id; });
    for (; at != items_.end(); ++at)
    {
        if (!wanted(**at))
            continue;
        if (page.triggers.size() >= filter.limit)
        {
            page.more = true;
            break;
        }
        page.triggers.push_back(*at);
    }
    return page;
}

trigger_counts trigger_log::counts(std::size_t most_places) const
{
    trigger_counts out;
    const std::scoped_lock lock(mutex_);
    out.total = next_id_ - 1;
    out.dropped = dropped_;
    out.last = next_id_ - 1;
    for (const auto& [kind, count] : by_kind_)
        out.kinds.emplace_back(kind, count);
    std::vector<std::pair<std::string, std::uint64_t>> all(by_place_.begin(),
                                                           by_place_.end());
    std::ranges::stable_sort(all, [](const auto& a, const auto& b)
                             { return a.second > b.second; });
    out.other_places = other_;
    for (std::size_t i = 0; i < all.size(); ++i)
    {
        if (i < most_places)
            out.places.push_back(std::move(all[i]));
        else
            out.other_places += all[i].second;
    }
    return out;
}

} // namespace vss::plugin::host
