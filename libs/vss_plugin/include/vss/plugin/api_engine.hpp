//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The engine operations that a plugin asks for.  docs/plugins.md, sections
// 7.5, 7.6, 7.7 and 20.8 (d), are the design.
//
// A fixture has an endpoint of its own, so `fixture.fault`,
// `fixture.line.set` and `fixture.reply` act on that endpoint.  A decoder, an
// async modifier or an adapter has none.  When one of them acts after the
// fact (section 20.8 (d), form 1), it names a place, and the host does the
// operation that Studio itself has: it raises a fault, sets lines, writes
// bytes, fills a slot of a rule set, or installs a rule set (`rules.set`
// with a `place`, api_fixture.hpp).
//
// Each operation is a request, and the host answers `engine.done` with the
// number of the action, which a plugin may write as `cause.own_action` of a
// trigger that the action causes (section 20.8).  What the host refuses it
// refuses with an `error`: `not_granted` when the plugin has not the
// permission, `not_declared` when the instance may not act on the place,
// `unsupported` when this engine cannot do it (the capability of the
// operation is not in `hello_ack`), `refused` when the engine said no, and
// `busy` when the plugin is over the budget of its actions.
//
// The permission is `faults` for `engine.fault` and `engine.lines`, and
// `ports.write` for `engine.write` and `engine.slot`.  A rule set needs
// `faults` when it raises an error or sets a line, and `ports.write` when it
// writes bytes.
//

#pragma once

#include <vss/plugin/api_fixture.hpp>
#include <vss/plugin/api_message.hpp>
#include <vss/plugin/api_modifier.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vss::plugin
{

/// The most bytes one `engine.write`, `engine.slot` or `modifier.inject`
/// carries.  It is `vss::rules::max_reply_bytes` for a write and
/// `vss::rules::max_slot_bytes` for a slot, and api_engine.cpp keeps it so.
inline constexpr std::size_t max_engine_bytes = std::size_t{4} * 1024;
/// The longest name of a slot, in bytes.  It is `vss::rules::max_name_bytes`.
inline constexpr std::size_t max_slot_name = 64;

/// The engine capabilities that these operations name.  A host that offers
/// one puts its name in `hello_ack.capabilities`.
inline constexpr std::string_view engine_fault_capability = "engine_fault";
inline constexpr std::string_view engine_lines_capability = "engine_lines";
inline constexpr std::string_view engine_write_capability = "engine_write";
inline constexpr std::string_view engine_slot_capability = "engine_slot";
inline constexpr std::string_view modifier_fault_capability = "modifier_fault";
inline constexpr std::string_view modifier_inject_capability =
    "modifier_inject";

/// Raises a fault on a port, as `fixture.fault` does on the endpoint of a
/// fixture.
struct engine_fault_message
{
    static constexpr std::string_view op() noexcept { return "engine.fault"; }
    static constexpr api_side from() noexcept { return api_side::plugin; }
    static constexpr api_role role() noexcept { return api_role::request; }

    std::uint64_t instance = 0;
    /// The port: 1 to `max_api_name` bytes.
    std::string place;
    line_fault fault = line_fault::parity;

    friend bool operator==(const engine_fault_message&,
                           const engine_fault_message&) = default;
};

/// Sets the lines that a device drives on a port, as the rule action
/// `lines` does.  At least one of the four is given.
struct engine_lines_message
{
    static constexpr std::string_view op() noexcept { return "engine.lines"; }
    static constexpr api_side from() noexcept { return api_side::plugin; }
    static constexpr api_role role() noexcept { return api_role::request; }

    std::uint64_t instance = 0;
    std::string place;
    std::optional<bool> cts;
    std::optional<bool> dsr;
    std::optional<bool> dcd;
    std::optional<bool> ri;

    friend bool operator==(const engine_lines_message&,
                           const engine_lines_message&) = default;
};

/// Writes bytes to a port, as the program on the far side would receive
/// them.
struct engine_write_message
{
    static constexpr std::string_view op() noexcept { return "engine.write"; }
    static constexpr api_side from() noexcept { return api_side::plugin; }
    static constexpr api_role role() noexcept { return api_role::request; }

    std::uint64_t instance = 0;
    std::string place;
    /// 1 to `max_engine_bytes` bytes, in the blob.
    byte_buffer data;

    friend bool operator==(const engine_write_message&,
                           const engine_write_message&) = default;
};

/// Fills a slot of the rule set that this plugin installed on a port
/// (`rules.set` with a `place`).  The new bytes are used by the next reply
/// that names the slot; a reply that was built before is not changed.
struct engine_slot_message
{
    static constexpr std::string_view op() noexcept { return "engine.slot"; }
    static constexpr api_side from() noexcept { return api_side::plugin; }
    static constexpr api_role role() noexcept { return api_role::request; }

    std::uint64_t instance = 0;
    std::string place;
    /// The name of the slot in the rule set: 1 to `max_slot_name` bytes.
    std::string slot;
    /// 0 to `max_engine_bytes` bytes, in the blob.
    byte_buffer data;

    friend bool operator==(const engine_slot_message&,
                           const engine_slot_message&) = default;
};

/// The most rules one `update_rules` changes, and the longest name of a rule.
inline constexpr std::size_t max_update_rules = 64;
inline constexpr std::string_view rules_update_capability = "rules_update";

/// One rule to switch on or off.
struct rule_switch
{
    /// The name of a rule of the set: 1 to `max_slot_name` bytes (it is
    /// `vss::rules::max_name_bytes`).
    std::string rule;
    bool enabled = true;

    friend bool operator==(const rule_switch&, const rule_switch&) = default;
};

/// Switches rules of the set that this instance installed on a port on or
/// off, without a new set (section 20.8 (d), form 2, "armed").  What the rules
/// have scheduled is kept.  The change is made at a chunk boundary.  The
/// capability is `rules_update`.  Studio does not offer it: a plugin that
/// arms a rule installs the set again with `rules.set` and the rule on or
/// off, which is atomic.
struct update_rules_message
{
    static constexpr std::string_view op() noexcept { return "update_rules"; }
    static constexpr api_side from() noexcept { return api_side::plugin; }
    static constexpr api_role role() noexcept { return api_role::request; }

    std::uint64_t instance = 0;
    std::string place;
    /// 1 to `max_update_rules` rules, no name twice.
    std::vector<rule_switch> rules;

    friend bool operator==(const update_rules_message&,
                           const update_rules_message&) = default;
};

/// The answer to the operations of this header: it was done.
struct engine_done_message
{
    static constexpr std::string_view op() noexcept { return "engine.done"; }
    static constexpr api_side from() noexcept { return api_side::host; }
    static constexpr api_role role() noexcept { return api_role::answer; }

    /// The number of the action, from 1.  The host counts them for each
    /// plugin, from the start of the plugin, and never gives one twice.
    std::uint64_t action = 0;

    friend bool operator==(const engine_done_message&,
                           const engine_done_message&) = default;
};

/// Writes bytes into one direction of the link of an async modifier, as if
/// the sender had written them (section 7.6).
struct modifier_inject_message
{
    static constexpr std::string_view op() noexcept
    {
        return "modifier.inject";
    }
    static constexpr api_side from() noexcept { return api_side::plugin; }
    static constexpr api_role role() noexcept { return api_role::request; }

    std::uint64_t instance = 0;
    modifier_direction direction = modifier_direction::a_to_b;
    /// 1 to `max_engine_bytes` bytes, in the blob.
    byte_buffer data;

    friend bool operator==(const modifier_inject_message&,
                           const modifier_inject_message&) = default;
};

/// Raises a fault on one direction of the link of an async modifier.
struct modifier_fault_message
{
    static constexpr std::string_view op() noexcept { return "modifier.fault"; }
    static constexpr api_side from() noexcept { return api_side::plugin; }
    static constexpr api_role role() noexcept { return api_role::request; }

    std::uint64_t instance = 0;
    modifier_direction direction = modifier_direction::a_to_b;
    line_fault fault = line_fault::parity;

    friend bool operator==(const modifier_fault_message&,
                           const modifier_fault_message&) = default;
};

template <>
result<engine_fault_message> decode_as<engine_fault_message>(const api_message&,
                                                             std::string*);
template <>
result<api_message> encode_as<engine_fault_message>(const engine_fault_message&,
                                                    std::uint64_t);
template <>
result<engine_lines_message> decode_as<engine_lines_message>(const api_message&,
                                                             std::string*);
template <>
result<api_message> encode_as<engine_lines_message>(const engine_lines_message&,
                                                    std::uint64_t);
template <>
result<engine_write_message> decode_as<engine_write_message>(const api_message&,
                                                             std::string*);
template <>
result<api_message> encode_as<engine_write_message>(const engine_write_message&,
                                                    std::uint64_t);
template <>
result<engine_slot_message> decode_as<engine_slot_message>(const api_message&,
                                                           std::string*);
template <>
result<api_message> encode_as<engine_slot_message>(const engine_slot_message&,
                                                   std::uint64_t);
template <>
result<update_rules_message>
decode_as<update_rules_message>(const api_message&, std::string*);
template <>
result<api_message> encode_as<update_rules_message>(const update_rules_message&,
                                                    std::uint64_t);
template <>
result<engine_done_message> decode_as<engine_done_message>(const api_message&,
                                                           std::string*);
template <>
result<api_message> encode_as<engine_done_message>(const engine_done_message&,
                                                   std::uint64_t);
template <>
result<modifier_inject_message>
decode_as<modifier_inject_message>(const api_message&, std::string*);
template <>
result<api_message>
encode_as<modifier_inject_message>(const modifier_inject_message&,
                                   std::uint64_t);
template <>
result<modifier_fault_message>
decode_as<modifier_fault_message>(const api_message&, std::string*);
template <>
result<api_message>
encode_as<modifier_fault_message>(const modifier_fault_message&, std::uint64_t);

} // namespace vss::plugin
