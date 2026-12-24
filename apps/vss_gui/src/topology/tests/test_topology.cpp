//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "test_framework.hpp"

#include "backend/fake_studio_backend.hpp"
#include "rendering/render_state.hpp"
#include "shell/shell_window.hpp"
#include "theme/focus_ring_style.hpp"
#include "theme/theme.hpp"
#include "topology/link_curve.hpp"
#include "topology/link_item.hpp"
#include "topology/links_list.hpp"
#include "topology/node_item.hpp"
#include "topology/topology_layout.hpp"
#include "topology/topology_text.hpp"
#include "topology/topology_view.hpp"
#include "widgets/notes.hpp"

#include <vss/config/document.hpp>

#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QDir>
#include <QDockWidget>
#include <QFontMetricsF>
#include <QHash>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QSet>
#include <QThread>
#include <QScrollBar>
#include <QSettings>
#include <QStatusBar>
#include <QToolButton>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace topo = vss::gui::topology;

namespace
{

void clear_settings()
{
    QSettings settings;
    settings.clear();
}

/// The sample setup of the Workspace mockup: device plus three virtual ports.
struct graph_fixture
{
    vss::gui::FakeStudioBackend backend;
    vss::endpoint_id device = 0;
    vss::endpoint_id terminal = 0;
    vss::endpoint_id test_tool = 0;
    vss::endpoint_id logger = 0;
    vss::link_id link = 0;

    graph_fixture()
    {
        if (const auto created = backend.attach_serial(
                QStringLiteral("device"), QStringLiteral("serial://COM3"), {},
                true))
        {
            device = *created;
        }
        if (const auto created = backend.create_virtual_port(
                QStringLiteral("terminal"), vss::virtual_port_kind::pty, true))
        {
            terminal = *created;
        }
        if (const auto created = backend.create_virtual_port(
                QStringLiteral("test-tool"), vss::virtual_port_kind::pty, true))
        {
            test_tool = *created;
        }
        if (const auto created = backend.create_virtual_port(
                QStringLiteral("logger"), vss::virtual_port_kind::loopback,
                true))
        {
            logger = *created;
        }
        if (const auto created =
                backend.split(device, {terminal, test_tool, logger}, {}))
        {
            link = *created;
        }
    }
};

void click(QWidget* target, const QPoint& position)
{
    const QPointF local(position);
    const QPointF global(target->mapToGlobal(position));
    QMouseEvent press(QEvent::MouseButtonPress, local, global, Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(target, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, local, global,
                        Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(target, &release);
    QApplication::processEvents();
}

void double_click(QWidget* target, const QPoint& position)
{
    click(target, position);
    const QPointF local(position);
    const QPointF global(target->mapToGlobal(position));
    QMouseEvent press(QEvent::MouseButtonDblClick, local, global,
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(target, &press);
    // The release that ends a real double-click, so the item does not keep
    // the mouse.
    QMouseEvent release(QEvent::MouseButtonRelease, local, global,
                        Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(target, &release);
    QApplication::processEvents();
}

void send_key(QWidget* target, int key,
              Qt::KeyboardModifiers modifiers = Qt::NoModifier)
{
    QKeyEvent press(QEvent::KeyPress, key, modifiers);
    QApplication::sendEvent(target, &press);
    QKeyEvent release(QEvent::KeyRelease, key, modifiers);
    QApplication::sendEvent(target, &release);
    QApplication::processEvents();
}

const topo::topo_node_placement* placement(const topo::topology_layout& layout,
                                           vss::endpoint_id id)
{
    return layout.find_node(id);
}

QVector<topo::topo_node_input> equal_nodes(int count)
{
    QVector<topo::topo_node_input> nodes;
    for (int index = 1; index <= count; ++index)
        nodes.append(
            {static_cast<vss::endpoint_id>(index), QSizeF(168.0, 56.0)});
    return nodes;
}

/// The connection of a port that the test has given one.
vss::gui::connection_view&
connection_at(std::vector<vss::gui::port_view>& ports, std::size_t at)
{
    auto& connection = ports[at].connection;
    REQUIRE(connection.has_value());
    return *connection;
}

} // namespace

TEST_CASE("topology: empty state, hint and accessible summary")
{
    topo::TopologyView view;
    view.resize(800, 600);
    view.show();
    QApplication::processEvents();

    REQUIRE_EQ(view.node_count(), 0);
    REQUIRE_EQ(view.link_count(), 0);
    REQUIRE_EQ(view.accessibleName(), QStringLiteral("Topology"));
    REQUIRE_EQ(view.accessibleDescription(),
               QStringLiteral("No ports yet. Add a port to see it here."));
    REQUIRE_EQ(view.summary(),
               QStringLiteral("No ports yet. Add a port to see it here."));

    auto* empty = view.findChild<QLabel*>(QStringLiteral("topologyEmptyState"));
    REQUIRE(empty != nullptr);
    REQUIRE(empty->isVisible());
    REQUIRE_EQ(empty->text(), QStringLiteral("Add a port to see it here."));
    REQUIRE_EQ(empty->accessibleName(),
               QStringLiteral("Add a port to see it here."));

    auto* hint = view.findChild<QLabel*>(QStringLiteral("topologyHint"));
    REQUIRE(hint != nullptr);
    REQUIRE_EQ(hint->text(),
               QStringLiteral("Click a box to inspect it. Click a line to "
                              "select the link."));
    REQUIRE_EQ(hint->accessibleName(),
               QStringLiteral("Click a box to inspect it. Click a line to "
                              "select the link."));

    view.set_topology({}, {});
    REQUIRE(empty->isVisible());
    view.close();
}

TEST_CASE("topology: nodes, sizes, link names and the generated summary")
{
    graph_fixture fixture;
    REQUIRE_NE(fixture.link, 0);

    topo::TopologyView view;
    view.resize(1000, 700);
    view.show();
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();

    REQUIRE_EQ(view.node_count(), 4);
    REQUIRE_EQ(view.link_count(), 1);
    REQUIRE(view.node_is_device(fixture.device));
    REQUIRE(!view.node_is_device(fixture.terminal));
    REQUIRE_EQ(view.node_size(fixture.device).height(), 64.0);
    REQUIRE(view.node_size(fixture.terminal).height() >= 56.0);
    REQUIRE(view.node_size(fixture.terminal).width() >= 168.0);
    REQUIRE_EQ(view.summary(),
               QStringLiteral("4 ports, 1 link: split from device to terminal, "
                              "test-tool and logger"));
    REQUIRE_EQ(view.accessibleDescription(), view.summary());
    REQUIRE_EQ(view.link_description(fixture.link),
               QStringLiteral("Split link, device to 3 ports, two-way"));
    REQUIRE_EQ(view.link_descriptions().size(), 1);
    REQUIRE_EQ(view.node_badges(fixture.device).size(), 0);

    // The split link's visual labels are Split above and two-way below.
    REQUIRE_EQ(vss::gui::topology_text::link_primary_label(
                   vss::gui::link_shape::split),
               QStringLiteral("Split"));
    REQUIRE_EQ(vss::gui::topology_text::link_primary_label(
                   vss::gui::link_shape::two_way),
               QStringLiteral("two-way"));
    REQUIRE_EQ(
        vss::gui::topology_text::link_primary_label(vss::gui::link_shape::join),
        QStringLiteral("Join"));
    REQUIRE_EQ(vss::gui::topology_text::link_primary_label(
                   vss::gui::link_shape::monitor),
               QStringLiteral("monitor"));
    REQUIRE_EQ(vss::gui::topology_text::link_primary_label(
                   vss::gui::link_shape::one_way),
               QString());

    view.close();
}

TEST_CASE("topology: owner, dropped and unlinked badges")
{
    std::vector<vss::gui::port_view> ports(3);
    ports[0].id = 1;
    ports[0].name = QStringLiteral("device");
    ports[0].path = QStringLiteral("COM1");
    ports[0].kind = vss::endpoint_kind::virtual_port;
    ports[0].stats.dropped = 3;
    ports[1].id = 2;
    ports[1].name = QStringLiteral("recipe-tool");
    ports[1].path = QStringLiteral("COM9");
    ports[1].kind = vss::endpoint_kind::virtual_port;
    ports[2].id = 3;
    ports[2].name = QStringLiteral("modem");
    ports[2].path = QStringLiteral("scripted");
    ports[2].kind = vss::endpoint_kind::mock;
    ports[2].studio_only = true;

    vss::gui::link_view link;
    link.id = 1;
    link.shape = vss::gui::link_shape::join;
    link.mode = vss::link_mode::one_way;
    link.sources = {2};
    link.targets = {1};
    link.options.policy = vss::merge_policy::owner;
    link.owner = 2;

    topo::TopologyView view;
    view.set_topology(ports, {link});

    REQUIRE_EQ(view.node_badges(2), QStringList{QStringLiteral("Owner")});
    REQUIRE_EQ(view.node_badges(1), QStringList{QStringLiteral("Dropped")});
    REQUIRE_EQ(view.node_badges(3), QStringList{QStringLiteral("not linked")});
    REQUIRE(view.node_is_unlinked(3));
    REQUIRE(!view.node_is_unlinked(1));
    // The target of a join uses the taller 64 px box even when it is virtual.
    REQUIRE_EQ(view.node_size(1).height(), 64.0);
    REQUIRE_EQ(view.node_size(2).height(), 56.0);
}

TEST_CASE("topology: a network client shows where it connects and its state")
{
    std::vector<vss::gui::port_view> ports(4);
    const char* const names[] = {"server", "connecting", "failed", "up"};
    for (std::size_t index = 0; index < ports.size(); ++index)
    {
        ports[index].id = static_cast<vss::endpoint_id>(index + 1);
        ports[index].name = QString::fromLatin1(names[index]);
        ports[index].kind = vss::endpoint_kind::rfc2217;
        ports[index].path = QStringLiteral("rfc2217://10.0.0.%1:4001")
                                .arg(index + 1);
    }
    ports[0].path = QStringLiteral("rfc2217-listen://0.0.0.0:4001");
    for (std::size_t index = 1; index < ports.size(); ++index)
    {
        vss::gui::connection_view connection;
        connection.target = ports[index].path;
        ports[index].connection = connection;
    }
    connection_at(ports, 2).phase = vss::gui::connect_phase::failed;
    connection_at(ports, 2).reason = QStringLiteral("Connection refused");
    connection_at(ports, 3).phase = vss::gui::connect_phase::connected;

    // Whether motion is reduced follows the system setting unless the
    // variable says otherwise, and a CI session can have animations off. Ask
    // for motion, so the test does not depend on the machine.
    qputenv("VSS_REDUCE_MOTION", QByteArrayLiteral("0"));
    topo::TopologyView view;
    view.set_topology(ports, {});

    // The address is on the pill, as a server's bind address is.
    REQUIRE_EQ(vss::gui::topology_text::node_detail(ports[1]),
               QStringLiteral("rfc2217://10.0.0.2:4001"));
    // Only a failure gets a chip; a try under way turns the icon.
    REQUIRE(!view.node_badges(2).contains(QStringLiteral("Failed")));
    REQUIRE(view.node_badges(3).contains(QStringLiteral("Failed")));
    REQUIRE(!view.node_badges(4).contains(QStringLiteral("Failed")));
    // An open connection says so on the pill too.
    REQUIRE(view.node_badges(4).contains(QStringLiteral("Connected")));
    REQUIRE(!view.node_badges(2).contains(QStringLiteral("Connected")));
    REQUIRE(vss::gui::topology_text::node_tooltip(ports[2], true)
                .contains(QStringLiteral("Could not connect to "
                                         "rfc2217://10.0.0.3:4001: "
                                         "Connection refused.")));
    REQUIRE(view.node_spins(2));
    REQUIRE(!view.node_spins(3));
    REQUIRE(!view.node_spins(4));
    REQUIRE(!view.node_spins(1));
    // Reduced motion keeps the icon still.
    REQUIRE(view.node_spin_timer_running());
    qputenv("VSS_REDUCE_MOTION", QByteArrayLiteral("1"));
    topo::TopologyView still;
    still.set_topology(ports, {});
    REQUIRE(!still.node_spin_timer_running());
    qunsetenv("VSS_REDUCE_MOTION");
    // A change of state reaches the canvas.
    connection_at(ports, 1).phase = vss::gui::connect_phase::connected;
    view.set_topology(ports, {});
    REQUIRE(!view.node_spins(2));
    REQUIRE(view.node_badges(2).contains(QStringLiteral("Connected")));
    connection_at(ports, 1).phase = vss::gui::connect_phase::connecting;
    view.set_topology(ports, {});

    // For a person to review: connecting, failed, connected and a server.
    const QString directory = QDir(QCoreApplication::applicationDirPath())
                                  .filePath(QStringLiteral("../gui-shots"));
    REQUIRE(QDir().mkpath(directory));
    view.resize(760, 360);
    view.show();
    QApplication::processEvents();
    REQUIRE(view.grab().save(QDir(directory).filePath(
        QStringLiteral("network-client-states.png"))));
    view.hide();
}

TEST_CASE("topology: a stopped port says so and offers Start")
{
    std::vector<vss::gui::port_view> ports(2);
    ports[0].id = 1;
    ports[0].name = QStringLiteral("client");
    ports[0].path = QStringLiteral("tcp://10.0.0.9:9001");
    ports[0].kind = vss::endpoint_kind::tcp;
    ports[0].can_stop = true;
    vss::gui::connection_view connection;
    connection.target = ports[0].path;
    ports[0].connection = connection;
    ports[1].id = 2;
    ports[1].name = QStringLiteral("plain");
    ports[1].path = QStringLiteral("COM9");
    ports[1].kind = vss::endpoint_kind::virtual_port;

    vss::gui::capabilities caps;
    caps.port_stop = true;
    topo::TopologyView view;
    view.set_capabilities(caps);
    view.set_topology(ports, {});
    REQUIRE(view.node_menu_labels(1).contains(QStringLiteral("Stop")));
    REQUIRE(!view.node_menu_labels(1).contains(QStringLiteral("Start")));
    // A virtual port cannot be stopped.
    REQUIRE(!view.node_menu_labels(2).contains(QStringLiteral("Stop")));

    ports[0].stopped = true;
    connection_at(ports, 0).phase = vss::gui::connect_phase::stopped;
    view.set_topology(ports, {});
    REQUIRE(view.node_menu_labels(1).contains(QStringLiteral("Start")));
    // Stopped is its own state: a chip, no spinning icon, no failure.
    REQUIRE(view.node_badges(1).contains(QStringLiteral("Stopped")));
    REQUIRE(!view.node_badges(1).contains(QStringLiteral("Failed")));
    REQUIRE(!view.node_spins(1));
    REQUIRE(vss::gui::topology_text::node_tooltip(ports[0], true)
                .contains(QStringLiteral("Stopped. Not connecting to "
                                         "tcp://10.0.0.9:9001.")));
}

TEST_CASE("topology: Pause and Resume in the menu, and a paused port")
{
    std::vector<vss::gui::port_view> ports(1);
    ports[0].id = 1;
    ports[0].name = QStringLiteral("client");
    ports[0].path = QStringLiteral("tcp://10.0.0.9:9001");
    ports[0].kind = vss::endpoint_kind::tcp;
    ports[0].can_stop = true;
    vss::gui::connection_view connection;
    connection.target = ports[0].path;
    ports[0].connection = connection;

    vss::gui::capabilities caps;
    caps.port_stop = true;
    caps.port_pause = true;
    topo::TopologyView view;
    view.set_capabilities(caps);
    view.set_topology(ports, {});
    REQUIRE(view.node_menu_labels(1).contains(QStringLiteral("Pause")));
    REQUIRE(view.node_menu_labels(1).contains(QStringLiteral("Stop")));
    REQUIRE(!view.node_menu_labels(1).contains(QStringLiteral("Resume")));

    ports[0].paused = true;
    connection_at(ports, 0).phase = vss::gui::connect_phase::paused;
    view.set_topology(ports, {});
    REQUIRE(view.node_menu_labels(1).contains(QStringLiteral("Resume")));
    REQUIRE(view.node_menu_labels(1).contains(QStringLiteral("Stop")));
    REQUIRE(!view.node_menu_labels(1).contains(QStringLiteral("Pause")));
    // Paused is its own state: a chip, no spinning icon, no failure.
    REQUIRE(view.node_badges(1).contains(QStringLiteral("Paused")));
    REQUIRE(!view.node_badges(1).contains(QStringLiteral("Stopped")));
    REQUIRE(!view.node_badges(1).contains(QStringLiteral("Failed")));
    REQUIRE(!view.node_spins(1));
    REQUIRE(vss::gui::topology_text::node_tooltip(ports[0], true)
                .contains(QStringLiteral("Paused. Not connecting to "
                                         "tcp://10.0.0.9:9001.")));

    // A stopped port has Start only.
    ports[0].paused = false;
    ports[0].stopped = true;
    connection_at(ports, 0).phase = vss::gui::connect_phase::stopped;
    view.set_topology(ports, {});
    REQUIRE(view.node_menu_labels(1).contains(QStringLiteral("Start")));
    REQUIRE(!view.node_menu_labels(1).contains(QStringLiteral("Pause")));

    // Without the capability there is no Pause.
    caps.port_pause = false;
    ports[0].stopped = false;
    connection_at(ports, 0).phase = vss::gui::connect_phase::connecting;
    view.set_capabilities(caps);
    view.set_topology(ports, {});
    REQUIRE(!view.node_menu_labels(1).contains(QStringLiteral("Pause")));
}

TEST_CASE("topology: layout for split, join, straight, chain and unlinked")
{
    const topo::topology_metrics metrics;
    const QVector<topo::topo_node_input> nodes = equal_nodes(6);

    // Split: one source, three targets, one junction in the gap that a curve
    // runs to each target from.
    {
        const QVector<topo::topo_link_input> links{
            {1, vss::gui::link_shape::split, {1}, {2, 3, 4}, false}};
        const topo::topology_layout layout =
            topo::compute_topology_layout(equal_nodes(4), links, metrics);
        REQUIRE_EQ(layout.links.size(), 1);
        const topo::topo_link_placement& link = layout.links.first();
        REQUIRE(link.bar.isNull());
        REQUIRE(!link.stroke.isEmpty());
        REQUIRE_EQ(link.segments.size(), 4);
        const qreal junction_x = link.segments.first().p2().x();

        const QRectF source = layout.node_rect(1);
        const QRectF first = layout.node_rect(2);
        const QRectF second = layout.node_rect(3);
        const QRectF third = layout.node_rect(4);
        REQUIRE(source.right() < first.left());
        REQUIRE_NEAR(first.left() - source.right(), metrics.horizontal_gap,
                     0.01);
        REQUIRE_NEAR(second.top() - first.bottom(), metrics.vertical_gap, 0.01);
        REQUIRE_NEAR(third.top() - second.bottom(), metrics.vertical_gap, 0.01);
        REQUIRE(junction_x > source.right());
        REQUIRE(junction_x < first.left());
        const qreal group_centre = (first.top() + third.bottom()) / 2.0;
        REQUIRE_NEAR(source.center().y(), group_centre, 0.5);
        REQUIRE_NEAR(link.primary_anchor.x(),
                     (source.right() + junction_x) / 2.0, 0.01);

        // The curves never cross each other.
        QVector<QPainterPath> curves;
        for (const QPolygonF& polygon : link.stroke.toSubpathPolygons())
        {
            QPainterPath curve;
            curve.addPolygon(polygon);
            curves.append(curve);
        }
        for (qsizetype a = 0; a < curves.size(); ++a)
        {
            for (qsizetype b = a + 1; b < curves.size(); ++b)
                REQUIRE_EQ(topo::path_crossings(curves.at(a), curves.at(b)), 0);
        }
    }

    // Join mirrors the split: two sources into one target.
    {
        const QVector<topo::topo_node_input> join_nodes{
            {2, QSizeF(168.0, 56.0)},
            {3, QSizeF(168.0, 56.0)},
            {4, QSizeF(168.0, 56.0)}};
        const QVector<topo::topo_link_input> links{
            {1, vss::gui::link_shape::join, {2, 3}, {4}, false}};
        const topo::topology_layout layout =
            topo::compute_topology_layout(join_nodes, links, metrics);
        REQUIRE_EQ(layout.links.size(), 1);
        const topo::topo_link_placement& link = layout.links.first();
        REQUIRE(link.bar.isNull());
        REQUIRE(!link.stroke.isEmpty());
        REQUIRE_EQ(link.segments.size(), 3);

        const QRectF first = layout.node_rect(2);
        const QRectF second = layout.node_rect(3);
        const QRectF target = layout.node_rect(4);
        REQUIRE(first.right() < target.left());
        REQUIRE_NEAR(second.top() - first.bottom(), metrics.vertical_gap, 0.01);
        const qreal group_centre = (first.top() + second.bottom()) / 2.0;
        REQUIRE_NEAR(target.center().y(), group_centre, 0.5);
    }

    // Two-way: one straight line, no arrow head.
    {
        const QVector<topo::topo_link_input> links{
            {1, vss::gui::link_shape::two_way, {1}, {2}, false}};
        const topo::topology_layout layout =
            topo::compute_topology_layout(equal_nodes(2), links, metrics);
        REQUIRE_EQ(layout.links.first().segments.size(), 1);
        REQUIRE(layout.links.first().bar.isNull());
        REQUIRE(layout.links.first().arrows.isEmpty());
        REQUIRE_NEAR(layout.node_rect(1).center().y(),
                     layout.node_rect(2).center().y(), 0.5);
    }

    // One-way and monitor end in a filled arrow head.
    for (const vss::gui::link_shape shape :
         {vss::gui::link_shape::one_way, vss::gui::link_shape::monitor})
    {
        const QVector<topo::topo_link_input> links{{1, shape, {1}, {2}, true}};
        const topo::topology_layout layout =
            topo::compute_topology_layout(equal_nodes(2), links, metrics);
        REQUIRE_EQ(layout.links.first().arrows.size(), 1);
        REQUIRE_EQ(layout.links.first().segments.size(), 1);
    }

    // A chain puts one column per hop, left to right.
    {
        const QVector<topo::topo_link_input> links{
            {1, vss::gui::link_shape::two_way, {1}, {2}, false},
            {2, vss::gui::link_shape::one_way, {2}, {3}, true}};
        const topo::topology_layout layout =
            topo::compute_topology_layout(equal_nodes(3), links, metrics);
        REQUIRE(layout.node_rect(1).right() < layout.node_rect(2).left());
        REQUIRE(layout.node_rect(2).right() < layout.node_rect(3).left());
    }

    // An unlinked port gets its own column after the graph, clear of the
    // linked nodes.
    {
        const QVector<topo::topo_link_input> links{
            {1, vss::gui::link_shape::two_way, {1}, {2}, false}};
        const topo::topology_layout layout =
            topo::compute_topology_layout(nodes, links, metrics);
        REQUIRE(placement(layout, 5) != nullptr);
        const QRectF linked = layout.node_rect(2);
        const QRectF unlinked = layout.node_rect(5);
        REQUIRE(unlinked.left() >= linked.right() + metrics.horizontal_gap);
        REQUIRE(!unlinked.intersects(linked));
    }
}

TEST_CASE("topology: mouse selection of nodes, links and empty canvas")
{
    graph_fixture fixture;
    topo::TopologyView view;
    view.resize(1000, 700);
    view.show();
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();

    vss::endpoint_id selected_port = 0;
    vss::link_id selected_link = 0;
    QObject::connect(&view, &topo::TopologyView::port_selected,
                     [&selected_port](vss::endpoint_id id)
                     { selected_port = id; });
    QObject::connect(&view, &topo::TopologyView::link_selected,
                     [&selected_link](vss::link_id id) { selected_link = id; });

    click(view.viewport(),
          view.mapFromScene(view.node_rect(fixture.terminal).center()));
    REQUIRE_EQ(view.selected_port(), fixture.terminal);
    REQUIRE_EQ(selected_port, fixture.terminal);
    REQUIRE_EQ(view.selected_link(), 0);
    REQUIRE_EQ(selected_link, 0);

    const QPoint link_position =
        view.mapFromScene(view.link_anchor(fixture.link));
    click(view.viewport(), link_position);
    REQUIRE_EQ(view.selected_link(), fixture.link);
    REQUIRE_EQ(selected_link, fixture.link);
    REQUIRE_EQ(view.selected_port(), 0);
    REQUIRE_EQ(selected_port, 0);

    // Clicking the background clears the selection; the empty corner is far
    // from every item.
    click(view.viewport(), QPoint(6, 6));
    REQUIRE_EQ(view.selected_port(), 0);
    REQUIRE_EQ(view.selected_link(), 0);

    view.close();
}

TEST_CASE("topology: Tab visits nodes then links, Enter and Delete act")
{
    graph_fixture fixture;
    topo::TopologyView view;
    view.resize(1000, 700);
    view.show();
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();

    send_key(&view, Qt::Key_Tab);
    REQUIRE_NE(view.focused_port(), 0);

    QVector<vss::endpoint_id> nodes;
    nodes.append(view.focused_port());
    for (int index = 1; index < view.node_count(); ++index)
    {
        send_key(&view, Qt::Key_Tab);
        REQUIRE_NE(view.focused_port(), 0);
        REQUIRE_EQ(view.focused_link(), 0);
        nodes.append(view.focused_port());
    }
    std::sort(nodes.begin(), nodes.end());
    nodes.erase(std::unique(nodes.begin(), nodes.end()), nodes.end());
    REQUIRE_EQ(nodes.size(), view.node_count());

    send_key(&view, Qt::Key_Tab);
    REQUIRE_EQ(view.focused_port(), 0);
    REQUIRE_EQ(view.focused_link(), fixture.link);
    REQUIRE_EQ(view.selected_link(), fixture.link);

    // Forward past the last item hands focus back to the window.
    send_key(&view, Qt::Key_Tab);
    REQUIRE_EQ(view.focused_port(), 0);
    REQUIRE_EQ(view.focused_link(), 0);

    // Backwards from outside enters at the last item again.
    send_key(&view, Qt::Key_Backtab);
    REQUIRE_EQ(view.focused_link(), fixture.link);

    vss::endpoint_id inspected = 0;
    vss::link_id removed_link = 0;
    vss::endpoint_id removed_port = 0;
    QObject::connect(&view, &topo::TopologyView::inspect_requested,
                     [&inspected](vss::endpoint_id id) { inspected = id; });
    QObject::connect(&view, &topo::TopologyView::remove_link_requested,
                     [&removed_link](vss::link_id id) { removed_link = id; });
    QObject::connect(&view, &topo::TopologyView::remove_port_requested,
                     [&removed_port](vss::endpoint_id id)
                     { removed_port = id; });

    // Back to the first node with Shift+Tab through the links.
    send_key(&view, Qt::Key_Backtab);
    REQUIRE_NE(view.focused_port(), 0);
    send_key(&view, Qt::Key_Return);
    REQUIRE_NE(inspected, 0);
    REQUIRE_EQ(inspected, view.focused_port());

    const vss::endpoint_id focused = view.focused_port();
    const QRectF before = view.node_rect(focused);
    send_key(&view, Qt::Key_Right);
    REQUIRE_NEAR(view.node_rect(focused).left(), before.left() + 8.0, 0.01);
    send_key(&view, Qt::Key_Right, Qt::ShiftModifier);
    REQUIRE_NEAR(view.node_rect(focused).left(), before.left() + 40.0, 0.01);
    send_key(&view, Qt::Key_Down);
    REQUIRE_NEAR(view.node_rect(focused).top(), before.top() + 8.0, 0.01);

    send_key(&view, Qt::Key_Delete);
    REQUIRE_EQ(removed_port, focused);
    REQUIRE_EQ(removed_link, 0);

    send_key(&view, Qt::Key_Tab);
    send_key(&view, Qt::Key_Delete);
    REQUIRE_EQ(removed_link, fixture.link);

    view.close();
}

TEST_CASE("topology: double-click opens Settings while editing, for a port "
          "and for a link, and does nothing on empty canvas")
{
    graph_fixture fixture;
    topo::TopologyView view;
    view.resize(1000, 700);
    view.show();
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    view.set_editing(true);
    QApplication::processEvents();

    QVector<vss::endpoint_id> settings;
    vss::link_id link_settings = 0;
    int inspected = 0;
    QObject::connect(&view, &topo::TopologyView::settings_requested,
                     [&settings](const QVector<vss::endpoint_id>& ports)
                     { settings = ports; });
    QObject::connect(&view, &topo::TopologyView::link_settings_requested,
                     [&link_settings](vss::link_id id) { link_settings = id; });
    QObject::connect(&view, &topo::TopologyView::inspect_requested,
                     [&inspected](vss::endpoint_id) { ++inspected; });

    double_click(view.viewport(),
                 view.mapFromScene(view.node_rect(fixture.terminal).center()));
    REQUIRE_EQ(settings, QVector<vss::endpoint_id>{fixture.terminal});
    REQUIRE_EQ(inspected, 0);
    // The double-click leaves the node selected, not toggled off.
    REQUIRE_EQ(view.selected_port(), fixture.terminal);

    double_click(view.viewport(),
                 view.mapFromScene(view.link_anchor(fixture.link)));
    REQUIRE_EQ(link_settings, fixture.link);

    settings.clear();
    link_settings = 0;
    double_click(view.viewport(), QPoint(6, 6));
    REQUIRE(settings.isEmpty());
    REQUIRE_EQ(link_settings, vss::link_id{0});
    REQUIRE_EQ(inspected, 0);

    // A monitor link has settings too (its direction).
    const auto monitor = fixture.backend.monitor(fixture.terminal, fixture.logger);
    REQUIRE(monitor.has_value());
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();
    link_settings = 0;
    double_click(view.viewport(),
                 view.mapFromScene(view.link_anchor(*monitor)));
    REQUIRE_EQ(link_settings, *monitor);

    // Not being edited, a double-click inspects, as the design had it.
    view.set_editing(false);
    double_click(view.viewport(),
                 view.mapFromScene(view.node_rect(fixture.terminal).center()));
    REQUIRE_EQ(inspected, 1);
    REQUIRE(settings.isEmpty());
}

TEST_CASE("topology: double-click and the context menu")
{
    graph_fixture fixture;
    topo::TopologyView view;
    view.resize(1000, 700);
    view.show();
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();

    vss::endpoint_id inspected = 0;
    vss::endpoint_id copied = 0;
    vss::endpoint_id connected = 0;
    QObject::connect(&view, &topo::TopologyView::inspect_requested,
                     [&inspected](vss::endpoint_id id) { inspected = id; });
    QObject::connect(&view, &topo::TopologyView::copy_name_requested,
                     [&copied](vss::endpoint_id id) { copied = id; });
    QObject::connect(&view, &topo::TopologyView::connect_requested,
                     [&connected](vss::endpoint_id id) { connected = id; });

    double_click(view.viewport(),
                 view.mapFromScene(view.node_rect(fixture.terminal).center()));
    REQUIRE_EQ(inspected, fixture.terminal);

    view.setFocus(Qt::TabFocusReason);
    send_key(&view, Qt::Key_Right); // make sure a node has the focus
    const QStringList expected = view.node_menu_labels(view.focused_port());
    QStringList wanted;
    wanted << QStringLiteral("Inspect") << QStringLiteral("Send bytes")
           << QStringLiteral("Open in monitor") << QStringLiteral("Copy name")
           << QStringLiteral("Connect from here") << QStringLiteral("Remove");
    REQUIRE_EQ(expected, wanted);
    REQUIRE(!expected.contains(QStringLiteral("Rename")));

    send_key(&view, Qt::Key_F10, Qt::ShiftModifier);
    QMenu* menu = view.findChild<QMenu*>();
    REQUIRE(menu != nullptr);
    QStringList labels;
    for (const QAction* action : menu->actions())
    {
        if (!action->isSeparator())
            labels.append(action->text());
    }
    REQUIRE_EQ(labels, expected);

    const vss::endpoint_id focused = view.focused_port();
    menu->actions().first()->trigger();
    REQUIRE_EQ(inspected, focused);
    for (QAction* action : menu->actions())
    {
        if (action->text() == QStringLiteral("Copy name") ||
            action->text() == QStringLiteral("Connect from here"))
            action->trigger();
    }
    REQUIRE_EQ(copied, focused);
    REQUIRE_EQ(connected, focused);
    menu->close();
    QApplication::processEvents();

    // The link menu only offers Remove link.
    REQUIRE_EQ(view.link_menu_labels(fixture.link),
               QStringList{QStringLiteral("Remove link")});
    view.close();
}

TEST_CASE("topology: fit, zoom and Ctrl+wheel stay inside the limits")
{
    graph_fixture fixture;
    topo::TopologyView view;
    view.resize(800, 600);
    view.show();
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();

    view.fit_content();
    const qreal fitted = view.zoom();
    REQUIRE(fitted >= 0.25);
    REQUIRE(fitted <= 1.25 + 0.001);

    const QPoint centre =
        view.mapFromScene(view.scene()->itemsBoundingRect().center());
    REQUIRE(std::abs(centre.x() - view.viewport()->width() / 2) < 40);
    REQUIRE(std::abs(centre.y() - view.viewport()->height() / 2) < 40);

    view.zoom_in();
    REQUIRE(view.zoom() > fitted);
    const qreal zoomed = view.zoom();
    view.zoom_out();
    REQUIRE(view.zoom() < zoomed);

    for (int index = 0; index < 20; ++index)
        view.zoom_out();
    REQUIRE_NEAR(view.zoom(), 0.25, 0.001);

    view.fit_content();
    const qreal before_wheel = view.zoom();
    QWheelEvent wheel(QPointF(200.0, 200.0),
                      QPointF(view.viewport()->mapToGlobal(QPoint(200, 200))),
                      QPoint(), QPoint(0, 120), Qt::NoButton,
                      Qt::ControlModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(view.viewport(), &wheel);
    QApplication::processEvents();
    REQUIRE(view.zoom() > before_wheel);

    // Ctrl+0 fits again.
    view.zoom_in();
    QKeyEvent ctrl_zero(QEvent::KeyPress, Qt::Key_0, Qt::ControlModifier);
    QApplication::sendEvent(&view, &ctrl_zero);
    QApplication::processEvents();
    REQUIRE_NEAR(view.zoom(), fitted, 0.001);

    view.close();
}

TEST_CASE("topology: compact nodes at the minimum window and 200% text")
{
    graph_fixture fixture;
    topo::TopologyView view;
    view.resize(440, 400);
    view.show();
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();

    REQUIRE(view.is_compact());
    REQUIRE(view.node_size(fixture.terminal).height() >= 48.0);
    REQUIRE(view.node_size(fixture.terminal).height() <= 52.0);

    view.resize(1000, 700);
    QApplication::processEvents();
    REQUIRE(!view.is_compact());
    REQUIRE(view.node_size(fixture.terminal).height() >= 56.0);

    // At 200 percent text the box grows instead of clipping the name.
    topo::node_data data;
    data.name = QStringLiteral("test-tool");
    data.detail = QStringLiteral("COM8");
    data.detail_mono = true;

    const QFont name_font =
        vss::gui::Theme::instance().font(vss::gui::text_style::label);
    const QFont detail_font =
        vss::gui::Theme::instance().font(vss::gui::text_style::data);
    const QFont badge_font =
        vss::gui::Theme::instance().font(vss::gui::text_style::caption);

    const QSizeF normal =
        topo::node_size_for(data, false, name_font, detail_font, badge_font);
    REQUIRE(normal.height() >= 56.0);

    QFont large_name = name_font;
    large_name.setPointSizeF(name_font.pointSizeF() * 2.0);
    QFont large_detail = detail_font;
    large_detail.setPointSizeF(detail_font.pointSizeF() * 2.0);
    const QSizeF large =
        topo::node_size_for(data, false, large_name, large_detail, badge_font);
    REQUIRE(large.height() > normal.height());
    REQUIRE(large.width() >= normal.width());
    const QFontMetricsF metrics(large_name);
    REQUIRE(metrics.horizontalAdvance(data.name) <= large.width() - 24.0 + 0.5);

    view.close();
}

TEST_CASE("topology: links list exposes every link with a 24px target")
{
    graph_fixture fixture;
    topo::LinksList list;
    list.resize(420, 240);
    list.show();
    list.set_links(fixture.backend.links(), fixture.backend.ports());
    QApplication::processEvents();

    REQUIRE_EQ(list.count(), 1);
    REQUIRE_EQ(list.accessibleName(), QStringLiteral("Links"));
    REQUIRE_EQ(
        list.item_texts(),
        QStringList{QStringLiteral("Split link, device to 3 ports, two-way")});

    auto* widget = list.findChild<QListWidget*>();
    REQUIRE(widget != nullptr);
    REQUIRE_EQ(widget->accessibleName(), QStringLiteral("Links"));
    REQUIRE_EQ(widget->count(), 1);
    REQUIRE(widget->item(0)->sizeHint().height() >= 24);
    REQUIRE(!widget->item(0)->text().isEmpty());

    vss::link_id chosen = 0;
    QObject::connect(&list, &topo::LinksList::link_selected,
                     [&chosen](vss::link_id id) { chosen = id; });
    widget->setCurrentRow(0);
    QApplication::processEvents();
    REQUIRE_EQ(chosen, fixture.link);

    list.set_selected(fixture.link);
    REQUIRE_EQ(list.selected(), fixture.link);
    list.set_selected(0);
    REQUIRE_EQ(list.selected(), 0);

    list.set_links({}, fixture.backend.ports());
    REQUIRE_EQ(list.count(), 0);
    REQUIRE_EQ(list.item_texts(), QStringList{QStringLiteral("No links yet.")});

    list.close();
}

TEST_CASE("topology: the generated summary follows the links")
{
    graph_fixture fixture;
    topo::TopologyView view;
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    REQUIRE_EQ(view.summary(),
               QStringLiteral("4 ports, 1 link: split from device to terminal, "
                              "test-tool and logger"));

    REQUIRE(fixture.backend.disconnect(fixture.link).has_value());
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    REQUIRE_EQ(view.link_count(), 0);
    REQUIRE_EQ(view.summary(), QStringLiteral("4 ports, no links"));
    REQUIRE_EQ(view.accessibleDescription(), view.summary());
}

TEST_CASE("topology: loop refusal highlights the cycle")
{
    vss::gui::FakeStudioBackend backend;
    const auto first = backend.create_virtual_port(
        QStringLiteral("device"), vss::virtual_port_kind::loopback, true);
    const auto second = backend.create_virtual_port(
        QStringLiteral("terminal"), vss::virtual_port_kind::pty, true);
    const auto third = backend.create_virtual_port(
        QStringLiteral("logger"), vss::virtual_port_kind::pty, true);
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    REQUIRE(third.has_value());
    REQUIRE(backend.connect_ports(*first, *second, {}).has_value());
    REQUIRE(backend.connect_ports(*second, *third, {}).has_value());
    REQUIRE(backend.connect_ports(*third, *first, {}).has_value());

    topo::TopologyView view;
    view.resize(900, 640);
    view.show();
    view.set_topology(backend.ports(), backend.links());
    QApplication::processEvents();

    REQUIRE(view.show_loop_note());
    REQUIRE_EQ(view.loop_link_count(), 3);
    REQUIRE_EQ(view.loop_ports().size(), 4);
    REQUIRE_EQ(
        view.loop_note_text(),
        QStringLiteral("That link would create a loop. Data would travel from "
                       "device to terminal and back to device forever. Nothing "
                       "was changed. Remove a link first, or choose different "
                       "ports."));

    auto* note = view.findChild<vss::gui::NoteBanner*>(
        QStringLiteral("topologyLoopNote"));
    REQUIRE(note != nullptr);
    REQUIRE(note->isVisible());
    REQUIRE_EQ(note->get_kind(), vss::gui::NoteBanner::kind::danger);
    REQUIRE(note->action_button() != nullptr);
    REQUIRE_EQ(note->action_button()->text(), QStringLiteral("Show the loop"));
    note->action_button()->click();
    QApplication::processEvents();

    view.dismiss_loop_note();
    REQUIRE_EQ(view.loop_link_count(), 0);
    REQUIRE(view.show_loop_note());
    REQUIRE_EQ(view.loop_link_count(), 3);
    view.close();
}

TEST_CASE("topology: no loop note for an acyclic graph")
{
    graph_fixture fixture;
    topo::TopologyView view;
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    REQUIRE(!view.show_loop_note());
    REQUIRE_EQ(view.loop_link_count(), 0);
}

TEST_CASE("topology: a session nudge survives a refresh and stays out of JSON")
{
    graph_fixture fixture;
    topo::TopologyView view;
    view.resize(1000, 700);
    view.show();
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();

    send_key(&view, Qt::Key_Tab);
    const vss::endpoint_id focused = view.focused_port();
    REQUIRE_NE(focused, 0);
    const QPointF before = view.node_rect(focused).topLeft();
    send_key(&view, Qt::Key_Right);
    send_key(&view, Qt::Key_Down);
    const QPointF nudged = view.node_rect(focused).topLeft();
    REQUIRE_NEAR(nudged.x(), before.x() + 8.0, 0.01);
    REQUIRE_NEAR(nudged.y(), before.y() + 8.0, 0.01);

    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();
    const QPointF kept = view.node_rect(focused).topLeft();
    REQUIRE_NEAR(kept.x(), nudged.x(), 0.01);
    REQUIRE_NEAR(kept.y(), nudged.y(), 0.01);

    const auto json = vss::config::to_json(fixture.backend.snapshot());
    REQUIRE(json.has_value());
    REQUIRE(
        !QString::fromStdString(*json).contains(QStringLiteral("position")));

    view.close();
}

TEST_CASE("topology: light and dark themes repaint from Theme tokens")
{
    graph_fixture fixture;
    topo::TopologyView view;
    view.resize(900, 640);
    view.show();
    view.set_topology(fixture.backend.ports(), fixture.backend.links());

    auto& theme = vss::gui::Theme::instance();
    theme.set_mode(vss::gui::theme_mode::light);
    QApplication::processEvents();
    const QImage light = view.grab().toImage();
    REQUIRE(!light.isNull());
    // The canvas is the sunken ground (with a dot grid between the nodes).
    const auto ground_at = [](const QImage& image)
    {
        int best = 0;
        QColor most;
        QHash<QRgb, int> counts;
        for (int y = 2; y < 22; ++y)
        {
            for (int x = image.width() - 22; x < image.width() - 2; ++x)
            {
                const int count = ++counts[image.pixel(x, y)];
                if (count > best)
                {
                    best = count;
                    most = image.pixelColor(x, y);
                }
            }
        }
        return most;
    };
    REQUIRE_EQ(ground_at(light), theme.colour(vss::gui::colour_role::sunken));

    theme.set_mode(vss::gui::theme_mode::dark);
    QApplication::processEvents();
    const QImage dark = view.grab().toImage();
    REQUIRE(!dark.isNull());
    REQUIRE_EQ(ground_at(dark), theme.colour(vss::gui::colour_role::sunken));
    REQUIRE(light != dark);

    theme.set_mode(vss::gui::theme_mode::light);
    QApplication::processEvents();
    view.close();
}

TEST_CASE("topology: names and 24px targets on every interactive item")
{
    graph_fixture fixture;
    topo::TopologyView view;
    view.resize(900, 640);
    view.show();
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();

    REQUIRE(!view.accessibleName().isEmpty());
    REQUIRE(!view.accessibleDescription().isEmpty());
    REQUIRE_EQ(view.accessibleName(), QStringLiteral("Topology"));

    for (const auto& port : fixture.backend.ports())
    {
        const QRectF rect = view.node_rect(port.id);
        REQUIRE(rect.isValid());
        REQUIRE(rect.width() >= 24.0);
        REQUIRE(rect.height() >= 24.0);
        REQUIRE(!view.link_descriptions().isEmpty() || view.link_count() == 0);
    }

    REQUIRE_EQ(view.link_descriptions().size(), view.link_count());
    REQUIRE(!view.link_description(fixture.link).isEmpty());
    view.close();
}

TEST_CASE("shell: the topology replaces the placeholder and shares selection")
{
    clear_settings();
    // The canvas is Advanced mode; Simple mode shows the setups page.
    QSettings().setValue(QStringLiteral("ui/advanced"), true);
    graph_fixture fixture;
    vss::gui::ShellWindow window(fixture.backend);
    window.resize(1280, 800);
    window.show();
    QApplication::processEvents();

    auto* view = window.findChild<topo::TopologyView*>();
    REQUIRE(view != nullptr);
    REQUIRE_EQ(view->node_count(), 4);
    REQUIRE_EQ(view->link_count(), 1);

    QAction* remove_link =
        window.findChild<QAction*>(QStringLiteral("topology.removeLink"));
    REQUIRE(remove_link != nullptr);
    REQUIRE(!remove_link->isEnabled());
    QAction* edit_remove =
        window.findChild<QAction*>(QStringLiteral("edit.remove"));
    REQUIRE(edit_remove != nullptr);
    // WP3's Ports dock selects the first port when the workspace opens.
    REQUIRE(edit_remove->isEnabled());

    click(view->viewport(),
          view->mapFromScene(view->node_rect(fixture.terminal).center()));
    REQUIRE_EQ(view->selected_port(), fixture.terminal);
    REQUIRE(edit_remove->isEnabled());
    REQUIRE(!remove_link->isEnabled());

    click(view->viewport(),
          view->mapFromScene(view->link_anchor(fixture.link)));
    REQUIRE_EQ(view->selected_link(), fixture.link);
    REQUIRE(remove_link->isEnabled());

    auto* links_action =
        window.findChild<QAction*>(QStringLiteral("view.links"));
    REQUIRE(links_action != nullptr);
    auto* links_dock =
        window.findChild<QDockWidget*>(QStringLiteral("linksDock"));
    REQUIRE(links_dock != nullptr);
    REQUIRE(!links_dock->isVisible());
    links_action->trigger();
    QApplication::processEvents();
    REQUIRE(links_dock->isVisible());

    auto* list = window.findChild<topo::LinksList*>();
    REQUIRE(list != nullptr);
    REQUIRE_EQ(list->count(), 1);
    auto* list_widget = list->findChild<QListWidget*>();
    REQUIRE(list_widget != nullptr);

    // The list drives the shared selection too.
    click(view->viewport(),
          view->mapFromScene(view->node_rect(fixture.terminal).center()));
    REQUIRE(!remove_link->isEnabled());
    list_widget->setCurrentRow(0);
    QApplication::processEvents();
    REQUIRE(view->selected_link() == fixture.link);
    REQUIRE(remove_link->isEnabled());

    window.close();
    clear_settings();
}

TEST_CASE("shell: topology actions name the next work package")
{
    clear_settings();
    graph_fixture fixture;
    vss::gui::ShellWindow window(fixture.backend);
    window.resize(1280, 800);
    window.show();
    QApplication::processEvents();

    auto* view = window.findChild<topo::TopologyView*>();
    REQUIRE(view != nullptr);

    QAction* connect =
        window.findChild<QAction*>(QStringLiteral("topology.connect"));
    QAction* share =
        window.findChild<QAction*>(QStringLiteral("topology.share"));
    QAction* watch =
        window.findChild<QAction*>(QStringLiteral("topology.watch"));
    QAction* wiring =
        window.findChild<QAction*>(QStringLiteral("topology.wiring"));
    QAction* owner =
        window.findChild<QAction*>(QStringLiteral("topology.owner"));
    QAction* fit = window.findChild<QAction*>(QStringLiteral("topology.fit"));
    REQUIRE(connect != nullptr);
    REQUIRE(share != nullptr);
    REQUIRE(watch != nullptr);
    REQUIRE(wiring != nullptr);
    REQUIRE(owner != nullptr);
    REQUIRE(fit != nullptr);
    REQUIRE(connect->isEnabled());

    // WP6/WP7 have replaced these placeholders with modal dialogs.  Their
    // behaviour is covered by the dialogs and advanced suites; this smoke test
    // only checks that the actions exist and Connect is usable.
    REQUIRE(connect->isEnabled());
    REQUIRE(share != nullptr);
    REQUIRE(watch != nullptr);
    REQUIRE(wiring != nullptr);
    REQUIRE(owner != nullptr);

    const qreal before = view->zoom();
    fit->trigger();
    QApplication::processEvents();
    REQUIRE(view->zoom() > 0.0);
    REQUIRE(before > 0.0);

    window.close();
    clear_settings();
}

TEST_CASE("topology: a bus hangs its members off one bar on their left")
{
    const topo::topology_metrics metrics;
    const QVector<topo::topo_link_input> links{
        {1, vss::gui::link_shape::bus, {1, 2, 3}, {}, false}};
    const topo::topology_layout layout =
        topo::compute_topology_layout(equal_nodes(3), links, metrics);

    REQUIRE_EQ(layout.links.size(), 1);
    const topo::topo_link_placement& bus = layout.links.first();
    REQUIRE(!bus.bar.isNull());
    REQUIRE_EQ(bus.segments.size(), 3);
    REQUIRE(bus.arrows.isEmpty());

    // The members share a column and the bar is clear of all of them.
    qreal leftmost = layout.node_rect(1).left();
    for (const vss::endpoint_id id :
         {vss::endpoint_id{1}, vss::endpoint_id{2}, vss::endpoint_id{3}})
    {
        REQUIRE_NEAR(layout.node_rect(id).left(), layout.node_rect(1).left(),
                     0.01);
        leftmost = std::min(leftmost, layout.node_rect(id).left());
    }
    REQUIRE(bus.bar.x1() < leftmost);
    REQUIRE(layout.content.left() <= bus.bar.x1());

    // The label sits at the top of the bar, away from the nodes.
    REQUIRE_NEAR(bus.primary_anchor.x(), bus.bar.x1(), 0.01);
    REQUIRE_EQ(
        vss::gui::topology_text::link_primary_label(vss::gui::link_shape::bus),
        QStringLiteral("Bus"));
}

TEST_CASE("topology: a bus has its own name and phrase")
{
    vss::gui::link_view bus;
    bus.shape = vss::gui::link_shape::bus;
    bus.mode = vss::link_mode::bus;
    bus.sources = {1, 2, 3};
    const QHash<vss::endpoint_id, QString> names{{1, QStringLiteral("master")},
                                                 {2, QStringLiteral("panel")},
                                                 {3, QStringLiteral("meter")}};

    REQUIRE_EQ(vss::gui::topology_text::link_name(bus, names),
               QStringLiteral("Bus link, 3 ports"));
    REQUIRE(vss::gui::topology_text::link_phrase(bus, names)
                .contains(QStringLiteral("master")));
}

namespace
{

/// A linked pair with a mock fixture on each port: the setup that used to put
/// a link under a box.
struct pair_with_fixtures
{
    vss::gui::FakeStudioBackend backend;
    vss::endpoint_id first = 0;
    vss::endpoint_id second = 0;
    vss::endpoint_id fixture_one = 0;
    vss::endpoint_id fixture_two = 0;

    pair_with_fixtures()
    {
        if (const auto created = backend.create_virtual_port(
                QStringLiteral("COM10"), vss::virtual_port_kind::pty, true))
        {
            first = *created;
        }
        if (const auto created = backend.create_virtual_port(
                QStringLiteral("COM11"), vss::virtual_port_kind::pty, true))
        {
            second = *created;
        }
        static_cast<void>(
            backend.connect_ports(first, second, vss::link_options{}));
        add_fixture(QStringLiteral("fixture-1"), first, fixture_one);
        add_fixture(QStringLiteral("fixture-2"), second, fixture_two);
    }

    void add_fixture(const QString& name, vss::endpoint_id target,
                     vss::endpoint_id& id)
    {
        if (const auto created = backend.create_mock_port(
                name, vss::serial_settings{}, QStringLiteral("scripted")))
        {
            id = *created;
            vss::link_options options;
            options.emulate_modem_lines = true;
            static_cast<void>(backend.connect_ports(id, target, options));
        }
    }
};

QVector<QRectF> view_rects(const topo::TopologyView& view,
                           const std::vector<vss::gui::port_view>& ports)
{
    QVector<QRectF> rects;
    for (const auto& port : ports)
        rects.append(view.node_rect(port.id));
    return rects;
}

bool nodes_overlap(const QVector<QRectF>& rects)
{
    for (qsizetype left = 0; left < rects.size(); ++left)
    {
        for (qsizetype right = left + 1; right < rects.size(); ++right)
        {
            if (rects.at(left).intersects(rects.at(right)))
                return true;
        }
    }
    return false;
}

/// True when no segment of the link passes through a node it is not on.
bool link_avoids_nodes(const topo::TopologyView& view,
                       const vss::gui::link_view& link,
                       const std::vector<vss::gui::port_view>& ports)
{
    QVector<QRectF> others;
    for (const auto& port : ports)
    {
        const bool attached =
            std::find(link.sources.begin(), link.sources.end(), port.id) !=
                link.sources.end() ||
            std::find(link.targets.begin(), link.targets.end(), port.id) !=
                link.targets.end();
        if (!attached)
            others.append(view.node_rect(port.id));
    }
    for (const QLineF& segment : view.link_segments(link.id))
    {
        if (topo::segment_blocked(segment, others, 0.0))
            return false;
    }
    return true;
}

void drag(QWidget* viewport, const QPoint& from, const QPoint& to)
{
    const auto event = [viewport](QEvent::Type type, const QPoint& at,
                                  Qt::MouseButton button,
                                  Qt::MouseButtons buttons)
    {
        QMouseEvent mouse(type, QPointF(at), QPointF(viewport->mapToGlobal(at)),
                          button, buttons, Qt::NoModifier);
        QApplication::sendEvent(viewport, &mouse);
    };
    event(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
    const QPoint middle = (from + to) / 2;
    event(QEvent::MouseMove, middle, Qt::NoButton, Qt::LeftButton);
    event(QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton);
    event(QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
    QApplication::processEvents();
}

} // namespace

TEST_CASE("topology layout: a pair with two fixtures has no overlap and no "
          "link under a box")
{
    pair_with_fixtures fixture;
    const auto ports = fixture.backend.ports();
    const auto links = fixture.backend.links();

    topo::TopologyView view;
    view.resize(1000, 700);
    view.show();
    view.set_topology(ports, links);
    QApplication::processEvents();

    REQUIRE_EQ(view.node_count(), 4);
    REQUIRE(!nodes_overlap(view_rects(view, ports)));
    for (const auto& link : links)
        REQUIRE(link_avoids_nodes(view, link, ports));
    view.close();
}

TEST_CASE("topology layout: the computed layout keeps the gaps and routes "
          "around the middle column")
{
    // 3 -> 1, 1 -> 2, 4 -> 2: the last link spans the column that holds 1.
    QVector<topo::topo_node_input> nodes;
    for (vss::endpoint_id id = 1; id <= 4; ++id)
        nodes.append({id, QSizeF(168.0, 56.0)});
    topo::topo_link_input one;
    one.id = 1;
    one.sources = {3};
    one.targets = {1};
    topo::topo_link_input two;
    two.id = 2;
    two.sources = {1};
    two.targets = {2};
    topo::topo_link_input three;
    three.id = 3;
    three.sources = {4};
    three.targets = {2};
    const QVector<topo::topo_link_input> links{one, two, three};

    const topo::topology_layout layout =
        topo::compute_topology_layout(nodes, links);
    QVector<QRectF> rects;
    for (const auto& node : layout.nodes)
        rects.append(node.rect);
    REQUIRE(!nodes_overlap(rects));

    for (const auto& placement : layout.links)
    {
        const topo::topo_link_input* input = nullptr;
        for (const auto& link : links)
        {
            if (link.id == placement.id)
                input = &link;
        }
        REQUIRE(input != nullptr);
        QVector<QRectF> others;
        for (const auto& node : layout.nodes)
        {
            if (!input->sources.contains(node.id) &&
                !input->targets.contains(node.id))
                others.append(node.rect);
        }
        REQUIRE(!placement.segments.isEmpty());
        for (const QLineF& segment : placement.segments)
            REQUIRE(!topo::segment_blocked(segment, others, 0.0));
    }

    // The long link bends: more than the one straight segment.
    const topo::topo_link_placement* long_link = layout.find_link(3);
    REQUIRE(long_link != nullptr);
    REQUIRE(long_link->segments.size() > 1);
}

TEST_CASE("topology layout: route_around keeps clear of an obstacle")
{
    const QVector<QRectF> obstacles{QRectF(100.0, 0.0, 100.0, 100.0)};
    const QPointF from(0.0, 50.0);
    const QPointF to(300.0, 50.0);
    REQUIRE(topo::segment_blocked(QLineF(from, to), obstacles, 12.0));

    const QVector<QPointF> path = topo::route_around(from, to, obstacles, 12.0);
    REQUIRE(path.size() >= 3);
    REQUIRE(path.first() == from);
    REQUIRE(path.last() == to);
    for (qsizetype index = 1; index < path.size(); ++index)
    {
        REQUIRE(!topo::segment_blocked(
            QLineF(path.at(index - 1), path.at(index)), obstacles, 12.0));
    }

    // A clear line is returned as it is.
    const QVector<QPointF> clear =
        topo::route_around(QPointF(0.0, 300.0), to, obstacles, 12.0);
    REQUIRE_EQ(clear.size(), 2);
}

TEST_CASE("topology layout: a free position is clear of every node and near "
          "its anchor")
{
    const QRectF anchor(16.0, 100.0, 168.0, 56.0);
    const QVector<QRectF> occupied{anchor, QRectF(280.0, 100.0, 168.0, 56.0),
                                   QRectF(280.0, 204.0, 168.0, 56.0)};
    const QSizeF size(168.0, 56.0);
    const QPointF position = topo::find_free_position(
        size, anchor, topo::anchor_side::right_of, occupied);
    const QRectF placed(position, size);
    for (const QRectF& rect : occupied)
        REQUIRE(!placed.intersects(rect));
    REQUIRE(position.x() > anchor.right());
    REQUIRE(std::abs(placed.center().y() - anchor.center().y()) < 400.0);

    const QPointF unlinked = topo::find_free_position(
        size, QRectF(), topo::anchor_side::none, occupied);
    for (const QRectF& rect : occupied)
        REQUIRE(!QRectF(unlinked, size).intersects(rect));

    // push_clear moves a rectangle off the one it overlaps, with the gap.
    const QRectF pushed =
        topo::push_clear(QRectF(300.0, 110.0, 168.0, 56.0), occupied, 16.0);
    for (const QRectF& rect : occupied)
        REQUIRE(!pushed.intersects(rect.adjusted(-15.9, -15.9, 15.9, 15.9)));
}

TEST_CASE("topology canvas: dragging a node moves it and its links follow")
{
    pair_with_fixtures fixture;
    const auto ports = fixture.backend.ports();
    const auto links = fixture.backend.links();

    topo::TopologyView view;
    view.resize(1000, 700);
    view.show();
    view.set_topology(ports, links);
    QApplication::processEvents();

    const vss::endpoint_id moved = fixture.fixture_one;
    const QRectF before = view.node_rect(moved);
    const QPoint start = view.mapFromScene(before.center());
    const qreal zoom = view.zoom();
    REQUIRE(!view.is_arranged());

    drag(view.viewport(), start, start + QPoint(0, 160));
    REQUIRE(view.is_arranged());
    REQUIRE(!view.is_auto_fit());
    const QRectF after = view.node_rect(moved);
    REQUIRE_NEAR(after.x(), before.x(), 1.0);
    REQUIRE(after.y() > before.y() + 40.0);
    REQUIRE(!nodes_overlap(view_rects(view, ports)));
    REQUIRE(zoom > 0.0);

    // The link that ends on the node ends on its new position.
    vss::link_id link = 0;
    for (const auto& item : links)
    {
        if (std::find(item.sources.begin(), item.sources.end(), moved) !=
            item.sources.end())
        {
            link = item.id;
        }
    }
    REQUIRE_NE(link, 0);
    bool follows = false;
    for (const QLineF& segment : view.link_segments(link))
    {
        if (std::abs(segment.p1().y() - after.center().y()) < 1.0 ||
            std::abs(segment.p2().y() - after.center().y()) < 1.0)
        {
            follows = true;
        }
    }
    REQUIRE(follows);
    for (const auto& item : links)
        REQUIRE(link_avoids_nodes(view, item, ports));

    // Dropping a node on top of another leaves them apart.
    const QPoint other =
        view.mapFromScene(view.node_rect(fixture.fixture_two).center());
    drag(view.viewport(), view.mapFromScene(view.node_rect(moved).center()),
         other);
    REQUIRE(!nodes_overlap(view_rects(view, ports)));
    for (const auto& item : links)
        REQUIRE(link_avoids_nodes(view, item, ports));
    view.close();
}

TEST_CASE("topology canvas: a click without a drag does not move the node")
{
    pair_with_fixtures fixture;
    topo::TopologyView view;
    view.resize(1000, 700);
    view.show();
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();

    const QRectF before = view.node_rect(fixture.first);
    click(view.viewport(), view.mapFromScene(before.center()));
    REQUIRE_EQ(view.selected_port(), fixture.first);
    REQUIRE(view.node_rect(fixture.first) == before);
    REQUIRE(!view.is_arranged());
    view.close();
}

TEST_CASE("topology canvas: arrow keys cannot push a node onto another")
{
    pair_with_fixtures fixture;
    const auto ports = fixture.backend.ports();
    topo::TopologyView view;
    view.resize(1000, 700);
    view.show();
    view.set_topology(ports, fixture.backend.links());
    QApplication::processEvents();

    send_key(&view, Qt::Key_Tab);
    for (int step = 0; step < 40; ++step)
        send_key(&view, Qt::Key_Down, Qt::ShiftModifier);
    for (int step = 0; step < 40; ++step)
        send_key(&view, Qt::Key_Right, Qt::ShiftModifier);
    REQUIRE(!nodes_overlap(view_rects(view, ports)));
    view.close();
}

TEST_CASE("topology canvas: a new node goes into free space next to its "
          "neighbour once the user has arranged the diagram")
{
    pair_with_fixtures fixture;
    topo::TopologyView view;
    view.resize(1000, 700);
    view.show();
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();

    // Arrange: the nodes stay where they are from now on.
    view.move_node(fixture.first,
                   view.node_rect(fixture.first).topLeft() + QPointF(0.0, 8.0));
    const QRectF first_before = view.node_rect(fixture.first);
    const QRectF second_before = view.node_rect(fixture.second);
    REQUIRE(view.is_arranged());

    vss::endpoint_id extra = 0;
    fixture.add_fixture(QStringLiteral("fixture-3"), fixture.first, extra);
    REQUIRE_NE(extra, 0);
    const auto ports = fixture.backend.ports();
    view.set_topology(ports, fixture.backend.links());
    QApplication::processEvents();

    REQUIRE(view.node_rect(fixture.first) == first_before);
    REQUIRE(view.node_rect(fixture.second) == second_before);
    REQUIRE(!nodes_overlap(view_rects(view, ports)));
    for (const auto& link : fixture.backend.links())
        REQUIRE(link_avoids_nodes(view, link, ports));
    // It is a source of the port, so it sits left of it.
    REQUIRE(view.node_rect(extra).right() < first_before.left());
    view.close();
}

TEST_CASE("topology canvas: Tidy layout restores the automatic layout")
{
    pair_with_fixtures fixture;
    topo::TopologyView view;
    view.resize(1000, 700);
    view.show();
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();

    const QRectF original = view.node_rect(fixture.first);
    view.move_node(fixture.first, original.topLeft() + QPointF(0.0, 120.0));
    REQUIRE(view.node_rect(fixture.first) != original);

    QString message;
    QObject::connect(&view, &topo::TopologyView::status_message,
                     [&message](const QString& text) { message = text; });
    view.tidy_layout();
    REQUIRE(!view.is_arranged());
    REQUIRE(view.is_auto_fit());
    REQUIRE(view.node_rect(fixture.first) == original);
    REQUIRE(!message.isEmpty());
    view.close();
}

TEST_CASE("topology canvas: Fit shows every item with a margin from any view")
{
    pair_with_fixtures fixture;
    topo::TopologyView view;
    view.resize(900, 600);
    view.show();
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();

    const auto check_fitted = [&view]
    {
        const QRectF visible =
            view.mapToScene(view.viewport()->rect()).boundingRect();
        const QRectF content = view.scene()->itemsBoundingRect();
        REQUIRE(visible.contains(content));
        // A margin on every side.
        REQUIRE(content.left() - visible.left() > 4.0);
        REQUIRE(visible.right() - content.right() > 4.0);
        REQUIRE(content.top() - visible.top() > 4.0);
        REQUIRE(visible.bottom() - content.bottom() > 4.0);
        REQUIRE(view.is_auto_fit());
    };
    check_fitted();
    const qreal fitted = view.zoom();

    // Zoomed in far enough to scroll, then scrolled away: Fit brings it all
    // back.
    for (int step = 0; step < 4; ++step)
        view.zoom_in();
    REQUIRE(view.zoom() > fitted);
    REQUIRE(!view.is_auto_fit());
    view.horizontalScrollBar()->setValue(view.horizontalScrollBar()->maximum());
    view.verticalScrollBar()->setValue(view.verticalScrollBar()->maximum());
    view.fit_content();
    check_fitted();
    REQUIRE_NEAR(view.zoom(), fitted, 0.001);

    // And zoomed out.
    for (int step = 0; step < 3; ++step)
        view.zoom_out();
    REQUIRE(view.zoom() < fitted);
    view.fit_content();
    check_fitted();

    // The canvas menu offers it.
    REQUIRE_EQ(view.canvas_menu_labels(),
               (QStringList{vss::gui::topology_text::tidy_layout_action(),
                            vss::gui::topology_text::fit_action()}));
    view.close();
}

TEST_CASE("topology canvas: a resize re-fits until the user takes over")
{
    pair_with_fixtures fixture;
    topo::TopologyView view;
    view.resize(900, 600);
    view.show();
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();

    // Automatic: the content still fits after the window changes.
    REQUIRE(view.is_auto_fit());
    view.resize(1200, 800);
    QApplication::processEvents();
    REQUIRE(view.is_auto_fit());
    {
        const QRectF visible =
            view.mapToScene(view.viewport()->rect()).boundingRect();
        REQUIRE(visible.contains(view.scene()->itemsBoundingRect()));
    }

    // Manual: the zoom is kept.
    view.zoom_in();
    const qreal zoom = view.zoom();
    REQUIRE(!view.is_auto_fit());
    view.resize(1000, 700);
    QApplication::processEvents();
    REQUIRE_NEAR(view.zoom(), zoom, 1e-9);
    REQUIRE(!view.is_auto_fit());

    // Shrunk so far that none of the content shows: it is brought back.
    view.resize(400, 300);
    QApplication::processEvents();
    REQUIRE_NEAR(view.zoom(), zoom, 1e-9);
    const QRectF visible =
        view.mapToScene(view.viewport()->rect()).boundingRect();
    REQUIRE(visible.intersects(view.scene()->itemsBoundingRect()));
    view.close();
}

TEST_CASE("topology canvas: a manual view keeps its centre across resizes")
{
    pair_with_fixtures fixture;
    topo::TopologyView view;
    view.resize(900, 600);
    view.show();
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();

    // Zoomed out a little, so the content is smaller than the window and the
    // user is in charge of the view.
    view.zoom_out();
    REQUIRE(!view.is_auto_fit());
    const qreal zoom = view.zoom();
    const auto view_centre = [&view]
    {
        return view.mapToScene(view.viewport()->rect().center());
    };
    const QPointF centre = view_centre();

    const QSize sizes[] = {{1400, 900}, {700, 500}, {1100, 800}, {900, 600},
                           {1600, 1000}, {900, 600}};
    for (const QSize& size : sizes)
    {
        view.resize(size);
        QApplication::processEvents();
        REQUIRE_NEAR(view.zoom(), zoom, 1e-9);
        REQUIRE(!view.is_auto_fit());

        // The same scene point stays at the centre: no drift.
        const QPointF now = view_centre();
        REQUIRE_NEAR(now.x(), centre.x(), 1.5 / zoom);
        REQUIRE_NEAR(now.y(), centre.y(), 1.5 / zoom);

        // The content stays in view whenever the window can hold it.
        const QRectF visible =
            view.mapToScene(view.viewport()->rect()).boundingRect();
        const QRectF content = view.scene()->itemsBoundingRect();
        if (content.width() * zoom < view.viewport()->width() &&
            content.height() * zoom < view.viewport()->height())
        {
            REQUIRE(visible.contains(content));
        }
    }

    // Zoomed in and scrolled by the user: the point they scrolled to stays at
    // the centre through the same resizes.
    view.resize(900, 600);
    QApplication::processEvents();
    for (int step = 0; step < 6; ++step)
        view.zoom_in();
    view.horizontalScrollBar()->triggerAction(
        QAbstractSlider::SliderPageStepAdd);
    QApplication::processEvents();
    const qreal big = view.zoom();
    const QPointF panned = view_centre();
    REQUIRE(panned != centre);
    for (const QSize& size : sizes)
    {
        view.resize(size);
        QApplication::processEvents();
        REQUIRE_NEAR(view.zoom(), big, 1e-9);
        const QPointF now = view_centre();
        REQUIRE_NEAR(now.x(), panned.x(), 1.5 / big);
        REQUIRE_NEAR(now.y(), panned.y(), 1.5 / big);
    }
    view.close();
}

TEST_CASE("topology canvas: zoom in, zoom out, Fit and Tidy through the shell")
{
    clear_settings();
    // A moved node is an unsaved change, so closing would ask.
    QSettings().setValue(QStringLiteral("ui/askOnDiscard"), false);
    {
        pair_with_fixtures fixture;
        vss::gui::ShellWindow window(fixture.backend);
        window.resize(1280, 800);
        window.show();
        QApplication::processEvents();
        auto* view = window.findChild<topo::TopologyView*>();
        REQUIRE(view != nullptr);
        view->set_topology(fixture.backend.ports(), fixture.backend.links());
        QApplication::processEvents();

        QAction* fit =
            window.findChild<QAction*>(QStringLiteral("topology.fit"));
        QAction* tidy =
            window.findChild<QAction*>(QStringLiteral("topology.tidy"));
        REQUIRE(fit != nullptr);
        REQUIRE(tidy != nullptr);

        fit->trigger();
        const qreal fitted = view->zoom();
        view->zoom_in();
        view->zoom_in();
        REQUIRE(view->zoom() > fitted);
        view->zoom_out();
        REQUIRE(view->zoom() > fitted);
        fit->trigger();
        QApplication::processEvents();
        REQUIRE_NEAR(view->zoom(), fitted, 0.001);
        REQUIRE(view->is_auto_fit());

        view->move_node(fixture.first,
                        view->node_rect(fixture.first).topLeft() +
                            QPointF(0.0, 90.0));
        REQUIRE(view->is_arranged());
        tidy->trigger();
        REQUIRE(!view->is_arranged());
        window.close();
    }
    clear_settings();
}

TEST_CASE("topology canvas: the link style redraws the links at once")
{
    graph_fixture fixture;
    topo::TopologyView view;
    view.resize(900, 600);
    view.show();
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();

    const auto has_curve = [](const QPainterPath& path)
    {
        for (int index = 0; index < path.elementCount(); ++index)
        {
            if (path.elementAt(index).type == QPainterPath::CurveToElement)
                return true;
        }
        return false;
    };
    const auto upright_lines = [](const QPainterPath& path)
    {
        QPointF last;
        for (int index = 0; index < path.elementCount(); ++index)
        {
            const QPainterPath::Element element = path.elementAt(index);
            const QPointF point(element.x, element.y);
            if (element.type == QPainterPath::LineToElement &&
                std::abs(point.x() - last.x()) > 0.01 &&
                std::abs(point.y() - last.y()) > 0.01)
                return false;
            last = point;
        }
        return true;
    };

    // Curved is the default.
    REQUIRE(view.link_style_mode() == vss::gui::link_style::curved);
    const QRectF before = view.node_rect(fixture.terminal);
    const QPainterPath curved = view.link_stroke(fixture.link);
    REQUIRE(!curved.isEmpty());
    REQUIRE(has_curve(curved));

    view.set_link_style(vss::gui::link_style::elbow);
    REQUIRE(view.link_style_mode() == vss::gui::link_style::elbow);
    const QPainterPath elbow = view.link_stroke(fixture.link);
    REQUIRE(!elbow.isEmpty());
    REQUIRE(upright_lines(elbow));
    REQUIRE(elbow != curved);
    // Only the links change; the nodes stay where they are.
    REQUIRE(view.node_rect(fixture.terminal) == before);

    view.set_link_style(vss::gui::link_style::curved);
    REQUIRE(view.link_stroke(fixture.link) == curved);
    view.close();
}

TEST_CASE("topology: zoom is limited to 25 to 400 percent")
{
    graph_fixture fixture;
    topo::TopologyView view;
    view.resize(800, 600);
    view.show();
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();

    REQUIRE_NEAR(topo::TopologyView::min_zoom(), 0.25, 0.0001);
    REQUIRE_NEAR(topo::TopologyView::max_zoom(), 4.0, 0.0001);

    for (int index = 0; index < 30; ++index)
        view.zoom_in();
    REQUIRE_NEAR(view.zoom(), 4.0, 0.001);
    auto* in_button = view.findChild<QToolButton*>(
        QStringLiteral("topologyZoomIn"));
    REQUIRE(in_button != nullptr);
    REQUIRE(!in_button->isEnabled());

    for (int index = 0; index < 40; ++index)
        view.zoom_out();
    REQUIRE_NEAR(view.zoom(), 0.25, 0.001);
    auto* out_button = view.findChild<QToolButton*>(
        QStringLiteral("topologyZoomOut"));
    REQUIRE(out_button != nullptr);
    REQUIRE(!out_button->isEnabled());
    REQUIRE(in_button->isEnabled());
    view.close();
}

TEST_CASE("topology: zoom keeps the point under the anchor still")
{
    graph_fixture fixture;
    topo::TopologyView view;
    view.resize(800, 600);
    // A scroll bar that appears after the zoom would shrink the viewport and move
    // its centre, and whether one appears depends on the size of the text. This
    // test is about the zoom, so the bars stay off.
    view.setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    view.setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    view.show();
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();
    view.fit_content();

    const QPoint anchor(300, 200);
    const QPointF before = view.mapToScene(anchor);
    view.zoom_at(1.5, anchor);
    REQUIRE(view.zoom() > 0.0);
    const QPointF after = view.mapToScene(anchor);
    REQUIRE_NEAR(after.x(), before.x(), 2.0);
    REQUIRE_NEAR(after.y(), before.y(), 2.0);
    REQUIRE(!view.is_auto_fit());

    // The buttons and keys zoom about the centre of the view.
    view.fit_content();
    const QPoint centre = view.viewport()->rect().center();
    const QPointF centre_before = view.mapToScene(centre);
    view.zoom_in();
    QApplication::processEvents();
    const QPointF centre_after = view.mapToScene(centre);
    REQUIRE_NEAR(centre_after.x(), centre_before.x(), 2.0);
    REQUIRE_NEAR(centre_after.y(), centre_before.y(), 2.0);
    view.close();
}

TEST_CASE("topology: the zoom buttons zoom, show the percentage and reset")
{
    graph_fixture fixture;
    topo::TopologyView view;
    view.resize(800, 600);
    view.show();
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();
    view.fit_content();

    auto* in_button =
        view.findChild<QToolButton*>(QStringLiteral("topologyZoomIn"));
    auto* out_button =
        view.findChild<QToolButton*>(QStringLiteral("topologyZoomOut"));
    auto* reset_button =
        view.findChild<QToolButton*>(QStringLiteral("topologyZoomReset"));
    REQUIRE(in_button != nullptr);
    REQUIRE(out_button != nullptr);
    REQUIRE(reset_button != nullptr);
    REQUIRE(!in_button->accessibleName().isEmpty());
    REQUIRE(!out_button->accessibleName().isEmpty());
    REQUIRE(!reset_button->accessibleName().isEmpty());
    REQUIRE(!in_button->toolTip().isEmpty());
    REQUIRE(in_button->focusPolicy() != Qt::NoFocus);
    REQUIRE(in_button->height() >= 24);
    REQUIRE(in_button->width() >= 24);
    REQUIRE(out_button->width() >= 24);
    REQUIRE(reset_button->width() >= 24);

    const qreal fitted = view.zoom();
    in_button->click();
    REQUIRE(view.zoom() > fitted);
    out_button->click();
    out_button->click();
    REQUIRE(view.zoom() < fitted);

    reset_button->click();
    REQUIRE_NEAR(view.zoom(), 1.0, 0.001);
    REQUIRE(reset_button->text() == QStringLiteral("100%"));

    // The bar stays inside the canvas, in its bottom-right corner.
    const QWidget* bar =
        view.findChild<QWidget*>(QStringLiteral("topologyZoomBar"));
    REQUIRE(bar != nullptr);
    REQUIRE(bar->isVisible());
    REQUIRE(bar->geometry().right() <= view.viewport()->width());
    REQUIRE(bar->geometry().bottom() <= view.viewport()->height());
    REQUIRE(bar->geometry().left() > view.viewport()->width() / 2);

    // Ctrl+1 resets from the keyboard; Ctrl+0 still fits.
    view.zoom_in();
    QKeyEvent ctrl_one(QEvent::KeyPress, Qt::Key_1, Qt::ControlModifier);
    QApplication::sendEvent(&view, &ctrl_one);
    REQUIRE_NEAR(view.zoom(), 1.0, 0.001);
    view.close();
}

TEST_CASE("topology: hit-testing and dragging stay correct when zoomed")
{
    graph_fixture fixture;
    topo::TopologyView view;
    view.resize(800, 600);
    view.show();
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();

    for (const qreal factor : {0.5, 3.0})
    {
        view.reset_zoom();
        view.zoom_at(factor, view.viewport()->rect().center());
        QApplication::processEvents();
        const QRectF node = view.node_rect(fixture.terminal);
        const QPoint at = view.mapFromScene(node.center());
        REQUIRE(view.itemAt(at) != nullptr);
        REQUIRE_NEAR(view.mapToScene(at).x(), node.center().x(), 1.0);
        REQUIRE_NEAR(view.mapToScene(at).y(), node.center().y(), 1.0);
    }
    view.close();
}

TEST_CASE("topology: the canvas is drawn by the CPU in software mode")
{
    vss::gui::rendering::set_state({});
    graph_fixture fixture;
    topo::TopologyView view;
    view.resize(1000, 700);
    view.show();
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();

    REQUIRE(!view.gpu_active());
    const QImage image = view.grab().toImage();
    REQUIRE(!image.isNull());
    // The ground, the dots and the cards are not one colour.
    QSet<QRgb> colours;
    for (int y = 0; y < image.height(); y += 7)
    {
        for (int x = 0; x < image.width(); x += 7)
            colours.insert(image.pixel(x, y));
    }
    REQUIRE(colours.size() > 3);
    REQUIRE_EQ(view.node_count(), 4);
}

TEST_CASE("topology: asking for the GPU where there is none leaves a working "
          "canvas")
{
    // The test programs run on the offscreen platform, which has no usable
    // graphics device, so this is the fallback path: the canvas must end up
    // drawn by the CPU, say so, and still hold its items.
    vss::gui::rendering::render_state state;
    state.requested = vss::gui::rendering::render_mode::hardware;
    state.active = vss::gui::rendering::renderer::hardware;
    vss::gui::rendering::set_state(state);

    graph_fixture fixture;
    topo::TopologyView view;
    view.resize(1000, 700);
    view.show();
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    for (int i = 0; i < 20; ++i)
    {
        QApplication::processEvents();
        QThread::msleep(15);
    }
    REQUIRE_EQ(view.node_count(), 4);
    REQUIRE(!view.grab().toImage().isNull());
    // Either the device came up (then it is the one asked for) or the canvas
    // went back to software and the state says so.
    if (!view.gpu_active())
    {
        REQUIRE(vss::gui::rendering::current().active ==
                vss::gui::rendering::renderer::software);
    }
    vss::gui::rendering::set_state({});
}

TEST_CASE("topology: an item reports a change in its drawing, not a move")
{
    // The GPU canvas keeps a texture per item and makes it again only when
    // the item's revision moves, so a move must not count and a change in
    // what is drawn must.
    topo::node_data data;
    data.id = 1;
    data.name = QStringLiteral("a");
    topo::NodeItem node(data, QSizeF(168.0, 56.0), {});
    const quint64 made = node.revision();
    node.setPos(40.0, 40.0);
    REQUIRE(node.revision() == made);
    node.set_state(true, false, false);
    const quint64 selected = node.revision();
    REQUIRE(selected != made);
    node.set_state(true, false, false);
    REQUIRE(node.revision() == selected);
    node.set_in_loop(true);
    REQUIRE(node.revision() != selected);

    topo::link_data link;
    link.id = 1;
    topo::LinkItem item(link, {});
    topo::topo_link_placement placement;
    placement.id = 1;
    placement.segments = {QLineF(0.0, 0.0, 100.0, 0.0)};
    placement.stroke.moveTo(0.0, 0.0);
    placement.stroke.lineTo(100.0, 0.0);
    item.set_geometry(placement);
    const quint64 placed = item.revision();
    REQUIRE(placed != 1);
    // The same geometry again, as every link gets when another node moves.
    item.set_geometry(placement);
    REQUIRE(item.revision() == placed);
    placement.stroke.lineTo(120.0, 10.0);
    item.set_geometry(placement);
    REQUIRE(item.revision() != placed);
    REQUIRE(item.geometry() == placement);
}

TEST_CASE("topology: a zoom button shows the focus ring for keyboard focus")
{
    graph_fixture fixture;
    topo::TopologyView view;
    view.resize(900, 600);
    view.show();
    view.activateWindow();
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();

    auto* button =
        view.findChild<QToolButton*>(QStringLiteral("topologyZoomIn"));
    REQUIRE(button != nullptr);
    button->setFocus(Qt::TabFocusReason);
    QApplication::processEvents();
    REQUIRE(button->hasFocus());
    REQUIRE(vss::gui::FocusRingStyle::keyboard_focus());

    const QImage image = button->grab().toImage();
    const QColor ring =
        vss::gui::Theme::instance().colour(vss::gui::colour_role::focus);
    bool found = false;
    for (int y = 0; y < 4 && !found; ++y)
        found = image.pixelColor(image.width() / 2, y) == ring;
    REQUIRE(found);
    view.close();
}

TEST_CASE("topology canvas: the places of a setup are taken and given")
{
    pair_with_fixtures fixture;
    topo::TopologyView view;
    view.resize(1000, 700);
    view.show();

    using places = QHash<vss::endpoint_id, QPoint>;
    int told = 0;
    places last;
    QObject::connect(&view, &topo::TopologyView::places_changed,
                     [&](const places& now)
                     {
                         ++told;
                         last = now;
                     });

    // The automatic layout is nothing to keep.
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();
    REQUIRE_EQ(told, 0);

    // One move keeps every node, as the others stay put from then on.
    view.move_node(fixture.first, QPointF(-300.4, 90.0));
    REQUIRE_EQ(told, 1);
    REQUIRE_EQ(last.size(),
               static_cast<qsizetype>(fixture.backend.ports().size()));
    REQUIRE(last.value(fixture.first) == QPoint(-300, 90));
    const places kept = last;

    // A new view of the same setup, as after opening the file.
    topo::TopologyView again;
    again.resize(1000, 700);
    again.show();
    int again_told = 0;
    QObject::connect(&again, &topo::TopologyView::places_changed,
                     [&again_told](const places&) { ++again_told; });
    again.set_places(kept);
    again.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();
    REQUIRE(again.is_arranged());
    for (auto it = kept.cbegin(); it != kept.cend(); ++it)
        REQUIRE(again.node_rect(it.key()).topLeft().toPoint() == it.value());
    REQUIRE_EQ(again_told, 0);

    // The same graph with other places moves the nodes.
    places moved = kept;
    moved[fixture.first] += QPoint(-60, 40);
    again.set_places(moved);
    again.set_topology(fixture.backend.ports(), fixture.backend.links());
    REQUIRE(again.node_rect(fixture.first).topLeft().toPoint() ==
            moved.value(fixture.first));

    // A node that joins gets a place, which is told.
    static_cast<void>(vss_test::require_value(fixture.backend.create_mock_port(
        QStringLiteral("late"), {}, QStringLiteral("scripted"))));
    again.set_places(moved);
    again.set_topology(fixture.backend.ports(), fixture.backend.links());
    REQUIRE_EQ(again_told, 1);

    // Tidy, and a setup without places, go back to the automatic layout.
    view.tidy_layout();
    REQUIRE(last.isEmpty());
    again.set_places({});
    again.set_topology(fixture.backend.ports(), fixture.backend.links());
    REQUIRE(!again.is_arranged());
    view.close();
    again.close();
}

TEST_CASE("topology: a port that starts to wait for its device shows it")
{
    pair_with_fixtures fixture;
    topo::TopologyView view;
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    REQUIRE(!view.node_spins(fixture.first));

    fixture.backend.set_waiting_for_device(fixture.first, true);
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    REQUIRE(view.node_spins(fixture.first));

    fixture.backend.set_waiting_for_device(fixture.first, false);
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    REQUIRE(!view.node_spins(fixture.first));
}
