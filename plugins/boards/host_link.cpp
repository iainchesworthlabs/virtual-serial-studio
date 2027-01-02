//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "host_link.hpp"

#include <utility>
#include <variant>

namespace boards
{

using vss::plugin::api_message;

bool host_link::send(const api_message& message)
{
    const std::scoped_lock lock(sending_);
    return send_(message);
}

std::uint64_t host_link::reserve(answer_hook hook)
{
    const std::scoped_lock lock(mutex_);
    const std::uint64_t id = next_++;
    pending_[id].hook = std::move(hook);
    return id;
}

void host_link::forget(std::uint64_t id)
{
    const std::scoped_lock lock(mutex_);
    pending_.erase(id);
}

api_message host_link::exchange(std::uint64_t id, const api_message& message,
                                const waiting& how)
{
    /// Whatever ends the wait, nobody waits for the answer after it.
    struct guard
    {
        host_link& link;
        std::uint64_t id;
        ~guard() { link.forget(id); }
    };
    const guard forgets{*this, id};

    if (!send(message))
        throw host_error("plugin_unavailable",
                         "The connection to Studio stopped.");
    const auto until = std::chrono::steady_clock::now() + how.patience;
    for (;;)
    {
        {
            std::unique_lock lock(mutex_);
            changed_.wait_for(
                lock, std::chrono::milliseconds(50),
                [&] { return ended_ || pending_.at(id).answer.has_value(); });
            if (auto& answer = pending_.at(id).answer)
            {
                if (const auto* const error =
                        std::get_if<vss::plugin::error_message>(&answer->body))
                    throw host_error(error->value, error->message);
                return std::move(*answer);
            }
            if (ended_)
                throw host_error("plugin_unavailable",
                                 "The connection to Studio stopped.");
        }
        if (how.meanwhile)
            how.meanwhile();
        if (std::chrono::steady_clock::now() > until)
            throw host_error("timeout",
                             "Studio did not respond in the permitted time.");
    }
}

void host_link::take_answer(const api_message& message)
{
    const std::scoped_lock lock(mutex_);
    const auto found = pending_.find(message.re);
    if (found == pending_.end())
        return;
    if (found->second.hook &&
        !std::holds_alternative<vss::plugin::error_message>(message.body))
        found->second.hook(message);
    found->second.answer = message;
    changed_.notify_all();
}

void host_link::end()
{
    const std::scoped_lock lock(mutex_);
    ended_ = true;
    changed_.notify_all();
}

} // namespace boards
