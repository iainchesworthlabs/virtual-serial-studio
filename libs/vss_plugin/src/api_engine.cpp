//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/plugin/api_engine.hpp>

#include <vss/rules/model.hpp>

#include "api_codec.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace vss::plugin
{

static_assert(max_engine_bytes == rules::max_reply_bytes);
static_assert(max_engine_bytes == rules::max_slot_bytes);
static_assert(max_slot_name == rules::max_name_bytes);

namespace
{

using namespace detail;

constexpr std::array<std::pair<std::string_view, modifier_direction>, 2>
    direction_names{{{"a_to_b", modifier_direction::a_to_b},
                     {"b_to_a", modifier_direction::b_to_a}}};

constexpr std::string_view fault_choices =
    "\"parity\", \"framing\", \"overrun\", \"break\", \"hang_up\" or "
    "\"disconnect\"";

std::uint64_t instance_of(reading& state, const json::object& object,
                          std::string_view where)
{
    return number_of(state, object, where, "instance", 1, max_api_number, true)
        .value_or(0);
}

modifier_direction direction_of(reading& state, const json::object& object,
                                std::string_view where)
{
    return choice_of(state, object, where, "direction", direction_names,
                     "\"a_to_b\" or \"b_to_a\"", true)
        .value_or(modifier_direction::a_to_b);
}

// -- engine.fault
// ---------------------------------------------------------------

void read_fault(reading& state, const json::object& object,
                engine_fault_message& out)
{
    constexpr auto where = engine_fault_message::op();
    out.instance = instance_of(state, object, where);
    out.place = place_of(state, object, where, "place", true);
    out.fault = choice_of(state, object, where, "fault", line_fault_names,
                          fault_choices, true)
                    .value_or(line_fault::parity);
}

bool write_fault(json::object& header, const engine_fault_message& body)
{
    header.emplace("instance", body.instance);
    header.emplace("place", text_value(body.place));
    header.emplace("fault", text_value(to_string(body.fault)));
    return true;
}

// -- engine.lines
// ---------------------------------------------------------------

void read_lines(reading& state, const json::object& object,
                engine_lines_message& out)
{
    constexpr auto where = engine_lines_message::op();
    out.instance = instance_of(state, object, where);
    out.place = place_of(state, object, where, "place", true);
    out.cts = bool_of(state, object, where, "cts", false);
    out.dsr = bool_of(state, object, where, "dsr", false);
    out.dcd = bool_of(state, object, where, "dcd", false);
    out.ri = bool_of(state, object, where, "ri", false);
    if (!state.failed() && !out.cts.has_value() && !out.dsr.has_value() &&
        !out.dcd.has_value() && !out.ri.has_value())
        state.fail(where, "needs cts, dsr, dcd or ri");
}

bool write_lines(json::object& header, const engine_lines_message& body)
{
    header.emplace("instance", body.instance);
    header.emplace("place", text_value(body.place));
    if (body.cts.has_value())
        header.emplace("cts", *body.cts);
    if (body.dsr.has_value())
        header.emplace("dsr", *body.dsr);
    if (body.dcd.has_value())
        header.emplace("dcd", *body.dcd);
    if (body.ri.has_value())
        header.emplace("ri", *body.ri);
    return true;
}

// -- engine.write
// ---------------------------------------------------------------

void read_write(reading& state, const json::object& object,
                engine_write_message& out)
{
    constexpr auto where = engine_write_message::op();
    out.instance = instance_of(state, object, where);
    out.place = place_of(state, object, where, "place", true);
    blob_between(state, where, out.data, 1, max_engine_bytes);
}

bool write_write(json::object& header, const engine_write_message& body)
{
    header.emplace("instance", body.instance);
    header.emplace("place", text_value(body.place));
    return true;
}

// -- engine.slot
// ----------------------------------------------------------------

void read_slot(reading& state, const json::object& object,
               engine_slot_message& out)
{
    constexpr auto where = engine_slot_message::op();
    out.instance = instance_of(state, object, where);
    out.place = place_of(state, object, where, "place", true);
    out.slot = text_of(state, object, where, "slot", max_slot_name, true, true);
    blob_between(state, where, out.data, 0, max_engine_bytes);
}

bool write_slot(json::object& header, const engine_slot_message& body)
{
    header.emplace("instance", body.instance);
    header.emplace("place", text_value(body.place));
    header.emplace("slot", text_value(body.slot));
    return true;
}

// -- update_rules
// --------------------------------------------------------------

void read_update(reading& state, const json::object& object,
                 update_rules_message& out)
{
    constexpr auto where = update_rules_message::op();
    out.instance = instance_of(state, object, where);
    out.place = place_of(state, object, where, "place", true);
    const json::array* const list =
        list_of(state, object, where, "rules", max_update_rules, true);
    if (list == nullptr)
        return;
    const std::string list_name = member(where, "rules");
    if (list->empty())
    {
        state.fail(list_name, "must not be empty");
        return;
    }
    for (std::size_t i = 0; i < list->size(); ++i)
    {
        const std::string at = entry(list_name, i);
        const json::object* const item = entry_object(state, (*list)[i], at);
        if (item == nullptr)
            return;
        rule_switch one;
        one.rule = text_of(state, *item, at, "rule", max_slot_name, true, true);
        one.enabled = bool_of(state, *item, at, "enabled", true).value_or(true);
        if (state.failed())
            return;
        if (std::ranges::any_of(out.rules, [&one](const rule_switch& other)
                                { return other.rule == one.rule; }))
        {
            state.fail(member(at, "rule"), "is given twice");
            return;
        }
        out.rules.push_back(std::move(one));
    }
}

bool write_update(json::object& header, const update_rules_message& body)
{
    header.emplace("instance", body.instance);
    header.emplace("place", text_value(body.place));
    json::array rules;
    for (const rule_switch& one : body.rules)
    {
        json::object item;
        item.emplace("rule", text_value(one.rule));
        item.emplace("enabled", one.enabled);
        rules.emplace_back(std::move(item));
    }
    header.emplace("rules", std::move(rules));
    return true;
}

// -- engine.done
// ----------------------------------------------------------------

void read_done(reading& state, const json::object& object,
               engine_done_message& out)
{
    out.action = number_of(state, object, engine_done_message::op(), "action",
                           1, max_api_number, true)
                     .value_or(0);
}

bool write_done(json::object& header, const engine_done_message& body)
{
    header.emplace("action", body.action);
    return true;
}

// -- modifier.inject
// ------------------------------------------------------------

void read_inject(reading& state, const json::object& object,
                 modifier_inject_message& out)
{
    constexpr auto where = modifier_inject_message::op();
    out.instance = instance_of(state, object, where);
    out.direction = direction_of(state, object, where);
    blob_between(state, where, out.data, 1, max_engine_bytes);
}

bool write_inject(json::object& header, const modifier_inject_message& body)
{
    header.emplace("instance", body.instance);
    header.emplace("direction", text_value(to_string(body.direction)));
    return true;
}

// -- modifier.fault
// -------------------------------------------------------------

void read_modifier_fault(reading& state, const json::object& object,
                         modifier_fault_message& out)
{
    constexpr auto where = modifier_fault_message::op();
    out.instance = instance_of(state, object, where);
    out.direction = direction_of(state, object, where);
    out.fault = choice_of(state, object, where, "fault", line_fault_names,
                          fault_choices, true)
                    .value_or(line_fault::parity);
}

bool write_modifier_fault(json::object& header,
                          const modifier_fault_message& body)
{
    header.emplace("instance", body.instance);
    header.emplace("direction", text_value(to_string(body.direction)));
    header.emplace("fault", text_value(to_string(body.fault)));
    return true;
}

} // namespace

template <>
result<engine_fault_message>
decode_as<engine_fault_message>(const api_message& message,
                                std::string* explain)
{
    return decode_with<engine_fault_message>(message, explain, read_fault);
}

template <>
result<api_message>
encode_as<engine_fault_message>(const engine_fault_message& body,
                                std::uint64_t number)
{
    return encode_with(body, number, write_fault);
}

template <>
result<engine_lines_message>
decode_as<engine_lines_message>(const api_message& message,
                                std::string* explain)
{
    return decode_with<engine_lines_message>(message, explain, read_lines);
}

template <>
result<api_message>
encode_as<engine_lines_message>(const engine_lines_message& body,
                                std::uint64_t number)
{
    return encode_with(body, number, write_lines);
}

template <>
result<engine_write_message>
decode_as<engine_write_message>(const api_message& message,
                                std::string* explain)
{
    return decode_with<engine_write_message>(message, explain, read_write);
}

template <>
result<api_message>
encode_as<engine_write_message>(const engine_write_message& body,
                                std::uint64_t number)
{
    return encode_with(body, number, write_write);
}

template <>
result<engine_slot_message>
decode_as<engine_slot_message>(const api_message& message, std::string* explain)
{
    return decode_with<engine_slot_message>(message, explain, read_slot);
}

template <>
result<api_message>
encode_as<engine_slot_message>(const engine_slot_message& body,
                               std::uint64_t number)
{
    return encode_with(body, number, write_slot);
}

template <>
result<update_rules_message>
decode_as<update_rules_message>(const api_message& message,
                                std::string* explain)
{
    return decode_with<update_rules_message>(message, explain, read_update);
}

template <>
result<api_message>
encode_as<update_rules_message>(const update_rules_message& body,
                                std::uint64_t number)
{
    return encode_with(body, number, write_update);
}

template <>
result<engine_done_message>
decode_as<engine_done_message>(const api_message& message, std::string* explain)
{
    return decode_with<engine_done_message>(message, explain, read_done);
}

template <>
result<api_message>
encode_as<engine_done_message>(const engine_done_message& body,
                               std::uint64_t number)
{
    return encode_with(body, number, write_done);
}

template <>
result<modifier_inject_message>
decode_as<modifier_inject_message>(const api_message& message,
                                   std::string* explain)
{
    return decode_with<modifier_inject_message>(message, explain, read_inject);
}

template <>
result<api_message>
encode_as<modifier_inject_message>(const modifier_inject_message& body,
                                   std::uint64_t number)
{
    return encode_with(body, number, write_inject);
}

template <>
result<modifier_fault_message>
decode_as<modifier_fault_message>(const api_message& message,
                                  std::string* explain)
{
    return decode_with<modifier_fault_message>(message, explain,
                                               read_modifier_fault);
}

template <>
result<api_message>
encode_as<modifier_fault_message>(const modifier_fault_message& body,
                                  std::uint64_t number)
{
    return encode_with(body, number, write_modifier_fault);
}

} // namespace vss::plugin
