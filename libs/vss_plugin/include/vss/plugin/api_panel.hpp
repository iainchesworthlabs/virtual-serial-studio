//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The messages of a panel: a tab that Studio draws and the plugin fills.
// docs/plugins.md, section 7.10, is the design, and the section "Panels" of
// docs/plugin-api-reference.md lists the messages.  The plugin declares the
// panel in its manifest (`contributes.panels`).  `panel.open` and
// `panel.close` tell it when the user opens and closes the tab.  The plugin
// sends its whole view with `panel.state`, and Studio sends what the user did
// as `panel.event`.  `panel.instance` makes and stops the instances of the
// extension points that the panel manages.
//
// This file is the codec only.  What the view may hold is in panel_view.hpp,
// and `panel_state_message::view` is the text of one JSON object: the codec
// does not read inside it, so a view that is wrong is dropped by the host and
// does not make the frame `bad_request`.
//
// API version 1.3.
//

#pragma once

#include <vss/plugin/api_message.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace vss::plugin
{

/// The longest `value` of a `panel.event`, as the text of its JSON, in bytes.
inline constexpr std::size_t max_panel_event_value = 4096;

/// The user opened the panel, or Studio opened it.  The plugin sends
/// `panel.state` after it.
struct panel_open_message
{
    static constexpr std::string_view op() noexcept { return "panel.open"; }
    static constexpr api_side from() noexcept { return api_side::host; }
    static constexpr api_role role() noexcept { return api_role::notification; }

    /// The `id` of a panel of the manifest: a token of 1 to 64 bytes.
    std::string panel;

    friend bool operator==(const panel_open_message&,
                           const panel_open_message&) = default;
};

/// The user closed the panel.  Instances that the panel made keep running.
struct panel_close_message
{
    static constexpr std::string_view op() noexcept { return "panel.close"; }
    static constexpr api_side from() noexcept { return api_side::host; }
    static constexpr api_role role() noexcept { return api_role::notification; }

    std::string panel;

    friend bool operator==(const panel_close_message&,
                           const panel_close_message&) = default;
};

/// The whole view of a panel.  It replaces the view before it.
struct panel_state_message
{
    static constexpr std::string_view op() noexcept { return "panel.state"; }
    static constexpr api_side from() noexcept { return api_side::plugin; }
    static constexpr api_role role() noexcept { return api_role::notification; }

    std::string panel;
    /// One JSON object, compact, of at most `max_panel_view_bytes` bytes
    /// (panel_view.hpp).  `parse_panel_view` reads it.  "{}" is a view with
    /// nothing in it.
    std::string view = "{}";

    friend bool operator==(const panel_state_message&,
                           const panel_state_message&) = default;
};

/// What the user did in the panel.
enum class panel_event_kind
{
    /// The user changed the control `item` to `value`.
    change,
    /// The user pressed the action `item`.  When the action asks a question,
    /// `value` holds the answer.
    action,
    /// The user chose the row `row` of the list `item`.
    select,
    /// The user chose the entry `item` that the panel added to the menu of a
    /// port or a link.  `value` is a list that holds the name of the place.
    place
};

std::string_view to_string(panel_event_kind value) noexcept;

struct panel_event_message
{
    static constexpr std::string_view op() noexcept { return "panel.event"; }
    static constexpr api_side from() noexcept { return api_side::host; }
    static constexpr api_role role() noexcept { return api_role::notification; }

    std::string panel;
    panel_event_kind kind = panel_event_kind::change;
    /// The `id` of the control, list, action or menu entry: a token of 1 to
    /// 64 bytes.  The member of the header is `item` and not `id`, because
    /// `id` of a header is the number of a request.
    std::string item;
    /// Empty when the event has no value.  Otherwise one JSON boolean, number,
    /// text or list of text, compact, of at most `max_panel_event_value`
    /// bytes.  `encode_as` writes the text only in the form that the codec
    /// reads, where a number with a fraction is written as the JSON writer
    /// writes it (0.5 is `5E-1`).  `json_as_written` (api_message.hpp) puts
    /// the text of a field in that form.
    std::string value;
    /// Empty when the event names no row.  Otherwise the `id` of a row:
    /// plain text of 1 to 128 bytes.
    std::string row;

    friend bool operator==(const panel_event_message&,
                           const panel_event_message&) = default;
};

enum class panel_instance_action
{
    create,
    stop
};

std::string_view to_string(panel_instance_action value) noexcept;

/// The plugin makes or stops an instance of an extension point that the panel
/// manages (the `panel` key of the extension point).  The host answers `ok`,
/// or an `error` with `not_declared`, `busy`, `refused` or `not_granted`.
struct panel_instance_message
{
    static constexpr std::string_view op() noexcept { return "panel.instance"; }
    static constexpr api_side from() noexcept { return api_side::plugin; }
    static constexpr api_role role() noexcept { return api_role::request; }

    std::string panel;
    panel_instance_action action = panel_instance_action::create;
    /// The `id` of an extension point whose `panel` is this panel.
    std::string type;
    /// `create` only: the parameters as one JSON object, to be checked
    /// against the manifest.  "{}" when there are none.
    std::string params = "{}";
    /// `stop` only: the number that `instance.create` gave.  None stops the
    /// instances of the type that this panel made.
    std::optional<std::uint64_t> instance;

    friend bool operator==(const panel_instance_message&,
                           const panel_instance_message&) = default;
};

template <>
result<panel_open_message>
decode_as<panel_open_message>(const api_message&, std::string*);
template <>
result<api_message> encode_as<panel_open_message>(const panel_open_message&,
                                                  std::uint64_t);
template <>
result<panel_close_message>
decode_as<panel_close_message>(const api_message&, std::string*);
template <>
result<api_message> encode_as<panel_close_message>(const panel_close_message&,
                                                   std::uint64_t);
template <>
result<panel_state_message>
decode_as<panel_state_message>(const api_message&, std::string*);
template <>
result<api_message> encode_as<panel_state_message>(const panel_state_message&,
                                                   std::uint64_t);
template <>
result<panel_event_message>
decode_as<panel_event_message>(const api_message&, std::string*);
template <>
result<api_message> encode_as<panel_event_message>(const panel_event_message&,
                                                   std::uint64_t);
template <>
result<panel_instance_message>
decode_as<panel_instance_message>(const api_message&, std::string*);
template <>
result<api_message>
encode_as<panel_instance_message>(const panel_instance_message&, std::uint64_t);

} // namespace vss::plugin
