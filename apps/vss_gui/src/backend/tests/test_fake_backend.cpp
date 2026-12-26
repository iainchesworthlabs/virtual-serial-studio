//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "backend/fake_studio_backend.hpp"

#include "test_framework.hpp"

#include <vss/core/error.hpp>
#include <vss/core/link.hpp>
#include <vss/core/types.hpp>
#include <vss/ports/virtual_port.hpp>

#include <QByteArray>
#include <QString>

#include <algorithm>
#include <string>
#include <vector>

TEST_CASE("fake backend: creates ports and suffixes duplicate names")
{
    vss::gui::FakeStudioBackend backend;
    int changes = 0;
    QObject::connect(&backend, &vss::gui::StudioBackend::ports_changed,
                     [&changes] { ++changes; });

    const auto first = backend.create_virtual_port(
        QStringLiteral("port-1"), vss::virtual_port_kind::loopback, true);
    REQUIRE(first.has_value());

    const auto second = backend.create_virtual_port(
        QStringLiteral("port-1"), vss::virtual_port_kind::loopback, true);
    REQUIRE(second.has_value());

    REQUIRE_EQ(backend.ports().size(), std::size_t{2});
    REQUIRE_EQ(backend.ports()[0].name, QStringLiteral("port-1"));
    REQUIRE_EQ(backend.ports()[1].name, QStringLiteral("port-1-2"));
    REQUIRE(backend.ports()[0].studio_only);
    REQUIRE(backend.ports()[0].open);
    REQUIRE_EQ(backend.ports()[0].peer, vss::gui::peer_state::unknown);
    REQUIRE(changes >= 2);

    const auto removed = backend.remove_port(*first);
    REQUIRE(removed.has_value());
    REQUIRE_EQ(backend.ports().size(), std::size_t{1});
}

TEST_CASE("fake backend: links, owner, lines and send")
{
    vss::gui::FakeStudioBackend backend;
    const auto a = backend.create_virtual_port(
        QStringLiteral("a"), vss::virtual_port_kind::loopback, true);
    const auto b = backend.create_virtual_port(
        QStringLiteral("b"), vss::virtual_port_kind::loopback, true);
    const auto c = backend.create_virtual_port(
        QStringLiteral("c"), vss::virtual_port_kind::loopback, true);
    REQUIRE(a.has_value());
    REQUIRE(b.has_value());
    REQUIRE(c.has_value());

    const auto duplex = backend.connect_ports(*a, *b, vss::link_options{});
    REQUIRE(duplex.has_value());
    REQUIRE_EQ(backend.links().size(), std::size_t{1});
    REQUIRE_EQ(backend.links()[0].shape, vss::gui::link_shape::two_way);

    const auto split = backend.split(*a, {*b, *c}, vss::link_options{});
    REQUIRE(split.has_value());
    REQUIRE_EQ(backend.links()[1].shape, vss::gui::link_shape::split);

    const auto joined = backend.join({*b, *c}, *a, vss::link_options{});
    REQUIRE(joined.has_value());
    REQUIRE_EQ(backend.links()[2].shape, vss::gui::link_shape::join);

    const auto one_way = backend.redirect(*a, *b, vss::link_options{});
    REQUIRE(one_way.has_value());
    REQUIRE_EQ(backend.links()[3].shape, vss::gui::link_shape::one_way);

    const auto monitor = backend.monitor(*a, *c);
    REQUIRE(monitor.has_value());
    REQUIRE_EQ(backend.links()[4].shape, vss::gui::link_shape::monitor);

    const auto owned = backend.set_owner(*joined, *b);
    REQUIRE(owned.has_value());
    REQUIRE_EQ(backend.links()[2].owner, *b);
    REQUIRE(!backend.set_owner(*joined, *a).has_value());
    REQUIRE(!backend.set_owner(*joined, 999).has_value());
    REQUIRE(backend.release_owner(*joined).has_value());
    REQUIRE_EQ(backend.links()[2].owner, vss::endpoint_id{0});

    REQUIRE(backend.send(*a, QByteArray("hello")).has_value());
    REQUIRE_EQ(backend.sent().size(), std::size_t{1});
    REQUIRE_EQ(backend.sent()[0], QByteArray("hello"));
    REQUIRE(backend.send(999, QByteArrayLiteral("x")).error() ==
            vss::make_error_code(vss::errc::not_found));

    REQUIRE(backend.set_line(*a, vss::control_line::dtr, true).has_value());
    REQUIRE(vss_test::require_value(backend.port(*a)).lines.dtr());
}

TEST_CASE("fake backend: the owner of a duplex link is a target")
{
    vss::gui::FakeStudioBackend backend;
    const auto a = backend.create_virtual_port(
        QStringLiteral("a"), vss::virtual_port_kind::loopback, true);
    const auto b = backend.create_virtual_port(
        QStringLiteral("b"), vss::virtual_port_kind::loopback, true);
    const auto c = backend.create_virtual_port(
        QStringLiteral("c"), vss::virtual_port_kind::loopback, true);
    REQUIRE(a.has_value());
    REQUIRE(b.has_value());
    REQUIRE(c.has_value());

    // Duplex: the routes that meet at one endpoint come from the targets.
    const auto split = backend.split(*a, {*b, *c}, vss::link_options{});
    REQUIRE(split.has_value());
    REQUIRE(backend.set_owner(*split, *b).has_value());
    REQUIRE_EQ(backend.links().front().owner, *b);
    REQUIRE(backend.set_owner(*split, *a).error() ==
            vss::make_error_code(vss::errc::invalid_argument));
    REQUIRE_EQ(backend.links().front().owner, *b);
    REQUIRE(backend.set_owner(*split, 999).error() ==
            vss::make_error_code(vss::errc::invalid_argument));

    // One-way: the owner is one of the sources.
    const auto joined = backend.join({*b, *c}, *a, vss::link_options{});
    REQUIRE(joined.has_value());
    REQUIRE(backend.set_owner(*joined, *c).has_value());
    REQUIRE(backend.set_owner(*joined, *a).error() ==
            vss::make_error_code(vss::errc::invalid_argument));

    // A bus has no owner.
    const auto d = backend.create_virtual_port(
        QStringLiteral("d"), vss::virtual_port_kind::loopback, true);
    const auto e = backend.create_virtual_port(
        QStringLiteral("e"), vss::virtual_port_kind::loopback, true);
    REQUIRE(d.has_value());
    REQUIRE(e.has_value());
    vss::gui::capabilities caps = backend.caps();
    caps.shared_bus = true;
    backend.set_capabilities(caps);
    const auto bus = backend.bus({*d, *e}, {});
    REQUIRE(bus.has_value());
    REQUIRE(backend.set_owner(*bus, *d).error() ==
            vss::make_error_code(vss::errc::unsupported));
}

TEST_CASE("fake backend: add_target and remove_target edit a duplex link")
{
    vss::gui::FakeStudioBackend backend;
    const auto a = backend.create_virtual_port(
        QStringLiteral("a"), vss::virtual_port_kind::loopback, true);
    const auto b = backend.create_virtual_port(
        QStringLiteral("b"), vss::virtual_port_kind::loopback, true);
    const auto c = backend.create_virtual_port(
        QStringLiteral("c"), vss::virtual_port_kind::loopback, true);
    const auto d = backend.create_virtual_port(
        QStringLiteral("d"), vss::virtual_port_kind::loopback, true);
    REQUIRE(a.has_value());
    REQUIRE(b.has_value());
    REQUIRE(c.has_value());
    REQUIRE(d.has_value());
    const auto not_found = vss::make_error_code(vss::errc::not_found);
    const auto unsupported = vss::make_error_code(vss::errc::unsupported);
    const auto invalid = vss::make_error_code(vss::errc::invalid_argument);
    const auto exists = vss::make_error_code(vss::errc::already_exists);

    const auto pair = backend.connect_ports(*a, *b, vss::link_options{});
    REQUIRE(pair.has_value());
    REQUIRE_EQ(backend.links().front().shape, vss::gui::link_shape::two_way);

    // Adding a second target makes the pair a split and keeps the link.
    REQUIRE(backend.add_target(*pair, *c).has_value());
    REQUIRE_EQ(backend.links().size(), std::size_t{1});
    REQUIRE_EQ(backend.links().front().id, *pair);
    REQUIRE_EQ(backend.links().front().shape, vss::gui::link_shape::split);
    REQUIRE_EQ(backend.links().front().sources.size(), 1);
    REQUIRE_EQ(backend.links().front().targets.size(), 2);

    // Every error code, and nothing changed by any of them.
    REQUIRE(backend.add_target(999, *d).error() == not_found);
    REQUIRE(backend.add_target(*pair, 999).error() == not_found);
    REQUIRE(backend.add_target(*pair, *a).error() == invalid);
    REQUIRE(backend.add_target(*pair, *c).error() == exists);
    REQUIRE(backend.remove_target(999, *c).error() == not_found);
    REQUIRE(backend.remove_target(*pair, 999).error() == not_found);
    REQUIRE(backend.remove_target(*pair, *d).error() == not_found);
    REQUIRE(backend.remove_target(*pair, *a).error() == invalid);
    REQUIRE_EQ(backend.links().front().targets.size(), 2);

    // The injected error comes first.
    backend.fail_next(vss::make_error_code(vss::errc::io_error));
    REQUIRE(backend.add_target(*pair, *d).error() ==
            vss::make_error_code(vss::errc::io_error));
    backend.fail_next(vss::make_error_code(vss::errc::io_error));
    REQUIRE(backend.remove_target(*pair, *c).error() ==
            vss::make_error_code(vss::errc::io_error));
    REQUIRE_EQ(backend.links().front().targets.size(), 2);

    // Removing the owner releases it; removing another target keeps it.
    REQUIRE(backend.set_owner(*pair, *c).has_value());
    REQUIRE(backend.add_target(*pair, *d).has_value());
    REQUIRE(backend.remove_target(*pair, *d).has_value());
    REQUIRE_EQ(backend.links().front().owner, *c);
    REQUIRE(backend.remove_target(*pair, *c).has_value());
    REQUIRE_EQ(backend.links().front().owner, vss::endpoint_id{0});
    REQUIRE_EQ(backend.links().front().id, *pair);

    // The last target stays.
    REQUIRE_EQ(backend.links().front().targets.size(), 1);
    REQUIRE(backend.remove_target(*pair, *b).error() == invalid);
    REQUIRE_EQ(backend.links().front().targets.size(), 1);

    // One-way links and buses are not edited in place.
    const auto joined = backend.join({*b, *c}, *d, vss::link_options{});
    REQUIRE(joined.has_value());
    REQUIRE(backend.add_target(*joined, *a).error() == unsupported);
    REQUIRE(backend.remove_target(*joined, *d).error() == unsupported);
    const auto redirected = backend.redirect(*a, *d, vss::link_options{});
    REQUIRE(redirected.has_value());
    REQUIRE(backend.add_target(*redirected, *c).error() == unsupported);
    vss::gui::capabilities caps = backend.caps();
    caps.shared_bus = true;
    backend.set_capabilities(caps);
    const auto bus = backend.bus({*b, *c}, {});
    REQUIRE(bus.has_value());
    REQUIRE(backend.add_target(*bus, *a).error() == unsupported);
    REQUIRE(backend.remove_target(*bus, *b).error() == unsupported);
}

TEST_CASE("fake backend: add_source and remove_source edit a one-way link")
{
    vss::gui::FakeStudioBackend backend;
    std::vector<vss::endpoint_id> ids;
    for (const char* name : {"a", "b", "c", "d", "e"})
    {
        const auto port = backend.create_virtual_port(
            QString::fromLatin1(name), vss::virtual_port_kind::loopback, true);
        REQUIRE(port.has_value());
        ids.push_back(*port);
    }
    const vss::endpoint_id a = ids[0];
    const vss::endpoint_id b = ids[1];
    const vss::endpoint_id c = ids[2];
    const vss::endpoint_id d = ids[3];
    const vss::endpoint_id e = ids[4];
    const auto not_found = vss::make_error_code(vss::errc::not_found);
    const auto unsupported = vss::make_error_code(vss::errc::unsupported);
    const auto invalid = vss::make_error_code(vss::errc::invalid_argument);
    const auto exists = vss::make_error_code(vss::errc::already_exists);

    const auto joined = backend.join({a, b}, c, vss::link_options{});
    REQUIRE(joined.has_value());

    // A source is added at the end, and the link is the same link.
    REQUIRE(backend.add_source(*joined, d).has_value());
    REQUIRE_EQ(backend.links().size(), std::size_t{1});
    REQUIRE_EQ(backend.links().front().id, *joined);
    REQUIRE_EQ(backend.links().front().shape, vss::gui::link_shape::join);
    REQUIRE_EQ(backend.links().front().sources.size(), 3);
    REQUIRE_EQ(backend.links().front().sources.back(), d);
    REQUIRE_EQ(backend.links().front().targets.size(), 1);

    // Every error code, and nothing changed by any of them.
    REQUIRE(backend.add_source(999, e).error() == not_found);
    REQUIRE(backend.add_source(*joined, 999).error() == not_found);
    REQUIRE(backend.add_source(*joined, c).error() == invalid);
    REQUIRE(backend.add_source(*joined, a).error() == exists);
    REQUIRE(backend.remove_source(999, a).error() == not_found);
    REQUIRE(backend.remove_source(*joined, 999).error() == not_found);
    REQUIRE(backend.remove_source(*joined, e).error() == not_found);
    // The target is not a source of the link.
    REQUIRE(backend.remove_source(*joined, c).error() == not_found);
    REQUIRE_EQ(backend.links().front().sources.size(), 3);

    // The injected error comes first.
    backend.fail_next(vss::make_error_code(vss::errc::io_error));
    REQUIRE(backend.add_source(*joined, e).error() ==
            vss::make_error_code(vss::errc::io_error));
    backend.fail_next(vss::make_error_code(vss::errc::io_error));
    REQUIRE(backend.remove_source(*joined, d).error() ==
            vss::make_error_code(vss::errc::io_error));
    REQUIRE_EQ(backend.links().front().sources.size(), 3);

    // Removing the owner releases it; removing another source keeps it.
    REQUIRE(backend.set_owner(*joined, d).has_value());
    REQUIRE(backend.remove_source(*joined, a).has_value());
    REQUIRE_EQ(backend.links().front().owner, d);
    REQUIRE(backend.remove_source(*joined, d).has_value());
    REQUIRE_EQ(backend.links().front().owner, vss::endpoint_id{0});
    REQUIRE_EQ(backend.links().front().id, *joined);

    // The last source stays, and the shape follows the count, as the
    // engine's does.
    REQUIRE_EQ(backend.links().front().sources.size(), 1);
    REQUIRE_EQ(backend.links().front().shape, vss::gui::link_shape::one_way);
    REQUIRE(backend.remove_source(*joined, b).error() == invalid);
    REQUIRE_EQ(backend.links().front().sources.size(), 1);

    // A monitor takes a source, and is a monitor again with one.
    const auto watched = backend.monitor(a, d);
    REQUIRE(watched.has_value());
    REQUIRE(backend.add_source(*watched, e).has_value());
    REQUIRE_EQ(backend.links().back().shape, vss::gui::link_shape::join);
    REQUIRE(!backend.links().back().options.emulate_modem_lines);
    REQUIRE(backend.remove_source(*watched, a).has_value());
    REQUIRE_EQ(backend.links().back().shape, vss::gui::link_shape::monitor);

    // Duplex links and buses are not edited this way.
    const auto split = backend.split(a, {b, c}, vss::link_options{});
    REQUIRE(split.has_value());
    REQUIRE(backend.add_source(*split, d).error() == unsupported);
    REQUIRE(backend.remove_source(*split, a).error() == unsupported);
    vss::gui::capabilities caps = backend.caps();
    caps.shared_bus = true;
    backend.set_capabilities(caps);
    const auto bus = backend.bus({d, e}, {});
    REQUIRE(bus.has_value());
    REQUIRE(backend.add_source(*bus, a).error() == unsupported);
    REQUIRE(backend.remove_source(*bus, d).error() == unsupported);
}

TEST_CASE("fake backend: add_member and remove_member edit a bus")
{
    vss::gui::FakeStudioBackend backend;
    vss::gui::capabilities caps = backend.caps();
    caps.shared_bus = true;
    backend.set_capabilities(caps);
    std::vector<vss::endpoint_id> ids;
    for (const char* name : {"a", "b", "c", "d", "e"})
    {
        const auto port = backend.create_virtual_port(
            QString::fromLatin1(name), vss::virtual_port_kind::loopback, true);
        REQUIRE(port.has_value());
        ids.push_back(*port);
    }
    const vss::endpoint_id a = ids[0];
    const vss::endpoint_id b = ids[1];
    const vss::endpoint_id c = ids[2];
    const vss::endpoint_id d = ids[3];
    const vss::endpoint_id e = ids[4];
    const auto not_found = vss::make_error_code(vss::errc::not_found);
    const auto unsupported = vss::make_error_code(vss::errc::unsupported);
    const auto invalid = vss::make_error_code(vss::errc::invalid_argument);
    const auto exists = vss::make_error_code(vss::errc::already_exists);

    const auto bus = backend.bus({a, b}, {});
    REQUIRE(bus.has_value());
    const auto other = backend.bus({d, e}, {});
    REQUIRE(other.has_value());

    // A member is added at the end, and the bus is the same bus.
    REQUIRE(backend.add_member(*bus, c).has_value());
    REQUIRE_EQ(backend.links().size(), std::size_t{2});
    REQUIRE_EQ(backend.links().front().id, *bus);
    REQUIRE_EQ(backend.links().front().shape, vss::gui::link_shape::bus);
    REQUIRE_EQ(backend.links().front().sources.size(), 3);
    REQUIRE_EQ(backend.links().front().sources.back(), c);
    REQUIRE_EQ(backend.links().front().targets.size(), 0);

    // Every error code, and nothing changed by any of them.
    REQUIRE(backend.add_member(999, c).error() == not_found);
    REQUIRE(backend.add_member(*bus, 999).error() == not_found);
    REQUIRE(backend.add_member(*bus, a).error() == exists);
    REQUIRE(backend.add_member(*bus, d).error() == exists);
    REQUIRE(backend.remove_member(999, a).error() == not_found);
    REQUIRE(backend.remove_member(*bus, 999).error() == not_found);
    REQUIRE(backend.remove_member(*bus, d).error() == not_found);
    REQUIRE_EQ(backend.links().front().sources.size(), 3);

    // The injected error comes first.
    backend.fail_next(vss::make_error_code(vss::errc::io_error));
    REQUIRE(backend.remove_member(*bus, c).error() ==
            vss::make_error_code(vss::errc::io_error));
    REQUIRE_EQ(backend.links().front().sources.size(), 3);

    // A removed member is free for another bus, and the bus keeps two.
    REQUIRE(backend.remove_member(*bus, a).has_value());
    REQUIRE(backend.add_member(*other, a).has_value());
    REQUIRE_EQ(backend.links().front().sources.size(), 2);
    REQUIRE(backend.remove_member(*bus, b).error() == invalid);
    REQUIRE(backend.remove_member(*bus, c).error() == invalid);
    REQUIRE_EQ(backend.links().front().sources.size(), 2);
    REQUIRE_EQ(backend.links().front().id, *bus);

    // Other links are not edited this way.
    const auto joined = backend.join({a, b}, c, vss::link_options{});
    REQUIRE(joined.has_value());
    REQUIRE(backend.add_member(*joined, d).error() == unsupported);
    REQUIRE(backend.remove_member(*joined, a).error() == unsupported);
}

TEST_CASE("fake backend: a bus goes on without a removed port")
{
    vss::gui::FakeStudioBackend backend;
    vss::gui::capabilities caps = backend.caps();
    caps.shared_bus = true;
    backend.set_capabilities(caps);
    std::vector<vss::endpoint_id> ids;
    for (const char* name : {"a", "b", "c"})
    {
        const auto port = backend.create_virtual_port(
            QString::fromLatin1(name), vss::virtual_port_kind::loopback, true);
        REQUIRE(port.has_value());
        ids.push_back(*port);
    }
    const auto bus = backend.bus(ids, {});
    REQUIRE(bus.has_value());
    REQUIRE(backend.remove_port(ids[0]).has_value());
    REQUIRE_EQ(backend.links().size(), std::size_t{1});
    REQUIRE_EQ(backend.links().front().id, *bus);
    REQUIRE_EQ(backend.links().front().sources.size(), 2);
    // One member is not a bus.
    REQUIRE(backend.remove_port(ids[1]).has_value());
    REQUIRE(backend.links().empty());
}

TEST_CASE("fake backend: a join goes on without a removed source")
{
    vss::gui::FakeStudioBackend backend;
    std::vector<vss::endpoint_id> ids;
    for (const char* name : {"a", "b", "c"})
    {
        const auto port = backend.create_virtual_port(
            QString::fromLatin1(name), vss::virtual_port_kind::loopback, true);
        REQUIRE(port.has_value());
        ids.push_back(*port);
    }
    const auto join =
        backend.join({ids[0], ids[1]}, ids[2], vss::link_options{});
    REQUIRE(join.has_value());
    REQUIRE(backend.set_owner(*join, ids[0]).has_value());
    REQUIRE(backend.remove_port(ids[0]).has_value());
    REQUIRE_EQ(backend.links().size(), std::size_t{1});
    REQUIRE_EQ(backend.links().front().id, *join);
    REQUIRE_EQ(backend.links().front().sources.size(), 1);
    REQUIRE_EQ(backend.links().front().owner, vss::endpoint_id{0});
    // The last source takes the link with it.
    REQUIRE(backend.remove_port(ids[1]).has_value());
    REQUIRE(backend.links().empty());
}

TEST_CASE("fake backend: a bus takes no more than the most members")
{
    vss::gui::FakeStudioBackend backend;
    vss::gui::capabilities caps = backend.caps();
    caps.shared_bus = true;
    backend.set_capabilities(caps);
    std::vector<vss::endpoint_id> ids;
    for (std::size_t index = 0; index <= vss::max_bus_members; ++index)
    {
        const auto port =
            backend.create_virtual_port(QStringLiteral("p%1").arg(index),
                                        vss::virtual_port_kind::loopback, true);
        REQUIRE(port.has_value());
        ids.push_back(*port);
    }
    const std::vector<vss::endpoint_id> first(
        ids.begin(), ids.begin() + (vss::max_bus_members - 1));
    const auto bus = backend.bus(first, {});
    REQUIRE(bus.has_value());
    REQUIRE(
        backend.add_member(*bus, ids[vss::max_bus_members - 1]).has_value());
    REQUIRE(backend.add_member(*bus, ids[vss::max_bus_members]).error() ==
            vss::make_error_code(vss::errc::invalid_argument));
}

TEST_CASE("fake backend: set_link_options changes a link in place")
{
    vss::gui::FakeStudioBackend backend;
    const auto a = backend.create_virtual_port(
        QStringLiteral("a"), vss::virtual_port_kind::loopback, true);
    const auto b = backend.create_virtual_port(
        QStringLiteral("b"), vss::virtual_port_kind::loopback, true);
    const auto c = backend.create_virtual_port(
        QStringLiteral("c"), vss::virtual_port_kind::loopback, true);
    REQUIRE(a.has_value());
    REQUIRE(b.has_value());
    REQUIRE(c.has_value());
    const auto not_found = vss::make_error_code(vss::errc::not_found);
    const auto invalid = vss::make_error_code(vss::errc::invalid_argument);

    const auto split = backend.split(*a, {*b, *c}, vss::link_options{});
    REQUIRE(split.has_value());

    vss::link_options options;
    options.delay_ms = 30;
    options.jitter_ms = 10;
    options.policy = vss::merge_policy::owner;
    options.emulate_modem_lines = false;
    REQUIRE(backend.set_link_options(*split, options).has_value());

    // The same link: its id, shape and ports are as they were.
    REQUIRE_EQ(backend.links().size(), std::size_t{1});
    const auto link = backend.links().front();
    REQUIRE_EQ(link.id, *split);
    REQUIRE_EQ(link.shape, vss::gui::link_shape::split);
    REQUIRE_EQ(link.sources.size(), 1);
    REQUIRE_EQ(link.targets.size(), 2);
    REQUIRE_EQ(link.options.delay_ms, 30u);
    REQUIRE_EQ(link.options.jitter_ms, 10u);
    REQUIRE(link.options.policy == vss::merge_policy::owner);
    REQUIRE(!link.options.emulate_modem_lines);

    // The owner stays while the policy is owner and goes when it is not.
    REQUIRE(backend.set_owner(*split, *b).has_value());
    options.delay_ms = 5;
    options.jitter_ms = 2;
    REQUIRE(backend.set_link_options(*split, options).has_value());
    REQUIRE_EQ(backend.links().front().owner, *b);
    options.policy = vss::merge_policy::interleave;
    REQUIRE(backend.set_link_options(*split, options).has_value());
    REQUIRE_EQ(backend.links().front().owner, vss::endpoint_id{0});

    // The latency is checked as the engine does, and a refusal changes
    // nothing.
    options.delay_ms = vss::max_link_delay_ms + 1;
    REQUIRE(backend.set_link_options(*split, options).error() == invalid);
    options.delay_ms = 10;
    options.jitter_ms = 11;
    REQUIRE(backend.set_link_options(*split, options).error() == invalid);
    REQUIRE_EQ(backend.links().front().options.delay_ms, 5u);
    REQUIRE(backend.set_link_options(999, vss::link_options{}).error() ==
            not_found);

    // The injected error comes first.
    backend.fail_next(vss::make_error_code(vss::errc::io_error));
    REQUIRE(backend.set_link_options(*split, vss::link_options{}).error() ==
            vss::make_error_code(vss::errc::io_error));
    REQUIRE_EQ(backend.links().front().options.delay_ms, 5u);
}

TEST_CASE("fake backend: a bus takes delay and jitter and nothing else")
{
    vss::gui::FakeStudioBackend backend;
    vss::gui::capabilities caps = backend.caps();
    caps.shared_bus = true;
    backend.set_capabilities(caps);
    const auto a = backend.create_virtual_port(
        QStringLiteral("a"), vss::virtual_port_kind::loopback, true);
    const auto b = backend.create_virtual_port(
        QStringLiteral("b"), vss::virtual_port_kind::loopback, true);
    REQUIRE(a.has_value());
    REQUIRE(b.has_value());
    const auto bus = backend.bus({*a, *b}, {});
    REQUIRE(bus.has_value());

    // Modem lines are forced off, as on creation.
    vss::link_options options;
    options.emulate_modem_lines = true;
    options.delay_ms = 40;
    REQUIRE(backend.set_link_options(*bus, options).has_value());
    REQUIRE(!backend.links().front().options.emulate_modem_lines);
    REQUIRE_EQ(backend.links().front().options.delay_ms, 40u);
    REQUIRE_EQ(backend.links().front().shape, vss::gui::link_shape::bus);

    // Any policy but interleave is refused and nothing changes.
    options.policy = vss::merge_policy::owner;
    options.delay_ms = 50;
    REQUIRE(backend.set_link_options(*bus, options).error() ==
            vss::make_error_code(vss::errc::unsupported));
    REQUIRE_EQ(backend.links().front().options.delay_ms, 40u);
}

TEST_CASE("fake backend: a monitor given modem lines is a one-way link")
{
    vss::gui::FakeStudioBackend backend;
    const auto a = backend.create_virtual_port(
        QStringLiteral("a"), vss::virtual_port_kind::loopback, true);
    const auto b = backend.create_virtual_port(
        QStringLiteral("b"), vss::virtual_port_kind::loopback, true);
    REQUIRE(a.has_value());
    REQUIRE(b.has_value());
    const auto monitor = backend.monitor(*a, *b);
    REQUIRE(monitor.has_value());
    REQUIRE_EQ(backend.links().front().shape, vss::gui::link_shape::monitor);

    vss::link_options options;
    options.emulate_modem_lines = true;
    REQUIRE(backend.set_link_options(*monitor, options).has_value());
    REQUIRE_EQ(backend.links().front().id, *monitor);
    REQUIRE_EQ(backend.links().front().shape, vss::gui::link_shape::one_way);

    options.emulate_modem_lines = false;
    REQUIRE(backend.set_link_options(*monitor, options).has_value());
    REQUIRE_EQ(backend.links().front().shape, vss::gui::link_shape::monitor);
}

TEST_CASE("fake backend: snapshot and apply round trip")
{
    vss::gui::FakeStudioBackend backend;
    const auto a = backend.create_virtual_port(
        QStringLiteral("a"), vss::virtual_port_kind::loopback, true);
    const auto b = backend.create_mock_port(QStringLiteral("fixture"),
                                            vss::serial_settings{},
                                            QStringLiteral("scripted"));
    REQUIRE(a.has_value());
    REQUIRE(b.has_value());
    REQUIRE(backend.connect_ports(*a, *b, vss::link_options{}).has_value());

    const vss::config::document document = backend.snapshot();
    REQUIRE_EQ(document.ports.size(), std::size_t{2});
    REQUIRE_EQ(document.links.size(), std::size_t{1});

    vss::gui::FakeStudioBackend copy;
    const auto applied = copy.apply(document, true);
    REQUIRE(applied.has_value());
    REQUIRE_EQ(copy.ports().size(), std::size_t{2});
    REQUIRE_EQ(copy.links().size(), std::size_t{1});
    REQUIRE_EQ(copy.ports()[0].name, QStringLiteral("a"));
    REQUIRE_EQ(copy.links()[0].shape, vss::gui::link_shape::two_way);
}

TEST_CASE("fake backend: wire timing is set, saved, applied and refused on a bus")
{
    vss::gui::FakeStudioBackend backend;
    vss::gui::capabilities caps = backend.caps();
    caps.shared_bus = true;
    backend.set_capabilities(caps);
    const auto a = backend.create_virtual_port(
        QStringLiteral("a"), vss::virtual_port_kind::loopback, true);
    const auto b = backend.create_virtual_port(
        QStringLiteral("b"), vss::virtual_port_kind::loopback, true);
    REQUIRE(a.has_value());
    REQUIRE(b.has_value());
    const auto invalid = vss::make_error_code(vss::errc::invalid_argument);
    const auto unsupported = vss::make_error_code(vss::errc::unsupported);

    const auto link = backend.connect_ports(*a, *b, vss::link_options{});
    REQUIRE(link.has_value());
    REQUIRE(!backend.links().front().options.wire_timing.enabled);

    vss::link_options options;
    options.wire_timing.enabled = true;
    options.wire_timing.bit_rate = 9600;
    options.wire_timing.framing =
        vss::wire_framing{7, vss::parity_mode::even, vss::stop_bits_mode::two};
    REQUIRE(backend.set_link_options(*link, options).has_value());
    REQUIRE(backend.links().front().options.wire_timing ==
            options.wire_timing);

    // It is saved, and applied again.
    const vss::config::document document = backend.snapshot();
    REQUIRE_EQ(document.links.size(), std::size_t{1});
    REQUIRE(document.links[0].wire_timing == options.wire_timing);
    vss::gui::FakeStudioBackend copy;
    REQUIRE(copy.apply(document, true).has_value());
    REQUIRE(copy.links()[0].options.wire_timing == options.wire_timing);

    // Values out of range are refused and change nothing.
    options.wire_timing.bit_rate = 10;
    REQUIRE(backend.set_link_options(*link, options).error() == invalid);
    REQUIRE_EQ(backend.links().front().options.wire_timing.bit_rate, 9600u);

    // A bus has a wire of its own.
    vss::link_options on_bus;
    on_bus.wire_timing.enabled = true;
    REQUIRE(backend.bus({*a, *b}, on_bus).error() == unsupported);
    const auto bus = backend.bus({*a, *b}, vss::link_options{});
    REQUIRE(bus.has_value());
    REQUIRE(backend.set_link_options(*bus, on_bus).error() == unsupported);
}

TEST_CASE("fake backend: errors are returned and capabilities are visible")
{
    vss::gui::FakeStudioBackend backend;
    backend.fail_next(vss::make_error_code(vss::errc::permission_denied));

    const auto failed = backend.create_virtual_port(
        QStringLiteral("a"), vss::virtual_port_kind::loopback, true);
    REQUIRE(!failed.has_value());
    REQUIRE_EQ(failed.error(),
               vss::make_error_code(vss::errc::permission_denied));
    REQUIRE(backend.ports().empty());

    const auto unknown = backend.remove_port(42);
    REQUIRE(!unknown.has_value());
    REQUIRE_EQ(unknown.error(), vss::make_error_code(vss::errc::not_found));

    vss::gui::capabilities caps;
    caps.faults = true;
    caps.peer_open = true;
    backend.set_capabilities(caps);
    REQUIRE(backend.caps().faults);
    REQUIRE(backend.caps().peer_open);

    const auto port = backend.create_virtual_port(
        QStringLiteral("a"), vss::virtual_port_kind::loopback, true);
    REQUIRE(port.has_value());
    backend.set_peer_state(*port, vss::gui::peer_state::not_open);
    REQUIRE_EQ(vss_test::require_value(backend.port(*port)).peer,
               vss::gui::peer_state::not_open);
}

namespace
{

/// A backend with a shared bus and the given half-duplex capability, and
/// three loopback ports.
struct bus_fixture
{
    explicit bus_fixture(bool half_duplex)
    {
        vss::gui::capabilities caps = backend.caps();
        caps.shared_bus = true;
        caps.half_duplex_bus = half_duplex;
        backend.set_capabilities(caps);
        for (const char* name : {"a", "b", "c"})
        {
            const auto made = backend.create_virtual_port(
                QString::fromLatin1(name), vss::virtual_port_kind::loopback,
                true);
            REQUIRE(made.has_value());
            members.push_back(*made);
        }
    }

    vss::gui::FakeStudioBackend backend;
    std::vector<vss::endpoint_id> members;
};

vss::link_options line_options()
{
    vss::link_options options;
    options.delay_ms = 20;
    options.jitter_ms = 5;
    options.half_duplex.enabled = true;
    options.half_duplex.bit_rate = 19200;
    options.half_duplex.turnaround_ms = 3;
    options.half_duplex.on_collision = vss::collision_action::garble;
    options.half_duplex.rts_gating = true;
    return options;
}

} // namespace

TEST_CASE("fake backend: a half-duplex bus keeps its line, delay and jitter")
{
    bus_fixture fixture(true);
    const auto made = fixture.backend.bus(fixture.members, line_options());
    REQUIRE(made.has_value());

    const auto links = fixture.backend.links();
    REQUIRE_EQ(links.size(), std::size_t{1});
    REQUIRE_EQ(links[0].shape, vss::gui::link_shape::bus);
    REQUIRE(links[0].options.half_duplex == line_options().half_duplex);
    REQUIRE_EQ(links[0].options.delay_ms, 20u);
    REQUIRE_EQ(links[0].options.jitter_ms, 5u);
    REQUIRE(!links[0].options.emulate_modem_lines);

    // A plain bus has no half-duplex line.
    bus_fixture plain(true);
    REQUIRE(plain.backend.bus(plain.members, vss::link_options{}).has_value());
    REQUIRE(!plain.backend.links()[0].options.half_duplex.enabled);
}

TEST_CASE("fake backend: a half-duplex bus needs the capability")
{
    bus_fixture fixture(false);
    const auto refused = fixture.backend.bus(fixture.members, line_options());
    REQUIRE(!refused.has_value());
    REQUIRE_EQ(refused.error(), vss::make_error_code(vss::errc::unsupported));
    REQUIRE(fixture.backend.links().empty());

    // A bus without the line is still made.
    REQUIRE(
        fixture.backend.bus(fixture.members, vss::link_options{}).has_value());
}

TEST_CASE("fake backend: a bus refuses values outside the limits")
{
    bus_fixture fixture(true);
    const auto refused = [&fixture](const vss::link_options& options)
    {
        const auto made = fixture.backend.bus(fixture.members, options);
        return !made.has_value() &&
               made.error() ==
                   vss::make_error_code(vss::errc::invalid_argument);
    };

    vss::link_options slow = line_options();
    slow.half_duplex.bit_rate = vss::min_bus_bit_rate - 1;
    REQUIRE(refused(slow));
    vss::link_options fast = line_options();
    fast.half_duplex.bit_rate = vss::max_bus_bit_rate + 1;
    REQUIRE(refused(fast));
    vss::link_options turn = line_options();
    turn.half_duplex.turnaround_ms = vss::max_link_delay_ms + 1;
    REQUIRE(refused(turn));
    vss::link_options jitter = line_options();
    jitter.jitter_ms = jitter.delay_ms + 1;
    REQUIRE(refused(jitter));
    REQUIRE(fixture.backend.links().empty());
}

TEST_CASE("fake backend: snapshot and apply keep a bus line and its delay")
{
    bus_fixture fixture(true);
    REQUIRE(fixture.backend.bus(fixture.members, line_options()).has_value());

    const vss::config::document document = fixture.backend.snapshot();
    REQUIRE_EQ(document.links.size(), std::size_t{1});
    REQUIRE_EQ(document.links[0].mode, std::string("bus"));
    REQUIRE(document.links[0].half_duplex == line_options().half_duplex);
    REQUIRE_EQ(document.links[0].delay_ms, 20u);
    REQUIRE_EQ(document.links[0].jitter_ms, 5u);

    vss::gui::FakeStudioBackend copy;
    vss::gui::capabilities caps = copy.caps();
    caps.shared_bus = true;
    caps.half_duplex_bus = true;
    copy.set_capabilities(caps);
    REQUIRE(copy.apply(document, true).has_value());
    REQUIRE_EQ(copy.links().size(), std::size_t{1});
    REQUIRE(copy.links()[0].options.half_duplex == line_options().half_duplex);
    REQUIRE_EQ(copy.links()[0].options.delay_ms, 20u);
    REQUIRE_EQ(copy.links()[0].options.jitter_ms, 5u);

    // Without the capability the document is refused and nothing changes.
    vss::gui::FakeStudioBackend limited;
    caps.half_duplex_bus = false;
    limited.set_capabilities(caps);
    const auto refused = limited.apply(document, true);
    REQUIRE(!refused.has_value());
    REQUIRE_EQ(refused.error(), vss::make_error_code(vss::errc::unsupported));
    REQUIRE(limited.links().empty());
}

TEST_CASE("fake backend: apply adds to the ports and replace swaps them")
{
    vss::config::document document;
    for (const char* name : {"a", "b"})
    {
        vss::config::port_entry port;
        port.name = name;
        port.kind = "virtual";
        port.virtual_kind = "loopback";
        document.ports.push_back(port);
    }
    vss::config::link_entry link;
    link.mode = "duplex";
    link.sources = {"a"};
    link.targets = {"b"};
    document.links.push_back(link);

    // Like the engine, apply adds: the same setup twice is four ports, and the
    // names of the second are numbered.
    vss::gui::FakeStudioBackend backend;
    REQUIRE(backend.apply(document, true).has_value());
    REQUIRE(backend.apply(document, true).has_value());
    REQUIRE_EQ(backend.ports().size(), std::size_t{4});
    REQUIRE_EQ(backend.links().size(), std::size_t{2});
    REQUIRE_EQ(backend.ports()[2].name, QStringLiteral("a-2"));
    const vss::link_id second = backend.links()[1].id;
    REQUIRE_EQ(backend.links()[1].sources.size(), qsizetype{1});
    REQUIRE_EQ(backend.links()[1].sources[0], backend.ports()[2].id);
    REQUIRE(second != backend.links()[0].id);

    // Replace leaves the document's ports and links.
    REQUIRE(backend.replace(document).has_value());
    REQUIRE_EQ(backend.ports().size(), std::size_t{2});
    REQUIRE_EQ(backend.links().size(), std::size_t{1});
    REQUIRE_EQ(backend.ports()[0].name, QStringLiteral("a"));
}

TEST_CASE("fake backend: a setup's plugin parts stay with their port")
{
    const auto at =
        [](const vss::gui::FakeStudioBackend& backend, const char* name)
    {
        for (const auto& entry : backend.snapshot().ports)
        {
            if (entry.name == name)
                return entry.plugins;
        }
        return std::vector<vss::config::plugin_binding>{};
    };

    vss::config::document document;
    vss::config::port_entry port;
    port.name = "meter";
    port.kind = "mock";
    vss::config::plugin_binding binding;
    binding.id = "org.example.acme";
    binding.kind = "fixture";
    binding.type = "meter";
    binding.name = "Acme Meters";
    port.plugins.push_back(binding);
    document.ports.push_back(port);

    vss::gui::FakeStudioBackend backend;
    REQUIRE(backend.apply(document, true).has_value());
    REQUIRE_EQ(at(backend, "meter").size(), std::size_t{1});
    REQUIRE(at(backend, "meter")[0].type == "meter");

    // A port made by hand has no part, and a setup read again keeps saying
    // what the first one said about its own ports.
    REQUIRE(backend
                .create_mock_port(QStringLiteral("plain"), {},
                                  QStringLiteral("scripted"))
                .has_value());
    REQUIRE(at(backend, "plain").empty());
    REQUIRE(backend.replace(document).has_value());
    REQUIRE_EQ(backend.ports().size(), std::size_t{1});
    REQUIRE_EQ(at(backend, "meter").size(), std::size_t{1});

    // The part goes with the port: a record of a port that is not there is
    // dropped, so a port made later with the same name does not inherit it.
    REQUIRE(backend.remove_port(backend.ports().front().id).has_value());
    REQUIRE(backend
                .create_mock_port(QStringLiteral("meter"), {},
                                  QStringLiteral("scripted"))
                .has_value());
    REQUIRE(at(backend, "meter").empty());
}
