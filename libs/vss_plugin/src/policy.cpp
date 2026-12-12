//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/plugin/policy.hpp>

#include "reader.hpp"

#include <boost/json.hpp>

#include <algorithm>
#include <array>
#include <filesystem>
#include <string>
#include <utility>

namespace vss::plugin
{

namespace
{

namespace json = boost::json;
using namespace std::string_view_literals;

constexpr std::array allow_names{
    std::pair{"official_only"sv, allow_level::official_only},
    std::pair{"signed"sv, allow_level::signed_only},
    std::pair{"any"sv, allow_level::any}};

constexpr std::array sandbox_names{
    std::pair{"none"sv, sandbox_level::none},
    std::pair{"partial"sv, sandbox_level::partial},
    std::pair{"full"sv, sandbox_level::full}};

constexpr std::array known_keys{
    "policy_version"sv, "allow"sv,           "allow_keys"sv,
    "deny_plugins"sv,   "min_sandbox"sv,     "allow_no_sandbox"sv,
    "user_plugins"sv,   "on_timeout"sv,      "permissions_denied"sv,
    "update_check"sv,   "machine_plugin_folder"sv};

std::string_view view_of(const json::string& text) noexcept
{
    return {text.data(), text.size()};
}

/// The reader stops at the first thing that is wrong and keeps the reason.
struct reading
{
    std::string problem;

    bool failed() const noexcept { return !problem.empty(); }

    void fail(std::string_view where, std::string_view what)
    {
        if (failed())
            return;
        problem.assign(where);
        problem += ": ";
        problem += what;
    }
};

std::optional<std::string_view> word(reading& state, const json::value& value,
                                     std::string_view where)
{
    if (!value.is_string())
    {
        state.fail(where, "must be a string");
        return std::nullopt;
    }
    return view_of(value.get_string());
}

bool flag(reading& state, const json::value& value, std::string_view where,
          bool fallback)
{
    if (!value.is_bool())
    {
        state.fail(where, "must be true or false");
        return fallback;
    }
    return value.get_bool();
}

/// Whether `text` can be the machine plugin folder: an absolute path of at
/// most `max_folder_length` bytes with no control character.  A name that
/// is relative would be taken from whatever folder a program starts in.
bool is_machine_folder(std::string_view text)
{
    if (text.empty() || text.size() > max_folder_length)
        return false;
    if (std::ranges::any_of(text, [](char c) {
            return static_cast<unsigned char>(c) < 0x20 || c == 0x7f;
        }))
        return false;
    const std::u8string wide(text.begin(), text.end());
    return std::filesystem::path(wide).is_absolute();
}

/// A list of strings with no entry twice, each accepted by `valid`.
template <class Valid>
std::vector<std::string> names(reading& state, const json::value& value,
                               std::string_view where, std::size_t limit,
                               Valid valid)
{
    std::vector<std::string> out;
    if (!value.is_array())
    {
        state.fail(where, "must be a list");
        return out;
    }
    const json::array& list = value.get_array();
    if (list.size() > limit)
    {
        state.fail(where, "has more than " + std::to_string(limit) +
                              " entries");
        return out;
    }
    for (const json::value& item : list)
    {
        const auto text = word(state, item, where);
        if (!text)
            return out;
        if (!valid(*text))
        {
            state.fail(where, "cannot hold " + detail::quoted(*text));
            return out;
        }
        if (std::ranges::find(out, *text) != out.end())
        {
            state.fail(where, "holds " + detail::quoted(*text) + " twice");
            return out;
        }
        out.emplace_back(*text);
    }
    return out;
}

/// The keys the administrator approves: objects with `key_id`,
/// `public_key` and, optionally, `name`.  An id is listed once.
std::vector<policy_key> keys(reading& state, const json::value& value)
{
    constexpr std::string_view where = "allow_keys";
    std::vector<policy_key> out;
    if (!value.is_array())
    {
        state.fail(where, "must be a list");
        return out;
    }
    const json::array& list = value.get_array();
    if (list.size() > max_policy_keys)
    {
        state.fail(where, "has more than " + std::to_string(max_policy_keys) +
                              " entries");
        return out;
    }
    for (const json::value& item : list)
    {
        if (!item.is_object())
        {
            state.fail(where, "must hold objects");
            return out;
        }
        const json::object& entry = item.get_object();
        for (const auto& member : entry)
        {
            const std::string_view key{member.key().data(),
                                       member.key().size()};
            if (key != "key_id" && key != "public_key" && key != "name")
            {
                state.fail(where, "unknown key " + detail::quoted(key));
                return out;
            }
        }

        policy_key key;
        const json::value* const id = entry.if_contains("key_id");
        if (id == nullptr || !id->is_string() ||
            !is_key_id(view_of(id->get_string())))
        {
            state.fail("allow_keys.key_id", "must be a key id");
            return out;
        }
        key.key_id = std::string(view_of(id->get_string()));

        const json::value* const bytes = entry.if_contains("public_key");
        if (bytes == nullptr || !bytes->is_string() ||
            !detail::hex_to_bytes(view_of(bytes->get_string()),
                                  key.public_key))
        {
            state.fail("allow_keys.public_key",
                       "must be 64 lower-case hex characters");
            return out;
        }

        if (const json::value* const name = entry.if_contains("name"))
        {
            if (!name->is_string() ||
                name->get_string().size() > max_name_length ||
                !detail::clean_text(view_of(name->get_string())))
            {
                state.fail("allow_keys.name", "must be a short plain text");
                return out;
            }
            key.name = std::string(view_of(name->get_string()));
        }

        if (std::ranges::find(out, key.key_id, &policy_key::key_id) !=
            out.end())
        {
            state.fail(where, "holds " + detail::quoted(key.key_id) +
                                  " twice");
            return out;
        }
        out.push_back(std::move(key));
    }
    return out;
}

} // namespace

std::string_view to_string(allow_level value) noexcept
{
    for (const auto& [name, level] : allow_names)
    {
        if (level == value)
            return name;
    }
    return {};
}

std::string_view to_string(sandbox_level value) noexcept
{
    for (const auto& [name, level] : sandbox_names)
    {
        if (level == value)
            return name;
    }
    return {};
}

bool is_key_id(std::string_view text) noexcept
{
    if (text.empty() || text.size() > max_key_id_length)
        return false;
    return std::ranges::all_of(text, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
    });
}

policy official_only_policy()
{
    policy out;
    out.allow = allow_level::official_only;
    out.min_sandbox = sandbox_level::full;
    out.allow_no_sandbox = false;
    out.user_plugins = false;
    // An untrusted policy file neither turns the update check off nor on:
    // the check follows the user's setting (docs/updates.md, section 6.3).
    out.update_check = true;
    return out;
}

/// Reads the policy file from its JSON text.  Every member is optional except
/// the version, and one that is missing keeps the default of `policy`.  A
/// fault gives `config_error`, and `explain`, when it is not null, then holds
/// the first problem in words for a person.
result<policy> parse_policy(std::string_view text, std::string* explain)
{
    // The first problem found is kept in `state` and reported at the end, or
    // as soon as the rest cannot be read.
    reading state;
    const auto failure = [&]() -> result<policy> {
        if (explain != nullptr)
            *explain = state.problem;
        return make_error_code(errc::config_error);
    };
    // The size is checked before the text is parsed, so that a very large
    // file is not read into a tree.
    if (text.size() > max_policy_size)
    {
        state.fail("policy", "is larger than " +
                                 std::to_string(max_policy_size) + " bytes");
        return failure();
    }
    std::string what;
    const std::optional<json::value> root =
        detail::parse_strict(text, max_policy_depth, what);
    if (!root)
    {
        state.fail("policy", what);
        return failure();
    }
    if (!root->is_object())
    {
        state.fail("policy", "must be an object");
        return failure();
    }
    // A key that is not known is a fault, so that a misspelt name does not
    // quietly leave a restriction off.
    const json::object& object = root->get_object();
    for (const auto& entry : object)
    {
        const std::string_view key{entry.key().data(), entry.key().size()};
        if (std::ranges::find(known_keys, key) == known_keys.end())
        {
            state.fail("policy", "unknown key " + detail::quoted(key));
            return failure();
        }
    }

    // The version is needed, so that a file meant for a later reader is
    // never half understood by this one.
    const json::value* const version = object.if_contains("policy_version");
    if (version == nullptr)
    {
        state.fail("policy_version", "is required");
        return failure();
    }
    if (!version->is_int64() ||
        version->get_int64() != std::int64_t{policy_format_version})
    {
        state.fail("policy_version",
                   "must be " + std::to_string(policy_format_version));
        return failure();
    }

    // What follows reads one member at a time into `out`.  A member that is
    // not there keeps its default, and one that is wrong adds to `state`.
    policy out;
    if (const json::value* const value = object.if_contains("allow"))
    {
        if (const auto text_value = word(state, *value, "allow"))
        {
            const auto found = std::ranges::find(
                allow_names, *text_value,
                &std::pair<std::string_view, allow_level>::first);
            if (found == allow_names.end())
                state.fail("allow",
                           "unknown value " + detail::quoted(*text_value));
            else
                out.allow = found->second;
        }
    }
    if (const json::value* const value = object.if_contains("allow_keys"))
        out.allow_keys = keys(state, *value);
    if (const json::value* const value = object.if_contains("deny_plugins"))
    {
        out.deny_plugins = names(state, *value, "deny_plugins",
                                 max_policy_plugins, detail::valid_plugin_id);
    }
    if (const json::value* const value = object.if_contains("min_sandbox"))
    {
        if (const auto text_value = word(state, *value, "min_sandbox"))
        {
            const auto found = std::ranges::find(
                sandbox_names, *text_value,
                &std::pair<std::string_view, sandbox_level>::first);
            if (found == sandbox_names.end())
                state.fail("min_sandbox",
                           "unknown value " + detail::quoted(*text_value));
            else
                out.min_sandbox = found->second;
        }
    }
    if (const json::value* const value =
            object.if_contains("allow_no_sandbox"))
    {
        out.allow_no_sandbox =
            flag(state, *value, "allow_no_sandbox", out.allow_no_sandbox);
    }
    if (const json::value* const value = object.if_contains("user_plugins"))
    {
        out.user_plugins =
            flag(state, *value, "user_plugins", out.user_plugins);
    }
    if (const json::value* const value = object.if_contains("update_check"))
    {
        out.update_check =
            flag(state, *value, "update_check", out.update_check);
    }
    if (const json::value* const value =
            object.if_contains("machine_plugin_folder"))
    {
        if (const auto text_value =
                word(state, *value, "machine_plugin_folder"))
        {
            if (!is_machine_folder(*text_value))
                state.fail("machine_plugin_folder",
                           "must be an absolute path of at most " +
                               std::to_string(max_folder_length) +
                               " bytes with no control character");
            else
                out.machine_plugin_folder = std::string(*text_value);
        }
    }
    // `on_timeout` may be null, which keeps the default.
    if (const json::value* const value = object.if_contains("on_timeout");
        value != nullptr && !value->is_null())
    {
        if (const auto text_value = word(state, *value, "on_timeout"))
        {
            if (*text_value == "fail_open")
                out.on_timeout = timeout_action::fail_open;
            else if (*text_value == "fail_closed")
                out.on_timeout = timeout_action::fail_closed;
            else
                state.fail("on_timeout",
                           "unknown value " + detail::quoted(*text_value));
        }
    }
    if (const json::value* const value =
            object.if_contains("permissions_denied"))
    {
        // Each name was checked as a permission by `names`, so the second
        // parse here only turns the text into the enumerator.
        const std::vector<std::string> listed = names(
            state, *value, "permissions_denied", max_permissions,
            [](std::string_view name) {
                return parse_permission(name).has_value();
            });
        for (const std::string& name : listed)
        {
            if (const auto parsed = parse_permission(name))
                out.permissions_denied.push_back(*parsed);
        }
    }

    if (state.failed())
        return failure();
    if (explain != nullptr)
        explain->clear();
    return out;
}

} // namespace vss::plugin
