//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The plugin's side of the channel: sends messages, and waits for the answers
// to its requests.
//

#pragma once

#include <vss/plugin/api_message.hpp>
#include <vss/plugin/protocol.hpp>

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>

namespace boards
{

/// Studio said no, or did not answer.
class host_error : public std::runtime_error
{
public:
    host_error(std::string value, const std::string& text)
        : std::runtime_error(text), value_(std::move(value))
    {
    }
    /// The name of the error, such as `refused`; `timeout` and
    /// `plugin_unavailable` when no answer came.
    const std::string& value() const noexcept { return value_; }

private:
    std::string value_;
};

class host_link
{
public:
    /// `send` writes one message to the channel and is called by one thread
    /// at a time.  False: the channel is gone.
    using send_function =
        std::function<bool(const vss::plugin::api_message&)>;
    /// Looks at the answer on the thread that reads the channel, before the
    /// message after it is taken.
    using answer_hook = std::function<void(const vss::plugin::api_message&)>;

    struct waiting
    {
        std::chrono::milliseconds patience{10000};
        /// Called about every 50 milliseconds; it may throw to stop waiting.
        std::function<void()> meanwhile;
        /// Not called for an error.
        answer_hook on_answer;
    };

    explicit host_link(send_function send) : send_(std::move(send)) {}

    /// Any thread.
    bool send(const vss::plugin::api_message& message);

    template <class M> bool tell(const M& body)
    {
        const auto message = vss::plugin::encode_as(body);
        return message.has_value() && send(*message);
    }

    /// Sends a request and waits for `ok`.  Never on the thread that reads
    /// the channel.
    template <class M> void ask(const M& body, waiting how = {})
    {
        static_cast<void>(request<M>(body, std::move(how)));
    }

    /// Sends a request and waits for an answer of the kind `A`.
    template <class A, class M> A ask_for(const M& body, waiting how = {})
    {
        auto out =
            vss::plugin::decode_as<A>(request<M>(body, std::move(how)));
        if (!out)
            throw host_error("bad_request", "Studio's answer can't be read");
        return std::move(*out);
    }

    /// The reading thread gives every answer here.
    void take_answer(const vss::plugin::api_message& message);
    /// The channel is gone: every wait ends with an error.
    void end();

private:
    struct pending
    {
        answer_hook hook;
        std::optional<vss::plugin::api_message> answer;
    };

    template <class M>
    vss::plugin::api_message request(const M& body, waiting how)
    {
        const std::uint64_t id = reserve(std::move(how.on_answer));
        const auto message = vss::plugin::encode_as(body, id);
        if (!message)
        {
            forget(id);
            throw host_error("bad_request", "the request can't be written");
        }
        return exchange(id, *message, how);
    }

    std::uint64_t reserve(answer_hook hook);
    void forget(std::uint64_t id);
    vss::plugin::api_message exchange(std::uint64_t id,
                                      const vss::plugin::api_message& message,
                                      const waiting& how);

    const send_function send_;
    std::mutex sending_;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::map<std::uint64_t, pending> pending_;
    /// 1 is the "hello".
    std::uint64_t next_ = 2;
    bool ended_ = false;
};

} // namespace boards
