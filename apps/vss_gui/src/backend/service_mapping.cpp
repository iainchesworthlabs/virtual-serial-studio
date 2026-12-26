//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "backend/service_mapping.hpp"

#include "backend/canvas_edit.hpp"

#include "backend/plugin_mapping.hpp"

#include <vss/core/profile.hpp>
#include <vss/plugin/error.hpp>
#include <vss/plugin/hash.hpp>
#include <vss/plugin/licence.hpp>
#include <vss/plugin/lifecycle.hpp>
#include <vss/plugin/parameters.hpp>

#include <QCoreApplication>
#include <QDate>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cmath>
#include <optional>
#include <span>
#include <string_view>

namespace vss::gui
{
namespace
{

namespace plug = vss::plugin;
namespace host = vss::plugin::host;

QString from_std(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

QString path_text(const std::filesystem::path& path)
{
    const std::u8string text = path.generic_u8string();
    return QString::fromUtf8(reinterpret_cast<const char*>(text.data()),
                             static_cast<qsizetype>(text.size()));
}

QDate date_of(std::chrono::year_month_day day)
{
    if (!day.ok())
        return {};
    return QDate(static_cast<int>(day.year()),
                 static_cast<int>(unsigned(day.month())),
                 static_cast<int>(unsigned(day.day())));
}

plugin_trust gui_trust(const std::optional<plug::trust_level>& level)
{
    if (!level.has_value())
        return plugin_trust::unsigned_plugin;
    switch (*level)
    {
    case plug::trust_level::official:
        return plugin_trust::official;
    case plug::trust_level::third_party_signed:
        return plugin_trust::third_party;
    case plug::trust_level::signed_unknown_key:
        return plugin_trust::unknown_key;
    case plug::trust_level::unsigned_plugin:
        return plugin_trust::unsigned_plugin;
    }
    return plugin_trust::unsigned_plugin;
}

plugin_installed_for installed_for_scope(plug::plugin_scope scope)
{
    switch (scope)
    {
    case plug::plugin_scope::with_studio:
        return plugin_installed_for::with_studio;
    case plug::plugin_scope::for_everyone:
        return plugin_installed_for::everyone;
    case plug::plugin_scope::for_user:
        return plugin_installed_for::you_only;
    }
    return plugin_installed_for::you_only;
}

bool is_plugin_code(const vss::error_code& code, plug::plugin_errc wanted)
{
    return code.category() == plug::plugin_category() &&
           code.value() == static_cast<int>(wanted);
}

QString code_text(const vss::error_code& code)
{
    if (!code.failed())
        return {};
    if (code.category() == plug::plugin_category())
    {
        return from_std(std::string(
            plug::to_string(static_cast<plug::plugin_errc>(code.value()))));
    }
    return QString::fromStdString(code.message());
}

plugin_addition_kind addition_kind(plug::extension_kind kind)
{
    switch (kind)
    {
    case plug::extension_kind::fixture:
        return plugin_addition_kind::fixture;
    case plug::extension_kind::generator:
        return plugin_addition_kind::generator;
    case plug::extension_kind::modifier:
    case plug::extension_kind::decoder:
        return plugin_addition_kind::link_behaviour;
    case plug::extension_kind::adapter:
        return plugin_addition_kind::connection;
    }
    return plugin_addition_kind::fixture;
}

plugin_isolation isolation_of(plug::sandbox_level level)
{
    switch (level)
    {
    case plug::sandbox_level::full:
        return plugin_isolation::full;
    case plug::sandbox_level::partial:
        return plugin_isolation::partial;
    case plug::sandbox_level::none:
        return plugin_isolation::none;
    }
    return plugin_isolation::none;
}

QString permission_id(plug::permission value)
{
    return from_std(std::string(plug::to_string(value)));
}

/// Why Studio, or the plugin, refused an instance, in a sentence.
QString refusal_text(const vss::error_code& problem)
{
    if (is_plugin_code(problem, plug::plugin_errc::capability_missing))
        return QCoreApplication::translate("PluginsDialog",
                                           "The plugin does not offer this.");
    if (is_plugin_code(problem, plug::plugin_errc::too_many))
        return QCoreApplication::translate(
            "PluginsDialog", "The plugin allows no more of these.");
    if (is_plugin_code(problem, plug::plugin_errc::unresponsive))
        return QCoreApplication::translate("PluginsDialog",
                                           "The plugin did not answer.");
    return QCoreApplication::translate("PluginsDialog",
                                       "The plugin turned it down.");
}

bool contains(const std::vector<plug::permission>& list, plug::permission value)
{
    return std::find(list.begin(), list.end(), value) != list.end();
}

bool has_hash(const host::service_plugin& plugin)
{
    return plugin.hash != plug::plugin_hash{};
}

/// The number a declared value holds, as a double.
std::optional<double> number_of(const plug::parameter_value& value)
{
    if (const auto* whole = std::get_if<std::int64_t>(&value))
        return static_cast<double>(*whole);
    if (const auto* real = std::get_if<double>(&value))
        return *real;
    return std::nullopt;
}

/// The bytes of a `bytes` default as the field shows them: two hexadecimal
/// digits for each byte, with a space between bytes (`02 31 03`). The parsed
/// default holds the bytes themselves, so showing them as text put a NUL
/// character in the field for the default `00`.
QString hex_of_bytes(std::string_view bytes)
{
    constexpr std::string_view kHexDigits = "0123456789abcdef";
    QString text;
    text.reserve(static_cast<qsizetype>(bytes.size()) * 3);
    for (const char each : bytes)
    {
        const auto byte = static_cast<unsigned char>(each);
        if (!text.isEmpty())
            text += QLatin1Char(' ');
        text += QLatin1Char(kHexDigits[byte >> 4]);
        text += QLatin1Char(kHexDigits[byte & 0x0f]);
    }
    return text;
}

/// What a port, a link or a place setting may name.
plugin_place_kind place_kind_of_setting(plug::parameter_type type)
{
    switch (type)
    {
    case plug::parameter_type::port:
        return plugin_place_kind::port;
    case plug::parameter_type::link:
        return plugin_place_kind::link;
    default:
        return plugin_place_kind::any;
    }
}

/// Whether a setting names a port, a link or either, by its type.
bool names_places(const plug::parameter& setting)
{
    return setting.type == plug::parameter_type::port ||
           setting.type == plug::parameter_type::link ||
           setting.type == plug::parameter_type::place;
}

/// A setting as the form draws it, or nothing for a kind the form cannot draw
/// (a secret).
std::optional<plugin_setting_view>
setting_view_of(const plug::parameter& setting)
{
    plugin_setting_view view;
    view.id = from_std(setting.id);
    const std::string_view label = setting.label.best("");
    view.label = from_std(label.empty() ? setting.id : std::string(label));
    view.help = from_std(std::string(setting.help.best("")));
    view.unit = from_std(setting.unit);
    view.max_length =
        static_cast<int>(std::min<std::uint32_t>(setting.max_length, 1u << 20));
    switch (setting.type)
    {
    case plug::parameter_type::boolean:
        view.type = plugin_setting_type::boolean;
        if (const auto* on = std::get_if<bool>(&setting.default_value))
            view.default_bool = *on;
        break;
    case plug::parameter_type::integer:
    case plug::parameter_type::number:
        view.type = setting.type == plug::parameter_type::integer
                        ? plugin_setting_type::integer
                        : plugin_setting_type::number;
        view.default_number = number_of(setting.default_value).value_or(0);
        if (const auto low = number_of(setting.min))
        {
            view.has_minimum = true;
            view.minimum = *low;
        }
        if (const auto high = number_of(setting.max))
        {
            view.has_maximum = true;
            view.maximum = *high;
        }
        if (const auto by = number_of(setting.step); by && *by > 0)
            view.step = *by;
        break;
    case plug::parameter_type::choice:
        view.type = plugin_setting_type::choice;
        for (const plug::parameter_choice& option : setting.choices)
        {
            plugin_setting_choice choice;
            choice.value = from_std(option.value);
            const std::string_view words = option.label.best("");
            choice.label =
                from_std(words.empty() ? option.value : std::string(words));
            view.choices.push_back(std::move(choice));
        }
        if (const auto* text = std::get_if<std::string>(&setting.default_value))
            view.default_text = from_std(*text);
        break;
    case plug::parameter_type::string:
        view.type = plugin_setting_type::text;
        if (const auto* text = std::get_if<std::string>(&setting.default_value))
            view.default_text = from_std(*text);
        break;
    case plug::parameter_type::bytes:
        view.type = plugin_setting_type::bytes;
        if (const auto* text = std::get_if<std::string>(&setting.default_value))
            view.default_text = hex_of_bytes(*text);
        break;
    case plug::parameter_type::port:
    case plug::parameter_type::link:
    case plug::parameter_type::place:
        // A setting the manifest declares `multiple` names several ports or
        // links, and is drawn as a list to tick. Its value leaves the form as
        // a list of the names.
        view.type = setting.multiple ? plugin_setting_type::places
                                     : plugin_setting_type::place;
        view.max_items = static_cast<int>(setting.max_items);
        view.place_kind = place_kind_of_setting(setting.type);
        break;
    case plug::parameter_type::path:
        view.type = plugin_setting_type::path;
        view.path_kind = setting.kind == plug::path_kind::directory
                             ? plugin_path_kind::directory
                             : plugin_path_kind::file;
        view.path_access = setting.access == plug::path_access::write
                               ? plugin_path_access::write
                               : plugin_path_access::read;
        break;
    case plug::parameter_type::duration:
    {
        // The manifest's nanoseconds, shown in milliseconds to three places.
        constexpr double kPerMillisecond = 1.0e6;
        view.type = plugin_setting_type::duration;
        view.default_number =
            number_of(setting.default_value).value_or(0) / kPerMillisecond;
        view.has_minimum = true;
        view.minimum = number_of(setting.min).value_or(0) / kPerMillisecond;
        if (const auto high = number_of(setting.max))
        {
            view.has_maximum = true;
            view.maximum = *high / kPerMillisecond;
        }
        break;
    }
    case plug::parameter_type::secret:
        return std::nullopt;
    }
    return view;
}

/// A setting that has no default and may be left out, as the sheet of a
/// fixture type or "Decode as..." draws it, or nothing when the form cannot
/// draw it that way. The form can leave a file or folder, text, bytes, a port,
/// a link or a place empty, and then sends no value for it. A check box, a
/// number, a duration or a choice always holds a value, so drawn here it would
/// send one the person never chose, and a secret is not drawn at all.
std::optional<plugin_setting_view>
optional_setting_view_of(const plug::parameter& setting)
{
    switch (setting.type)
    {
    case plug::parameter_type::path:
    case plug::parameter_type::string:
    case plug::parameter_type::bytes:
    case plug::parameter_type::port:
    case plug::parameter_type::link:
    case plug::parameter_type::place:
        break;
    case plug::parameter_type::boolean:
    case plug::parameter_type::integer:
    case plug::parameter_type::number:
    case plug::parameter_type::choice:
    case plug::parameter_type::duration:
    case plug::parameter_type::secret:
        return std::nullopt;
    }
    std::optional<plugin_setting_view> shown = setting_view_of(setting);
    if (shown)
        shown->optional = true;
    return shown;
}

namespace
{

plugin_place_kind place_kind_of(plug::panel_place_kind kind)
{
    switch (kind)
    {
    case plug::panel_place_kind::port:
        return plugin_place_kind::port;
    case plug::panel_place_kind::link:
        return plugin_place_kind::link;
    case plug::panel_place_kind::any:
        break;
    }
    return plugin_place_kind::any;
}

plugin_path_kind path_kind_of(plug::path_kind kind)
{
    return kind == plug::path_kind::directory ? plugin_path_kind::directory
                                              : plugin_path_kind::file;
}

plugin_path_access path_access_of(plug::path_access access)
{
    return access == plug::path_access::write ? plugin_path_access::write
                                              : plugin_path_access::read;
}

QStringList list_of(const std::vector<std::string>& values)
{
    QStringList out;
    for (const std::string& each : values)
        out << from_std(each);
    return out;
}

// The helpers below turn one part of a panel view into the GUI type, so
// that `panel_view_of` reads as a list of the four kinds of part.

plugin_panel_activity activity_of(plug::panel_activity activity)
{
    switch (activity)
    {
    case plug::panel_activity::idle:
        return plugin_panel_activity::idle;
    case plug::panel_activity::recording:
        return plugin_panel_activity::recording;
    case plug::panel_activity::playing:
        return plugin_panel_activity::playing;
    }
    return plugin_panel_activity::idle;
}

// The type of a control decides which member of the value the GUI keeps:
// a switch keeps `on`, a number keeps `number`, a list of places keeps
// `list`, and text, a choice, a place and a path keep their text below.
void set_control_type(plugin_panel_control& made,
                      const plug::panel_control& each)
{
    switch (each.type)
    {
    case plug::panel_control_type::boolean:
        made.type = plugin_setting_type::boolean;
        if (const auto* value = std::get_if<bool>(&each.value))
            made.on = *value;
        break;
    case plug::panel_control_type::integer:
        made.type = plugin_setting_type::integer;
        if (const auto* value = std::get_if<std::int64_t>(&each.value))
            made.number = static_cast<double>(*value);
        break;
    case plug::panel_control_type::number:
        made.type = plugin_setting_type::number;
        if (const auto* value = std::get_if<double>(&each.value))
            made.number = *value;
        break;
    case plug::panel_control_type::text:
        made.type = plugin_setting_type::text;
        break;
    case plug::panel_control_type::choice:
        made.type = plugin_setting_type::choice;
        break;
    case plug::panel_control_type::place:
        made.type = plugin_setting_type::place;
        break;
    case plug::panel_control_type::places:
        made.type = plugin_setting_type::places;
        if (const auto* value =
                std::get_if<std::vector<std::string>>(&each.value))
            made.list = list_of(*value);
        break;
    case plug::panel_control_type::path:
        made.type = plugin_setting_type::path;
        break;
    }
}

plugin_panel_control control_of(const plug::panel_control& each)
{
    plugin_panel_control made;
    made.id = from_std(each.id);
    made.label = from_std(each.label);
    made.group = from_std(each.group);
    made.help = from_std(each.help);
    made.unit = from_std(each.unit);
    made.enabled = each.enabled;
    set_control_type(made, each);
    if (const auto* value = std::get_if<std::string>(&each.value))
        made.text = from_std(*value);
    if (each.min.has_value())
    {
        made.has_minimum = true;
        made.minimum = *each.min;
    }
    if (each.max.has_value())
    {
        made.has_maximum = true;
        made.maximum = *each.max;
    }
    if (each.step.has_value() && *each.step > 0)
        made.step = *each.step;
    // A text limit above one mebibyte is cut to it, so a plugin cannot make
    // the editor promise more than it can hold.
    if (each.max_length.has_value())
        made.max_length = static_cast<int>(
            std::min<std::uint32_t>(*each.max_length, 1u << 20));
    for (const plug::panel_option& option : each.options)
        made.options.push_back(
            {from_std(option.value), from_std(option.label)});
    made.place_kind = place_kind_of(each.kinds);
    made.path_kind = path_kind_of(each.kind);
    made.path_access = path_access_of(each.access);
    return made;
}

plugin_panel_list panel_list_of(const plug::panel_list& each)
{
    plugin_panel_list made;
    made.id = from_std(each.id);
    made.label = from_std(each.label);
    made.group = from_std(each.group);
    made.selected = from_std(each.selected);
    made.empty_text = from_std(each.empty);
    for (const plug::panel_column& column : each.columns)
        made.columns.push_back(
            {from_std(column.id), from_std(column.label), column.number});
    for (const plug::panel_row& row : each.rows)
        made.rows.push_back(
            {from_std(row.id), list_of(row.cells), row.attention});
    return made;
}

plugin_panel_note note_of(const plug::panel_note& each)
{
    plugin_panel_note made;
    made.id = from_std(each.id);
    made.label = from_std(each.label);
    made.group = from_std(each.group);
    made.text = from_std(each.text);
    made.mono = each.mono;
    made.finding = each.finding;
    return made;
}

plugin_action_role action_role_of(plug::panel_action_role role)
{
    switch (role)
    {
    case plug::panel_action_role::standard:
        return plugin_action_role::normal;
    case plug::panel_action_role::primary:
        return plugin_action_role::primary;
    case plug::panel_action_role::quiet:
        return plugin_action_role::quiet;
    case plug::panel_action_role::danger:
        return plugin_action_role::danger;
    }
    return plugin_action_role::normal;
}

plugin_panel_action action_of(const plug::panel_action& each)
{
    plugin_panel_action made;
    made.id = from_std(each.id);
    made.label = from_std(each.label);
    made.group = from_std(each.group);
    made.enabled = each.enabled;
    made.row_list = from_std(each.row_list);
    made.confirm = from_std(each.confirm);
    made.role = action_role_of(each.role);
    // An action may ask for one value first, a path or some text.
    if (each.ask.has_value())
    {
        made.has_ask = true;
        made.ask.type = each.ask->type == plug::panel_ask_type::path
                            ? plugin_setting_type::path
                            : plugin_setting_type::text;
        made.ask.label = from_std(each.ask->label);
        made.ask.value = from_std(each.ask->value);
        made.ask.path_kind = path_kind_of(each.ask->kind);
        made.ask.path_access = path_access_of(each.ask->access);
    }
    return made;
}

} // namespace

plugin_panel_view panel_view_of(const plug::panel_view& view)
{
    plugin_panel_view out;
    out.status = from_std(view.status);
    out.badge = from_std(view.badge);
    out.activity = activity_of(view.activity);
    if (view.progress.has_value())
    {
        out.has_progress = true;
        out.progress = *view.progress;
    }
    // The four kinds of part keep the order the plugin gave them.
    for (const plug::panel_control& each : view.controls)
        out.controls.push_back(control_of(each));
    for (const plug::panel_list& each : view.lists)
        out.lists.push_back(panel_list_of(each));
    for (const plug::panel_note& each : view.notes)
        out.notes.push_back(note_of(each));
    for (const plug::panel_action& each : view.actions)
        out.actions.push_back(action_of(each));
    return out;
}

/// What the plugin is for: what its manifest says, or else what it adds.
plugin_theme theme_of(const plug::manifest& declared)
{
    switch (declared.theme)
    {
    case plug::plugin_theme::decode:
        return plugin_theme::decode;
    case plug::plugin_theme::analyse:
        return plugin_theme::analyse;
    case plug::plugin_theme::record:
        return plugin_theme::record;
    case plug::plugin_theme::simulate:
        return plugin_theme::simulate;
    case plug::plugin_theme::remote:
        return plugin_theme::remote;
    case plug::plugin_theme::none:
        break;
    }
    const auto adds = [&declared](plug::extension_kind kind)
    {
        return std::any_of(declared.extension_points.begin(),
                           declared.extension_points.end(),
                           [kind](const plug::extension_point& each)
                           { return each.kind == kind; });
    };
    if (adds(plug::extension_kind::decoder))
        return plugin_theme::decode;
    if (adds(plug::extension_kind::fixture) ||
        adds(plug::extension_kind::generator))
        return plugin_theme::simulate;
    return plugin_theme::other;
}

void fill_from_manifest(plugin_view& view, const plug::manifest& declared)
{
    view.theme = theme_of(declared);
    for (const plug::panel_spec& each : declared.panels)
    {
        plugin_panel_decl panel;
        panel.id = from_std(each.id);
        const std::string_view title = each.title.best("");
        panel.title = from_std(title.empty() ? each.id : std::string(title));
        panel.description = from_std(std::string(each.description.best("")));
        for (const plug::panel_place_action& entry : each.place_actions)
        {
            plugin_place_action action;
            action.id = from_std(entry.id);
            const std::string_view words = entry.label.best("");
            action.label =
                from_std(words.empty() ? entry.id : std::string(words));
            action.kinds = place_kind_of(entry.kinds);
            panel.place_actions.push_back(std::move(action));
        }
        view.panels.push_back(std::move(panel));
    }
    view.description = from_std(declared.description);
    view.summary = from_std(declared.summary);
    if (declared.not_after.has_value())
        view.expires = date_of(*declared.not_after);
    bool in_line = false;
    bool beside = false;
    for (const plug::extension_point& point : declared.extension_points)
    {
        plugin_addition addition;
        addition.kind = addition_kind(point.kind);
        const std::string_view best = point.name.best("");
        addition.type_name =
            from_std(best.empty() ? point.id : std::string(best));
        addition.type_id = from_std(point.id);
        addition.max_instances = static_cast<int>(point.max_instances);
        addition.decoder = point.kind == plug::extension_kind::decoder;
        addition.panel_id = from_std(point.panel);
        // A setting with no default must be given. Studio asks for it in a
        // small dialog: a line of text for text, a port, a link, a duration
        // or bytes, a check box, a number or a choice for those types, and a
        // file or folder picker for a path. A secret cannot be asked for yet,
        // so a point with one cannot be started from the page.
        for (const plug::parameter& setting : point.parameters)
        {
            if (!std::holds_alternative<std::monostate>(setting.default_value))
            {
                // A setting with a default is not asked for, but the sheet
                // of a fixture type and "Decode as..." let the person
                // change it.
                if (auto shown = setting_view_of(setting))
                    addition.options.push_back(std::move(*shown));
                continue;
            }
            // A setting that may be left out is not asked for, and is not a
            // reason the point cannot be started. The sheet of a fixture type
            // and "Decode as..." offer it as an optional field, so that the
            // person can give it (the scenario file of the Advanced fixture
            // or the trigger rules file of a decoder). It is offered for no
            // other kind of point: a modifier, a generator and an adapter
            // have no form that draws their settings.
            if (!setting.required)
            {
                if (point.kind == plug::extension_kind::fixture ||
                    point.kind == plug::extension_kind::decoder)
                {
                    if (auto shown = optional_setting_view_of(setting))
                        addition.options.push_back(std::move(*shown));
                }
                continue;
            }
            const bool text = setting.type == plug::parameter_type::string ||
                              names_places(setting) ||
                              setting.type == plug::parameter_type::duration ||
                              setting.type == plug::parameter_type::bytes;
            const bool typed = setting.type == plug::parameter_type::boolean ||
                               setting.type == plug::parameter_type::integer ||
                               setting.type == plug::parameter_type::number ||
                               setting.type == plug::parameter_type::choice ||
                               setting.type == plug::parameter_type::path;
            if (!text && !typed)
            {
                addition.needs_settings = true;
                continue;
            }
            plugin_parameter_ask ask;
            ask.id = from_std(setting.id);
            const std::string_view label = setting.label.best("");
            ask.label =
                from_std(label.empty() ? setting.id : std::string(label));
            ask.help = from_std(std::string(setting.help.best("")));
            // A port, a link or a place names one. A text setting called
            // `port` or `place` is read the same way: plugins that were made
            // before the types of settings had a `place` declared it so.
            const bool multiple = names_places(setting) && setting.multiple;
            ask.place_name = names_places(setting) ||
                             (setting.type == plug::parameter_type::string &&
                              (setting.id == "port" || setting.id == "place"));
            ask.multiple = multiple;
            if (typed || multiple)
            {
                if (auto drawn = setting_view_of(setting))
                {
                    ask.typed = std::move(*drawn);
                    ask.has_typed = true;
                }
            }
            addition.asks.push_back(std::move(ask));
        }
        addition.description =
            from_std(std::string(point.description.best("")));
        addition.summary = from_std(std::string(point.summary.best("")));
        view.adds.push_back(addition);
        if (point.timing.type == plug::timing_class::in_line)
        {
            in_line = true;
            view.budget_us = std::max<int>(
                view.budget_us, static_cast<int>(point.timing.budget_us));
        }
        else if (point.timing.type == plug::timing_class::async)
        {
            beside = true;
        }
    }
    for (const plug::bundle_section& section : declared.bundle_sections)
    {
        plugin_bundle_section_view added;
        added.id = from_std(section.id);
        const std::string_view title = section.title.best("");
        added.title = from_std(title.empty() ? section.id : std::string(title));
        added.sensitive = section.sensitive;
        for (const plug::parameter& setting : section.parameters)
        {
            if (auto shown = setting_view_of(setting))
                added.settings.push_back(std::move(*shown));
        }
        view.bundle_sections.push_back(std::move(added));
    }
    view.timing =
        in_line ? plugin_timing::in_path
                : (beside ? plugin_timing::beside : plugin_timing::by_studio);
    QStringList runtimes;
    for (const std::string& runtime : declared.needs.runtime)
        runtimes << from_std(runtime);
    view.runtime_name = runtimes.join(QStringLiteral(", "));
}

/// The reason the licence does not cover the plugin, in the licence library's
/// own terms.
vss::license::reason licence_reason_for(const host::service_plugin& plugin,
                                        const vss::license::status& licence)
{
    vss::license::entitlement said =
        vss::license::check(licence, plug::plugin_feature(plugin.id));
    if (!said.granted)
    {
        said = vss::license::check(licence, plug::all_official_plugins_feature);
    }
    return said.reason;
}

/// The name of the limit a plugin went over, from the host's line, when it
/// has one in parentheses: "... (frames per second)".
QString limit_from(const std::string& detail)
{
    const auto open = detail.find('(');
    const auto close = detail.find(')', open == std::string::npos ? 0 : open);
    if (open == std::string::npos || close == std::string::npos ||
        close <= open + 1)
        return {};
    return from_std(detail.substr(open + 1, close - open - 1));
}

} // namespace

plugin_panel_view map_panel_view(const plug::panel_view& view)
{
    return panel_view_of(view);
}

void fill_view_from_manifest(plugin_view& view, const plug::manifest& declared)
{
    view.id = from_std(declared.id);
    view.name = from_std(declared.name);
    view.version = from_std(plug::to_string(declared.version));
    view.author = from_std(declared.author.name);
    fill_from_manifest(view, declared);
    for (const plug::permission_request& request : declared.permissions)
    {
        plugin_permission_view permission;
        permission.id = permission_id(request.name);
        permission.required = request.required;
        permission.reason = from_std(request.reason);
        for (const std::string& scope : request.scope)
            permission.scope << from_std(scope);
        view.permissions.push_back(permission);
    }
}

std::vector<std::string> reserved_bundle_sections(std::string_view plugin_id,
                                                  bool official)
{
    if (!official)
        return {};
    if (plugin_id == "com.virtualserialstudio.diagnostics")
        return {"traffic", "notes"};
    if (plugin_id == "com.virtualserialstudio.protocol")
        return {"triggers"};
    return {};
}

std::string bundle_section_id(std::string_view plugin_id, bool official,
                              std::string_view declared_id)
{
    const std::vector<std::string> reserved =
        reserved_bundle_sections(plugin_id, official);
    if (std::find(reserved.begin(), reserved.end(), declared_id) !=
        reserved.end())
        return std::string(declared_id);
    std::string own(plugin_id);
    own.push_back('.');
    own.append(declared_id);
    return own;
}

QString sandbox_missing_text(const host::sandbox_report& report)
{
    QStringList parts;
    for (const host::sandbox_part part : report.not_applied())
    {
        switch (part)
        {
        case host::sandbox_part::containment:
            parts << QCoreApplication::translate("PluginSandbox",
                                                 "no containment");
            break;
        case host::sandbox_part::file_system:
            parts << QCoreApplication::translate("PluginSandbox",
                                                 "no file isolation");
            break;
        case host::sandbox_part::network:
            parts << QCoreApplication::translate("PluginSandbox",
                                                 "no network isolation");
            break;
        case host::sandbox_part::other_processes:
            parts << QCoreApplication::translate(
                "PluginSandbox", "other programs are not kept out of reach");
            break;
        case host::sandbox_part::system_calls:
            parts << QCoreApplication::translate(
                "PluginSandbox", "system calls are not limited");
            break;
        case host::sandbox_part::user_interface:
            parts << QCoreApplication::translate(
                "PluginSandbox", "the desktop is not kept out of reach");
            break;
        case host::sandbox_part::limits:
            parts << QCoreApplication::translate("PluginSandbox",
                                                 "no limits on resources");
            break;
        }
    }
    return parts.join(QStringLiteral(", "));
}

plugin_snapshot map_service_snapshot(const host::service_snapshot& snapshot,
                                     const service_mapping_inputs& inputs,
                                     std::chrono::steady_clock::time_point now)
{
    plugin_snapshot out;
    out.can_run_plugins = true;
    // Until the first scan has finished, nothing has been found yet.
    out.looking = snapshot.scans == 0;
    out.machine_folder = inputs.machine_folder;
    out.user_folder = inputs.user_folder;
    out.user_plugins_allowed =
        !inputs.rules.has_value() || inputs.rules->user_plugins;
    const bool override_allowed = plug::may_override_sandbox(
        inputs.rules ? &*inputs.rules : nullptr, inputs.install);

    // A line about the computer that names the policy: the file could not be
    // trusted.
    for (const std::string& note : snapshot.notes)
    {
        const QString line = from_std(note);
        if (line.contains(QStringLiteral("policy"), Qt::CaseInsensitive))
        {
            out.banner = plugin_banner::policy_untrusted;
            out.policy_detail +=
                (out.policy_detail.isEmpty() ? QString()
                                             : QStringLiteral("\n")) +
                line;
        }
    }

    bool official_installed = false;
    for (const host::service_plugin& plugin : snapshot.plugins)
    {
        plugin_view view;
        view.id = from_std(plugin.id);
        view.name = from_std(plugin.name);
        view.version = from_std(plugin.version);
        view.author = from_std(plugin.author);
        view.folder = path_text(plugin.directory);
        view.installed_for = installed_for_scope(plugin.scope);
        view.trust = gui_trust(plugin.level);
        view.key_id = from_std(plugin.key_id);
        view.reason_code = code_text(plugin.problem);
        view.detail = from_std(plugin.detail);
        if (has_hash(plugin))
        {
            view.hash = hash_text(plugin.hash);
            view.fingerprint = from_std(plugin.hash.short_text());
        }
        if (plugin.level == plug::trust_level::official)
            official_installed = true;
        // The key's name and day come from the keys the service holds.
        for (const plug::approved_key& key : snapshot.approved_keys)
        {
            if (key.key_id == plugin.key_id)
            {
                view.key_name = from_std(key.name);
                view.key_approved_on = date_of(key.approved_on);
            }
        }
        // What the manifest says, when the service could read it.
        if (plugin.declared.has_value())
        {
            fill_from_manifest(view, *plugin.declared);
            // A section goes by the id the host knows it by.
            for (std::size_t at = 0; at < view.bundle_sections.size(); ++at)
            {
                view.bundle_sections[at].id = from_std(bundle_section_id(
                    plugin.id, plugin.level == plug::trust_level::official,
                    plugin.declared->bundle_sections[at].id));
            }
        }
        if (view.name.isEmpty())
            view.name = path_text(plugin.directory.filename());
        if (view.id.isEmpty())
            view.id = view.name;

        view.bundle_granted =
            contains(plugin.granted, plug::permission::bundle_section);

        // What was asked and what the plugin gets.
        for (const plug::permission_request& request : plugin.asked)
        {
            plugin_permission_view permission;
            permission.id = permission_id(request.name);
            permission.required = request.required;
            permission.reason = from_std(request.reason);
            for (const std::string& scope : request.scope)
                permission.scope << from_std(scope);
            permission.turned_down = contains(plugin.withheld, request.name);
            view.permissions.push_back(permission);
        }

        // The decision, if there is one: the wish and the override.
        const plug::plugin_decision* decision =
            plugin.decision.has_value() ? &*plugin.decision : nullptr;
        view.wished_on = plugin.enabled;
        view.override_allowed = override_allowed;
        if (decision != nullptr)
        {
            view.override_active = decision->run_without_sandbox;
            view.override_on = date_of(decision->decided_on);
        }
        // A copy nobody has decided about, of a plugin the user decided
        // about before: what it asks beyond that decision is new.
        if (decision == nullptr && plugin.earlier_decision.has_value())
        {
            view.differs_from_approved = true;
            for (plugin_permission_view& permission : view.permissions)
            {
                permission.is_new = !std::any_of(
                    plugin.earlier_decision->granted.begin(),
                    plugin.earlier_decision->granted.end(),
                    [&permission](plug::permission each)
                    { return permission_id(each) == permission.id; });
            }
        }
        // What the plugin said of its own check of the licence. Its claim:
        // the page shows Studio's sentence for the reason, never its words.
        if (plugin.licence_report.has_value())
        {
            view.has_licence_report = true;
            view.licence_report_reason = plugin.licence_report->reason;
        }
        if (plugin.adapter.has_value())
        {
            view.has_adapter_state = true;
            view.adapter_listening = plugin.adapter->listening;
            view.adapter_address = from_std(plugin.adapter->address);
            view.adapter_protocol = from_std(plugin.adapter->protocol);
        }

        // What Studio runs of this plugin. A plugin that is not running keeps
        // its instances, shown as not running.
        {
            const bool alive =
                plugin.run != nullptr &&
                plugin.run->state != plug::run_state::stopped &&
                plugin.run->state != plug::run_state::quarantined;
            for (const host::instance_view& each : plugin.instances)
            {
                plugin_instance_view made;
                made.number = each.spec.instance;
                made.point_id = from_std(each.spec.type);
                made.point_name = made.point_id;
                for (const plugin_addition& point : view.adds)
                {
                    if (point.type_id == made.point_id)
                        made.point_name = point.type_name;
                }
                made.settings_pending = each.params_pending;
                made.decoder = each.spec.kind == plug::extension_kind::decoder;
                made.transient = each.spec.transient;
                const std::span<const plug::parameter> declared_settings =
                    plugin.declared.has_value()
                        ? declared_parameters(
                              plugin.declared->extension_points,
                              each.spec.kind, each.spec.type)
                        : std::span<const plug::parameter>{};
                for (const std::string& place :
                     place_names_of(each.spec.params, declared_settings))
                    made.places << from_std(place);
                made.values =
                    instance_values_from_params(from_std(each.spec.params));
                if (!alive)
                {
                    made.state = plugin_instance_state::not_running;
                }
                else
                {
                    switch (each.state)
                    {
                    case host::instance_state::waiting:
                        made.state = plugin_instance_state::waiting;
                        break;
                    case host::instance_state::creating:
                        made.state = plugin_instance_state::starting;
                        break;
                    case host::instance_state::running:
                        made.state = plugin_instance_state::running;
                        break;
                    case host::instance_state::stopping:
                        made.state = plugin_instance_state::stopping;
                        break;
                    case host::instance_state::refused:
                        made.state = plugin_instance_state::refused;
                        break;
                    }
                }
                if (made.state == plugin_instance_state::refused)
                {
                    made.refusal = refusal_text(each.problem);
                    made.reason = from_std(each.reason);
                }
                view.instances.push_back(std::move(made));
            }
        }

        // What this plugin's sandbox is, or what this computer can give it.
        const host::sandbox_report& report =
            plugin.run ? plugin.run->sandbox : inputs.available;
        view.isolation = isolation_of(report.level());
        if (view.isolation == plugin_isolation::partial)
            view.isolation_missing = sandbox_missing_text(report);
        view.studio_version = from_std(inputs.studio_version);

        if (plugin.run)
        {
            const host::runner_snapshot& run = *plugin.run;
            if (run.status.has_value())
                view.status_text = from_std(run.status->text);
            for (const host::runner_log_line& line : run.log)
            {
                plugin_log_line mapped;
                mapped.text = from_std(line.text);
                view.log.push_back(std::move(mapped));
            }
        }

        const auto finish = [&](plugin_state state, plugin_note note)
        {
            view.state = state;
            view.note = note;
            out.plugins.push_back(view);
        };

        // -- the plugin may not run, for a reason the host found
        if (plugin.problem.failed())
        {
            const bool plugin_code =
                plugin.problem.category() == plug::plugin_category();
            const auto code =
                plugin_code
                    ? static_cast<plug::plugin_errc>(plugin.problem.value())
                    : plug::plugin_errc::manifest_invalid;
            using code_t = plug::plugin_errc;
            switch (code)
            {
            case code_t::signature_missing:
            case code_t::key_unknown:
                finish(plugin_state::needs_decision,
                       view.differs_from_approved
                           ? plugin_note::decision_changed
                           : plugin_note::decision_first);
                continue;
            case code_t::changed:
                view.differs_from_approved = true;
                finish(plugin_state::needs_decision,
                       plugin_note::decision_changed);
                continue;
            case code_t::policy:
            {
                const bool official_only =
                    inputs.rules.has_value() &&
                    inputs.rules->allow == plug::allow_level::official_only &&
                    plugin.level != plug::trust_level::official;
                const bool named =
                    inputs.rules.has_value() &&
                    std::find(inputs.rules->deny_plugins.begin(),
                              inputs.rules->deny_plugins.end(),
                              plugin.id) != inputs.rules->deny_plugins.end();
                finish(plugin_state::blocked,
                       named
                           ? plugin_note::blocked_named
                           : (official_only ? plugin_note::blocked_official_only
                                            : plugin_note::blocked_named));
                continue;
            }
            case code_t::sandbox_insufficient:
            {
                const bool policy_forbids =
                    inputs.rules.has_value() && !inputs.rules->allow_no_sandbox;
                if (override_allowed)
                    finish(plugin_state::needs_isolation,
                           plugin_note::isolation_override);
                else
                    finish(plugin_state::blocked,
                           policy_forbids ? plugin_note::blocked_protection
                                          : plugin_note::isolation_no_override);
                continue;
            }
            case code_t::not_licensed:
                view.licence_reason =
                    licence_reason_for(plugin, inputs.licence);
                view.licence_status = inputs.licence;
                view.wished_on = true;
                finish(plugin_state::needs_licence, plugin_note::needs_licence);
                continue;
            case code_t::api_incompatible:
            case code_t::manifest_unsupported_version:
                finish(plugin_state::needs_newer_studio,
                       plugin_note::newer_studio_version);
                continue;
            case code_t::capability_missing:
                view.capability_name = view.detail;
                finish(plugin_state::needs_newer_studio,
                       plugin_note::newer_studio_capability);
                continue;
            case code_t::shadowed:
            {
                plugin_note note = plugin_note::not_used_same;
                for (const host::service_plugin& other : snapshot.plugins)
                {
                    if (&other == &plugin || other.id != plugin.id ||
                        is_plugin_code(other.problem, code_t::shadowed))
                        continue;
                    view.used_copy_folder = path_text(other.directory);
                    view.used_copy_trust = gui_trust(other.level);
                    view.used_copy_author = from_std(other.author);
                    view.used_copy_id = from_std(other.id);
                    view.used_copy_installed_for =
                        installed_for_scope(other.scope);
                    view.has_used_copy = true;
                    if (other.level != plugin.level ||
                        other.key_id != plugin.key_id)
                        note = plugin_note::not_used_different_signer;
                    break;
                }
                finish(plugin_state::not_used, note);
                continue;
            }
            case code_t::reserved_id:
                finish(plugin_state::not_used, plugin_note::not_used_reserved);
                continue;
            case code_t::revoked:
                finish(plugin_state::cannot_be_used, plugin_note::withdrawn);
                continue;
            case code_t::expired:
                finish(plugin_state::cannot_be_used, plugin_note::expired);
                continue;
            case code_t::signature_invalid:
            case code_t::unlisted_file:
                finish(plugin_state::cannot_be_used,
                       plugin_note::invalid_signature);
                continue;
            default:
                finish(plugin_state::cannot_be_used,
                       plugin_note::invalid_manifest);
                continue;
            }
        }

        // -- it may run: what its run says
        if (plugin.run)
        {
            const host::runner_snapshot& run = *plugin.run;
            switch (run.state)
            {
            case plug::run_state::ready:
                finish(plugin_state::available, plugin_note::none);
                continue;
            case plug::run_state::starting:
                finish(plugin_state::starting, plugin_note::starting);
                continue;
            case plug::run_state::stopping:
                finish(plugin_state::starting, plugin_note::none);
                continue;
            case plug::run_state::backing_off:
            {
                view.attempt = static_cast<int>(run.failures) + 1;
                view.failure_count = static_cast<int>(run.failures);
                int seconds = 1;
                if (run.next_start.has_value())
                {
                    const auto wait = *run.next_start - now;
                    seconds = std::max<int>(
                        1, static_cast<int>(std::ceil(
                               std::chrono::duration<double>(wait).count())));
                }
                view.back_off_seconds = seconds;
                finish(plugin_state::starting, plugin_note::backing_off);
                continue;
            }
            case plug::run_state::quarantined:
            {
                view.failure_count = static_cast<int>(run.failures);
                plugin_note note = plugin_note::stopped_failures;
                if (is_plugin_code(run.last_failure,
                                   plug::plugin_errc::unresponsive))
                    note = plugin_note::stopped_unresponsive;
                else if (is_plugin_code(run.last_failure,
                                        plug::plugin_errc::misbehaving))
                {
                    note = plugin_note::stopped_limit;
                    view.limit_name = limit_from(run.detail);
                }
                if (run.last_failure.failed())
                    view.reason_code = code_text(run.last_failure);
                if (!run.detail.empty())
                    view.detail = from_std(run.detail);
                view.wished_on = true;
                finish(plugin_state::stopped, note);
                continue;
            }
            case plug::run_state::stopped:
                break;
            }
            // Stopped after a start that failed, and still wished on. The
            // host does not try again by itself, so this is not "Starting".
            if (plugin.enabled && run.last_failure.failed())
            {
                view.wished_on = true;
                view.reason_code = code_text(run.last_failure);
                if (!run.detail.empty())
                    view.detail = from_std(run.detail);
                if (is_plugin_code(run.last_failure,
                                   plug::plugin_errc::sandbox_insufficient))
                {
                    const bool policy_forbids = inputs.rules.has_value() &&
                                                !inputs.rules->allow_no_sandbox;
                    if (override_allowed)
                        finish(plugin_state::needs_isolation,
                               plugin_note::isolation_override);
                    else
                        finish(plugin_state::blocked,
                               policy_forbids
                                   ? plugin_note::blocked_protection
                                   : plugin_note::isolation_no_override);
                }
                else
                {
                    finish(plugin_state::stopped, plugin_note::could_not_start);
                }
                continue;
            }
        }
        // No run, or one that is stopped: Off when the user did not switch
        // it on, and about to start when they did.
        if (plugin.enabled)
            finish(plugin_state::starting, plugin_note::starting);
        else
            finish(plugin_state::off, plugin_note::none);
    }

    // -- the note at the top of the page
    if (out.banner != plugin_banner::policy_untrusted)
    {
        if (inputs.rules.has_value() &&
            inputs.rules->allow == plug::allow_level::official_only)
            out.banner = plugin_banner::official_only;
        else if (!out.user_plugins_allowed)
            out.banner = plugin_banner::user_plugins_off;
        else if (official_installed &&
                 inputs.licence.state == vss::license::state::none)
            out.banner = plugin_banner::no_licence_for_official;
    }
    return out;
}

plugin_frames
map_decoded_frames(const host::decode_since<host::decoded_frame>& since)
{
    VSS_PROFILE_ZONE("gui.backend.decoded_frames");
    plugin_frames out;
    out.next = since.last_sequence;
    out.rows.reserve(since.items.size());
    const QString separator = QStringLiteral(" · ");
    for (const auto& item : since.items)
    {
        const host::decoded_frame& frame = item->value;
        plugin_frame_row row;
        row.place = QString::fromStdString(frame.place);
        row.received = frame.direction == host::decode_direction::rx;
        row.length = frame.length;
        row.text = QString::fromStdString(frame.message);
        for (const host::decode_field& field : frame.fields)
        {
            const QString part = QString::fromStdString(field.name) +
                                 QLatin1Char(' ') +
                                 QString::fromStdString(field.value);
            // A decoder often names the message after one of its fields
            // ("command 11"); that field is not said twice.
            if (!row.text.contains(part))
                row.text += separator + part;
        }
        if (frame.fields.empty() && !frame.summary.empty())
            row.text += separator + QString::fromStdString(frame.summary);
        out.rows.push_back(std::move(row));
    }
    return out;
}

plugin_found_ptr map_decode_snapshot(const host::decode_snapshot& window)
{
    VSS_PROFILE_ZONE("gui.backend.decoded_found");
    auto out = std::make_shared<plugin_found>();
    if (!window.frames || !window.triggers)
        return out;
    // Both numbers start at 1 and count each thing that was found.
    out->messages = window.frames->next_sequence - 1;
    out->problems = window.triggers->next_sequence - 1;
    constexpr std::size_t kRows = 300;
    // The windows are in arrival order and hold thousands of items: only the
    // newest of each can be among the newest rows, so only those are made.
    const auto newest = [](const auto& items)
    {
        return items.size() > kRows
                   ? items.end() - static_cast<std::ptrdiff_t>(kRows)
                   : items.begin();
    };
    for (auto each = newest(window.frames->items);
         each != window.frames->items.end(); ++each)
    {
        const auto& item = *each;
        plugin_found_row row;
        row.time_ns = item->value.t_start_ns;
        row.place = QString::fromStdString(item->value.place);
        row.received = item->value.direction == host::decode_direction::rx;
        row.what = QString::fromStdString(item->value.summary);
        row.kind = QString::fromStdString(item->value.message);
        out->rows.push_back(std::move(row));
    }
    for (auto each = newest(window.triggers->items);
         each != window.triggers->items.end(); ++each)
    {
        const auto& item = *each;
        plugin_found_row row;
        row.time_ns = item->value.when_ns;
        row.place = QString::fromStdString(item->value.place);
        row.received = item->value.direction == host::decode_direction::rx;
        row.what = QString::fromStdString(item->value.text);
        row.trigger = true;
        switch (item->value.kind)
        {
        case host::decode_trigger_kind::framing:
            row.kind = QCoreApplication::translate("PluginsDialog", "Framing");
            break;
        case host::decode_trigger_kind::unknown_type:
            row.kind =
                QCoreApplication::translate("PluginsDialog", "Unknown type");
            break;
        case host::decode_trigger_kind::unknown_value:
            row.kind =
                QCoreApplication::translate("PluginsDialog", "Unknown value");
            break;
        case host::decode_trigger_kind::check:
            row.kind = QCoreApplication::translate("PluginsDialog", "Check");
            break;
        case host::decode_trigger_kind::length:
            row.kind = QCoreApplication::translate("PluginsDialog", "Length");
            break;
        case host::decode_trigger_kind::timeout:
            row.kind = QCoreApplication::translate("PluginsDialog", "Timeout");
            break;
        case host::decode_trigger_kind::sequence:
            row.kind = QCoreApplication::translate("PluginsDialog", "Sequence");
            break;
        case host::decode_trigger_kind::contention:
            row.kind =
                QCoreApplication::translate("PluginsDialog", "Contention");
            break;
        case host::decode_trigger_kind::line_error:
            row.kind =
                QCoreApplication::translate("PluginsDialog", "Line error");
            break;
        case host::decode_trigger_kind::decoder_lost:
            row.kind =
                QCoreApplication::translate("PluginsDialog", "Decoder lost");
            break;
        case host::decode_trigger_kind::custom:
            row.kind = QString::fromStdString(item->value.code);
            break;
        }
        out->rows.push_back(std::move(row));
    }
    // Frames that came in one read can have the same time.  The later one is
    // the newer one, and what was found in a frame comes after it.
    std::reverse(out->rows.begin(), out->rows.end());
    std::stable_sort(out->rows.begin(), out->rows.end(),
                     [](const plugin_found_row& a, const plugin_found_row& b)
                     { return a.time_ns > b.time_ns; });
    out->held = window.frames->items.size() + window.triggers->items.size();
    if (out->rows.size() > kRows)
        out->rows.resize(kRows);
    out->dropped = window.frames->dropped + window.triggers->dropped;
    out->refused = window.frames->rejected + window.triggers->rejected;
    out->over_budget =
        window.frames->over_budget + window.triggers->over_budget;
    out->revision = window.frames->next_sequence * 1000003ULL +
                    window.triggers->next_sequence + out->dropped +
                    out->refused + out->over_budget;
    return out;
}


std::span<const plug::parameter>
declared_parameters(const std::vector<plug::extension_point>& points,
                    plug::extension_kind kind, std::string_view type)
{
    for (const plug::extension_point& each : points)
    {
        if (each.kind == kind && each.id == type)
            return each.parameters;
    }
    return {};
}

/// The places an instance's settings name, trimmed and without repeats: first
/// those of the settings that the manifest declares as a port, a link or a
/// place (one name, or a list when `multiple`), then those of the keys
/// `places`, `place` and `port`, which a host reads for a setting that is not
/// declared, such as the `place` that Studio adds to a decoder.
namespace
{

/// The settings whose values are names of ports or links.
QStringList place_keys(std::span<const plug::parameter> declared)
{
    QStringList keys;
    for (const plug::parameter& each : declared)
    {
        if (names_places(each))
            keys << from_std(each.id);
    }
    keys << QStringLiteral("places") << QStringLiteral("place")
         << QStringLiteral("port");
    return keys;
}

} // namespace

std::vector<std::string> place_names_of(const std::string& params,
                                        std::span<const plug::parameter> declared)
{
    const QJsonObject settings =
        QJsonDocument::fromJson(QByteArray::fromStdString(params)).object();
    std::vector<std::string> places;
    const auto add = [&places](const QString& name)
    {
        const std::string text = name.trimmed().toStdString();
        if (!text.empty() &&
            std::find(places.begin(), places.end(), text) == places.end())
            places.push_back(text);
    };
    for (const QString& key : place_keys(declared))
    {
        const QJsonValue value = settings.value(key);
        if (value.isString())
            add(value.toString());
        else if (value.isArray())
        {
            for (const QJsonValue item : value.toArray())
                add(item.toString());
        }
    }
    return places;
}

std::string
with_renamed_places(const std::string& params,
                    const std::map<std::string, std::string>& renamed,
                    std::span<const plug::parameter> declared)
{
    QJsonObject settings =
        QJsonDocument::fromJson(QByteArray::fromStdString(params)).object();
    bool changed = false;
    const auto now_called = [&renamed, &changed](const QString& name)
    {
        const auto found = renamed.find(name.trimmed().toStdString());
        if (found == renamed.end())
            return name;
        changed = true;
        return from_std(found->second);
    };
    for (const QString& key : place_keys(declared))
    {
        const QJsonValue value = settings.value(key);
        if (value.isString())
        {
            settings.insert(key, now_called(value.toString()));
        }
        else if (value.isArray())
        {
            QJsonArray names;
            for (const QJsonValue item : value.toArray())
                names.append(now_called(item.toString()));
            settings.insert(key, names);
        }
    }
    if (!changed)
        return params;
    return QJsonDocument(settings).toJson(QJsonDocument::Compact).toStdString();
}

} // namespace vss::gui
