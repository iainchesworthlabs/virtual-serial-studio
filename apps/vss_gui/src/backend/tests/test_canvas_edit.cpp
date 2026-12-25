//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "backend/canvas_edit.hpp"
#include "backend/driver_error.hpp"
#include "backend/engine_studio_backend.hpp"
#include "backend/fake_studio_backend.hpp"

#include "test_framework.hpp"

#include <vss/core/error.hpp>
#include <vss/studio/studio.hpp>

#include <QString>

namespace
{

using namespace vss::gui;

std::optional<port_view> named(const StudioBackend& backend,
                               const QString& name)
{
    for (const auto& port : backend.ports())
    {
        if (port.name == name)
            return port;
    }
    return std::nullopt;
}

/// What the setup says provides what at this port.
std::vector<vss::config::plugin_binding>
provided_at(const StudioBackend& backend, const QString& name)
{
    for (const auto& entry : backend.snapshot().ports)
    {
        if (QString::fromStdString(entry.name) == name)
            return entry.plugins;
    }
    return {};
}

/// A slot for the fixture type `meter` of the plugin `acme`.
bundle_slot plugin_slot(const QString& name)
{
    bundle_slot slot;
    slot.kind = slot_kind::plugin_fixture;
    slot.name = name;
    slot.plugin_id = QStringLiteral("org.example.acme");
    slot.plugin_name = QStringLiteral("Acme Meters");
    slot.type_id = QStringLiteral("meter");
    return slot;
}

/// A build whose plugin host takes the messages of a fixture.
void allow_plugin_fixtures(FakeStudioBackend& backend)
{
    capabilities caps = backend.caps();
    caps.plugins = true;
    caps.plugin_fixtures = true;
    backend.set_capabilities(caps);
}

} // namespace

TEST_CASE("canvas edit: a pair of two fixtures is made in one step")
{
    FakeStudioBackend backend;
    bundle_request request = default_request(canvas_item::pair, {});
    REQUIRE_EQ(request.slots.size(), 2);
    request.slots[0] = {slot_kind::new_fixture, QStringLiteral("rx-sim")};
    request.slots[1] = {slot_kind::new_fixture, QStringLiteral("tx-sim")};

    const auto made = build_bundle(backend, request);
    REQUIRE(made.has_value());
    REQUIRE_EQ(made->created.size(), 2);
    REQUIRE_EQ(backend.ports().size(), std::size_t{2});
    REQUIRE_EQ(backend.links().size(), std::size_t{1});
    REQUIRE(vss_test::require_value(named(backend, QStringLiteral("rx-sim"))).kind ==
            vss::endpoint_kind::mock);
    REQUIRE(backend.links().front().shape == link_shape::two_way);
}

TEST_CASE("canvas edit: default requests name every slot freshly")
{
    FakeStudioBackend backend;
    REQUIRE(backend.create_auto_port(QStringLiteral("port-1"), true));
    const auto request = default_request(canvas_item::split, backend.ports());
    REQUIRE_EQ(request.slots.size(), 3);
    REQUIRE_EQ(request.slots[0].name, QStringLiteral("port-2"));
    REQUIRE_EQ(request.slots[2].name, QStringLiteral("port-4"));

    const auto bench = default_request(canvas_item::bench, {}, 3);
    REQUIRE_EQ(bench.slots.size(), 6);
    REQUIRE(bench.slots[0].kind == slot_kind::new_fixture);
    REQUIRE(bench.slots[1].kind == slot_kind::new_port);
    REQUIRE_EQ(slot_count(canvas_item::pair, 7), 2);
    REQUIRE_EQ(slot_count(canvas_item::join, 9), 9);
}

TEST_CASE("canvas edit: a failed link takes the new ports away again")
{
    FakeStudioBackend backend;
    REQUIRE(backend.create_auto_port(QStringLiteral("kept"), true));
    bundle_request request =
        default_request(canvas_item::split, backend.ports());
    request.slots[1] = {slot_kind::existing, QStringLiteral("kept")};
    // The first new port is made, then the last slot names no port.
    bundle_request broken = request;
    broken.slots[2] = {slot_kind::existing, QStringLiteral("missing")};
    const auto failed = build_bundle(backend, broken);
    REQUIRE(!failed.has_value());
    REQUIRE_EQ(backend.ports().size(), std::size_t{1});
    REQUIRE(backend.links().empty());

    const auto made = build_bundle(backend, request);
    REQUIRE(made.has_value());
    REQUIRE_EQ(made->created.size(), 2);
    REQUIRE(backend.links().front().shape == link_shape::split);
}

TEST_CASE("canvas edit: a refused driver port names the missing part")
{
    // The Advanced canvas used to show the bare "permission denied".
    FakeStudioBackend backend;
    setup_facts facts;
    facts.platform = QStringLiteral("windows");
    facts.driver.problem = driver_problem::helper_stopped;
    backend.set_facts(facts);

    const bundle_request request =
        default_request(canvas_item::port, backend.ports());
    backend.fail_next(vss::make_error_code(vss::errc::permission_denied));
    const auto failed = build_bundle(backend, request);
    REQUIRE(!failed.has_value());
    const auto found = driver_problem_of(failed.error());
    REQUIRE(found.has_value());
    REQUIRE(*found == driver_problem::helper_stopped);
    REQUIRE(backend.ports().empty());

    // A fixture needs no driver, so a refusal of that is left as it was.
    bundle_request fixture = default_request(canvas_item::fixture, {});
    backend.fail_next(vss::make_error_code(vss::errc::permission_denied));
    const auto other = build_bundle(backend, fixture);
    REQUIRE(!other.has_value());
    REQUIRE(!driver_problem_of(other.error()).has_value());
}

TEST_CASE("canvas edit: a switch gives the first program the line")
{
    FakeStudioBackend backend;
    const auto made =
        build_bundle(backend, default_request(canvas_item::switch_link, {}));
    REQUIRE(made.has_value());
    const auto link = backend.links().front();
    REQUIRE(link.options.policy == vss::merge_policy::owner);
    REQUIRE(link.shape == link_shape::join);
    REQUIRE_EQ(link.owner, link.sources.first());
}

TEST_CASE("canvas edit: a bus needs the shared bus capability")
{
    FakeStudioBackend backend;
    capabilities caps = backend.caps();
    caps.shared_bus = false;
    backend.set_capabilities(caps);
    REQUIRE(!item_available(caps, canvas_item::bus));
    REQUIRE(!build_bundle(backend, default_request(canvas_item::bus, {})));
    REQUIRE(backend.ports().empty());
}

TEST_CASE("canvas edit: duplicate copies the ports and the link between them")
{
    FakeStudioBackend backend;
    bundle_request request = default_request(canvas_item::pair, {});
    request.slots[0] = {slot_kind::new_fixture, QStringLiteral("rx-sim")};
    request.slots[1] = {slot_kind::new_fixture, QStringLiteral("fixture-1")};
    REQUIRE(build_bundle(backend, request));

    QVector<vss::endpoint_id> ids;
    for (const auto& port : backend.ports())
        ids.append(port.id);
    const auto copied = duplicate_ports(backend, ids);
    REQUIRE(copied.has_value());
    REQUIRE(copied->created.contains(QStringLiteral("rx-sim-copy")));
    REQUIRE(copied->created.contains(QStringLiteral("fixture-2")));
    REQUIRE_EQ(backend.ports().size(), std::size_t{4});
    REQUIRE_EQ(backend.links().size(), std::size_t{2});
    REQUIRE(vss_test::require_value(named(backend, QStringLiteral("fixture-2"))).kind ==
            vss::endpoint_kind::mock);
}

TEST_CASE("canvas edit: a removal is made again by name")
{
    FakeStudioBackend backend;
    REQUIRE(build_bundle(backend, default_request(canvas_item::pair, {})));
    const auto first = backend.ports().front().id;
    const QString name = backend.ports().front().name;

    const removal what = describe_removal(backend, {first}, {});
    REQUIRE_EQ(what.ports.size(), 1);
    REQUIRE_EQ(what.links.size(), 1);
    REQUIRE(apply_removal(backend, what));
    REQUIRE_EQ(backend.ports().size(), std::size_t{1});
    REQUIRE(backend.links().empty());

    REQUIRE(restore_removal(backend, what));
    REQUIRE_EQ(backend.ports().size(), std::size_t{2});
    REQUIRE_EQ(backend.links().size(), std::size_t{1});
    REQUIRE(named(backend, name).has_value());
}

namespace
{

void allow_shared_bus(FakeStudioBackend& backend)
{
    capabilities caps = backend.caps();
    caps.shared_bus = true;
    backend.set_capabilities(caps);
}

/// Makes a fixture for each name and returns the ids.
std::vector<vss::endpoint_id> fixtures(StudioBackend& backend,
                                       std::initializer_list<const char*> names)
{
    std::vector<vss::endpoint_id> ids;
    for (const char* name : names)
    {
        const auto made = backend.create_mock_port(
            QString::fromLatin1(name), {}, QStringLiteral("scripted"));
        REQUIRE(made.has_value());
        ids.push_back(*made);
    }
    backend.refresh();
    return ids;
}

/// Deletes one of the three ports on a bus, and brings it back.
void delete_a_bus_member(StudioBackend& backend)
{
    const auto ids = fixtures(backend, {"client", "server", "fixture"});
    vss::link_options options;
    options.delay_ms = 5;
    const auto bus = backend.bus(ids, options);
    REQUIRE(bus.has_value());
    backend.refresh();

    // The first member goes: nothing about the bus depends on which one it is.
    const removal what = describe_removal(backend, {ids[0]}, {});
    REQUIRE(what.links.isEmpty());
    REQUIRE_EQ(what.departures.size(), 1);
    REQUIRE(apply_removal(backend, what).has_value());
    REQUIRE(!named(backend, QStringLiteral("client")).has_value());

    // The same bus, with the other two on it.
    REQUIRE_EQ(backend.links().size(), std::size_t{1});
    link_view left = backend.links().front();
    REQUIRE_EQ(left.id, *bus);
    REQUIRE(left.shape == link_shape::bus);
    REQUIRE_EQ(left.options.delay_ms, 5u);
    REQUIRE((left.sources == QVector<vss::endpoint_id>{ids[1], ids[2]}));

    REQUIRE(restore_removal(backend, what).has_value());
    REQUIRE_EQ(backend.links().size(), std::size_t{1});
    left = backend.links().front();
    REQUIRE_EQ(left.id, *bus);
    REQUIRE_EQ(left.sources.size(), 3);
    REQUIRE(left.sources.contains(
        vss_test::require_value(named(backend, QStringLiteral("client"))).id));

    // Redo runs the same description again.
    REQUIRE(apply_removal(backend, what).has_value());
    REQUIRE_EQ(backend.links().size(), std::size_t{1});
    REQUIRE_EQ(backend.links().front().id, *bus);
    REQUIRE_EQ(backend.links().front().sources.size(), 2);
}

/// Deletes one program of a share that has the line, and brings it back.
void delete_a_share_program(StudioBackend& backend)
{
    const auto ids = fixtures(backend, {"device", "one", "two"});
    vss::link_options options;
    options.policy = vss::merge_policy::owner;
    const auto share = backend.split(ids[0], {ids[1], ids[2]}, options);
    REQUIRE(share.has_value());
    REQUIRE(backend.set_owner(*share, ids[1]).has_value());
    backend.refresh();

    const removal what = describe_removal(backend, {ids[1]}, {});
    REQUIRE(apply_removal(backend, what).has_value());
    REQUIRE_EQ(backend.links().size(), std::size_t{1});
    REQUIRE_EQ(backend.links().front().id, *share);
    REQUIRE(
        (backend.links().front().targets == QVector<vss::endpoint_id>{ids[2]}));

    REQUIRE(restore_removal(backend, what).has_value());
    REQUIRE_EQ(backend.links().size(), std::size_t{1});
    const link_view back = backend.links().front();
    REQUIRE_EQ(back.id, *share);
    REQUIRE_EQ(back.targets.size(), 2);
    REQUIRE_EQ(
        back.owner,
        vss_test::require_value(named(backend, QStringLiteral("one"))).id);
}

/// Deletes the source of a join that has the line, and brings it back, with a
/// monitor beside the join that ends up with the same two ports.
void delete_a_join_source(StudioBackend& backend)
{
    const auto ids = fixtures(backend, {"one", "two", "device"});
    const auto watch = backend.monitor(ids[1], ids[2]);
    REQUIRE(watch.has_value());
    vss::link_options options;
    options.policy = vss::merge_policy::owner;
    options.emulate_modem_lines = false;
    const auto join = backend.join({ids[0], ids[1]}, ids[2], options);
    REQUIRE(join.has_value());
    REQUIRE(backend.set_owner(*join, ids[0]).has_value());
    backend.refresh();

    const removal what = describe_removal(backend, {ids[0]}, {});
    REQUIRE(what.links.isEmpty());
    REQUIRE(apply_removal(backend, what).has_value());
    REQUIRE_EQ(backend.links().size(), std::size_t{2});
    REQUIRE((vss_test::require_value(backend.link(*join)).sources ==
             QVector<vss::endpoint_id>{ids[1]}));

    REQUIRE(restore_removal(backend, what).has_value());
    const link_view back = vss_test::require_value(backend.link(*join));
    REQUIRE(back.shape == link_shape::join);
    REQUIRE_EQ(back.sources.size(), 2);
    REQUIRE_EQ(
        back.owner,
        vss_test::require_value(named(backend, QStringLiteral("one"))).id);
    REQUIRE_EQ(vss_test::require_value(backend.link(*watch)).sources.size(), 1);

    // Without its target the join goes.
    const removal target = describe_removal(backend, {ids[2]}, {});
    REQUIRE(target.departures.isEmpty());
    REQUIRE_EQ(target.links.size(), 2);
}

} // namespace

TEST_CASE("canvas edit: deleting a bus member keeps the bus")
{
    FakeStudioBackend fake;
    allow_shared_bus(fake);
    delete_a_bus_member(fake);

    vss::studio studio;
    EngineStudioBackend engine(studio);
    delete_a_bus_member(engine);
}

TEST_CASE("canvas edit: deleting a program of a share keeps the share")
{
    FakeStudioBackend fake;
    delete_a_share_program(fake);

    vss::studio studio;
    EngineStudioBackend engine(studio);
    delete_a_share_program(engine);
}

TEST_CASE("canvas edit: deleting a source of a join keeps the join")
{
    FakeStudioBackend fake;
    delete_a_join_source(fake);

    vss::studio studio;
    EngineStudioBackend engine(studio);
    delete_a_join_source(engine);
}

TEST_CASE("canvas edit: a link goes when too few ports are left on it")
{
    FakeStudioBackend backend;
    allow_shared_bus(backend);
    const auto ids = fixtures(backend, {"a", "b", "c", "d", "e"});
    const auto bus = backend.bus({ids[0], ids[1], ids[2]}, {});
    REQUIRE(bus.has_value());
    REQUIRE(backend.split(ids[3], {ids[4], ids[0]}, {}).has_value());

    // One member left, and a split without its source.
    const removal what =
        describe_removal(backend, {ids[0], ids[1], ids[3]}, {});
    REQUIRE_EQ(what.links.size(), 2);
    REQUIRE(what.departures.isEmpty());

    // A bus that is itself deleted goes whole, whatever is left on it.
    const removal whole = describe_removal(backend, {ids[0]}, {*bus});
    REQUIRE_EQ(whole.links.size(), 1);
    REQUIRE(whole.links.first().shape == link_shape::bus);
    REQUIRE_EQ(whole.departures.size(), 1);
}

TEST_CASE("canvas edit: new link options change the link in place")
{
    FakeStudioBackend backend;
    REQUIRE(build_bundle(backend, default_request(canvas_item::pair, {})));
    const auto before = backend.links().front();
    vss::link_options options = before.options;
    options.delay_ms = 20;
    options.jitter_ms = 5;
    REQUIRE(change_link_options(backend, before.id, options).has_value());
    REQUIRE_EQ(backend.links().size(), std::size_t{1});
    // The same link, not one made again.
    REQUIRE_EQ(backend.links().front().id, before.id);
    REQUIRE_EQ(backend.links().front().options.delay_ms, 20u);
    REQUIRE_EQ(backend.links().front().options.jitter_ms, 5u);
    REQUIRE(backend.links().front().sources == before.sources);
    REQUIRE(backend.links().front().targets == before.targets);
}

TEST_CASE("canvas edit: refused link options change nothing")
{
    FakeStudioBackend backend;
    REQUIRE(build_bundle(backend, default_request(canvas_item::pair, {})));
    const auto before = backend.links().front();
    vss::link_options options = before.options;
    options.delay_ms = 5;
    options.jitter_ms = 6;
    REQUIRE(!change_link_options(backend, before.id, options).has_value());
    REQUIRE_EQ(backend.links().front().options.delay_ms, 0u);
    REQUIRE(!change_link_options(backend, before.id + 100, {}).has_value());
}

TEST_CASE("canvas edit: a bus keeps its delay when its line changes")
{
    FakeStudioBackend backend;
    capabilities caps = backend.caps();
    caps.shared_bus = true;
    caps.half_duplex_bus = true;
    backend.set_capabilities(caps);
    std::vector<vss::endpoint_id> members;
    for (const char* name : {"a", "b", "c"})
    {
        const auto made = backend.create_virtual_port(
            QString::fromLatin1(name), vss::virtual_port_kind::loopback, true);
        REQUIRE(made.has_value());
        members.push_back(*made);
    }
    vss::link_options options;
    options.delay_ms = 12;
    options.jitter_ms = 4;
    options.half_duplex.enabled = true;
    options.half_duplex.bit_rate = 4800;
    options.half_duplex.turnaround_ms = 7;
    options.half_duplex.on_collision = vss::collision_action::garble;
    REQUIRE(backend.bus(members, options).has_value());
    const auto before = backend.links().front();

    // The same options leave the same bus.
    REQUIRE(change_link_options(backend, before.id, before.options));
    REQUIRE_EQ(backend.links().size(), std::size_t{1});
    REQUIRE_EQ(backend.links().front().id, before.id);
    REQUIRE_EQ(backend.links().front().options.delay_ms, 12u);
    REQUIRE_EQ(backend.links().front().options.jitter_ms, 4u);
    REQUIRE(backend.links().front().options.half_duplex == options.half_duplex);

    // A changed rate is applied and the delay stays.
    vss::link_options changed = backend.links().front().options;
    changed.half_duplex.bit_rate = 9600;
    REQUIRE(change_link_options(backend, before.id, changed));
    REQUIRE_EQ(backend.links().front().id, before.id);
    REQUIRE_EQ(backend.links().front().options.half_duplex.bit_rate, 9600u);
    REQUIRE_EQ(backend.links().front().options.delay_ms, 12u);

    // The recipe of a bus carries the options too.
    const link_recipe recipe =
        recipe_of(backend.ports(), backend.links().front());
    REQUIRE(backend.disconnect(backend.links().front().id));
    REQUIRE(make_link(backend, recipe).has_value());
    REQUIRE(backend.links().front().options.half_duplex == changed.half_duplex);
    REQUIRE_EQ(backend.links().front().options.delay_ms, 12u);
}

TEST_CASE("canvas edit: a wire makes the link it names")
{
    FakeStudioBackend backend;
    const auto a = backend.create_mock_port(QStringLiteral("a"), {},
                                            QStringLiteral("scripted"));
    const auto b = backend.create_mock_port(QStringLiteral("b"), {},
                                            QStringLiteral("scripted"));
    REQUIRE(a && b);
    REQUIRE(make_wire(backend, *a, *b, wire_kind::one_way));
    REQUIRE(backend.links().front().shape == link_shape::one_way);
}

TEST_CASE("canvas edit: port settings change on a fixture")
{
    FakeStudioBackend backend;
    const auto a = backend.create_mock_port(QStringLiteral("a"), {},
                                            QStringLiteral("scripted"));
    REQUIRE(a);
    vss::serial_settings settings;
    settings.baud_rate = 9600;
    settings.data_bits = 7;
    settings.parity = vss::parity_mode::even;
    REQUIRE(backend.set_port_settings(*a, settings));
    REQUIRE(vss_test::require_value(backend.port(*a)).serial == settings);
    settings.data_bits = 2;
    REQUIRE(!backend.set_port_settings(*a, settings));
}

TEST_CASE("canvas edit: a new fixture next to a port runs at that port's "
          "baud rate")
{
    FakeStudioBackend backend;
    vss::serial_settings slow;
    slow.baud_rate = 9600;
    const auto base = backend.create_mock_port(
        QStringLiteral("base"), slow, QStringLiteral("scripted"));
    REQUIRE(base.has_value());

    bundle_request request = default_request(canvas_item::pair, {});
    request.slots[0] = {slot_kind::existing, QStringLiteral("base")};
    request.slots[1] = {slot_kind::new_fixture, QStringLiteral("probe")};
    REQUIRE(build_bundle(backend, request).has_value());
    const auto probe = named(backend, QStringLiteral("probe"));
    REQUIRE(probe.has_value());
    REQUIRE_EQ(probe->serial.baud_rate, 9600u);

    // Settings that the request chose win.
    bundle_request chosen = default_request(canvas_item::pair, {});
    chosen.settings.baud_rate = 19200;
    chosen.slots[0] = {slot_kind::existing, QStringLiteral("base")};
    chosen.slots[1] = {slot_kind::new_fixture, QStringLiteral("probe-2")};
    REQUIRE(build_bundle(backend, chosen).has_value());
    const auto second = named(backend, QStringLiteral("probe-2"));
    REQUIRE(second.has_value());
    REQUIRE_EQ(second->serial.baud_rate, 19200u);
}

TEST_CASE("canvas edit: the connected set follows the links that carry data")
{
    FakeStudioBackend backend;
    const auto a = backend.create_mock_port(
        QStringLiteral("a"), {}, QStringLiteral("scripted"));
    const auto b = backend.create_mock_port(
        QStringLiteral("b"), {}, QStringLiteral("scripted"));
    const auto c = backend.create_mock_port(
        QStringLiteral("c"), {}, QStringLiteral("scripted"));
    const auto d = backend.create_mock_port(
        QStringLiteral("d"), {}, QStringLiteral("scripted"));
    REQUIRE(a.has_value());
    REQUIRE(b.has_value());
    REQUIRE(c.has_value());
    REQUIRE(d.has_value());
    REQUIRE(backend.connect_ports(*a, *b, {}).has_value());
    REQUIRE(backend.connect_ports(*b, *c, {}).has_value());
    // A monitor carries a copy, so it is not part of the set.
    REQUIRE(backend.monitor(*c, *d).has_value());

    const auto set = connected_set(backend, *a);
    REQUIRE_EQ(set.size(), 2);
    REQUIRE(set.contains(*b));
    REQUIRE(set.contains(*c));
    REQUIRE(!set.contains(*d));
    REQUIRE(same_line_format(backend, {*a, *b, *c}));

    vss::serial_settings slow;
    slow.baud_rate = 9600;
    REQUIRE(backend.set_port_settings(*c, slow).has_value());
    REQUIRE(!same_line_format(backend, {*a, *b, *c}));
}

TEST_CASE("canvas edit: a plugin fixture slot names its plugin on the port")
{
    FakeStudioBackend backend;
    allow_plugin_fixtures(backend);
    bundle_request request;
    request.item = canvas_item::fixture;
    request.slots = {plugin_slot(QStringLiteral("meter"))};

    const auto made = build_bundle(backend, request);
    REQUIRE(made.has_value());
    const auto port = named(backend, QStringLiteral("meter"));
    REQUIRE(port.has_value());
    // A plugin stands in for the port, so the port is a mock port.
    REQUIRE(port->kind == vss::endpoint_kind::mock);
    const auto recorded = provided_at(backend, QStringLiteral("meter"));
    REQUIRE_EQ(recorded.size(), std::size_t{1});
    REQUIRE(recorded[0].id == "org.example.acme");
    REQUIRE(recorded[0].kind == "fixture");
    REQUIRE(recorded[0].type == "meter");
    REQUIRE(recorded[0].name == "Acme Meters");
    // The name comes from the type, as any other new port's does.
    REQUIRE_EQ(slot_name_base(plugin_slot(QStringLiteral("x"))),
               QStringLiteral("meter"));
}

TEST_CASE("canvas edit: without the capability no plugin port is made")
{
    FakeStudioBackend backend;
    bundle_request request;
    request.item = canvas_item::fixture;
    request.slots = {plugin_slot(QStringLiteral("meter"))};
    // The sheet never offers this entry, and a request that names one anyway
    // makes nothing: a plain mock port with a plugin's name on it would lie.
    REQUIRE(!build_bundle(backend, request).has_value());
    REQUIRE_EQ(backend.ports().size(), std::size_t{0});
}

TEST_CASE("canvas edit: a bundle that fails leaves no plugin part behind")
{
    FakeStudioBackend backend;
    allow_plugin_fixtures(backend);
    REQUIRE(backend
                .create_mock_port(QStringLiteral("base"), {},
                                  QStringLiteral("scripted"))
                .has_value());
    bundle_request request;
    request.item = canvas_item::pair;
    request.slots = {plugin_slot(QStringLiteral("meter")),
                     {slot_kind::existing, QStringLiteral("gone")}};
    // The other end names a port that is not there, so the whole add is taken
    // back: no port is left, and no part is named on a port made with that
    // name later.
    REQUIRE(!build_bundle(backend, request).has_value());
    REQUIRE_EQ(backend.ports().size(), std::size_t{1});
    REQUIRE(backend
                .create_mock_port(QStringLiteral("meter"), {},
                                  QStringLiteral("scripted"))
                .has_value());
    REQUIRE(provided_at(backend, QStringLiteral("meter")).empty());
}

TEST_CASE("canvas edit: undo takes the port and its plugin part back")
{
    FakeStudioBackend backend;
    allow_plugin_fixtures(backend);
    bundle_request request;
    request.item = canvas_item::fixture;
    request.slots = {plugin_slot(QStringLiteral("meter"))};
    REQUIRE(build_bundle(backend, request).has_value());
    const auto port = named(backend, QStringLiteral("meter"));
    REQUIRE(port.has_value());

    const removal what = describe_removal(backend, {port->id}, {});
    REQUIRE_EQ(what.ports.size(), 1);
    REQUIRE_EQ(what.ports.front().plugins.size(), std::size_t{1});
    REQUIRE(apply_removal(backend, what).has_value());
    REQUIRE_EQ(backend.ports().size(), std::size_t{0});
    REQUIRE(restore_removal(backend, what).has_value());
    const auto back = provided_at(backend, QStringLiteral("meter"));
    REQUIRE_EQ(back.size(), std::size_t{1});
    REQUIRE(back[0].id == "org.example.acme");
}

TEST_CASE("canvas edit: a copy of a port a plugin provides has no part")
{
    FakeStudioBackend backend;
    allow_plugin_fixtures(backend);
    bundle_request request;
    request.item = canvas_item::fixture;
    request.slots = {plugin_slot(QStringLiteral("meter"))};
    REQUIRE(build_bundle(backend, request).has_value());
    const auto port = named(backend, QStringLiteral("meter"));
    REQUIRE(port.has_value());
    const auto copied = duplicate_ports(backend, {port->id});
    REQUIRE(copied.has_value());
    REQUIRE_EQ(copied->created.size(), 1);
    // One instance of the plugin's fixture, not two.
    REQUIRE(provided_at(backend, copied->created.front()).empty());
    REQUIRE_EQ(provided_at(backend, QStringLiteral("meter")).size(),
               std::size_t{1});
}

TEST_CASE("canvas edit: a script comes back with its port and goes to a copy")
{
    FakeStudioBackend backend;
    capabilities caps;
    caps.port_scripts = true;
    backend.set_capabilities(caps);
    const auto device = backend.create_mock_port(QStringLiteral("device"), {},
                                                 QStringLiteral("scripted"));
    REQUIRE(device.has_value());
    const QString script =
        QStringLiteral(R"({"rules":[{"match":"01","reply":"02"}]})");
    REQUIRE(backend.set_port_script(*device, script).has_value());
    backend.refresh();

    const auto copied = duplicate_ports(backend, {*device});
    REQUIRE(copied.has_value());
    for (const port_view& port : backend.ports())
        REQUIRE_EQ(backend.port_script(port.id), script);

    const removal what = describe_removal(backend, {*device}, {});
    REQUIRE(apply_removal(backend, what).has_value());
    REQUIRE(restore_removal(backend, what).has_value());
    REQUIRE_EQ(backend.ports().size(), std::size_t{2});
    for (const port_view& port : backend.ports())
        REQUIRE_EQ(backend.port_script(port.id), script);
}
