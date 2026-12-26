//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The pieces the plugin backends share: what a reason code leads to, the
// checks on a public key file, and the fake backend that records requests.
// The real backend is the plugin service's adapter; its mapping and its run
// against a real service are in test_service_mapping.cpp and
// test_service_backend.cpp.
//

#include "backend/engine_studio_backend.hpp"
#include "backend/fake_plugin_backend.hpp"
#include "backend/fake_studio_backend.hpp"
#include "backend/plugin_mapping.hpp"
#include "backend/plugin_places.hpp"

#include <vss/license/sign.hpp>
#include <vss/plugin/trust_store.hpp>
#include <vss/studio/studio.hpp>

#include "qt_wait.hpp"
#include "test_framework.hpp"

#include <QCoreApplication>
#include <QJsonArray>
#include <QMap>
#include <QTemporaryDir>
#include <QTimer>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

using namespace vss::gui;
namespace plug = vss::plugin;
namespace fs = std::filesystem;
namespace signing = vss::license::signing;

namespace
{

fs::path path_of(const QTemporaryDir& dir)
{
    return fs::path(dir.path().toStdWString());
}

void write_file(const fs::path& path, std::string_view content)
{
    std::error_code ignored;
    fs::create_directories(path.parent_path(), ignored);
    std::ofstream out(path, std::ios::binary);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

signing::seed test_seed(std::uint8_t fill)
{
    signing::seed seed{};
    seed.fill(fill);
    return seed;
}

std::string hex_of(const plug::key_bytes& key)
{
    constexpr std::string_view kDigits = "0123456789abcdef";
    std::string out;
    for (const std::uint8_t byte : key)
    {
        out += kDigits[byte >> 4];
        out += kDigits[byte & 0x0f];
    }
    return out;
}

constexpr std::uint8_t kAuthorFill = 0x04;

} // namespace

TEST_CASE("plugin mapping: every reason code leads to one group")
{
    using code = plug::plugin_errc;
    using state = plugin_state;
    struct row
    {
        code reason;
        state expected;
    };
    const row table[] = {
        {code::manifest_invalid, state::cannot_be_used},
        {code::manifest_too_large, state::cannot_be_used},
        {code::manifest_unsupported_version, state::needs_newer_studio},
        {code::too_many, state::cannot_be_used},
        {code::shadowed, state::not_used},
        {code::layout_invalid, state::cannot_be_used},
        {code::file_missing, state::cannot_be_used},
        {code::unlisted_file, state::cannot_be_used},
        {code::signature_missing, state::needs_decision},
        {code::signature_invalid, state::cannot_be_used},
        {code::key_unknown, state::needs_decision},
        {code::changed, state::needs_decision},
        {code::revoked, state::cannot_be_used},
        {code::expired, state::cannot_be_used},
        {code::policy, state::blocked},
        {code::not_licensed, state::needs_licence},
        {code::api_incompatible, state::needs_newer_studio},
        {code::capability_missing, state::needs_newer_studio},
        {code::reserved_id, state::not_used},
        {code::unresponsive, state::stopped},
        {code::misbehaving, state::stopped},
        {code::crashed, state::stopped},
        {code::exited, state::stopped},
        {code::start_failed, state::stopped},
        {code::quarantined, state::stopped},
    };
    for (const row& each : table)
        REQUIRE(state_for_reason(each.reason, false).state == each.expected);
    // The isolation reason depends on whether the user may override it.
    REQUIRE(state_for_reason(code::sandbox_insufficient, true).state ==
            state::needs_isolation);
    REQUIRE(state_for_reason(code::sandbox_insufficient, false).state ==
            state::blocked);
}

TEST_CASE("plugin mapping: a key file is read, checked and compared")
{
    QTemporaryDir dir;
    const fs::path folder = path_of(dir) / "plugins" / "tool";
    fs::create_directories(folder);
    key_check_context context;
    context.plugin_folders = {folder};
    plug::trust_store store;

    const std::string public_key =
        hex_of(signing::public_key_of(test_seed(kAuthorFill)));
    const auto key_json = [&](std::string_view id, std::string_view name)
    {
        return std::string(R"({ "key_id": ")") + std::string(id) +
               R"(", "public_key": ")" + public_key + R"(", "name": ")" +
               std::string(name) + R"(" })";
    };

    const fs::path good = path_of(dir) / "author.vsskey.json";
    write_file(good, key_json("author-1", "Author Name"));
    plug::approved_key approved;
    plugin_key_file_view view =
        read_key_file_view(good, context, store, &approved);
    REQUIRE(view.failure == plugin_key_file_view::problem::none);
    REQUIRE_EQ(view.author, QStringLiteral("Author Name"));
    REQUIRE_EQ(view.key_id, QStringLiteral("author-1"));
    REQUIRE_EQ(view.fingerprint.size(), 16);
    REQUIRE(!view.inside_plugin_folder);
    REQUIRE_EQ(approved.key_id, std::string("author-1"));

    // Inside a plugin's own folder: the page must say so.
    const fs::path inside = folder / "author.vsskey.json";
    write_file(inside, key_json("author-1", "Author Name"));
    view = read_key_file_view(inside, context, store, nullptr);
    REQUIRE(view.failure == plugin_key_file_view::problem::none);
    REQUIRE(view.inside_plugin_folder);

    // Not a key file.
    const fs::path junk = path_of(dir) / "junk.vsskey.json";
    write_file(junk, "not json at all");
    view = read_key_file_view(junk, context, store, nullptr);
    REQUIRE(view.failure == plugin_key_file_view::problem::not_a_key_file);

    // A name with a direction override is refused.
    const fs::path rough = path_of(dir) / "rough.vsskey.json";
    write_file(rough, key_json("author-1", "Author\\u202eName"));
    view = read_key_file_view(rough, context, store, nullptr);
    REQUIRE(view.failure == plugin_key_file_view::problem::text_not_plain);

    // The id of an approved key never changes its key.
    plug::approved_key taken;
    taken.key_id = "author-1";
    taken.public_key = signing::public_key_of(test_seed(0x09));
    taken.name = "Somebody else";
    taken.approved_on = std::chrono::year_month_day{
        std::chrono::year{2026}, std::chrono::month{11}, std::chrono::day{14}};
    REQUIRE(store.approve_key(taken).has_value());
    view = read_key_file_view(good, context, store, nullptr);
    REQUIRE(view.failure == plugin_key_file_view::problem::id_in_use);
}

TEST_CASE("plugin backend: a burst of changes is announced once, and every "
          "request is recorded")
{
    FakePluginBackend backend;
    int announcements = 0;
    QObject::connect(&backend, &PluginBackend::snapshot_changed, &backend,
                     [&announcements] { ++announcements; });
    for (int index = 0; index < 10; ++index)
        backend.set_plugins(fake_plugin_samples());
    REQUIRE_EQ(announcements, 0);
    backend.flush();
    REQUIRE_EQ(announcements, 1);
    REQUIRE_EQ(backend.snapshot()->plugins.size(), fake_plugin_samples().size());

    backend.rescan();
    backend.set_enabled(QStringLiteral("a"), QStringLiteral("b"), true);
    REQUIRE_EQ(backend.requests().size(), std::size_t{2});
    REQUIRE(backend.requests()[1].kind == plugin_request_kind::set_enabled);
    REQUIRE(backend.requests()[1].flag);
}

TEST_CASE("plugin places: ports by name, links by the names of their ends")
{
    FakeStudioBackend studio;
    const auto first = studio.create_virtual_port(
        QStringLiteral("Alpha"), vss::virtual_port_kind::loopback, false);
    const auto second = studio.create_virtual_port(
        QStringLiteral("Beta"), vss::virtual_port_kind::loopback, false);
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    REQUIRE(studio.connect_ports(*first, *second, {}).has_value());
    const auto table = make_plugin_place_table(studio);
    REQUIRE(table != nullptr);
    const std::vector<port_view> ports = studio.ports();
    REQUIRE(!ports.empty());
    for (const port_view& port : ports)
    {
        const auto found = table->find(port.name.toStdString());
        REQUIRE(found != table->end());
        REQUIRE(found->second.kind == vss::plugin::host::place_kind::port);
        REQUIRE_EQ(found->second.tap.endpoints.size(), std::size_t{1});
        REQUIRE_EQ(found->second.tap.endpoints[0], port.id);
        REQUIRE_EQ(found->second.settings, vss::to_label(port.serial));
    }
    int links = 0;
    for (const link_view& link : studio.links())
    {
        if (link.sources.isEmpty() || link.targets.isEmpty())
            continue;
        ++links;
        bool found_link = false;
        for (const auto& each : *table)
        {
            if (each.second.kind == vss::plugin::host::place_kind::link &&
                each.second.tap.link == link.id)
            {
                found_link = true;
                REQUIRE(each.first.find(" - ") != std::string::npos);
                REQUIRE_EQ(each.second.tap.endpoints.size(),
                           static_cast<std::size_t>(link.sources.size() +
                                                    link.targets.size()));
            }
        }
        REQUIRE(found_link);
    }
    REQUIRE(links > 0);
    // A name nobody has is not there.
    REQUIRE(table->find(std::string("no such place")) == table->end());
}

TEST_CASE("plugin places: the ports a plugin may write to are the hub's own "
          "endpoints, by name")
{
    vss::studio_options options;
    vss::studio studio(options);
    EngineStudioBackend backend(studio);
    const auto first = backend.create_virtual_port(
        QStringLiteral("Alpha"), vss::virtual_port_kind::loopback, false);
    const auto second = backend.create_virtual_port(
        QStringLiteral("Beta"), vss::virtual_port_kind::loopback, false);
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    const auto table = make_plugin_endpoint_table(backend, studio.engine());
    REQUIRE(table != nullptr);
    REQUIRE_EQ(table->size(), std::size_t{2});
    const auto alpha = table->find(std::string("Alpha"));
    REQUIRE(alpha != table->end());
    REQUIRE(alpha->second == studio.engine().find_endpoint(*first));
    REQUIRE(table->find(std::string("Beta"))->second ==
            studio.engine().find_endpoint(*second));
    REQUIRE(table->find(std::string("Gamma")) == table->end());
}

TEST_CASE("plugin places: only a port or a link with the same number and a new "
          "name was renamed")
{
    using vss::plugin::host::place_kind;
    const auto place = [](place_kind kind, std::vector<vss::endpoint_id> ports,
                          vss::link_id link = 0)
    {
        vss::plugin::host::capture_place out;
        out.kind = kind;
        out.tap.endpoints = std::move(ports);
        out.tap.link = link;
        return out;
    };
    plugin_place_table before;
    before.emplace("a", place(place_kind::port, {1}));
    before.emplace("b", place(place_kind::port, {2}));
    before.emplace("c", place(place_kind::port, {3}));
    before.emplace("a - b", place(place_kind::link, {1, 2}, 7));
    plugin_place_table after;
    after.emplace("pool", place(place_kind::port, {1}));
    after.emplace("b", place(place_kind::port, {2}));
    after.emplace("d", place(place_kind::port, {4}));
    after.emplace("pool - b, d", place(place_kind::link, {1, 2, 4}, 7));
    const auto renamed = renamed_places(before, after);
    REQUIRE_EQ(renamed.size(), std::size_t{2});
    REQUIRE_EQ(renamed.at("a"), std::string("pool"));
    REQUIRE_EQ(renamed.at("a - b"), std::string("pool - b, d"));
    REQUIRE(renamed_places(after, after).empty());
}

TEST_CASE("plugin places: a deleted port takes the links along that ended "
          "with it")
{
    using vss::plugin::host::place_kind;
    const auto place = [](place_kind kind, std::vector<vss::endpoint_id> ports,
                          vss::link_id link = 0)
    {
        vss::plugin::host::capture_place out;
        out.kind = kind;
        out.tap.endpoints = std::move(ports);
        out.tap.link = link;
        return out;
    };
    plugin_place_table before;
    before.emplace("a", place(place_kind::port, {1}));
    before.emplace("b", place(place_kind::port, {2}));
    before.emplace("c", place(place_kind::port, {3}));
    before.emplace("a - b", place(place_kind::link, {1, 2}, 7));
    before.emplace("a - b, c", place(place_kind::link, {1, 2, 3}, 8));
    before.emplace("b - c", place(place_kind::link, {2, 3}, 9));
    std::map<vss::endpoint_id, std::string> deleted{{1, "a"}};
    // The port is still in this table.
    REQUIRE(deleted_places(deleted, before, before, {}).empty());
    REQUIRE_EQ(deleted.size(), std::size_t{1});

    plugin_place_table after;
    after.emplace("b", place(place_kind::port, {2}));
    after.emplace("c", place(place_kind::port, {3}));
    after.emplace("b, c", place(place_kind::link, {2, 3}, 8));
    REQUIRE((
        deleted_places(deleted, before, after, renamed_places(before, after)) ==
        std::set<std::string>{"a", "a - b"}));
    REQUIRE(deleted.empty());

    // Made again under its name.
    deleted = {{1, "a"}};
    after.emplace("a", place(place_kind::port, {4}));
    REQUIRE(deleted_places(deleted, before, after, {}).empty());
    REQUIRE(deleted.empty());
}

TEST_CASE("plugin places: the engine's backend says which port was deleted")
{
    vss::studio studio(vss::studio_options{});
    EngineStudioBackend ports(studio);
    auto owned = std::make_unique<FakePluginBackend>();
    FakePluginBackend& plugins = *owned;
    ports.set_plugin_backend(std::move(owned));
    plugin_view view;
    view.id = QStringLiteral("com.example.decoder");
    plugins.set_plugins({view});
    for (const char* name : {"Alpha", "Beta"})
        plugins.add_instance(
            view.id, QStringLiteral("pulse"),
            {{QStringLiteral("place"), QString::fromLatin1(name)}});
    const auto made = ports.create_virtual_port(
        QStringLiteral("Alpha"), vss::virtual_port_kind::loopback, false);
    REQUIRE(made.has_value());
    REQUIRE(ports.remove_port(*made).has_value());
    const auto& left = plugins.snapshot()->plugins.front().instances;
    REQUIRE_EQ(left.size(), std::size_t{1});
    REQUIRE((left.front().places == QStringList{QStringLiteral("Beta")}));
}

TEST_CASE("plugin places: a new port is published while control lines keep "
          "changing")
{
    QTemporaryDir dir;
    vss::studio studio(vss::studio_options{});
    EngineStudioBackend ports(studio);
    service_plugin_options options;
    options.data_root =
        std::filesystem::path(dir.path().toStdWString()) / "data";
    options.hub = &studio.engine();
    ServicePluginBackend plugins(std::move(options));
    publish_plugin_places(ports, plugins, studio.engine());
    REQUIRE(plugins.place_names().isEmpty());
    const auto made = ports.create_virtual_port(
        QStringLiteral("Alpha"), vss::virtual_port_kind::loopback, false);
    REQUIRE(made.has_value());
    // A line that changes more often than the table is published.
    QTimer lines;
    QObject::connect(&lines, &QTimer::timeout, &ports,
                     [&] { Q_EMIT ports.lines_changed(*made); });
    lines.start(20);
    REQUIRE(vss_test::wait_until(
        [&]
        {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
            return plugins.place_names().contains(QStringLiteral("Alpha"));
        },
        5000));
    plugins.shut_down();
}

namespace
{

/// A plugin with one fixture type, as a plugin that can stand at a port is
/// described to Studio.
plugin_view meter_plugin()
{
    plugin_view view;
    view.id = QStringLiteral("com.virtualserialstudio.modbus");
    view.name = QStringLiteral("Modbus fixture");
    view.state = plugin_state::available;
    plugin_addition point;
    point.type_id = QStringLiteral("meter");
    point.type_name = QStringLiteral("Meter device");
    view.adds = {point};
    return view;
}

/// The instances the plugin has of the extension point `type_id`.
std::vector<plugin_instance_view> held_of(const FakePluginBackend& backend,
                                          const QString& type_id)
{
    std::vector<plugin_instance_view> held;
    for (const plugin_view& plugin : backend.snapshot()->plugins)
    {
        for (const plugin_instance_view& one : plugin.instances)
        {
            if (one.point_id == type_id)
                held.push_back(one);
        }
    }
    return held;
}

/// The settings of an instance of a type that stands at the port `name`.
QMap<QString, QString> at_port(const QString& name)
{
    return {{QStringLiteral("places"), name}};
}

/// The number the one add_instance was given, or nought when nothing was
/// asked.
quint64 number_asked(const FakePluginBackend& backend)
{
    for (const fake_plugin_request& each : backend.requests())
    {
        if (each.kind == plugin_request_kind::add_instance)
            return each.number;
    }
    return 0;
}

} // namespace

TEST_CASE("plugin backend: an instance is taken back by the port its settings "
          "name, and the request carries its number")
{
    FakePluginBackend backend;
    const plugin_view host = meter_plugin();
    backend.set_plugins({host});
    backend.flush();

    // The canvas asks with the name of the port it made, and knows nothing of
    // the number the instance was given.
    backend.add_instance(host.id, QStringLiteral("meter"),
                         at_port(QStringLiteral("meter-1")));
    const quint64 made = number_asked(backend);
    REQUIRE(made > 0);
    REQUIRE_EQ(held_of(backend, QStringLiteral("meter")).size(),
               std::size_t{1});

    backend.clear_requests();
    backend.drop_instance(host.id, QStringLiteral("meter"),
                          QStringLiteral("meter-1"));
    // The take-back is the one the Plugins page makes, for that number.
    REQUIRE_EQ(backend.requests().size(), std::size_t{1});
    REQUIRE(backend.requests()[0].kind == plugin_request_kind::remove_instance);
    REQUIRE_EQ(backend.requests()[0].plugin_id, host.id);
    REQUIRE_EQ(backend.requests()[0].number, made);
    // The plugin has no instance standing at a port any more.
    REQUIRE(held_of(backend, QStringLiteral("meter")).empty());
}

TEST_CASE("plugin backend: of two instances of one type, only the one naming "
          "the port is taken back")
{
    FakePluginBackend backend;
    const plugin_view host = meter_plugin();
    backend.set_plugins({host});
    backend.flush();
    backend.add_instance(host.id, QStringLiteral("meter"),
                         at_port(QStringLiteral("meter-1")));
    backend.add_instance(host.id, QStringLiteral("meter"),
                         at_port(QStringLiteral("meter-2")));
    const auto both = held_of(backend, QStringLiteral("meter"));
    REQUIRE_EQ(both.size(), std::size_t{2});

    backend.clear_requests();
    backend.drop_instance(host.id, QStringLiteral("meter"),
                          QStringLiteral("meter-2"));
    REQUIRE_EQ(backend.requests().size(), std::size_t{1});
    REQUIRE(backend.requests()[0].kind == plugin_request_kind::remove_instance);
    REQUIRE_EQ(backend.requests()[0].number, both[1].number);
    // The other instance stands at its own port, untouched.
    const auto left = held_of(backend, QStringLiteral("meter"));
    REQUIRE_EQ(left.size(), std::size_t{1});
    REQUIRE_EQ(left[0].number, both[0].number);
}

TEST_CASE("plugin backend: taking back a port no instance names asks for "
          "nothing")
{
    FakePluginBackend backend;
    const plugin_view host = meter_plugin();
    backend.set_plugins({host});
    backend.flush();
    backend.add_instance(host.id, QStringLiteral("meter"),
                         at_port(QStringLiteral("meter-1")));
    backend.clear_requests();

    // A port nobody was asked about, and the same name under another
    // extension point: neither takes an instance away, and nothing is
    // recorded as having been asked.
    backend.drop_instance(host.id, QStringLiteral("meter"),
                          QStringLiteral("gauge-1"));
    backend.drop_instance(host.id, QStringLiteral("counter"),
                          QStringLiteral("meter-1"));
    REQUIRE(backend.requests().empty());
    REQUIRE_EQ(held_of(backend, QStringLiteral("meter")).size(),
               std::size_t{1});
}

// -- panels -------------------------------------------------------------------

TEST_CASE("plugin backend: a panel is declared in the snapshot, opened and "
          "closed once, and events are recorded")
{
    FakePluginBackend backend;
    backend.set_plugins({fake_recorder_plugin()});
    backend.flush();
    const QString id = QStringLiteral("com.virtualserialstudio.recorder");
    const QString panel = QStringLiteral("recorder");

    const plugin_snapshot_ptr snapshot = backend.snapshot();
    REQUIRE_EQ(snapshot->plugins.size(), std::size_t{1});
    REQUIRE_EQ(snapshot->plugins[0].panels.size(), std::size_t{1});
    REQUIRE_EQ(snapshot->plugins[0].panels[0].place_actions.size(),
               std::size_t{2});
    // The two points of the recorder are managed by its panel.
    for (const plugin_addition& each : snapshot->plugins[0].adds)
        REQUIRE_EQ(each.panel_id, panel);

    REQUIRE(!backend.panel_open(id, panel));
    backend.open_panel(id, panel);
    backend.open_panel(id, panel);
    REQUIRE(backend.panel_open(id, panel));
    // Opening an open panel sends nothing more.
    REQUIRE_EQ(backend.panel_requests().size(), std::size_t{1});

    backend.panel_event(id, panel, plugin_panel_event_kind::place,
                        QStringLiteral("record-place"),
                        QJsonArray{QStringLiteral("COM3")}, {});
    backend.panel_event(id, panel, plugin_panel_event_kind::select,
                        QStringLiteral("recordings"),
                        QJsonValue(QJsonValue::Undefined),
                        QStringLiteral("r1"));
    const auto events = backend.panel_events();
    REQUIRE_EQ(events.size(), std::size_t{2});
    REQUIRE(events[0].event == plugin_panel_event_kind::place);
    REQUIRE_EQ(events[0].value.toArray().at(0).toString(),
               QStringLiteral("COM3"));
    REQUIRE_EQ(events[1].row, QStringLiteral("r1"));

    backend.close_panel(id, panel);
    backend.close_panel(id, panel);
    REQUIRE(!backend.panel_open(id, panel));
    REQUIRE_EQ(backend.panel_requests().size(), std::size_t{4});
}

TEST_CASE("plugin backend: a new view arrives as a changed snapshot, and a "
          "panel's instance is transient")
{
    FakePluginBackend backend;
    backend.set_plugins({fake_recorder_plugin()});
    backend.flush();
    const QString id = QStringLiteral("com.virtualserialstudio.recorder");
    int changed = 0;
    QObject::connect(&backend, &PluginBackend::snapshot_changed, &backend,
                     [&changed] { ++changed; });

    plugin_panel_view view;
    view.status = QStringLiteral("Ready");
    view.activity = plugin_panel_activity::recording;
    REQUIRE(backend.set_panel_view(id, QStringLiteral("recorder"), view));
    REQUIRE(!backend.set_panel_view(id, QStringLiteral("nothing"), view));
    backend.flush();
    REQUIRE_EQ(changed, 1);
    const auto& declared = backend.snapshot()->plugins[0].panels[0];
    REQUIRE(declared.has_view);
    REQUIRE_EQ(declared.view.status, QStringLiteral("Ready"));

    const quint64 number =
        backend.add_panel_instance(id, QStringLiteral("recording"));
    REQUIRE(number != 0);
    backend.flush();
    const auto& instances = backend.snapshot()->plugins[0].instances;
    REQUIRE_EQ(instances.size(), std::size_t{1});
    REQUIRE(instances[0].transient);
    REQUIRE_EQ(instances[0].point_name, QStringLiteral("Recording"));
    // Taking it back is the page's own request.
    backend.remove_instance(id, number);
    REQUIRE(backend.snapshot()->plugins[0].instances.empty());
}
