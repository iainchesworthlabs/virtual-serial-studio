//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// How a snapshot of the plugin service becomes what the Plugins page shows.
// The snapshots are made by hand: no plugin runs here.
//

#include "backend/service_mapping.hpp"

#include <vss/plugin/error.hpp>
#include <vss/plugin/hash.hpp>
#include <vss/plugin/host/runner.hpp>
#include <vss/plugin/host/sandbox.hpp>
#include <vss/plugin/lifecycle.hpp>
#include <vss/plugin/manifest.hpp>

#include "test_framework.hpp"

#include <algorithm>
#include <chrono>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace vss::gui;
namespace plug = vss::plugin;
namespace host = vss::plugin::host;
using namespace std::chrono_literals;

namespace
{

host::service_plugin make_entry(const char* id)
{
    host::service_plugin plugin;
    plugin.id = id;
    plugin.name = "Example";
    plugin.version = "1.2.0";
    plugin.author = "Example Ltd";
    plugin.directory = std::filesystem::path("C:/plugins") / id;
    plugin.scope = plug::plugin_scope::for_user;
    plugin.hash.bytes[0] = 0x12;
    plugin.hash.bytes[1] = 0xab;
    plugin.level = plug::trust_level::unsigned_plugin;
    return plugin;
}

host::service_plugin with_problem(const char* id, plug::plugin_errc code,
                                  const char* detail = "")
{
    host::service_plugin plugin = make_entry(id);
    plugin.problem = vss::error_code(code);
    plugin.detail = detail;
    return plugin;
}

std::shared_ptr<host::runner_snapshot> run_in(plug::run_state state)
{
    auto run = std::make_shared<host::runner_snapshot>();
    run->state = state;
    run->sandbox.applied.assign(std::begin(host::all_sandbox_parts),
                                std::end(host::all_sandbox_parts));
    return run;
}

plugin_view one(const host::service_plugin& plugin,
                const service_mapping_inputs& inputs = {},
                std::chrono::steady_clock::time_point now =
                    std::chrono::steady_clock::now())
{
    host::service_snapshot snapshot;
    snapshot.plugins.push_back(plugin);
    const plugin_snapshot mapped = map_service_snapshot(snapshot, inputs, now);
    REQUIRE_EQ(mapped.plugins.size(), std::size_t{1});
    return mapped.plugins.front();
}

std::chrono::year_month_day day(int year, unsigned month, unsigned today)
{
    return std::chrono::year_month_day{std::chrono::year{year},
                                       std::chrono::month{month},
                                       std::chrono::day{today}};
}

std::string bidi_mark()
{
    // U+202E, the right-to-left override, as its bytes.
    return std::string{static_cast<char>(0xe2), static_cast<char>(0x80),
                       static_cast<char>(0xae)};
}

/// A required permission and an optional one, the two a test plugin asks for.
std::vector<plug::permission_request> asked_permissions()
{
    plug::permission_request needed;
    needed.name = plug::permission::ports_read;
    needed.required = true;
    needed.reason = "To read.";
    plug::permission_request optional_one;
    optional_one.name = plug::permission::ports_write;
    optional_one.required = false;
    return {needed, optional_one};
}

} // namespace

TEST_CASE("service mapping: a run is Available, Starting, Starting again or "
          "Stopped after failing")
{
    const auto now = std::chrono::steady_clock::now();

    host::service_plugin ready = make_entry("org.example.ready");
    ready.enabled = true;
    ready.run = run_in(plug::run_state::ready);
    plugin_view view = one(ready);
    REQUIRE(view.state == plugin_state::available);
    REQUIRE(view.wished_on);
    REQUIRE(view.note == plugin_note::none);

    host::service_plugin starting = make_entry("org.example.starting");
    starting.enabled = true;
    starting.run = run_in(plug::run_state::starting);
    view = one(starting);
    REQUIRE(view.state == plugin_state::starting);
    REQUIRE(view.note == plugin_note::starting);

    // Backing off: how long until the next start, and which attempt it is.
    host::service_plugin waiting = make_entry("org.example.waiting");
    waiting.enabled = true;
    auto run = run_in(plug::run_state::backing_off);
    run->failures = 2;
    run->failure_limit = 5;
    run->next_start = now + 4s;
    run->last_failure = vss::error_code(plug::plugin_errc::crashed);
    waiting.run = run;
    view = one(waiting, {}, now);
    REQUIRE(view.state == plugin_state::starting);
    REQUIRE(view.note == plugin_note::backing_off);
    REQUIRE_EQ(view.back_off_seconds, 4);
    REQUIRE_EQ(view.attempt, 3);

    // Quarantined: stopped after failing, and why.
    host::service_plugin stopped = make_entry("org.example.stopped");
    stopped.enabled = true;
    run = run_in(plug::run_state::quarantined);
    run->failures = 5;
    run->failure_limit = 5;
    run->last_failure = vss::error_code(plug::plugin_errc::crashed);
    run->detail = "exited with code 3";
    stopped.run = run;
    view = one(stopped);
    REQUIRE(view.state == plugin_state::stopped);
    REQUIRE(view.note == plugin_note::stopped_failures);
    REQUIRE_EQ(view.failure_count, 5);
    REQUIRE_EQ(view.reason_code, QStringLiteral("crashed"));
    REQUIRE_EQ(view.detail, QStringLiteral("exited with code 3"));
    REQUIRE(view.wished_on);

    run->last_failure = vss::error_code(plug::plugin_errc::unresponsive);
    stopped.run = run;
    REQUIRE(one(stopped).note == plugin_note::stopped_unresponsive);
    run->last_failure = vss::error_code(plug::plugin_errc::misbehaving);
    run->detail = "sent too much (frames per second)";
    stopped.run = run;
    view = one(stopped);
    REQUIRE(view.note == plugin_note::stopped_limit);
    REQUIRE_EQ(view.limit_name, QStringLiteral("frames per second"));

    // No run and not switched on: Off, with the wish not made.
    host::service_plugin off = make_entry("org.example.off");
    view = one(off);
    REQUIRE(view.state == plugin_state::off);
    REQUIRE(!view.wished_on);
    // Switched on and not yet running: about to start.
    off.enabled = true;
    REQUIRE(one(off).state == plugin_state::starting);
}

TEST_CASE("service mapping: a runner stopped by a failed start is not Starting")
{
    // The host stops a runner for good when the computer cannot keep the
    // plugin apart. It is still wished on, and it must not read "Starting".
    host::service_plugin plugin = make_entry("org.example.cannot-start");
    plugin.enabled = true;
    auto run = run_in(plug::run_state::stopped);
    run->last_failure = vss::error_code(plug::plugin_errc::start_failed);
    run->detail = "the process could not be started";
    plugin.run = run;
    plugin_view view = one(plugin);
    REQUIRE(view.state == plugin_state::stopped);
    REQUIRE(view.note == plugin_note::could_not_start);
    REQUIRE(view.wished_on);
    REQUIRE_EQ(view.reason_code, QStringLiteral("start_failed"));
    REQUIRE_EQ(view.detail, QStringLiteral("the process could not be started"));

    // Not enough isolation: the same words as when the host knew beforehand.
    run->last_failure = vss::error_code(plug::plugin_errc::sandbox_insufficient);
    plugin.run = run;
    view = one(plugin);
    REQUIRE(view.state != plugin_state::starting);
    REQUIRE(view.note == plugin_note::isolation_override ||
            view.note == plugin_note::isolation_no_override ||
            view.note == plugin_note::blocked_protection);

    // Stopped with no failure and switched on: about to start.
    run->last_failure = vss::error_code{};
    plugin.run = run;
    REQUIRE(one(plugin).state == plugin_state::starting);
}

TEST_CASE("service mapping: each reason code leads to its group")
{
    using code = plug::plugin_errc;
    struct row
    {
        code reason;
        plugin_state state;
        plugin_note note;
    };
    const row rows[] = {
        {code::signature_missing, plugin_state::needs_decision,
         plugin_note::decision_first},
        {code::key_unknown, plugin_state::needs_decision,
         plugin_note::decision_first},
        {code::changed, plugin_state::needs_decision,
         plugin_note::decision_changed},
        {code::policy, plugin_state::blocked, plugin_note::blocked_named},
        {code::not_licensed, plugin_state::needs_licence,
         plugin_note::needs_licence},
        {code::api_incompatible, plugin_state::needs_newer_studio,
         plugin_note::newer_studio_version},
        {code::manifest_unsupported_version, plugin_state::needs_newer_studio,
         plugin_note::newer_studio_version},
        {code::capability_missing, plugin_state::needs_newer_studio,
         plugin_note::newer_studio_capability},
        {code::manifest_invalid, plugin_state::cannot_be_used,
         plugin_note::invalid_manifest},
        {code::layout_invalid, plugin_state::cannot_be_used,
         plugin_note::invalid_manifest},
        {code::signature_invalid, plugin_state::cannot_be_used,
         plugin_note::invalid_signature},
        {code::revoked, plugin_state::cannot_be_used, plugin_note::withdrawn},
        {code::expired, plugin_state::cannot_be_used, plugin_note::expired},
        {code::reserved_id, plugin_state::not_used,
         plugin_note::not_used_reserved},
    };
    for (const row& each : rows)
    {
        const plugin_view view =
            one(with_problem("org.example.thing", each.reason, "a line"));
        REQUIRE(view.state == each.state);
        REQUIRE(view.note == each.note);
        // The code and the host's line are kept, for Show details.
        REQUIRE_EQ(view.reason_code, QString::fromStdString(std::string(
                                         plug::to_string(each.reason))));
        REQUIRE_EQ(view.detail, QStringLiteral("a line"));
    }
    // A capability that is missing is named by the host's line.
    REQUIRE_EQ(one(with_problem("org.example.thing", code::capability_missing,
                                "engine_rules"))
                   .capability_name,
               QStringLiteral("engine_rules"));
    // Any other reason is "Can't be used".
    REQUIRE(one(with_problem("org.example.thing", code::file_missing)).state ==
            plugin_state::cannot_be_used);
}

TEST_CASE("service mapping: policy, licence and isolation reasons")
{
    using code = plug::plugin_errc;
    // Only official plugins by policy.
    service_mapping_inputs inputs;
    inputs.rules = plug::policy{};
    inputs.rules->allow = plug::allow_level::official_only;
    plugin_view view =
        one(with_problem("org.example.thing", code::policy), inputs);
    REQUIRE(view.note == plugin_note::blocked_official_only);
    // A plugin the administrator named.
    inputs.rules->allow = plug::allow_level::any;
    inputs.rules->deny_plugins = {"org.example.thing"};
    view = one(with_problem("org.example.thing", code::policy), inputs);
    REQUIRE(view.note == plugin_note::blocked_named);

    // The licence's own reason.
    view = one(with_problem("org.example.thing", code::not_licensed));
    REQUIRE(view.licence_reason == vss::license::reason::no_licence);

    // The isolation reasons: the user may override on an install of their
    // own; nobody may on an install for everyone with no policy; a policy
    // that forbids it says so.
    service_mapping_inputs mine;
    mine.install = plug::install_kind::for_one_user;
    view = one(with_problem("org.example.thing", code::sandbox_insufficient),
               mine);
    REQUIRE(view.state == plugin_state::needs_isolation);
    REQUIRE(view.note == plugin_note::isolation_override);
    REQUIRE(view.override_allowed);

    service_mapping_inputs everyone;
    everyone.install = plug::install_kind::for_everyone;
    view = one(with_problem("org.example.thing", code::sandbox_insufficient),
               everyone);
    REQUIRE(view.state == plugin_state::blocked);
    REQUIRE(view.note == plugin_note::isolation_no_override);
    REQUIRE(!view.override_allowed);

    everyone.rules = plug::policy{};
    everyone.rules->allow_no_sandbox = false;
    view = one(with_problem("org.example.thing", code::sandbox_insufficient),
               everyone);
    REQUIRE(view.note == plugin_note::blocked_protection);

    // An override stored for this copy shows in the isolation row.
    plug::plugin_decision decision;
    decision.plugin_id = "org.example.thing";
    decision.hash.bytes[0] = 0x12;
    decision.hash.bytes[1] = 0xab;
    decision.level = plug::trust_level::unsigned_plugin;
    decision.enabled = true;
    decision.run_without_sandbox = true;
    decision.decided_on = day(2026, 11, 14);
    host::service_plugin running = make_entry("org.example.thing");
    running.enabled = true;
    running.decided = true;
    running.decision = decision;
    running.run = run_in(plug::run_state::ready);
    view = one(running);
    REQUIRE(view.override_active);
    REQUIRE_EQ(view.override_on, QDate(2026, 11, 14));
}

TEST_CASE("service mapping: the sandbox shown is the one the run reached, or "
          "what this computer can give")
{
    host::service_plugin plugin = make_entry("org.example.thing");
    plugin.enabled = true;
    auto run = run_in(plug::run_state::ready);
    plugin.run = run;
    REQUIRE(one(plugin).isolation == plugin_isolation::full);

    // Without the network part the level is lower, and the missing part is
    // named.
    run->sandbox.applied.erase(std::remove(run->sandbox.applied.begin(),
                                           run->sandbox.applied.end(),
                                           host::sandbox_part::network),
                               run->sandbox.applied.end());
    plugin.run = run;
    const plugin_view view = one(plugin);
    REQUIRE(view.isolation != plugin_isolation::full);
    if (view.isolation == plugin_isolation::partial)
    {
        REQUIRE(view.isolation_missing.contains(
            QStringLiteral("no network isolation")));
    }
    REQUIRE(sandbox_missing_text(run->sandbox)
                .contains(QStringLiteral("no network isolation")));

    // Nothing applied: none.
    run->sandbox.applied.clear();
    plugin.run = run;
    REQUIRE(one(plugin).isolation == plugin_isolation::none);

    // A plugin that is not running shows what this computer can apply.
    const host::service_plugin idle = make_entry("org.example.idle");
    service_mapping_inputs inputs;
    inputs.available.applied.assign(std::begin(host::all_sandbox_parts),
                                    std::end(host::all_sandbox_parts));
    REQUIRE(one(idle, inputs).isolation == plugin_isolation::full);
    REQUIRE(one(idle).isolation == plugin_isolation::none);
}

TEST_CASE("service mapping: permissions, manifest and the key of a plugin")
{
    host::service_plugin plugin = make_entry("org.example.thing");
    plugin.asked = asked_permissions();
    plugin.granted = {plug::permission::ports_read};
    plugin.withheld = {plug::permission::ports_write};
    plugin.level = plug::trust_level::third_party_signed;
    plugin.key_id = "example-1";

    service_mapping_inputs inputs;
    plug::manifest declared;
    declared.id = "org.example.thing";
    plug::extension_point point;
    point.kind = plug::extension_kind::fixture;
    point.id = "meter";
    point.name.entries.push_back({"", "Meter"});
    declared.extension_points.push_back(point);
    plugin.declared = declared;
    plug::approved_key key;
    key.key_id = "example-1";
    key.name = "Example Instruments";
    key.approved_on = day(2026, 10, 2);

    host::service_snapshot keyed;
    keyed.plugins.push_back(plugin);
    keyed.approved_keys.push_back(key);
    const plugin_snapshot keyed_view = map_service_snapshot(keyed, inputs);
    REQUIRE_EQ(keyed_view.plugins.size(), std::size_t{1});
    const plugin_view& view = keyed_view.plugins.front();
    REQUIRE(view.trust == plugin_trust::third_party);
    REQUIRE_EQ(view.key_name, QStringLiteral("Example Instruments"));
    REQUIRE_EQ(view.key_approved_on, QDate(2026, 10, 2));
    REQUIRE_EQ(view.permissions.size(), std::size_t{2});
    REQUIRE(view.permissions[0].required);
    REQUIRE(!view.permissions[0].turned_down);
    REQUIRE_EQ(view.permissions[0].reason, QStringLiteral("To read."));
    REQUIRE(!view.permissions[1].required);
    REQUIRE(view.permissions[1].turned_down);
    REQUIRE_EQ(view.adds.size(), std::size_t{1});
    REQUIRE_EQ(view.adds[0].type_name, QStringLiteral("Meter"));
    REQUIRE_EQ(view.adds[0].type_id, QStringLiteral("meter"));
    REQUIRE_EQ(view.fingerprint.size(), 16);
    REQUIRE_EQ(view.hash.size(), 128);
    REQUIRE(view.installed_for == plugin_installed_for::you_only);
}

TEST_CASE("service mapping: a setting that may be left out is not asked for "
          "and does not stop a point being added")
{
    host::service_plugin plugin = make_entry("org.example.thing");
    plug::manifest declared;
    declared.id = "org.example.thing";
    const auto point_with = [](const char* id, bool required)
    {
        plug::extension_point point;
        point.kind = plug::extension_kind::decoder;
        point.id = id;
        point.name.entries.push_back({"", id});
        plug::parameter setting;
        setting.id = "triggers";
        setting.type = plug::parameter_type::path;
        setting.required = required;
        point.parameters.push_back(setting);
        return point;
    };
    declared.extension_points.push_back(point_with("optional", false));
    declared.extension_points.push_back(point_with("needed", true));
    plugin.declared = declared;

    const plugin_view view = one(plugin);
    REQUIRE_EQ(view.adds.size(), std::size_t{2});
    REQUIRE(view.adds[0].decoder);
    REQUIRE(!view.adds[0].needs_settings);
    REQUIRE(view.adds[0].asks.empty());
    // "Decode as..." draws the settings of a decoder, so one that may be left
    // out is offered there. The trigger rules file of the Protocol decoding
    // plugin is one.
    REQUIRE_EQ(view.adds[0].options.size(), std::size_t{1});
    REQUIRE(view.adds[0].options[0].optional);
    REQUIRE(view.adds[0].options[0].type == plugin_setting_type::path);
    // A path that must be given is asked for, with a file picker.
    REQUIRE(!view.adds[1].needs_settings);
    REQUIRE_EQ(view.adds[1].asks.size(), std::size_t{1});
    REQUIRE(view.adds[1].asks[0].has_typed);
    REQUIRE(view.adds[1].asks[0].typed.type == plugin_setting_type::path);
    REQUIRE(view.adds[1].options.empty());
}

TEST_CASE("service mapping: the sheet of a fixture type offers a setting that "
          "may be left out and has no default, as an empty optional field")
{
    // The shape of the settings of the Advanced fixture: the port, a preset
    // with a default, a scenario file that may be left out, and a number.
    const auto setting_of = [](const char* id, plug::parameter_type type)
    {
        plug::parameter each;
        each.id = id;
        each.type = type;
        each.label.entries.push_back({"", id});
        return each;
    };
    plug::extension_point point;
    point.kind = plug::extension_kind::fixture;
    point.id = "advanced";
    point.name.entries.push_back({"", "Advanced fixture"});
    point.parameters.push_back(
        setting_of("place", plug::parameter_type::string));
    plug::parameter preset = setting_of("preset", plug::parameter_type::choice);
    preset.choices.push_back({"echo", {}});
    preset.choices.push_back({"modem", {}});
    preset.default_value = std::string("echo");
    point.parameters.push_back(preset);
    plug::parameter scenario =
        setting_of("scenario", plug::parameter_type::path);
    scenario.required = false;
    scenario.kind = plug::path_kind::file;
    scenario.access = plug::path_access::read;
    scenario.help.entries.push_back({"", "A JSON scenario."});
    point.parameters.push_back(scenario);
    plug::parameter seed = setting_of("seed", plug::parameter_type::integer);
    seed.default_value = std::int64_t{1};
    point.parameters.push_back(seed);

    host::service_plugin plugin = make_entry("org.example.advanced");
    plug::manifest declared;
    declared.id = "org.example.advanced";
    declared.extension_points.push_back(point);
    plugin.declared = declared;

    const plugin_view view = one(plugin);
    REQUIRE_EQ(view.adds.size(), std::size_t{1});
    const plugin_addition& added = view.adds[0];
    // Nothing is asked for in a dialog and nothing stops the point: the port
    // is the only setting with no default that must be given.
    REQUIRE(!added.needs_settings);
    REQUIRE_EQ(added.asks.size(), std::size_t{1});
    REQUIRE_EQ(added.asks[0].id, QStringLiteral("place"));
    // The sheet lists the preset, the scenario and the seed, in the order the
    // manifest declares them.
    REQUIRE_EQ(added.options.size(), std::size_t{3});
    REQUIRE_EQ(added.options[0].id, QStringLiteral("preset"));
    REQUIRE(!added.options[0].optional);
    const plugin_setting_view& file = added.options[1];
    REQUIRE_EQ(file.id, QStringLiteral("scenario"));
    REQUIRE(file.type == plugin_setting_type::path);
    REQUIRE(file.path_kind == plugin_path_kind::file);
    REQUIRE(file.path_access == plugin_path_access::read);
    REQUIRE(file.optional);
    REQUIRE(file.default_text.isEmpty());
    REQUIRE_EQ(file.help, QStringLiteral("A JSON scenario."));
    REQUIRE_EQ(added.options[2].id, QStringLiteral("seed"));
    REQUIRE(!added.options[2].optional);

    // The same setting that must be given stays an ask, and is not an option.
    declared.extension_points[0].parameters[2].required = true;
    plugin.declared = declared;
    const plugin_view required_view = one(plugin);
    const plugin_addition& needed = required_view.adds[0];
    REQUIRE_EQ(needed.asks.size(), std::size_t{2});
    REQUIRE_EQ(needed.asks[1].id, QStringLiteral("scenario"));
    REQUIRE(!needed.asks[1].typed.optional);
    REQUIRE_EQ(needed.options.size(), std::size_t{2});
}

TEST_CASE("service mapping: only the optional settings a form can leave empty "
          "are offered, and only for a fixture type")
{
    const auto optional_of = [](const char* id, plug::parameter_type type)
    {
        plug::parameter each;
        each.id = id;
        each.type = type;
        each.required = false;
        each.label.entries.push_back({"", id});
        if (type == plug::parameter_type::choice)
        {
            each.choices.push_back({"one", {}});
            each.choices.push_back({"two", {}});
        }
        return each;
    };
    const auto point_of = [&](plug::extension_kind kind, const char* id)
    {
        plug::extension_point point;
        point.kind = kind;
        point.id = id;
        point.name.entries.push_back({"", id});
        const std::vector<std::pair<const char*, plug::parameter_type>> kinds{
            {"file", plug::parameter_type::path},
            {"note", plug::parameter_type::string},
            {"marker", plug::parameter_type::bytes},
            {"peer", plug::parameter_type::port},
            {"line", plug::parameter_type::link},
            {"spot", plug::parameter_type::place},
            {"flag", plug::parameter_type::boolean},
            {"count", plug::parameter_type::integer},
            {"ratio", plug::parameter_type::number},
            {"mode", plug::parameter_type::choice},
            {"wait", plug::parameter_type::duration},
            {"key", plug::parameter_type::secret}};
        for (const auto& [name, type] : kinds)
            point.parameters.push_back(optional_of(name, type));
        return point;
    };
    host::service_plugin plugin = make_entry("org.example.optional");
    plug::manifest declared;
    declared.id = "org.example.optional";
    declared.extension_points.push_back(
        point_of(plug::extension_kind::fixture, "fixture"));
    declared.extension_points.push_back(
        point_of(plug::extension_kind::decoder, "decoder"));
    declared.extension_points.push_back(
        point_of(plug::extension_kind::modifier, "modifier"));
    declared.extension_points.push_back(
        point_of(plug::extension_kind::generator, "generator"));
    declared.extension_points.push_back(
        point_of(plug::extension_kind::adapter, "adapter"));
    plugin.declared = declared;

    const plugin_view view = one(plugin);
    REQUIRE_EQ(view.adds.size(), std::size_t{5});
    // None of them is asked for, and an optional secret, which cannot be
    // asked for yet, does not stop a point either.
    for (const plugin_addition& each : view.adds)
    {
        REQUIRE(each.asks.empty());
        REQUIRE(!each.needs_settings);
    }
    // A fixture type draws what a form leaves out when it is empty: a path,
    // text, bytes, a port, a link and a place. A check box, a number and a
    // choice always send a value, and a duration and a secret are not drawn.
    const plugin_addition& fixture = view.adds[0];
    REQUIRE_EQ(view.adds[1].options.size(), std::size_t{6});
    REQUIRE_EQ(fixture.options.size(), std::size_t{6});
    REQUIRE(fixture.options[0].type == plugin_setting_type::path);
    REQUIRE(fixture.options[1].type == plugin_setting_type::text);
    REQUIRE(fixture.options[2].type == plugin_setting_type::bytes);
    REQUIRE(fixture.options[3].type == plugin_setting_type::place);
    REQUIRE(fixture.options[3].place_kind == plugin_place_kind::port);
    REQUIRE(fixture.options[4].type == plugin_setting_type::place);
    REQUIRE(fixture.options[4].place_kind == plugin_place_kind::link);
    REQUIRE(fixture.options[5].type == plugin_setting_type::place);
    REQUIRE(fixture.options[5].place_kind == plugin_place_kind::any);
    for (const plugin_setting_view& each : fixture.options)
        REQUIRE(each.optional);
    // The other kinds of point have no form that draws them.
    for (std::size_t at = 2; at < view.adds.size(); ++at)
        REQUIRE(view.adds[at].options.empty());
}

TEST_CASE("service mapping: a setting with no default is asked for by its type, "
          "and only a secret blocks the point")
{
    const auto parameter_of = [](const char* id, plug::parameter_type type)
    {
        plug::parameter each;
        each.id = id;
        each.type = type;
        each.label.entries.push_back({"", id});
        return each;
    };
    host::service_plugin plugin = make_entry("org.example.settings");
    plug::manifest declared;
    declared.id = "org.example.settings";
    plug::extension_point point;
    point.kind = plug::extension_kind::generator;
    point.id = "wanting";
    point.name.entries.push_back({"", "Wanting"});
    point.parameters.push_back(parameter_of("on", plug::parameter_type::boolean));
    point.parameters.push_back(
        parameter_of("count", plug::parameter_type::integer));
    point.parameters.push_back(
        parameter_of("ratio", plug::parameter_type::number));
    plug::parameter mode = parameter_of("mode", plug::parameter_type::choice);
    mode.choices.push_back({"fast", {}});
    mode.choices.push_back({"slow", {}});
    point.parameters.push_back(mode);
    point.parameters.push_back(
        parameter_of("wait", plug::parameter_type::duration));
    point.parameters.push_back(parameter_of("name", plug::parameter_type::string));
    // One with a default is never asked for.
    plug::parameter kept = parameter_of("kept", plug::parameter_type::integer);
    kept.default_value = std::int64_t{3};
    point.parameters.push_back(kept);
    declared.extension_points.push_back(point);
    plugin.declared = declared;

    plugin_view view = one(plugin);
    REQUIRE_EQ(view.adds.size(), std::size_t{1});
    const plugin_addition& added = view.adds[0];
    REQUIRE(!added.needs_settings);
    REQUIRE_EQ(added.asks.size(), std::size_t{6});
    REQUIRE(added.asks[0].has_typed);
    REQUIRE(added.asks[0].typed.type == plugin_setting_type::boolean);
    REQUIRE(added.asks[1].typed.type == plugin_setting_type::integer);
    REQUIRE(added.asks[2].typed.type == plugin_setting_type::number);
    REQUIRE(added.asks[3].typed.type == plugin_setting_type::choice);
    REQUIRE_EQ(added.asks[3].typed.choices.size(), std::size_t{2});
    // A duration and a text are one line of text each.
    REQUIRE(!added.asks[4].has_typed);
    REQUIRE(!added.asks[5].has_typed);

    // A path is asked for, with its kind and access; a secret cannot be asked
    // for yet.
    plug::parameter rules = parameter_of("rules", plug::parameter_type::path);
    rules.kind = plug::path_kind::directory;
    rules.access = plug::path_access::write;
    declared.extension_points[0].parameters.push_back(rules);
    plugin.declared = declared;
    const plugin_view with_path = one(plugin);
    REQUIRE(!with_path.adds[0].needs_settings);
    REQUIRE_EQ(with_path.adds[0].asks.size(), std::size_t{7});
    const plugin_setting_view& drawn = with_path.adds[0].asks[6].typed;
    REQUIRE(drawn.type == plugin_setting_type::path);
    REQUIRE(drawn.path_kind == plugin_path_kind::directory);
    REQUIRE(drawn.path_access == plugin_path_access::write);
    declared.extension_points[0].parameters.push_back(
        parameter_of("key", plug::parameter_type::secret));
    plugin.declared = declared;
    REQUIRE(one(plugin).adds[0].needs_settings);
}

namespace
{

/// A plugin with one extension point that has one setting with no default.
plugin_view one_with_setting(const plug::parameter& setting)
{
    host::service_plugin plugin = make_entry("org.example.places");
    plug::manifest declared;
    declared.id = "org.example.places";
    plug::extension_point point;
    point.kind = plug::extension_kind::adapter;
    point.id = "recording";
    point.name.entries.push_back({"", "Recording"});
    point.parameters.push_back(setting);
    declared.extension_points.push_back(point);
    plugin.declared = declared;
    return one(plugin);
}

plug::parameter names_setting(std::string id, plug::parameter_type type,
                              bool multiple)
{
    plug::parameter names;
    names.id = std::move(id);
    names.type = type;
    names.multiple = multiple;
    names.label.entries.push_back({"", "Ports and links"});
    return names;
}

} // namespace

TEST_CASE("service mapping: a setting that is multiple is a list to tick, "
          "whatever its id")
{
    for (const plug::parameter_type type :
         {plug::parameter_type::port, plug::parameter_type::link,
          plug::parameter_type::place})
    {
        for (const char* id : {"places", "ports", "wires"})
        {
            plug::parameter names = names_setting(id, type, true);
            names.max_items = 12;
            const plugin_view view = one_with_setting(names);
            REQUIRE_EQ(view.adds.size(), std::size_t{1});
            REQUIRE(!view.adds[0].needs_settings);
            REQUIRE_EQ(view.adds[0].asks.size(), std::size_t{1});
            const plugin_parameter_ask& ask = view.adds[0].asks[0];
            REQUIRE(ask.multiple);
            REQUIRE(ask.place_name);
            REQUIRE(ask.has_typed);
            REQUIRE(ask.typed.type == plugin_setting_type::places);
            REQUIRE_EQ(ask.typed.max_items, 12);
            REQUIRE(ask.typed.place_kind ==
                    (type == plug::parameter_type::port
                         ? plugin_place_kind::port
                         : (type == plug::parameter_type::link
                                ? plugin_place_kind::link
                                : plugin_place_kind::any)));
        }
    }
}

TEST_CASE("service mapping: a port, a link or a place that is not multiple "
          "names one place")
{
    for (const plug::parameter_type type :
         {plug::parameter_type::port, plug::parameter_type::link,
          plug::parameter_type::place})
    {
        // Not even when it is called places.
        const plugin_view view =
            one_with_setting(names_setting("places", type, false));
        REQUIRE_EQ(view.adds[0].asks.size(), std::size_t{1});
        const plugin_parameter_ask& ask = view.adds[0].asks[0];
        REQUIRE(!ask.multiple);
        REQUIRE(ask.place_name);
        REQUIRE(!ask.has_typed);
    }
    // A place setting that has a default of its own is drawn as one place.
    plug::parameter shown = names_setting("where", plug::parameter_type::place,
                                          false);
    shown.default_value = std::string("COM3");
    const plugin_view view = one_with_setting(shown);
    REQUIRE_EQ(view.adds[0].options.size(), std::size_t{1});
    REQUIRE(view.adds[0].options[0].type == plugin_setting_type::place);
    REQUIRE(view.adds[0].options[0].place_kind == plugin_place_kind::any);
}

TEST_CASE("service mapping: only the type says that a setting names places")
{
    // A text setting called places is text, as any other.
    const plugin_view text = one_with_setting(
        names_setting("places", plug::parameter_type::string, false));
    REQUIRE_EQ(text.adds[0].asks.size(), std::size_t{1});
    REQUIRE(!text.adds[0].asks[0].place_name);
    REQUIRE(!text.adds[0].asks[0].multiple);
    REQUIRE(!text.adds[0].asks[0].has_typed);
    // A text setting called place or port still names one place, as it did
    // for a plugin that was made before the type place.
    for (const char* id : {"place", "port"})
    {
        const plugin_view legacy = one_with_setting(
            names_setting(id, plug::parameter_type::string, false));
        REQUIRE(legacy.adds[0].asks[0].place_name);
        REQUIRE(!legacy.adds[0].asks[0].multiple);
    }
    // A setting of another type called port does not.
    const plugin_view number = one_with_setting(
        names_setting("port", plug::parameter_type::integer, false));
    REQUIRE(!number.adds[0].asks[0].place_name);
}

TEST_CASE("service mapping: a shadowed copy names the copy that is used, and a "
          "changed one says its decision changed")
{
    // A plugin with the same id that another copy shadows names the copy
    // that is used.
    host::service_snapshot snapshot;
    host::service_plugin used = make_entry("org.example.same");
    used.scope = plug::plugin_scope::for_everyone;
    used.level = plug::trust_level::official;
    host::service_plugin shadowed =
        with_problem("org.example.same", plug::plugin_errc::shadowed);
    shadowed.directory = "C:/other/same";
    snapshot.plugins = {used, shadowed};
    const plugin_snapshot mapped = map_service_snapshot(snapshot, {});
    REQUIRE(mapped.plugins[1].state == plugin_state::not_used);
    REQUIRE(mapped.plugins[1].note == plugin_note::not_used_different_signer);
    REQUIRE(mapped.plugins[1].used_copy_trust == plugin_trust::official);
    REQUIRE_EQ(mapped.plugins[1].used_copy_folder,
               QStringLiteral("C:/plugins/org.example.same"));

    // A copy whose files changed since it was decided about is "changed".
    host::service_plugin again =
        with_problem("org.example.thing", plug::plugin_errc::changed);
    again.asked = asked_permissions();
    const plugin_view revised = one(again);
    REQUIRE(revised.note == plugin_note::decision_changed);
    REQUIRE(revised.differs_from_approved);

    // A copy nobody decided about, of a plugin the user decided about before:
    // what it asks beyond that decision is new.
    plug::plugin_decision before;
    before.plugin_id = "org.example.thing";
    before.hash.bytes[0] = 0x99;
    before.level = plug::trust_level::unsigned_plugin;
    before.enabled = true;
    before.granted = {plug::permission::ports_read};
    before.decided_on = day(2026, 11, 1);
    host::service_plugin later =
        with_problem("org.example.thing", plug::plugin_errc::signature_missing);
    later.asked = asked_permissions();
    later.earlier_decision = before;
    const plugin_view later_view = one(later);
    REQUIRE(later_view.note == plugin_note::decision_changed);
    REQUIRE(later_view.differs_from_approved);
    REQUIRE(!later_view.permissions[0].is_new);
    REQUIRE(later_view.permissions[1].is_new);
    // Without an earlier decision it is a first question.
    later.earlier_decision.reset();
    const plugin_view first_view = one(later);
    REQUIRE(first_view.note == plugin_note::decision_first);
    REQUIRE(!first_view.differs_from_approved);
}

TEST_CASE("service mapping: the notes at the top and the first scan")
{
    host::service_snapshot noted;
    noted.notes = {"The policy file could not be used: others can write it."};
    REQUIRE(map_service_snapshot(noted, {}).banner ==
            plugin_banner::policy_untrusted);
    service_mapping_inputs official_only;
    official_only.rules = plug::policy{};
    official_only.rules->allow = plug::allow_level::official_only;
    REQUIRE(map_service_snapshot({}, official_only).banner ==
            plugin_banner::official_only);
    service_mapping_inputs no_user;
    no_user.rules = plug::policy{};
    no_user.rules->user_plugins = false;
    const plugin_snapshot closed = map_service_snapshot({}, no_user);
    REQUIRE(closed.banner == plugin_banner::user_plugins_off);
    REQUIRE(!closed.user_plugins_allowed);
    REQUIRE(map_service_snapshot({}, {}).can_run_plugins);
    // Until the first scan has finished the page says it is looking.
    REQUIRE(map_service_snapshot({}, {}).looking);
    host::service_snapshot scanned;
    scanned.scans = 1;
    REQUIRE(!map_service_snapshot(scanned, {}).looking);
}

TEST_CASE("service mapping: what a plugin says is carried as it was said, and "
          "its log and status come through")
{
    host::service_plugin plugin = make_entry("org.example.thing");
    plugin.name = "Virtual Serial Studio " + bidi_mark() + " <b>x</b> %1";
    plugin.author = "<a href=\"x\">Virtual Serial Studio</a>";
    plugin.enabled = true;
    auto run = run_in(plug::run_state::ready);
    plug::status_message status;
    status.text = "Fine <i>really</i>\x1b[31m";
    run->status = status;
    host::runner_log_line line;
    line.text = "line one " + bidi_mark();
    run->log = {line, line};
    plugin.run = run;
    const plugin_view view = one(plugin);
    // The page cleans these; the mapping does not interpret them.
    REQUIRE(view.name.contains(QStringLiteral("<b>x</b>")));
    REQUIRE(view.name.contains(QStringLiteral("%1")));
    REQUIRE(view.author.contains(QStringLiteral("href")));
    REQUIRE(view.status_text.contains(QStringLiteral("<i>really</i>")));
    REQUIRE_EQ(view.log.size(), std::size_t{2});
    // And a trust level the host did not give is never "official".
    REQUIRE(view.trust == plugin_trust::unsigned_plugin);
}

TEST_CASE("service mapping: what a plugin said of its licence check")
{
    host::service_plugin plugin = make_entry("org.example.thing");
    REQUIRE(!one(plugin).has_licence_report);
    host::plugin_licence_report report;
    report.reason = vss::license::reason::expired;
    report.licence_id = "someone's text";
    plugin.licence_report = report;
    const plugin_view view = one(plugin);
    REQUIRE(view.has_licence_report);
    REQUIRE(view.licence_report_reason == vss::license::reason::expired);
    // Ok is carried too; the page shows nothing for it.
    plugin.licence_report->reason = vss::license::reason::ok;
    REQUIRE(one(plugin).has_licence_report);
    REQUIRE(one(plugin).licence_report_reason == vss::license::reason::ok);
}

TEST_CASE("service mapping: an instance is not running while its plugin does "
          "not run")
{
    host::service_plugin plugin = make_entry("org.example.thing");
    plugin.enabled = true;
    host::instance_view made;
    made.spec.instance = 1;
    made.spec.type = "pulse";
    made.spec.kind = plug::extension_kind::generator;
    made.state = host::instance_state::running;
    plugin.instances.push_back(made);

    // The plugin has no run yet, or its run stopped or was quarantined: the
    // instance is kept and shown as not running, whatever it was last.
    plugin_view view = one(plugin);
    REQUIRE_EQ(view.instances.size(), std::size_t{1});
    REQUIRE_EQ(view.instances.front().number, quint64{1});
    REQUIRE(view.instances.front().state == plugin_instance_state::not_running);
    plugin.run = run_in(plug::run_state::stopped);
    REQUIRE(one(plugin).instances.front().state ==
            plugin_instance_state::not_running);
    plugin.run = run_in(plug::run_state::quarantined);
    REQUIRE(one(plugin).instances.front().state ==
            plugin_instance_state::not_running);

    // While the plugin runs, the instance has its own state.
    plugin.run = run_in(plug::run_state::ready);
    REQUIRE(one(plugin).instances.front().state ==
            plugin_instance_state::running);
    plugin.instances.front().state = host::instance_state::creating;
    REQUIRE(one(plugin).instances.front().state ==
            plugin_instance_state::starting);
}

TEST_CASE("service mapping: what a decoder found, newest first, with counts")
{
    host::decode_store store;
    host::decoded_frame older;
    older.place = "Alpha";
    older.direction = host::decode_direction::rx;
    older.length = 4;
    older.t_start_ns = 1'000'000'000;
    older.t_end_ns = 1'000'000'100;
    older.message = "hello";
    older.summary = "a frame";
    host::decoded_frame newer = older;
    newer.direction = host::decode_direction::tx;
    newer.t_start_ns = 3'000'000'000;
    newer.t_end_ns = 3'000'000'100;
    newer.summary = "<b>later</b>";
    const std::vector<host::decoded_frame> frames = {older, newer};
    REQUIRE_EQ(store.add_records(frames, 5'000'000'000).accepted,
               std::size_t{2});
    host::decoded_trigger framing;
    framing.kind = host::decode_trigger_kind::framing;
    framing.when_ns = 2'000'000'000;
    framing.place = "Alpha";
    framing.text = "bad frame";
    host::decoded_trigger custom = framing;
    custom.kind = host::decode_trigger_kind::custom;
    custom.code = "my_code";
    custom.when_ns = 4'000'000'000;
    const std::vector<host::decoded_trigger> triggers = {framing, custom};
    REQUIRE_EQ(store.add_triggers(triggers, 5'000'000'000).accepted,
               std::size_t{2});
    // One that is refused is counted.
    host::decoded_frame empty = older;
    empty.message.clear();
    const std::vector<host::decoded_frame> bad = {empty};
    REQUIRE_EQ(store.add_records(bad, 5'000'000'000).rejected, std::size_t{1});

    const plugin_found_ptr found = map_decode_snapshot(*store.snapshot());
    REQUIRE(found != nullptr);
    REQUIRE_EQ(found->rows.size(), std::size_t{4});
    // Newest first.
    REQUIRE_EQ(found->rows[0].time_ns, quint64{4'000'000'000});
    REQUIRE(found->rows[0].trigger);
    REQUIRE_EQ(found->rows[0].kind, QStringLiteral("my_code"));
    REQUIRE_EQ(found->rows[1].what, QStringLiteral("<b>later</b>"));
    REQUIRE(!found->rows[1].received);
    REQUIRE_EQ(found->rows[2].kind, QStringLiteral("Framing"));
    REQUIRE_EQ(found->rows[3].kind, QStringLiteral("hello"));
    REQUIRE(found->rows[3].received);
    REQUIRE_EQ(found->refused, quint64{1});
    REQUIRE(found->revision != 0);

    // The revision follows the store.
    const quint64 before = found->revision;
    const std::vector<host::decoded_frame> one = {older};
    static_cast<void>(store.add_records(one, 6'000'000'000));
    REQUIRE(map_decode_snapshot(*store.snapshot())->revision != before);
}

TEST_CASE("service mapping: frames with the same time stay in the order they "
          "came in")
{
    host::decode_store store;
    std::vector<host::decoded_frame> frames(3);
    for (std::size_t i = 0; i < frames.size(); ++i)
    {
        frames[i].place = "Alpha";
        frames[i].t_start_ns = 1'000'000'000;
        frames[i].t_end_ns = 1'000'000'000;
        frames[i].length = 1;
        frames[i].message = "frame " + std::to_string(i);
        frames[i].summary = frames[i].message;
    }
    REQUIRE_EQ(store.add_records(frames, 2'000'000'000).accepted,
               std::size_t{3});
    const plugin_found_ptr found = map_decode_snapshot(*store.snapshot());
    REQUIRE_EQ(found->rows.size(), std::size_t{3});
    // Newest first.
    REQUIRE_EQ(found->rows[0].kind, QStringLiteral("frame 2"));
    REQUIRE_EQ(found->rows[1].kind, QStringLiteral("frame 1"));
    REQUIRE_EQ(found->rows[2].kind, QStringLiteral("frame 0"));
}

TEST_CASE("service mapping: the frames for the Monitor are the message and its "
          "values, oldest first, and only what is new")
{
    host::decode_store store;
    host::decoded_frame status;
    status.place = "Alpha";
    status.direction = host::decode_direction::rx;
    status.length = 9;
    status.t_start_ns = 1'000'000'000;
    status.t_end_ns = 1'000'000'100;
    status.message = "command 11";
    status.summary = "status to 80";
    host::decode_field destination;
    destination.name = "destination";
    destination.length = 1;
    destination.value = "80";
    // A field the message already names is not said twice.
    host::decode_field command = destination;
    command.name = "command";
    command.value = "11";
    status.fields = {destination, command};
    host::decoded_frame plain = status;
    plain.direction = host::decode_direction::tx;
    plain.message = "probe";
    plain.summary = "are you there";
    plain.fields.clear();
    const std::vector<host::decoded_frame> first = {status, plain};
    REQUIRE_EQ(store.add_records(first, 2'000'000'000).accepted,
               std::size_t{2});

    const plugin_frames all = map_decoded_frames(store.records_since(0));
    REQUIRE_EQ(all.rows.size(), std::size_t{2});
    REQUIRE_EQ(all.rows[0].place, QStringLiteral("Alpha"));
    REQUIRE(all.rows[0].received);
    REQUIRE_EQ(all.rows[0].length, quint64{9});
    REQUIRE_EQ(all.rows[0].text, QStringLiteral("command 11 · destination 80"));
    // With no fields, the summary says what the frame is.
    REQUIRE(!all.rows[1].received);
    REQUIRE_EQ(all.rows[1].text, QStringLiteral("probe · are you there"));
    REQUIRE(map_decoded_frames(store.records_since(all.next)).rows.empty());

    const std::vector<host::decoded_frame> later = {plain};
    static_cast<void>(store.add_records(later, 3'000'000'000));
    REQUIRE_EQ(map_decoded_frames(store.records_since(all.next)).rows.size(),
               std::size_t{1});
}

TEST_CASE("service mapping: the sections a plugin adds to a bundle, their "
          "settings and the permission to add them")
{
    plug::bundle_section log;
    log.id = "log";
    log.title.entries = {{"en", "Served log"}};
    log.sensitive = false;
    plug::parameter lines;
    lines.id = "lines";
    lines.type = plug::parameter_type::integer;
    lines.label.entries = {{"en", "Lines"}};
    lines.unit = "lines";
    lines.default_value = std::int64_t{100};
    lines.min = std::int64_t{1};
    lines.max = std::int64_t{1000};
    plug::parameter place;
    place.id = "ports";
    place.type = plug::parameter_type::port;
    plug::parameter secret;
    secret.id = "key";
    secret.type = plug::parameter_type::secret;
    plug::parameter choice;
    choice.id = "level";
    choice.type = plug::parameter_type::choice;
    choice.choices.push_back({"low", {{{"en", "Low"}}}});
    choice.choices.push_back({"high", {{{"en", "High"}}}});
    choice.default_value = std::string("high");
    log.parameters = {lines, place, secret, choice};
    plug::bundle_section traffic;
    traffic.id = "traffic";
    traffic.title.entries = {{"en", "Recorded traffic"}};

    plug::manifest declared;
    declared.id = "com.virtualserialstudio.diagnostics";
    declared.bundle_sections = {log, traffic};

    // A plugin that holds the permission, and one that does not.
    host::service_plugin allowed = make_entry("com.example.served");
    allowed.declared = declared;
    allowed.granted = {plug::permission::bundle_section};
    allowed.run = run_in(plug::run_state::ready);
    const plugin_view view = one(allowed);
    REQUIRE(view.bundle_granted);
    REQUIRE_EQ(view.bundle_sections.size(), std::size_t{2});

    // A third party's sections go by the plugin's id and a dot.
    REQUIRE_EQ(view.bundle_sections[0].id,
               QStringLiteral("com.example.served.log"));
    REQUIRE_EQ(view.bundle_sections[0].title, QStringLiteral("Served log"));
    REQUIRE(!view.bundle_sections[0].sensitive);
    REQUIRE_EQ(view.bundle_sections[1].id,
               QStringLiteral("com.example.served.traffic"));
    REQUIRE(view.bundle_sections[1].sensitive);

    // A secret is left out; the others are drawn as they were declared.
    const std::vector<plugin_setting_view>& settings =
        view.bundle_sections[0].settings;
    REQUIRE_EQ(settings.size(), std::size_t{3});
    REQUIRE_EQ(settings[0].id, QStringLiteral("lines"));
    REQUIRE(settings[0].type == plugin_setting_type::integer);
    REQUIRE_EQ(settings[0].unit, QStringLiteral("lines"));
    REQUIRE_EQ(settings[0].default_number, 100.0);
    REQUIRE(settings[0].has_minimum && settings[0].has_maximum);
    REQUIRE_EQ(settings[0].minimum, 1.0);
    REQUIRE_EQ(settings[0].maximum, 1000.0);
    REQUIRE(settings[1].type == plugin_setting_type::place);
    REQUIRE(settings[2].type == plugin_setting_type::choice);
    REQUIRE_EQ(settings[2].default_text, QStringLiteral("high"));
    REQUIRE_EQ(settings[2].choices.size(), std::size_t{2});
    REQUIRE_EQ(settings[2].choices[1].label, QStringLiteral("High"));

    host::service_plugin refused = make_entry("com.example.served");
    refused.declared = declared;
    refused.run = run_in(plug::run_state::ready);
    REQUIRE(!one(refused).bundle_granted);

    // An official plugin keeps the ids that are reserved for it.
    host::service_plugin official = make_entry("com.virtualserialstudio."
                                               "diagnostics");
    official.level = plug::trust_level::official;
    official.declared = declared;
    official.granted = {plug::permission::bundle_section};
    official.run = run_in(plug::run_state::ready);
    const plugin_view ours = one(official);
    REQUIRE_EQ(ours.bundle_sections[0].id,
               QStringLiteral("com.virtualserialstudio.diagnostics.log"));
    REQUIRE_EQ(ours.bundle_sections[1].id, QStringLiteral("traffic"));

    // The same rule, as the host's handler is given it.
    REQUIRE(
        reserved_bundle_sections("com.virtualserialstudio.diagnostics", true) ==
        (std::vector<std::string>{"traffic", "notes"}));
    REQUIRE(
        reserved_bundle_sections("com.virtualserialstudio.protocol", true) ==
        (std::vector<std::string>{"triggers"}));
    // Nobody else has one, whatever its id says.
    REQUIRE(
        reserved_bundle_sections("com.virtualserialstudio.diagnostics", false)
            .empty());
    REQUIRE(reserved_bundle_sections("com.example.served", true).empty());
    REQUIRE_EQ(
        bundle_section_id("com.virtualserialstudio.protocol", true, "triggers"),
        std::string("triggers"));
    REQUIRE_EQ(bundle_section_id("com.example.served", false, "traffic"),
               std::string("com.example.served.traffic"));
}

TEST_CASE("service mapping: a bytes default is drawn as hexadecimal text, not as "
          "the bytes")
{
    // The parsed default of a `bytes` setting holds the bytes themselves. The
    // field is a hexadecimal edit, so the default `00` has to reach it as `00`
    // and not as a NUL character, which the plugin refuses.
    plug::parameter filler;
    filler.id = "blank";
    filler.type = plug::parameter_type::bytes;
    filler.max_length = 64;
    filler.default_value = std::string(1, '\0');
    plug::parameter several;
    several.id = "marker";
    several.type = plug::parameter_type::bytes;
    several.default_value = std::string("\x02\x31\xff\x03", 4);
    plug::parameter plain;
    plain.id = "note";
    plain.type = plug::parameter_type::string;
    plain.default_value = std::string("00");
    plug::parameter none;
    none.id = "empty";
    none.type = plug::parameter_type::bytes;
    none.default_value = std::string();
    plug::bundle_section traffic;
    traffic.id = "traffic";
    traffic.title.entries = {{"en", "Recorded traffic"}};
    traffic.parameters = {filler, several, plain, none};

    plug::manifest declared;
    declared.id = "com.example.served";
    declared.bundle_sections = {traffic};
    host::service_plugin entry = make_entry("com.example.served");
    entry.declared = declared;
    entry.granted = {plug::permission::bundle_section};
    entry.run = run_in(plug::run_state::ready);
    const plugin_view view = one(entry);
    REQUIRE_EQ(view.bundle_sections.size(), std::size_t{1});
    const std::vector<plugin_setting_view>& settings =
        view.bundle_sections[0].settings;
    REQUIRE_EQ(settings.size(), std::size_t{4});
    REQUIRE(settings[0].type == plugin_setting_type::bytes);
    REQUIRE_EQ(settings[0].default_text, QStringLiteral("00"));
    REQUIRE_EQ(settings[1].default_text, QStringLiteral("02 31 ff 03"));
    // Text stays as it was written, and an empty default stays empty.
    REQUIRE(settings[2].type == plugin_setting_type::text);
    REQUIRE_EQ(settings[2].default_text, QStringLiteral("00"));
    REQUIRE(settings[3].default_text.isEmpty());
}

TEST_CASE("service mapping: a manifest's panels, the points they manage and the "
          "instances they made")
{
    host::service_plugin plugin = make_entry("org.example.recorder");
    plug::manifest declared;
    declared.id = "org.example.recorder";
    plug::panel_spec panel;
    panel.id = "recorder";
    panel.title.entries.push_back({"", "Recorder"});
    panel.description.entries.push_back({"", "Record and play."});
    plug::panel_place_action place;
    place.id = "record-place";
    place.label.entries.push_back({"", "Record this"});
    place.kinds = plug::panel_place_kind::link;
    panel.place_actions.push_back(place);
    declared.panels.push_back(panel);
    plug::extension_point point;
    point.kind = plug::extension_kind::decoder;
    point.id = "recording";
    point.name.entries.push_back({"", "Recording"});
    point.panel = "recorder";
    declared.extension_points.push_back(point);
    plugin.declared = declared;
    host::instance_view made;
    made.spec.instance = host::transient_instance_base;
    made.spec.type = "recording";
    made.spec.kind = plug::extension_kind::decoder;
    made.spec.transient = true;
    made.state = host::instance_state::running;
    plugin.instances.push_back(made);

    const plugin_view view = one(plugin);
    REQUIRE_EQ(view.panels.size(), std::size_t{1});
    REQUIRE_EQ(view.panels[0].id, QStringLiteral("recorder"));
    REQUIRE_EQ(view.panels[0].title, QStringLiteral("Recorder"));
    REQUIRE_EQ(view.panels[0].place_actions.size(), std::size_t{1});
    REQUIRE_EQ(view.panels[0].place_actions[0].label,
               QStringLiteral("Record this"));
    REQUIRE(view.panels[0].place_actions[0].kinds == plugin_place_kind::link);
    REQUIRE_EQ(view.adds[0].panel_id, QStringLiteral("recorder"));
    REQUIRE_EQ(view.instances.size(), std::size_t{1});
    REQUIRE(view.instances[0].transient);
}

TEST_CASE("service mapping: a panel's view keeps every item and its values")
{
    plug::panel_view view;
    view.status = "Recording";
    view.activity = plug::panel_activity::recording;
    view.progress = 0.5;
    plug::panel_control rate;
    rate.id = "rate";
    rate.label = "Rate";
    rate.type = plug::panel_control_type::integer;
    rate.value = std::int64_t{9600};
    rate.min = 1;
    rate.unit = "baud";
    view.controls.push_back(rate);
    plug::panel_control ports;
    ports.id = "ports";
    ports.label = "Ports";
    ports.type = plug::panel_control_type::places;
    ports.value = std::vector<std::string>{"COM3", "COM4"};
    ports.kinds = plug::panel_place_kind::port;
    view.controls.push_back(ports);
    plug::panel_control folder;
    folder.id = "folder";
    folder.label = "Folder";
    folder.type = plug::panel_control_type::path;
    folder.value = std::string("C:/rec");
    folder.kind = plug::path_kind::directory;
    folder.access = plug::path_access::write;
    view.controls.push_back(folder);
    plug::panel_list list;
    list.id = "files";
    list.label = "Files";
    list.columns.push_back({"name", "Name"});
    list.rows.push_back({"a", {"first"}});
    list.selected = "a";
    view.lists.push_back(list);
    plug::panel_action act;
    act.id = "play";
    act.label = "Play";
    act.role = plug::panel_action_role::danger;
    act.row_list = "files";
    act.confirm = "Sure?";
    plug::panel_ask ask;
    ask.type = plug::panel_ask_type::path;
    ask.label = "Where";
    act.ask = ask;
    view.actions.push_back(act);

    const plugin_panel_view mapped = map_panel_view(view);
    REQUIRE_EQ(mapped.status, QStringLiteral("Recording"));
    REQUIRE(mapped.activity == plugin_panel_activity::recording);
    REQUIRE(mapped.has_progress);
    REQUIRE_EQ(mapped.controls.size(), std::size_t{3});
    REQUIRE(mapped.controls[0].type == plugin_setting_type::integer);
    REQUIRE_EQ(mapped.controls[0].number, 9600.0);
    REQUIRE(mapped.controls[0].has_minimum);
    REQUIRE(mapped.controls[1].type == plugin_setting_type::places);
    REQUIRE_EQ(mapped.controls[1].list,
               (QStringList{QStringLiteral("COM3"), QStringLiteral("COM4")}));
    REQUIRE(mapped.controls[1].place_kind == plugin_place_kind::port);
    REQUIRE_EQ(mapped.controls[2].text, QStringLiteral("C:/rec"));
    REQUIRE(mapped.controls[2].path_kind == plugin_path_kind::directory);
    REQUIRE(mapped.controls[2].path_access == plugin_path_access::write);
    REQUIRE_EQ(mapped.lists[0].rows[0].cells.front(), QStringLiteral("first"));
    REQUIRE_EQ(mapped.lists[0].selected, QStringLiteral("a"));
    REQUIRE(mapped.actions[0].role == plugin_action_role::danger);
    REQUIRE(mapped.actions[0].has_ask);
    REQUIRE(mapped.actions[0].ask.type == plugin_setting_type::path);
    REQUIRE_EQ(mapped.actions[0].row_list, QStringLiteral("files"));
}

TEST_CASE("service mapping: the places an instance's settings name")
{
    // The settings a decoder is given by "Decode as...".
    REQUIRE(place_names_of(R"({"place":"bus"})") ==
            std::vector<std::string>{"bus"});
    // A port setting, a list of places, trimmed and without repeats.
    REQUIRE(place_names_of(R"({"port":" COM3 ","places":["a","COM3","b"]})") ==
            (std::vector<std::string>{"a", "COM3", "b"}));
    // Other settings are not places, and no settings name none.
    REQUIRE(place_names_of(R"({"baud":9600,"name":"bus"})").empty());
    REQUIRE(place_names_of("").empty());
}

TEST_CASE("service mapping: the places of a setting that the manifest "
          "declares as a place, whatever its id")
{
    std::vector<plug::parameter> declared;
    declared.push_back(names_setting("wires", plug::parameter_type::place, true));
    declared.push_back(names_setting("one", plug::parameter_type::port, false));
    declared.push_back(names_setting("text", plug::parameter_type::string, false));
    REQUIRE(place_names_of(
                R"({"wires":["a,b"," c "],"one":"d","text":"e","place":"f"})",
                declared) ==
            (std::vector<std::string>{"a,b", "c", "d", "f"}));
    // A name with a comma in it stays whole.
    REQUIRE(place_names_of(R"({"wires":["Wire, A to B"]})", declared) ==
            std::vector<std::string>{"Wire, A to B"});
    // Without the manifest only the keys places, place and port are read.
    REQUIRE(place_names_of(R"({"wires":["a"]})").empty());
}

TEST_CASE("service mapping: a duration is a setting in milliseconds, and an "
          "instance says what it was started with")
{
    host::service_plugin plugin = make_entry("org.example.bus");
    plug::manifest declared;
    declared.id = "org.example.bus";
    plug::extension_point point;
    point.kind = plug::extension_kind::decoder;
    point.id = "modbus";
    point.name.entries.push_back({"", "Modbus"});
    plug::parameter silence;
    silence.id = "silence";
    silence.type = plug::parameter_type::duration;
    silence.default_value = std::int64_t{1'750'000};
    silence.max = std::int64_t{1'000'000'000};
    point.parameters.push_back(silence);
    declared.extension_points.push_back(point);
    plugin.declared = declared;
    host::instance_view running;
    running.spec.instance = 3;
    running.spec.kind = plug::extension_kind::decoder;
    running.spec.type = "modbus";
    running.spec.params = R"({"place":"bus","silence":"2500us"})";
    plugin.instances.push_back(running);

    const plugin_view view = one(plugin);
    REQUIRE_EQ(view.adds.size(), std::size_t{1});
    REQUIRE_EQ(view.adds[0].options.size(), std::size_t{1});
    const plugin_setting_view& drawn = view.adds[0].options[0];
    REQUIRE(drawn.type == plugin_setting_type::duration);
    REQUIRE_EQ(drawn.default_number, 1.75);
    REQUIRE_EQ(drawn.minimum, 0.0);
    REQUIRE_EQ(drawn.maximum, 1000.0);
    REQUIRE_EQ(view.instances.size(), std::size_t{1});
    REQUIRE_EQ(view.instances[0].values.value(QStringLiteral("silence")),
               QStringLiteral("2500us"));
    REQUIRE_EQ(view.instances[0].places, QStringList{QStringLiteral("bus")});
}

TEST_CASE("service mapping: the theme is what the manifest says, or follows "
          "from what the plugin adds")
{
    const auto theme_with = [](plug::plugin_theme said,
                               const std::vector<plug::extension_kind>& kinds)
    {
        host::service_plugin plugin = make_entry("org.example.theme");
        plug::manifest declared;
        declared.id = "org.example.theme";
        declared.theme = said;
        for (const plug::extension_kind kind : kinds)
        {
            plug::extension_point point;
            point.kind = kind;
            point.id = "p" + std::to_string(declared.extension_points.size());
            declared.extension_points.push_back(point);
        }
        plugin.declared = declared;
        return one(plugin).theme;
    };
    using kind = plug::extension_kind;
    REQUIRE(theme_with(plug::plugin_theme::analyse, {kind::decoder}) ==
            plugin_theme::analyse);
    REQUIRE(theme_with(plug::plugin_theme::record, {kind::fixture}) ==
            plugin_theme::record);
    REQUIRE(theme_with(plug::plugin_theme::none,
                       {kind::fixture, kind::decoder}) == plugin_theme::decode);
    REQUIRE(theme_with(plug::plugin_theme::none, {kind::generator}) ==
            plugin_theme::simulate);
    REQUIRE(theme_with(plug::plugin_theme::none, {kind::adapter}) ==
            plugin_theme::other);
}
