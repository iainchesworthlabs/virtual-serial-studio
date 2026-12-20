//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/plugin/api_panel.hpp>

#include <vss/plugin/api_instance.hpp>
#include <vss/plugin/panel_view.hpp>

#include "api_codec.hpp"

#include <array>
#include <cmath>
#include <utility>

namespace vss::plugin
{

namespace
{

using namespace detail;

constexpr std::array event_names{
    std::pair{"change"sv, panel_event_kind::change},
    std::pair{"action"sv, panel_event_kind::action},
    std::pair{"select"sv, panel_event_kind::select},
    std::pair{"place"sv, panel_event_kind::place}};

constexpr std::array action_names{
    std::pair{"create"sv, panel_instance_action::create},
    std::pair{"stop"sv, panel_instance_action::stop}};

std::string panel_of(reading& state, const json::object& object,
                     std::string_view where)
{
    return token_of(state, object, where, "panel", max_api_id, true);
}

// -- panel.open and panel.close ----------------------------------------------

void read_open(reading& state, const json::object& object,
               panel_open_message& out)
{
    out.panel = panel_of(state, object, panel_open_message::op());
}

bool write_open(json::object& header, const panel_open_message& body)
{
    header.emplace("panel", text_value(body.panel));
    return true;
}

void read_close(reading& state, const json::object& object,
                panel_close_message& out)
{
    out.panel = panel_of(state, object, panel_close_message::op());
}

bool write_close(json::object& header, const panel_close_message& body)
{
    header.emplace("panel", text_value(body.panel));
    return true;
}

// -- panel.state -------------------------------------------------------------

void read_state(reading& state, const json::object& object,
                panel_state_message& out)
{
    constexpr auto where = panel_state_message::op();
    out.panel = panel_of(state, object, where);
    out.view = object_text_of(state, object, where, "view", true);
    if (!state.failed() && out.view.size() > max_panel_view_bytes)
        state.fail(member(where, "view"),
                   "is longer than " + std::to_string(max_panel_view_bytes) +
                       " bytes");
}

bool write_state(json::object& header, const panel_state_message& body)
{
    header.emplace("panel", text_value(body.panel));
    return put_object_text(header, "view", body.view);
}

// -- panel.event -------------------------------------------------------------

/// Whether `value` is one JSON boolean, number, plain text or list of plain
/// text.
bool is_event_value(const json::value& value)
{
    const auto clean = [](const json::value& item)
    {
        return item.is_string() && clean_text(view_of(item.get_string()));
    };
    if (value.is_bool() || value.is_int64() || value.is_uint64())
        return true;
    if (value.is_double())
        return std::isfinite(value.get_double());
    if (value.is_string())
        return clean(value);
    if (value.is_array())
    {
        for (const json::value& item : value.get_array())
        {
            if (!clean(item))
                return false;
        }
        return true;
    }
    return false;
}

/// The member as the compact text of its JSON, or empty when it is not there.
/// What is read is written back as the same text.
std::string event_value_of(reading& state, const json::object& object,
                           std::string_view where, std::string_view key)
{
    const json::value* const value = object.if_contains(key);
    if (value == nullptr)
        return {};
    if (!is_event_value(*value))
    {
        state.fail(member(where, key),
                   "must be a boolean, a number, plain text or a list of "
                   "plain text");
        return {};
    }
    std::string text = json::serialize(*value);
    if (text.size() > max_panel_event_value)
    {
        state.fail(member(where, key),
                   "is longer than " + std::to_string(max_panel_event_value) +
                       " bytes");
        return {};
    }
    boost::system::error_code failed;
    const json::value again = json::parse(text, failed);
    if (failed || json::serialize(again) != text)
    {
        state.fail(member(where, key),
                   "holds a number that does not read back the same");
        return {};
    }
    return text;
}

void read_event(reading& state, const json::object& object,
                panel_event_message& out)
{
    constexpr auto where = panel_event_message::op();
    out.panel = panel_of(state, object, where);
    out.kind = choice_of(state, object, where, "kind", event_names,
                         "change, action, select or place", true)
                   .value_or(panel_event_kind::change);
    out.item = token_of(state, object, where, "item", max_api_id, true);
    out.value = event_value_of(state, object, where, "value");
    out.row = text_of(state, object, where, "row", max_api_name, false, true);
}

bool write_event(json::object& header, const panel_event_message& body)
{
    header.emplace("panel", text_value(body.panel));
    header.emplace("kind", text_value(name_of(event_names, body.kind)));
    header.emplace("item", text_value(body.item));
    if (!body.value.empty())
    {
        std::string what;
        std::optional<json::value> value =
            parse_strict(body.value, max_header_depth - 1, what,
                         /*exact_numbers=*/true);
        if (!value)
            return false;
        header.emplace("value", std::move(*value));
    }
    put_optional(header, "row", body.row);
    return true;
}

// -- panel.instance ----------------------------------------------------------

void read_instance(reading& state, const json::object& object,
                   panel_instance_message& out)
{
    constexpr auto where = panel_instance_message::op();
    out.panel = panel_of(state, object, where);
    out.action = choice_of(state, object, where, "action", action_names,
                           "create or stop", true)
                     .value_or(panel_instance_action::create);
    out.type = token_of(state, object, where, "type", max_api_id, true);
    // Each action reads the members that it uses; the other's are passed over.
    if (out.action == panel_instance_action::create)
        out.params = object_text_of(state, object, where, "params", false);
    else
        out.instance =
            number_of(state, object, where, "instance", 1, max_api_number, false);
}

bool write_instance(json::object& header, const panel_instance_message& body)
{
    header.emplace("panel", text_value(body.panel));
    header.emplace("action", text_value(name_of(action_names, body.action)));
    header.emplace("type", text_value(body.type));
    if (body.action == panel_instance_action::create)
        return put_object_text(header, "params", body.params);
    if (body.instance)
        header.emplace("instance", *body.instance);
    return true;
}

} // namespace

std::string_view to_string(panel_event_kind value) noexcept
{
    return name_of(event_names, value);
}

std::string_view to_string(panel_instance_action value) noexcept
{
    return name_of(action_names, value);
}

template <>
result<panel_open_message>
decode_as<panel_open_message>(const api_message& message, std::string* explain)
{
    return decode_with<panel_open_message>(message, explain, read_open);
}

template <>
result<api_message> encode_as<panel_open_message>(const panel_open_message& body,
                                                  std::uint64_t number)
{
    return encode_with(body, number, write_open);
}

template <>
result<panel_close_message>
decode_as<panel_close_message>(const api_message& message, std::string* explain)
{
    return decode_with<panel_close_message>(message, explain, read_close);
}

template <>
result<api_message>
encode_as<panel_close_message>(const panel_close_message& body,
                               std::uint64_t number)
{
    return encode_with(body, number, write_close);
}

template <>
result<panel_state_message>
decode_as<panel_state_message>(const api_message& message, std::string* explain)
{
    return decode_with<panel_state_message>(message, explain, read_state);
}

template <>
result<api_message>
encode_as<panel_state_message>(const panel_state_message& body,
                               std::uint64_t number)
{
    return encode_with(body, number, write_state);
}

template <>
result<panel_event_message>
decode_as<panel_event_message>(const api_message& message, std::string* explain)
{
    return decode_with<panel_event_message>(message, explain, read_event);
}

template <>
result<api_message>
encode_as<panel_event_message>(const panel_event_message& body,
                               std::uint64_t number)
{
    return encode_with(body, number, write_event);
}

template <>
result<panel_instance_message>
decode_as<panel_instance_message>(const api_message& message,
                                  std::string* explain)
{
    return decode_with<panel_instance_message>(message, explain,
                                               read_instance);
}

template <>
result<api_message>
encode_as<panel_instance_message>(const panel_instance_message& body,
                                  std::uint64_t number)
{
    return encode_with(body, number, write_instance);
}

} // namespace vss::plugin
