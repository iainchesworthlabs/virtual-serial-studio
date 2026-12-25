//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/plugin/panel_view.hpp>

#include "api_codec.hpp"

#include <boost/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <set>
#include <utility>

namespace vss::plugin
{

namespace
{

using namespace detail;

/// The numbers that a control may hold exactly: every JSON reader agrees on
/// them.
constexpr double max_exact = 9007199254740991.0;

constexpr std::array activity_names{
    std::pair{"idle"sv, panel_activity::idle},
    std::pair{"recording"sv, panel_activity::recording},
    std::pair{"playing"sv, panel_activity::playing}};

constexpr std::array control_names{
    std::pair{"bool"sv, panel_control_type::boolean},
    std::pair{"int"sv, panel_control_type::integer},
    std::pair{"number"sv, panel_control_type::number},
    std::pair{"text"sv, panel_control_type::text},
    std::pair{"choice"sv, panel_control_type::choice},
    std::pair{"place"sv, panel_control_type::place},
    std::pair{"places"sv, panel_control_type::places},
    std::pair{"path"sv, panel_control_type::path}};

constexpr std::array role_names{
    std::pair{"primary"sv, panel_action_role::primary},
    std::pair{"quiet"sv, panel_action_role::quiet},
    std::pair{"danger"sv, panel_action_role::danger}};

constexpr std::array ask_names{std::pair{"text"sv, panel_ask_type::text},
                               std::pair{"path"sv, panel_ask_type::path}};

constexpr std::array kinds_names{std::pair{"any"sv, panel_place_kind::any},
                                 std::pair{"port"sv, panel_place_kind::port},
                                 std::pair{"link"sv, panel_place_kind::link}};

constexpr std::array path_kind_names{std::pair{"file"sv, path_kind::file},
                                     std::pair{"directory"sv,
                                               path_kind::directory}};

constexpr std::array path_access_names{std::pair{"read"sv, path_access::read},
                                       std::pair{"write"sv, path_access::write}};

// -- the reader --------------------------------------------------------------

/// One object of the view.  Each member that is known is taken by name;
/// `finish` refuses what was not taken.
class members
{
public:
    members(reading& state, const json::value& value, std::string where)
        : state_(state), where_(std::move(where))
    {
        if (const json::object* const object =
                entry_object(state, value, where_))
            object_ = object;
    }

    bool ok() const noexcept { return object_ != nullptr && !state_.failed(); }
    const json::object& object() const { return *object_; }
    const std::string& where() const noexcept { return where_; }

    /// Marks `key` as known, whether or not it is there.
    void know(std::string_view key) { known_.push_back(key); }

    void finish()
    {
        if (object_ == nullptr || state_.failed())
            return;
        for (const auto& item : *object_)
        {
            const std::string_view key{item.key().data(), item.key().size()};
            if (std::ranges::find(known_, key) == known_.end())
            {
                state_.fail(where_,
                            "has the member " + quoted(key) +
                                ", which is not listed for it");
                return;
            }
        }
    }

private:
    reading& state_;
    std::string where_;
    const json::object* object_ = nullptr;
    std::vector<std::string_view> known_;
};

/// A text of 0 to `most` bytes.
std::string text_member(members& in, reading& state, std::string_view key,
                        std::size_t most)
{
    in.know(key);
    if (!in.ok())
        return {};
    return text_of(state, in.object(), in.where(), key, most, false);
}

/// A text of 1 to `most` bytes, or empty when the member is not there.
std::string some_text(members& in, reading& state, std::string_view key,
                      std::size_t most, bool required)
{
    in.know(key);
    if (!in.ok())
        return {};
    return text_of(state, in.object(), in.where(), key, most, required, true);
}

std::string token_member(members& in, reading& state, std::string_view key,
                         bool required)
{
    in.know(key);
    if (!in.ok())
        return {};
    return token_of(state, in.object(), in.where(), key, max_panel_id,
                    required);
}

bool bool_member(members& in, reading& state, std::string_view key,
                 bool fallback)
{
    in.know(key);
    if (!in.ok())
        return fallback;
    return bool_of(state, in.object(), in.where(), key, false)
        .value_or(fallback);
}

template <class Enum, std::size_t N>
std::optional<Enum>
choice_member(members& in, reading& state, std::string_view key,
              const std::array<std::pair<std::string_view, Enum>, N>& names,
              std::string_view what, bool required)
{
    in.know(key);
    if (!in.ok())
        return std::nullopt;
    return choice_of(state, in.object(), in.where(), key, names, what,
                     required);
}

/// A number of the JSON as a double, whole or not.  Nothing when it is not a
/// number, or when it is one that JSON cannot write.
std::optional<double> number_value(const json::value& value) noexcept
{
    double out = 0;
    if (value.is_double())
        out = value.get_double();
    else if (value.is_int64())
        out = static_cast<double>(value.get_int64());
    else if (value.is_uint64())
        out = static_cast<double>(value.get_uint64());
    else
        return std::nullopt;
    if (!std::isfinite(out))
        return std::nullopt;
    return out;
}

/// The member as a finite number that lies within +-`max_exact` when
/// `whole`, which it must then be.
std::optional<double> real_member(members& in, reading& state,
                                  std::string_view key, bool whole,
                                  bool required)
{
    in.know(key);
    if (!in.ok())
        return std::nullopt;
    const json::value* const value = in.object().if_contains(key);
    if (value == nullptr)
    {
        if (required)
            state.fail(member(in.where(), key), "is required");
        return std::nullopt;
    }
    const std::optional<double> number = number_value(*value);
    if (!number)
    {
        state.fail(member(in.where(), key), "must be a finite number");
        return std::nullopt;
    }
    if (whole)
    {
        if (!(value->is_int64() || value->is_uint64()) ||
            std::fabs(*number) > max_exact)
        {
            state.fail(member(in.where(), key),
                       "must be a whole number within 2^53");
            return std::nullopt;
        }
    }
    return number;
}

/// The member as a list of at most `most` entries.
const json::array* list_member(members& in, reading& state,
                               std::string_view key, std::size_t most,
                               bool required)
{
    in.know(key);
    if (!in.ok())
        return nullptr;
    return list_of(state, in.object(), in.where(), key, most, required);
}

// -- items -------------------------------------------------------------------

/// The `id`, `label` and `group` that every item has.
template <class Item>
void read_item_head(members& in, reading& state, Item& out)
{
    out.id = token_member(in, state, "id", true);
    out.label = some_text(in, state, "label", max_panel_label, true);
    out.group = some_text(in, state, "group", max_panel_label, false);
}

void read_choice_options(members& in, reading& state, panel_control& out)
{
    const json::array* const list =
        list_member(in, state, "options", max_panel_options, true);
    if (list == nullptr)
        return;
    if (list->empty())
    {
        state.fail(member(in.where(), "options"), "must not be empty");
        return;
    }
    for (std::size_t i = 0; i < list->size() && !state.failed(); ++i)
    {
        members option(state, (*list)[i], entry(member(in.where(), "options"), i));
        panel_option read;
        read.value = some_text(option, state, "value", max_panel_row_id, true);
        read.label = some_text(option, state, "label", max_panel_label, true);
        option.finish();
        if (state.failed())
            return;
        if (std::ranges::any_of(out.options, [&](const panel_option& other)
                                { return other.value == read.value; }))
        {
            state.fail(member(option.where(), "value"), "is given twice");
            return;
        }
        out.options.push_back(std::move(read));
    }
}

/// The `value` of a control, as its type says.
void read_control_value(members& in, reading& state, panel_control& out)
{
    in.know("value");
    if (!in.ok())
        return;
    const std::string at = member(in.where(), "value");
    const json::value* const value = in.object().if_contains("value");
    if (value == nullptr)
    {
        state.fail(at, "is required");
        return;
    }
    switch (out.type)
    {
    case panel_control_type::boolean:
        if (!value->is_bool())
        {
            state.fail(at, "must be true or false");
            return;
        }
        out.value = value->get_bool();
        return;
    case panel_control_type::integer:
    {
        const auto number = real_member(in, state, "value", true, true);
        if (!number)
            return;
        out.value = static_cast<std::int64_t>(*number);
        return;
    }
    case panel_control_type::number:
    {
        const auto number = real_member(in, state, "value", false, true);
        if (number)
            out.value = *number;
        return;
    }
    case panel_control_type::text:
    case panel_control_type::choice:
    case panel_control_type::place:
    case panel_control_type::path:
    {
        std::size_t most = max_panel_text_value;
        if (out.type == panel_control_type::choice ||
            out.type == panel_control_type::place)
            most = max_panel_row_id;
        else if (out.type == panel_control_type::path)
            most = max_panel_path;
        else if (out.max_length)
            most = *out.max_length;
        out.value = text_of(state, in.object(), in.where(), "value", most, true);
        return;
    }
    case panel_control_type::places:
    {
        out.value = place_list_of(state, in.object(), in.where(), "value",
                                  max_panel_places, true, false);
        return;
    }
    }
}

/// What lies between a control's type and its value.
void check_control_value(reading& state, const members& in,
                         const panel_control& out)
{
    if (state.failed())
        return;
    const std::string at = member(in.where(), "value");
    if (out.type == panel_control_type::integer ||
        out.type == panel_control_type::number)
    {
        const double value =
            out.type == panel_control_type::integer
                ? static_cast<double>(std::get<std::int64_t>(out.value))
                : std::get<double>(out.value);
        if (out.min && value < *out.min)
            state.fail(at, "is below min");
        else if (out.max && value > *out.max)
            state.fail(at, "is above max");
    }
    else if (out.type == panel_control_type::choice)
    {
        const std::string& value = std::get<std::string>(out.value);
        if (!std::ranges::any_of(out.options, [&](const panel_option& option)
                                 { return option.value == value; }))
            state.fail(at, "is not the value of an option");
    }
}

panel_control read_control(reading& state, const json::value& value,
                           const std::string& where)
{
    panel_control out;
    members in(state, value, where);
    read_item_head(in, state, out);
    in.know("enabled");
    out.enabled = bool_member(in, state, "enabled", true);
    out.help = text_member(in, state, "help", max_panel_help);
    const auto type = choice_member(
        in, state, "type", control_names,
        "bool, int, number, text, choice, place, places or path", true);
    if (!type || state.failed())
    {
        in.know("value");
        return out;
    }
    out.type = *type;
    switch (out.type)
    {
    case panel_control_type::boolean:
        break;
    case panel_control_type::integer:
    case panel_control_type::number:
    {
        const bool whole = out.type == panel_control_type::integer;
        out.min = real_member(in, state, "min", whole, false);
        out.max = real_member(in, state, "max", whole, false);
        out.step = real_member(in, state, "step", whole, false);
        out.unit = text_member(in, state, "unit", max_panel_unit);
        if (!state.failed() && out.min && out.max && *out.min > *out.max)
            state.fail(member(where, "min"), "is above max");
        if (!state.failed() && out.step && *out.step <= 0)
            state.fail(member(where, "step"), "must be above 0");
        break;
    }
    case panel_control_type::text:
        in.know("max_length");
        if (in.ok())
        {
            if (const auto most = number_of(state, in.object(), where,
                                            "max_length", 1,
                                            max_panel_text_value, false))
                out.max_length = static_cast<std::uint32_t>(*most);
        }
        break;
    case panel_control_type::choice:
        read_choice_options(in, state, out);
        break;
    case panel_control_type::place:
    case panel_control_type::places:
        out.kinds = choice_member(in, state, "kinds", kinds_names,
                                  "port, link or any", false)
                        .value_or(panel_place_kind::any);
        break;
    case panel_control_type::path:
        out.kind = choice_member(in, state, "kind", path_kind_names,
                                 "file or directory", false)
                       .value_or(path_kind::file);
        out.access = choice_member(in, state, "access", path_access_names,
                                   "read or write", false)
                         .value_or(path_access::read);
        break;
    }
    read_control_value(in, state, out);
    in.finish();
    check_control_value(state, in, out);
    return out;
}

panel_list read_list(reading& state, const json::value& value,
                     const std::string& where)
{
    panel_list out;
    members in(state, value, where);
    read_item_head(in, state, out);
    if (const json::array* const columns =
            list_member(in, state, "columns", max_panel_columns, true))
    {
        if (columns->empty())
            state.fail(member(where, "columns"), "must not be empty");
        for (std::size_t i = 0; i < columns->size() && !state.failed(); ++i)
        {
            members one(state, (*columns)[i],
                        entry(member(where, "columns"), i));
            panel_column column;
            column.id = token_member(one, state, "id", true);
            column.label =
                some_text(one, state, "label", max_panel_label, true);
            column.number = bool_member(one, state, "number", false);
            one.finish();
            if (state.failed())
                break;
            if (std::ranges::any_of(out.columns, [&](const panel_column& other)
                                    { return other.id == column.id; }))
            {
                state.fail(member(one.where(), "id"), "is given twice");
                break;
            }
            out.columns.push_back(std::move(column));
        }
    }
    if (const json::array* const rows =
            list_member(in, state, "rows", max_panel_rows, true))
    {
        out.rows.reserve(rows->size());
        for (std::size_t i = 0; i < rows->size() && !state.failed(); ++i)
        {
            members one(state, (*rows)[i], entry(member(where, "rows"), i));
            panel_row row;
            row.id = some_text(one, state, "id", max_panel_row_id, true);
            one.know("cells");
            if (one.ok())
            {
                if (const json::array* const cells = list_of(
                        state, one.object(), one.where(), "cells",
                        max_panel_columns, true))
                {
                    if (cells->size() != out.columns.size())
                        state.fail(member(one.where(), "cells"),
                                   "must have one text for each column");
                    for (std::size_t c = 0;
                         c < cells->size() && !state.failed(); ++c)
                    {
                        const json::value& cell = (*cells)[c];
                        const std::string at =
                            entry(member(one.where(), "cells"), c);
                        if (!cell.is_string())
                        {
                            state.fail(at, "must be a string");
                            break;
                        }
                        const std::string_view text = view_of(cell.get_string());
                        if (text.size() > max_panel_cell || !clean_text(text))
                        {
                            state.fail(at, "must be plain text of at most " +
                                               std::to_string(max_panel_cell) +
                                               " bytes");
                            break;
                        }
                        row.cells.emplace_back(text);
                    }
                }
            }
            row.attention = bool_member(one, state, "attention", false);
            one.finish();
            if (state.failed())
                break;
            if (std::ranges::any_of(out.rows, [&](const panel_row& other)
                                    { return other.id == row.id; }))
            {
                state.fail(member(one.where(), "id"), "is given twice");
                break;
            }
            out.rows.push_back(std::move(row));
        }
    }
    out.selected = some_text(in, state, "selected", max_panel_row_id, false);
    out.empty = text_member(in, state, "empty", max_panel_sentence);
    in.finish();
    if (!state.failed() && !out.selected.empty() &&
        std::ranges::none_of(out.rows, [&](const panel_row& row)
                             { return row.id == out.selected; }))
        state.fail(member(where, "selected"), "is not the id of a row");
    return out;
}

/// The text of a note: plain text that may hold line feeds and tabs.
std::string note_text(members& in, reading& state)
{
    in.know("text");
    if (!in.ok())
        return {};
    const std::string at = member(in.where(), "text");
    const json::value* const value = in.object().if_contains("text");
    if (value == nullptr)
    {
        state.fail(at, "is required");
        return {};
    }
    if (!value->is_string())
    {
        state.fail(at, "must be a string");
        return {};
    }
    const std::string_view text = view_of(value->get_string());
    if (text.size() > max_panel_note_text)
    {
        state.fail(at, "is longer than " + std::to_string(max_panel_note_text) +
                           " bytes");
        return {};
    }
    // A line feed and a tab are allowed.  Every other control character is
    // refused, as in any other text, so they are set aside before the check.
    std::string rest(text);
    std::ranges::replace(rest, '\n', ' ');
    std::ranges::replace(rest, '\t', ' ');
    if (!clean_text(rest))
    {
        state.fail(at, "must be plain text, with no control character or "
                       "direction mark");
        return {};
    }
    return std::string(text);
}

panel_note read_note(reading& state, const json::value& value,
                     const std::string& where)
{
    panel_note out;
    members in(state, value, where);
    read_item_head(in, state, out);
    out.text = note_text(in, state);
    out.mono = bool_member(in, state, "mono", false);
    out.finding = bool_member(in, state, "finding", false);
    in.finish();
    return out;
}

panel_ask read_ask(reading& state, const json::value& value,
                   const std::string& where)
{
    panel_ask out;
    members in(state, value, where);
    const auto type =
        choice_member(in, state, "type", ask_names, "text or path", true);
    if (type)
        out.type = *type;
    out.label = some_text(in, state, "label", max_panel_label, true);
    out.value = text_member(in, state, "value",
                            out.type == panel_ask_type::path
                                ? max_panel_path
                                : max_panel_text_value);
    if (out.type == panel_ask_type::path)
    {
        out.kind = choice_member(in, state, "kind", path_kind_names,
                                 "file or directory", false)
                       .value_or(path_kind::file);
        out.access = choice_member(in, state, "access", path_access_names,
                                   "read or write", false)
                         .value_or(path_access::read);
    }
    in.finish();
    return out;
}

panel_action read_action(reading& state, const json::value& value,
                         const std::string& where)
{
    panel_action out;
    members in(state, value, where);
    read_item_head(in, state, out);
    out.role = choice_member(in, state, "role", role_names,
                             "primary, quiet or danger", false)
                   .value_or(panel_action_role::standard);
    out.enabled = bool_member(in, state, "enabled", true);
    out.row_list = token_member(in, state, "row", false);
    out.confirm = text_member(in, state, "confirm", max_panel_sentence);
    in.know("ask");
    if (in.ok() && in.object().if_contains("ask") != nullptr)
        out.ask = read_ask(state, *in.object().if_contains("ask"),
                           member(where, "ask"));
    in.finish();
    return out;
}

/// Reads the list `key` of `in` with `read`, and keeps the ids that it uses.
template <class Item, class Read>
void read_items(members& in, reading& state, std::string_view key,
                std::size_t most, std::set<std::string, std::less<>>& ids,
                std::vector<Item>& out, Read read)
{
    const json::array* const list = list_member(in, state, key, most, false);
    if (list == nullptr)
        return;
    out.reserve(list->size());
    for (std::size_t i = 0; i < list->size() && !state.failed(); ++i)
    {
        const std::string at = entry(member(in.where(), key), i);
        Item item = read(state, (*list)[i], at);
        if (state.failed())
            return;
        if (!ids.insert(item.id).second)
        {
            state.fail(member(at, "id"), "is used by another item");
            return;
        }
        out.push_back(std::move(item));
    }
}

panel_view read_view(reading& state, const json::value& root)
{
    panel_view out;
    members in(state, root, {});
    out.status = text_member(in, state, "status", max_panel_status);
    out.badge = text_member(in, state, "badge", max_panel_badge);
    out.activity = choice_member(in, state, "activity", activity_names,
                                 "idle, recording or playing", false)
                       .value_or(panel_activity::idle);
    in.know("progress");
    if (in.ok() && in.object().if_contains("progress") != nullptr)
    {
        const auto progress = real_member(in, state, "progress", false, false);
        if (progress && (*progress < 0 || *progress > 1))
            state.fail("progress", "must be a number from 0 to 1");
        out.progress = progress;
    }
    std::set<std::string, std::less<>> ids;
    read_items(in, state, "controls", max_panel_controls, ids, out.controls,
               read_control);
    read_items(in, state, "lists", max_panel_lists, ids, out.lists, read_list);
    read_items(in, state, "notes", max_panel_notes, ids, out.notes, read_note);
    read_items(in, state, "actions", max_panel_actions, ids, out.actions,
               read_action);
    in.finish();
    if (state.failed())
        return out;
    for (std::size_t i = 0; i < out.actions.size(); ++i)
    {
        const panel_action& action = out.actions[i];
        if (!action.row_list.empty() &&
            std::ranges::none_of(out.lists, [&](const panel_list& list)
                                 { return list.id == action.row_list; }))
        {
            state.fail(member(entry("actions", i), "row"),
                       "is not the id of a list of this view");
            break;
        }
    }
    return out;
}

// -- writing -----------------------------------------------------------------

json::string as_text(std::string_view value)
{
    return text_value(value);
}

void put_head(json::object& out, const std::string& id,
              const std::string& label, const std::string& group)
{
    out.emplace("id", as_text(id));
    out.emplace("label", as_text(label));
    if (!group.empty())
        out.emplace("group", as_text(group));
}

json::value control_json(const panel_control& control)
{
    json::object out;
    put_head(out, control.id, control.label, control.group);
    out.emplace("type", as_text(name_of(control_names, control.type)));
    if (!control.enabled)
        out.emplace("enabled", false);
    if (!control.help.empty())
        out.emplace("help", as_text(control.help));
    switch (control.type)
    {
    case panel_control_type::boolean:
        if (const bool* const value = std::get_if<bool>(&control.value))
            out.emplace("value", *value);
        break;
    case panel_control_type::integer:
    case panel_control_type::number:
    {
        const auto put = [&](std::string_view key,
                             const std::optional<double>& number)
        {
            if (!number)
                return;
            if (control.type == panel_control_type::integer)
                out.emplace(key, static_cast<std::int64_t>(*number));
            else
                out.emplace(key, *number);
        };
        put("min", control.min);
        put("max", control.max);
        put("step", control.step);
        if (!control.unit.empty())
            out.emplace("unit", as_text(control.unit));
        if (const auto* const whole = std::get_if<std::int64_t>(&control.value))
            out.emplace("value", *whole);
        else if (const auto* const real = std::get_if<double>(&control.value))
            out.emplace("value", *real);
        break;
    }
    case panel_control_type::text:
        if (control.max_length)
            out.emplace("max_length", *control.max_length);
        if (const auto* const value = std::get_if<std::string>(&control.value))
            out.emplace("value", as_text(*value));
        break;
    case panel_control_type::choice:
    {
        json::array options;
        for (const panel_option& option : control.options)
        {
            json::object one;
            one.emplace("value", as_text(option.value));
            one.emplace("label", as_text(option.label));
            options.emplace_back(std::move(one));
        }
        out.emplace("options", std::move(options));
        if (const auto* const value = std::get_if<std::string>(&control.value))
            out.emplace("value", as_text(*value));
        break;
    }
    case panel_control_type::place:
    case panel_control_type::places:
        if (control.kinds != panel_place_kind::any)
            out.emplace("kinds", as_text(name_of(kinds_names, control.kinds)));
        if (const auto* const value = std::get_if<std::string>(&control.value))
            out.emplace("value", as_text(*value));
        else if (const auto* const names =
                     std::get_if<std::vector<std::string>>(&control.value))
        {
            json::array list;
            for (const std::string& name : *names)
                list.emplace_back(as_text(name));
            out.emplace("value", std::move(list));
        }
        break;
    case panel_control_type::path:
        if (control.kind != path_kind::file)
            out.emplace("kind", as_text(name_of(path_kind_names, control.kind)));
        if (control.access != path_access::read)
            out.emplace("access",
                        as_text(name_of(path_access_names, control.access)));
        if (const auto* const value = std::get_if<std::string>(&control.value))
            out.emplace("value", as_text(*value));
        break;
    }
    return out;
}

json::value list_json(const panel_list& list)
{
    json::object out;
    put_head(out, list.id, list.label, list.group);
    json::array columns;
    for (const panel_column& column : list.columns)
    {
        json::object one;
        one.emplace("id", as_text(column.id));
        one.emplace("label", as_text(column.label));
        if (column.number)
            one.emplace("number", true);
        columns.emplace_back(std::move(one));
    }
    out.emplace("columns", std::move(columns));
    json::array rows;
    for (const panel_row& row : list.rows)
    {
        json::object one;
        one.emplace("id", as_text(row.id));
        json::array cells;
        for (const std::string& cell : row.cells)
            cells.emplace_back(as_text(cell));
        one.emplace("cells", std::move(cells));
        if (row.attention)
            one.emplace("attention", true);
        rows.emplace_back(std::move(one));
    }
    out.emplace("rows", std::move(rows));
    if (!list.selected.empty())
        out.emplace("selected", as_text(list.selected));
    if (!list.empty.empty())
        out.emplace("empty", as_text(list.empty));
    return out;
}

json::value note_json(const panel_note& note)
{
    json::object out;
    put_head(out, note.id, note.label, note.group);
    out.emplace("text", as_text(note.text));
    if (note.mono)
        out.emplace("mono", true);
    if (note.finding)
        out.emplace("finding", true);
    return out;
}

json::value action_json(const panel_action& action)
{
    json::object out;
    put_head(out, action.id, action.label, action.group);
    if (action.role != panel_action_role::standard)
        out.emplace("role", as_text(to_string(action.role)));
    if (!action.enabled)
        out.emplace("enabled", false);
    if (!action.row_list.empty())
        out.emplace("row", as_text(action.row_list));
    if (!action.confirm.empty())
        out.emplace("confirm", as_text(action.confirm));
    if (action.ask)
    {
        json::object ask;
        ask.emplace("type", as_text(to_string(action.ask->type)));
        ask.emplace("label", as_text(action.ask->label));
        if (!action.ask->value.empty())
            ask.emplace("value", as_text(action.ask->value));
        if (action.ask->type == panel_ask_type::path)
        {
            if (action.ask->kind != path_kind::file)
                ask.emplace("kind",
                            as_text(name_of(path_kind_names, action.ask->kind)));
            if (action.ask->access != path_access::read)
                ask.emplace("access", as_text(name_of(path_access_names,
                                                   action.ask->access)));
        }
        out.emplace("ask", std::move(ask));
    }
    return out;
}

template <class Item, class Write>
void put_items(json::object& out, std::string_view key,
               const std::vector<Item>& items, Write write)
{
    if (items.empty())
        return;
    json::array list;
    for (const Item& item : items)
        list.emplace_back(write(item));
    out.emplace(key, std::move(list));
}

} // namespace

std::string_view to_string(panel_activity value) noexcept
{
    return name_of(activity_names, value);
}

std::string_view to_string(panel_control_type value) noexcept
{
    return name_of(control_names, value);
}

std::string_view to_string(panel_action_role value) noexcept
{
    if (value == panel_action_role::standard)
        return "standard";
    return name_of(role_names, value);
}

std::string_view to_string(panel_ask_type value) noexcept
{
    return name_of(ask_names, value);
}

result<panel_view> parse_panel_view(std::string_view json_text,
                                    std::string* detail)
{
    try
    {
        reading state;
        panel_view out;
        if (json_text.size() > max_panel_view_bytes)
        {
            state.fail("view", "is longer than " +
                                   std::to_string(max_panel_view_bytes) +
                                   " bytes");
        }
        else
        {
            std::string what;
            const std::optional<json::value> root =
                parse_strict(json_text, max_header_depth - 1, what,
                             /*exact_numbers=*/true);
            if (!root)
                state.fail("view", json_problem(what));
            else if (!root->is_object())
                state.fail("view", "must be a JSON object");
            else
                out = read_view(state, *root);
        }
        if (state.failed())
        {
            if (detail != nullptr)
                *detail = state.problem;
            return make_error_code(api_errc::bad_request);
        }
        if (detail != nullptr)
            detail->clear();
        return out;
    }
    catch (...)
    {
        // Only running out of memory gets here.  The view was not wrong.
        return make_error_code(errc::internal);
    }
}

std::string to_json(const panel_view& view)
{
    json::object out;
    if (!view.status.empty())
        out.emplace("status", as_text(view.status));
    if (!view.badge.empty())
        out.emplace("badge", as_text(view.badge));
    if (view.activity != panel_activity::idle)
        out.emplace("activity", as_text(to_string(view.activity)));
    if (view.progress)
        out.emplace("progress", *view.progress);
    put_items(out, "controls", view.controls, control_json);
    put_items(out, "lists", view.lists, list_json);
    put_items(out, "notes", view.notes, note_json);
    put_items(out, "actions", view.actions, action_json);
    return json::serialize(out);
}

} // namespace vss::plugin
