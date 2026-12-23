//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "bus_wire.hpp"

#include <vss/core/profile.hpp>

#include <boost/asio/post.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <utility>

namespace vss
{
namespace
{

/// How often a wire on a clock that is not the steady clock looks at it.  A
/// timer cannot be asked to wait for such a clock, which a test moves by
/// hand, so the wire looks again this often while something is on it.
constexpr std::chrono::milliseconds foreign_clock_poll{1};

} // namespace

bus_wire::bus_wire(const boost::asio::any_io_executor& executor,
                   clock_function clock,
                   std::shared_ptr<std::atomic<std::uint64_t>> garbled,
                   forward_function forward)
    : strand_(boost::asio::make_strand(executor)), timer_(strand_),
      clock_(std::move(clock)), garbled_(std::move(garbled)),
      forward_(std::move(forward))
{
}

time_point bus_wire::now() const
{
    return clock_ ? clock_() : clock_type::now();
}

void bus_wire::push(endpoint_id sender, time_point due,
                    const stream_item& item,
                    std::shared_ptr<bus_transmission> transmission,
                    std::vector<delivery> receivers, visited_set visited)
{
    if (receivers.empty())
        return;
    owned_item owned;
    if (const auto* data = std::get_if<data_view>(&item))
    {
        if (data->bytes.empty())
            return;
        owned =
            owned_data{{data->bytes.begin(), data->bytes.end()}, data->ninth};
    }
    else
    {
        owned = std::get<line_break>(item);
    }

    VSS_PROFILE_ZONE("link.wire_push");

    bool first = false;
    {
        std::lock_guard lock(mutex_);
        if (closed_)
            return;
        const auto placed = queue_.emplace(
            due, slot{sender, std::move(owned), std::move(transmission),
                       std::move(receivers), std::move(visited)});
        first = placed == queue_.begin();
        VSS_PROFILE_PLOT("link.wire_queue", queue_.size());
    }

    // Only a chunk that is now the next to leave changes what the timer
    // waits for.  As in delay_line, the handlers hold a weak reference, so a
    // bus that goes away takes its wire with it.
    if (!first)
        return;
    boost::asio::post(strand_,
                      [weak = weak_from_this()]
                      {
                          if (const auto self = weak.lock())
                              self->arm();
                      });
}

void bus_wire::forget(endpoint_id member)
{
    std::lock_guard lock(mutex_);
    for (auto it = queue_.begin(); it != queue_.end();)
    {
        auto& receivers = it->second.receivers;
        std::erase_if(receivers, [member](const delivery& hearer)
                      { return hearer.target->id() == member; });
        if (it->second.sender == member || receivers.empty())
            it = queue_.erase(it);
        else
            ++it;
    }
}

void bus_wire::close()
{
    std::lock_guard delivering(deliver_mutex_);
    std::lock_guard lock(mutex_);
    closed_ = true;
    queue_.clear();
}

void bus_wire::arm()
{
    time_point due;
    {
        std::lock_guard lock(mutex_);
        if (queue_.empty())
            return;
        due = queue_.begin()->first;
    }

    if (clock_)
    {
        const bool ready = due <= clock_();
        timer_.expires_after(ready ? std::chrono::milliseconds(0)
                                   : foreign_clock_poll);
    }
    else
    {
        timer_.expires_at(due);
    }
    timer_.async_wait(
        [weak = weak_from_this()](boost::system::error_code ec)
        {
            if (ec)
                return;
            if (const auto self = weak.lock())
                self->fire();
        });
}

void bus_wire::fire()
{
    VSS_PROFILE_ZONE("link.wire_fire");
    // Only this strand and close() take it, so it is free unless the hub is
    // replacing the wire.
    std::lock_guard delivering(deliver_mutex_);
    std::vector<slot> ready = take_due();
    deliver(ready);
    arm();
}

std::vector<bus_wire::slot> bus_wire::take_due()
{
    std::vector<slot> ready;
    std::lock_guard lock(mutex_);
    const time_point current = now();
    while (!queue_.empty() && queue_.begin()->first <= current)
    {
        ready.push_back(std::move(queue_.begin()->second));
        queue_.erase(queue_.begin());
    }
    return ready;
}

void bus_wire::deliver(std::vector<slot>& ready)
{
    for (auto& chunk : ready)
    {
        // Read here and not when the chunk was queued: a chunk that ran into
        // this one while it was on the wire set the flag since.
        auto* data = std::get_if<owned_data>(&chunk.data);
        // A break is not inverted: it is the wire held low.
        if (data && chunk.transmission && chunk.transmission->garble.load())
        {
            for (auto& value : data->bytes)
                value = static_cast<byte_buffer::value_type>(~value);
            data->ninth = inverted(data->ninth);
            garbled_->fetch_add(data->bytes.size() * chunk.receivers.size());
        }
        const stream_item shown = view_of(chunk.data);
        for (const delivery& target : chunk.receivers)
        {
            if (target.delay)
            {
                target.delay->push(shown, chunk.visited);
                continue;
            }
            if (chunk.visited && forward_)
                forward_(target.target->id(), shown, chunk.visited, now());
            if (data)
                target.target->write_data(owned_data(*data));
            else
                target.target->write_break(std::get<line_break>(chunk.data));
        }
    }
}

} // namespace vss
