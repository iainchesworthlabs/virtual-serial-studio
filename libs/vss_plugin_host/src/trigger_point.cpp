//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/plugin/host/trigger_point.hpp>

#include <vss/plugin/api_decoder.hpp>
#include <vss/plugin/api_message.hpp>
#include <vss/plugin/host/decode_store.hpp>
#include <vss/plugin/host/extension.hpp>
#include <vss/plugin/manifest.hpp>
#include <vss/plugin/protocol.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vss::plugin::host
{

namespace
{

trigger_kind kind_to(decode_trigger_kind value) noexcept
{
    switch (value)
    {
    case decode_trigger_kind::framing:
        return trigger_kind::framing;
    case decode_trigger_kind::unknown_type:
        return trigger_kind::unknown_type;
    case decode_trigger_kind::unknown_value:
        return trigger_kind::unknown_value;
    case decode_trigger_kind::check:
        return trigger_kind::check;
    case decode_trigger_kind::length:
        return trigger_kind::length;
    case decode_trigger_kind::timeout:
        return trigger_kind::timeout;
    case decode_trigger_kind::sequence:
        return trigger_kind::sequence;
    case decode_trigger_kind::contention:
        return trigger_kind::contention;
    case decode_trigger_kind::line_error:
        return trigger_kind::line_error;
    case decode_trigger_kind::decoder_lost:
        return trigger_kind::decoder_lost;
    case decode_trigger_kind::custom:
        return trigger_kind::custom;
    }
    return trigger_kind::framing;
}

decode_trigger_kind kind_from(trigger_kind value) noexcept
{
    switch (value)
    {
    case trigger_kind::framing:
        return decode_trigger_kind::framing;
    case trigger_kind::unknown_type:
        return decode_trigger_kind::unknown_type;
    case trigger_kind::unknown_value:
        return decode_trigger_kind::unknown_value;
    case trigger_kind::check:
        return decode_trigger_kind::check;
    case trigger_kind::length:
        return decode_trigger_kind::length;
    case trigger_kind::timeout:
        return decode_trigger_kind::timeout;
    case trigger_kind::sequence:
        return decode_trigger_kind::sequence;
    case trigger_kind::contention:
        return decode_trigger_kind::contention;
    case trigger_kind::line_error:
        return decode_trigger_kind::line_error;
    case trigger_kind::decoder_lost:
        return decode_trigger_kind::decoder_lost;
    case trigger_kind::custom:
        return decode_trigger_kind::custom;
    }
    return decode_trigger_kind::framing;
}

decoder_direction direction_to(decode_direction value) noexcept
{
    return value == decode_direction::tx ? decoder_direction::tx
                                         : decoder_direction::rx;
}

decoder_fault fault_to(decode_fault value) noexcept
{
    switch (value)
    {
    case decode_fault::overlap:
        return decoder_fault::overlap;
    case decode_fault::too_soon:
        return decoder_fault::too_soon;
    case decode_fault::line_held:
        return decoder_fault::line_held;
    case decode_fault::transmitter_off:
        return decoder_fault::transmitter_off;
    case decode_fault::overrun:
        return decoder_fault::overrun;
    }
    return decoder_fault::overlap;
}

/// The trigger as the message has it.  `with_bytes` is false for a plugin that
/// may not read the traffic: what can show bytes is left out.
trigger_row row_of(const logged_trigger& in, bool with_bytes)
{
    trigger_row row;
    row.id = in.id;
    row.from = in.from;
    row.received_ns = in.received_ns;
    trigger_publish_message& out = row.trigger;
    const decoded_trigger& from = in.trigger;
    out.instance = in.instance;
    out.kind = kind_to(from.kind);
    out.code = from.code;
    out.when_ns = from.when_ns;
    out.place = from.place;
    out.direction = direction_to(from.direction);
    out.sender = from.sender;
    if (from.protocol)
        out.protocol =
            trigger_protocol{from.protocol->id, from.protocol->version};
    if (from.frame)
    {
        trigger_frame frame;
        frame.offset = from.frame->offset;
        frame.length = from.frame->length;
        frame.t_start_ns = from.frame->t_start_ns;
        frame.t_end_ns = from.frame->t_end_ns;
        frame.message = from.frame->message;
        out.frame = std::move(frame);
    }
    if (from.field)
    {
        trigger_field field;
        field.name = from.field->name;
        field.offset = from.field->offset;
        field.length = from.field->length;
        out.field = std::move(field);
    }
    if (with_bytes)
    {
        out.expected = from.expected;
        out.actual = from.actual;
        out.text = from.text;
    }
    if (from.covers)
        out.covers = trigger_covers{from.covers->first, from.covers->last};
    if (from.cause)
    {
        if (from.cause->which == decode_cause::kind::bus_fault)
            out.cause = trigger_cause{trigger_bus_cause{
                fault_to(from.cause->fault), from.cause->event}};
        else
            out.cause =
                trigger_cause{trigger_own_action{from.cause->own_action}};
    }
    if (from.request)
        out.request = trigger_request{
            from.request->offset, from.request->length, from.request->t_end_ns};
    return row;
}

class trigger_point_impl final : public trigger_point
{
public:
    using clock_type = std::chrono::steady_clock;

    trigger_point_impl(extension_context context,
                       std::shared_ptr<const trigger_log> log,
                       std::function<clock_type::time_point()> now)
        : context_(std::move(context)), log_(std::move(log)),
          now_(std::move(now))
    {
    }

    bool take(const api_message& message) override
    {
        if (message.op == triggers_query_message::op())
        {
            query(message);
            return true;
        }
        if (message.op == trigger_stats_message::op())
        {
            stats(message);
            return true;
        }
        return false;
    }

    trigger_point_counts counts() const override { return counts_; }

private:
    void refuse(std::uint64_t id, api_errc code, const std::string& text)
    {
        ++counts_.refused;
        if (id != 0)
            context_.link.answer(id, error_answer(code, text));
    }

    /// True when the question may be answered; when not, it was answered.
    bool allowed(std::uint64_t id)
    {
        if (!log_)
        {
            refuse(id, api_errc::unsupported,
                   "this program keeps no triggers for a plugin");
            return false;
        }
        if (!context_.may(permission::ports_read))
        {
            refuse(id, api_errc::not_granted,
                   "the plugin may not read the ports");
            return false;
        }
        const auto now = now_ ? now_() : clock_type::now();
        if (!window_.has_value() || now < *window_ ||
            now - *window_ >= std::chrono::seconds(1))
        {
            window_ = now;
            asked_ = 0;
        }
        if (asked_ >= max_trigger_questions_per_second)
        {
            refuse(id, api_errc::busy, "too many questions in a second");
            return false;
        }
        ++asked_;
        return true;
    }

    void query(const api_message& message)
    {
        const auto asked = decode_as<triggers_query_message>(message);
        if (!asked)
        {
            refuse(message.id, api_errc::bad_request,
                   "the triggers were not asked for as they must be");
            return;
        }
        if (!allowed(message.id))
            return;
        trigger_filter filter;
        filter.since = asked->since;
        filter.limit = static_cast<std::size_t>(asked->limit);
        for (const trigger_kind kind : asked->kinds)
            filter.kinds.push_back(kind_from(kind));
        filter.places = asked->places;
        const trigger_page page = log_->read(filter);
        const bool with_bytes = context_.may(permission::traffic_tap);

        triggers_result_message body;
        body.last = page.last;
        body.gap = page.gap;
        body.more = page.more;
        for (const auto& item : page.triggers)
            body.triggers.push_back(row_of(*item, with_bytes));
        // A list that does not fit a header is cut at the last trigger that
        // does, and the rest is `more`.
        auto encoded = encode_as(body, message.id);
        while (!encoded && !body.triggers.empty())
        {
            body.triggers.resize(body.triggers.size() / 2);
            body.more = true;
            encoded = encode_as(body, message.id);
        }
        if (!encoded)
        {
            refuse(message.id, api_errc::refused,
                   "the answer could not be written");
            return;
        }
        ++counts_.queries;
        context_.link.answer(message.id, std::move(*encoded));
    }

    void stats(const api_message& message)
    {
        if (!decode_as<trigger_stats_message>(message))
        {
            refuse(message.id, api_errc::bad_request,
                   "the counts were not asked for as they must be");
            return;
        }
        if (!allowed(message.id))
            return;
        const trigger_counts counted = log_->counts(max_trigger_stat_places);
        trigger_stats_result_message body;
        body.total = counted.total;
        body.dropped = counted.dropped;
        body.last = counted.last;
        body.other_places = counted.other_places;
        for (const auto& [kind, count] : counted.kinds)
            body.kinds.push_back(
                trigger_kind_count_entry{kind_to(kind), count});
        std::ranges::sort(body.kinds, [](const auto& a, const auto& b)
                          { return a.kind < b.kind; });
        for (const auto& [place, count] : counted.places)
            body.places.push_back(trigger_place_count_entry{place, count});
        auto encoded = encode_as(body, message.id);
        if (!encoded)
        {
            refuse(message.id, api_errc::refused,
                   "the answer could not be written");
            return;
        }
        ++counts_.stats;
        context_.link.answer(message.id, std::move(*encoded));
    }

    extension_context context_;
    std::shared_ptr<const trigger_log> log_;
    std::function<clock_type::time_point()> now_;
    trigger_point_counts counts_;
    std::optional<clock_type::time_point> window_;
    std::size_t asked_ = 0;
};

} // namespace

std::unique_ptr<trigger_point>
make_trigger_point(const extension_context& context,
                   std::shared_ptr<const trigger_log> log,
                   std::function<std::chrono::steady_clock::time_point()> now)
{
    return std::make_unique<trigger_point_impl>(context, std::move(log),
                                                std::move(now));
}

} // namespace vss::plugin::host
