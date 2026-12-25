//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The view of a panel: the data that a plugin sends with `panel.state` and
// that Studio draws.  docs/plugins.md, section 7.10, is the design, and the
// section "Panels" of docs/plugin-api-reference.md lists every member and
// limit.
//
// A plugin never draws.  It sends one `panel_view`: a status line, an
// activity, a progress, and four lists of items (controls, lists, notes and
// actions).  Studio draws the items with its own widgets, and sends what the
// user did as `panel.event`.  The view that arrives is the whole state of the
// panel: the next view replaces it.
//
// `parse_panel_view` is the strict reader that the host runs on the text of
// the `view` member.  It refuses a member that is not listed, a member that does
// not belong to the control's type, a text with a control character or a
// mark that changes the direction of text, a list over its limit, an id that
// is used twice, and a value that is outside the limits of its own control.
// What it returns is therefore safe to draw: every text is plain text that
// fits its limit, and every reference (the `selected` row of a list, the
// list an action works on) names something that is in the view.  Nothing here
// draws, does I/O or keeps state.
//
// Names: the structs follow the members of the JSON.  A JSON member that is
// optional is an empty string, a `std::optional`, or a default in the struct;
// the table in each comment says which.
//
// Threads: nothing here is shared.  A `panel_view` is a plain value and may
// be copied to another thread.
//

#pragma once

#include <vss/plugin/manifest.hpp>
#include <vss/plugin/protocol.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace vss::plugin
{

// -- limits -----------------------------------------------------------------

/// The most bytes the text of a view may take.  It is also the most that the
/// `view` member of `panel.state` holds.
inline constexpr std::size_t max_panel_view_bytes = 65536;
/// `status` and `badge`, in bytes.
inline constexpr std::size_t max_panel_status = 200;
inline constexpr std::size_t max_panel_badge = 40;
/// How many controls, lists, notes and actions a view holds.
inline constexpr std::size_t max_panel_controls = 64;
inline constexpr std::size_t max_panel_lists = 4;
inline constexpr std::size_t max_panel_notes = 4;
inline constexpr std::size_t max_panel_actions = 32;
/// The `id` of an item, a column or an option's value are tokens of at
/// most `max_panel_id` bytes.  The `label` and the `group` of an item and the
/// `label` of a column, an option or a question have 1 to `max_panel_label`
/// bytes.
inline constexpr std::size_t max_panel_id = 64;
inline constexpr std::size_t max_panel_label = 100;
/// `help`, in bytes.
inline constexpr std::size_t max_panel_help = 500;
/// `unit` of a number, in bytes.
inline constexpr std::size_t max_panel_unit = 32;
/// The value of a `text` control or of a question, in bytes.  A `text`
/// control may say a smaller `max_length`.
inline constexpr std::size_t max_panel_text_value = 4096;
/// The value of a `path` control or of a question that asks for a path, in
/// bytes.
inline constexpr std::size_t max_panel_path = 1024;
/// The names a `places` control holds.
inline constexpr std::size_t max_panel_places = 128;
/// The options of a `choice` control.
inline constexpr std::size_t max_panel_options = 64;
/// The value of an option and the `id` of a row, in bytes: the same as the
/// `row` of `panel.event`.
inline constexpr std::size_t max_panel_row_id = 128;
/// The columns of a list.
inline constexpr std::size_t max_panel_columns = 12;
/// The rows of a list.
inline constexpr std::size_t max_panel_rows = 500;
/// One cell of a row, in bytes.
inline constexpr std::size_t max_panel_cell = 200;
/// The `empty` text of a list and the `confirm` text of an action, in bytes.
inline constexpr std::size_t max_panel_sentence = 200;
/// The `text` of a note, in bytes.  It may hold line feeds and tabs.
inline constexpr std::size_t max_panel_note_text = 4096;

// -- what a view holds -------------------------------------------------------

/// What the plugin is doing.  Studio puts `recording` and `playing` in the
/// status bar, with the plugin's name, until the next view.
enum class panel_activity
{
    idle,
    recording,
    playing
};

std::string_view to_string(panel_activity value) noexcept;

enum class panel_control_type
{
    boolean,
    integer,
    number,
    text,
    choice,
    place,
    places,
    path
};

/// The name in the JSON: `bool`, `int`, `number`, `text`, `choice`, `place`,
/// `places` or `path`.
std::string_view to_string(panel_control_type value) noexcept;

/// One option of a `choice` control.
struct panel_option
{
    /// 1 to `max_panel_row_id` bytes of plain text; none twice in a control.
    std::string value;
    /// 1 to `max_panel_label` bytes.
    std::string label;

    friend bool operator==(const panel_option&, const panel_option&) = default;
};

/// What a control holds.  By type: `bool` a `bool`; `int` a `std::int64_t`;
/// `number` a `double`; `text`, `choice`, `place` and `path` a
/// `std::string`; `places` a `std::vector<std::string>`.
///
/// Take care when you assign a text: a `const char*` converts to `bool`.
/// Write `std::string("x")`.
using panel_control_value = std::variant<bool, std::int64_t, double,
                                         std::string, std::vector<std::string>>;

/// One control: a value that the user can change.  Studio sends
/// `panel.event` of the kind `change` with the `id` and the new value, and
/// does not change the value itself.
///
/// Members by type (a member that does not belong to the type is refused):
///
/// | Type | Value | Other members |
/// |---|---|---|
/// | `bool` | `bool` | none |
/// | `int`, `number` | whole number within +-2^53, or a finite number | `min`, `max`, `step`, `unit` |
/// | `text` | text up to `max_length` bytes | `max_length` |
/// | `choice` | the value of one option | `options` (1 to 64) |
/// | `place` | a place name, or empty for none | `kinds` |
/// | `places` | up to 128 names, none twice | `kinds` |
/// | `path` | up to `max_panel_path` bytes, or empty | `kind`, `access` |
struct panel_control
{
    /// A token of 1 to `max_panel_id` bytes, unique in the view.
    std::string id;
    /// 1 to `max_panel_label` bytes.
    std::string label;
    /// Empty, or 1 to `max_panel_label` bytes.  Items with the same group
    /// are drawn together.
    std::string group;
    panel_control_type type = panel_control_type::boolean;
    panel_control_value value;
    bool enabled = true;
    /// Empty, or up to `max_panel_help` bytes.
    std::string help;
    /// `int` and `number`.  For `int` they hold whole numbers.  `value` is
    /// inside `min` and `max` when they are given, `min` is not above `max`
    /// and `step` is above 0.
    std::optional<double> min;
    std::optional<double> max;
    std::optional<double> step;
    /// Empty, or up to `max_panel_unit` bytes.  `int` and `number`.
    std::string unit;
    /// `text`: the longest value, 1 to `max_panel_text_value`.  None means
    /// `max_panel_text_value`.
    std::optional<std::uint32_t> max_length;
    /// `choice`.
    std::vector<panel_option> options;
    /// `place` and `places`: which places the control lists.
    panel_place_kind kinds = panel_place_kind::any;
    /// `path`.
    path_kind kind = path_kind::file;
    path_access access = path_access::read;

    friend bool operator==(const panel_control&, const panel_control&) = default;
};

struct panel_column
{
    /// A token of 1 to `max_panel_id` bytes, unique in the list.
    std::string id;
    /// 1 to `max_panel_label` bytes.
    std::string label;
    /// The cells are numbers, so they line up at their end.  API 1.4.
    bool number = false;

    friend bool operator==(const panel_column&, const panel_column&) = default;
};

struct panel_row
{
    /// 1 to `max_panel_row_id` bytes of plain text, unique in the list.  It
    /// is the `row` of the events that name this row.
    std::string id;
    /// One text for each column, each at most `max_panel_cell` bytes.
    std::vector<std::string> cells;
    /// The row that a person should look at first.  API 1.4.
    bool attention = false;

    friend bool operator==(const panel_row&, const panel_row&) = default;
};

/// A table of rows.  When the user chooses a row Studio sends `panel.event` of
/// the kind `select`, with the `id` of the list and the `row`.
struct panel_list
{
    std::string id;
    std::string label;
    std::string group;
    /// 1 to `max_panel_columns`.
    std::vector<panel_column> columns;
    /// 0 to `max_panel_rows`.
    std::vector<panel_row> rows;
    /// The `id` of a row of this list, or empty when none is chosen.
    std::string selected;
    /// What Studio shows when there is no row.  Empty, or up to
    /// `max_panel_sentence` bytes.
    std::string empty;

    friend bool operator==(const panel_list&, const panel_list&) = default;
};

/// A text for the person to read, with line breaks.
struct panel_note
{
    std::string id;
    std::string label;
    std::string group;
    /// Up to `max_panel_note_text` bytes of plain text that may also hold line
    /// feeds and tabs.
    std::string text;
    /// True to draw it in a fixed-width font.
    bool mono = false;
    /// What the panel concludes: `label` in one line and `text` for the
    /// reasons.  Studio draws it as a card beside the lists that have no
    /// group.  API 1.4.
    bool finding = false;

    friend bool operator==(const panel_note&, const panel_note&) = default;
};

enum class panel_action_role
{
    /// The member is left out.
    standard,
    primary,
    quiet,
    danger
};

std::string_view to_string(panel_action_role value) noexcept;

enum class panel_ask_type
{
    text,
    path
};

std::string_view to_string(panel_ask_type value) noexcept;

/// A question that Studio asks before it sends the event of an action.  The
/// answer is the `value` of the event.
struct panel_ask
{
    panel_ask_type type = panel_ask_type::text;
    /// 1 to `max_panel_label` bytes.
    std::string label;
    /// The start of the answer.  Empty, or up to `max_panel_text_value`
    /// bytes (`max_panel_path` for a `path`).
    std::string value;
    /// `path` only.
    path_kind kind = path_kind::file;
    path_access access = path_access::read;

    friend bool operator==(const panel_ask&, const panel_ask&) = default;
};

/// A button.  When the user presses it Studio sends `panel.event` of the kind
/// `action` with its `id`.
struct panel_action
{
    std::string id;
    std::string label;
    std::string group;
    panel_action_role role = panel_action_role::standard;
    bool enabled = true;
    /// The `id` of a list of this view, or empty.  The action works on the
    /// selected row of that list, is off when no row is selected, and its
    /// event holds that row in `row`.  (The JSON member is called `row`.)
    std::string row_list;
    /// Empty, or text that Studio shows for the user to confirm before it
    /// sends the event.  Up to `max_panel_sentence` bytes.
    std::string confirm;
    std::optional<panel_ask> ask;

    friend bool operator==(const panel_action&, const panel_action&) = default;
};

/// The whole view.  Every `id` of a control, a list, a note and an action is
/// unique in the view, whatever its kind.
struct panel_view
{
    /// One line under the controls.  Empty, or up to `max_panel_status` bytes.
    std::string status;
    /// A few words that Studio puts after the title of the panel's tab, such as
    /// "1 finding".  Empty, or up to `max_panel_badge` bytes.  API 1.4.
    std::string badge;
    panel_activity activity = panel_activity::idle;
    /// 0 to 1: Studio draws a bar.  None draws none.
    std::optional<double> progress;
    std::vector<panel_control> controls;
    std::vector<panel_list> lists;
    std::vector<panel_note> notes;
    std::vector<panel_action> actions;

    friend bool operator==(const panel_view&, const panel_view&) = default;
};

// -- reading and writing ----------------------------------------------------

/// Reads the text of a view.
///
/// `api_errc::bad_request` when the text is over `max_panel_view_bytes`, is
/// not one JSON object (a key given twice is refused too), or holds anything
/// that the tables in the reference do not allow.  `detail`, when given,
/// receives one line for the log of the plugin: where the first problem is and
/// what it is, in printable ASCII, with nothing the plugin sent except a
/// member name cut short.
result<panel_view> parse_panel_view(std::string_view json,
                                    std::string* detail = nullptr);

/// The view as compact JSON, as `panel.state` carries it.  It writes what it is
/// given: a view that `parse_panel_view` would refuse gives text that it would
/// refuse too.  What `parse_panel_view` read is written as text that reads
/// back as an equal view.
std::string to_json(const panel_view& view);

} // namespace vss::plugin
