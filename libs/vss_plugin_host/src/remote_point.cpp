//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/plugin/host/remote_point.hpp>

#include <vss/plugin/protocol.hpp>

#include <boost/asio/post.hpp>
#include <boost/json.hpp>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>

namespace vss::plugin::host
{

namespace
{

namespace json = boost::json;
using namespace std::chrono_literals;

constexpr std::string_view call_op = "remote.call";
constexpr std::string_view result_op = "remote.result";
constexpr std::string_view event_op = "remote.event";

constexpr auto shortest_wait = 100ms;
constexpr auto longest_wait = 120'000ms;
/// The plugin's own wait is `timeout_ms`; this much more is the time it
/// has to answer.
constexpr auto answer_slack = 3'000ms;

/// A call as the codec of the plugin library would take it: a token of 1 to
/// `max_remote_call` lower-case letters, digits, dots, hyphens and
/// underscores, starting with a letter.
bool is_call_name(std::string_view text) noexcept
{
    if (text.empty() || text.size() > max_remote_call)
        return false;
    if (text.front() < 'a' || text.front() > 'z')
        return false;
    return std::ranges::all_of(text,
                               [](char c)
                               {
                                   return (c >= 'a' && c <= 'z') ||
                                          (c >= '0' && c <= '9') || c == '.' ||
                                          c == '-' || c == '_';
                               });
}

std::optional<json::object> header_of(const api_message& message)
{
    const auto* const other = std::get_if<other_message>(&message.body);
    if (other == nullptr)
        return std::nullopt;
    boost::system::error_code failed;
    json::value parsed = json::parse(other->header, failed);
    if (failed || !parsed.is_object())
        return std::nullopt;
    json::object object = std::move(parsed.get_object());
    return object;
}

remote_outcome unavailable(std::string text)
{
    remote_outcome out;
    out.category = "vss.plugin.api";
    out.value = std::string(to_string(api_errc::plugin_unavailable));
    out.message = std::move(text);
    return out;
}

remote_outcome refused(api_errc code, std::string text)
{
    remote_outcome out;
    out.category = "vss.plugin.api";
    out.value = std::string(to_string(code));
    out.message = std::move(text);
    return out;
}

/// Everything the relay and the handler share.  Changed on the service's
/// strand only, except `alive`, which a caller reads to decide whether to
/// post.
struct shared_state
{
    extension_context context;
    remote_hooks hooks;
    bool ready = false;
    std::size_t waiting = 0;
    /// Goes up when the plugin goes, so that an answer for the plugin that
    /// went never counts for the one that came after it.
    std::uint64_t epoch = 0;
    bool gone = false;
};

class relay_impl final : public remote_relay
{
public:
    explicit relay_impl(std::shared_ptr<shared_state> state)
        : state_(std::move(state))
    {
    }

    void call(remote_ask ask, std::function<void(remote_outcome)> done) override
    {
        boost::asio::post(state_->context.executor,
                          [state = state_, ask = std::move(ask),
                           done = std::move(done)]() mutable
                          { start(state, std::move(ask), std::move(done)); });
    }

    bool ready() const noexcept override { return ready_.load(); }

    void set_ready(bool value) noexcept { ready_.store(value); }

private:
    std::atomic<bool> ready_{false};

    static void start(const std::shared_ptr<shared_state>& state,
                      remote_ask ask, std::function<void(remote_outcome)> done)
    {
        if (state->gone || !state->ready)
        {
            done(unavailable("the Remote plugin is not running"));
            return;
        }
        if (!is_call_name(ask.call) || ask.call == "hello" ||
            ask.data.size() > max_remote_send || ask.timeout < shortest_wait ||
            ask.timeout > longest_wait)
        {
            done(refused(api_errc::bad_request, "the call is not valid"));
            return;
        }
        boost::system::error_code failed;
        json::value args = json::parse(ask.args, failed);
        if (failed || !args.is_object())
        {
            done(refused(api_errc::bad_request, "the arguments are not an "
                                                "object"));
            return;
        }
        if (state->waiting >= most_remote_calls)
        {
            done(refused(api_errc::busy, "too many calls are waiting"));
            return;
        }
        json::object header;
        header.emplace("op", call_op);
        header.emplace("call", ask.call);
        header.emplace("args", std::move(args));
        header.emplace("timeout_ms",
                       static_cast<std::int64_t>(ask.timeout.count()));
        api_message message;
        message.op = std::string(call_op);
        message.body = other_message{json::serialize(header)};
        message.blob = std::move(ask.data);
        ++state->waiting;
        const std::uint64_t epoch = state->epoch;
        state->context.link.request(
            std::move(message),
            [state, epoch, done = std::move(done)](error_code failure,
                                                   const api_message& reply)
            {
                if (state->epoch == epoch && state->waiting > 0)
                    --state->waiting;
                done(read_answer(failure, reply));
            },
            ask.timeout + answer_slack);
    }

    static remote_outcome read_answer(error_code failure,
                                      const api_message& reply)
    {
        if (failure)
        {
            if (failure == api_errc::timeout)
                return refused(api_errc::timeout,
                               "the plugin did not answer in time");
            return unavailable("the Remote plugin stopped");
        }
        if (const auto* const error = std::get_if<error_message>(&reply.body))
        {
            remote_outcome out;
            out.category = error->category;
            out.value = error->value;
            out.message = error->message;
            return out;
        }
        if (reply.op != result_op)
            return refused(api_errc::refused,
                           "the plugin's answer is not a result");
        const auto header = header_of(reply);
        if (!header)
            return refused(api_errc::refused,
                           "the plugin's answer cannot be read");
        remote_outcome out;
        if (const json::value* const found = header->if_contains("result"))
        {
            if (!found->is_object())
                return refused(api_errc::refused,
                               "the plugin's result is not an object");
            out.result = json::serialize(*found);
        }
        if (reply.blob.size() > max_remote_reply)
            return refused(api_errc::refused, "the plugin's answer is too big");
        out.answered = true;
        out.data = reply.blob;
        return out;
    }

    std::shared_ptr<shared_state> state_;
};

class remote_point final : public extension_handler
{
public:
    remote_point(extension_context context, remote_hooks hooks)
        : state_(std::make_shared<shared_state>()),
          relay_(std::make_shared<relay_impl>(state_))
    {
        state_->context = std::move(context);
        state_->hooks = std::move(hooks);
        if (state_->hooks.attached)
            state_->hooks.attached(relay_);
    }

    ~remote_point() override
    {
        state_->gone = true;
        state_->ready = false;
        relay_->set_ready(false);
        if (state_->hooks.attached)
            state_->hooks.attached(nullptr);
    }

    bool take(const api_message& message) override
    {
        if (message.op != event_op)
            return false;
        // A notification: nothing is answered, and what is not an event is
        // dropped.
        if (message.id != 0)
        {
            state_->context.link.answer(
                message.id, error_answer(api_errc::bad_request,
                                         "a remote event is a notification"));
            return true;
        }
        const auto header = header_of(message);
        if (!header || !state_->ready)
            return true;
        const json::value* const event = header->if_contains("event");
        if (event == nullptr || !event->is_object() ||
            message.blob.size() > max_remote_reply)
            return true;
        if (state_->hooks.event)
        {
            remote_event_in out;
            out.event = json::serialize(*event);
            out.data = message.blob;
            state_->hooks.event(std::move(out));
        }
        return true;
    }

    void plugin_ready() override
    {
        state_->ready = true;
        relay_->set_ready(true);
    }

    void plugin_gone() override
    {
        state_->ready = false;
        relay_->set_ready(false);
        ++state_->epoch;
        state_->waiting = 0;
    }

private:
    std::shared_ptr<shared_state> state_;
    std::shared_ptr<relay_impl> relay_;
};

} // namespace

bool remote_point_allowed(const extension_context& context) noexcept
{
    return context.official && context.plugin_id == remote_plugin_id;
}

std::unique_ptr<extension_handler>
make_remote_point(const extension_context& context, remote_hooks hooks)
{
    return std::make_unique<remote_point>(context, std::move(hooks));
}

} // namespace vss::plugin::host
