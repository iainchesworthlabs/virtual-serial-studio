//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The parts of the Inspector: what is wrong with the port, its traffic of the
// last minute, the sections that open and close, the switches of the tools
// that look at a whole line, and the ports at the other end of the links.
//

#include "test_framework.hpp"

#include "backend/fake_plugin_backend.hpp"
#include "backend/fake_studio_backend.hpp"
#include "panes/inspector_panel.hpp"
#include "panes/traffic_strip.hpp"
#include "theme/theme.hpp"
#include "widgets/notes.hpp"
#include "widgets/section.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QColor>
#include <QImage>
#include <QLabel>
#include <QPushButton>
#include <QSettings>

#include <cstdlib>
#include <deque>

namespace
{

using namespace vss::gui;

/// A plugin, available, with one tool that looks at a whole line and has a
/// panel.
plugin_view line_tool()
{
    plugin_view plugin;
    plugin.id = QStringLiteral("com.example.health");
    plugin.name = QStringLiteral("Bus health");
    plugin.state = plugin_state::available;
    plugin.theme = plugin_theme::analyse;
    plugin_addition tool;
    tool.kind = plugin_addition_kind::link_behaviour;
    tool.type_name = QStringLiteral("Bus health");
    tool.type_id = QStringLiteral("bus-health");
    tool.decoder = true;
    plugin_parameter_ask place;
    place.id = QStringLiteral("place");
    place.label = QStringLiteral("Place");
    place.place_name = true;
    tool.asks.push_back(place);
    plugin.adds.push_back(tool);
    plugin_panel_decl panel;
    panel.id = QStringLiteral("overview");
    panel.title = QStringLiteral("Bus health");
    plugin.panels.push_back(panel);
    return plugin;
}

Section* section(const InspectorPanel& panel, const char* name)
{
    return panel.findChild<Section*>(QString::fromLatin1(name));
}

} // namespace

TEST_CASE("traffic history: a rate for each sample, for one minute, and none "
          "for a port that is new or made again")
{
    TrafficHistory history;
    port_view port;
    port.id = 4;
    port.stats.bytes_rx = 100;
    history.sample({port}, 1.0);
    REQUIRE(history.of(4).empty());
    REQUIRE(history.of(5).empty());

    port.stats.bytes_rx = 300;
    port.stats.bytes_tx = 50;
    history.sample({port}, 2.0);
    REQUIRE_EQ(history.of(4).size(), std::size_t{1});
    REQUIRE((history.of(4).back() == traffic_sample{100.0, 25.0}));

    // The counters of a port that was made again start from nothing.
    port.stats.bytes_rx = 10;
    history.sample({port}, 1.0);
    REQUIRE(history.of(4).back() == traffic_sample{});

    for (std::size_t index = 0; index < 2 * TrafficHistory::kKept; ++index)
        history.sample({port}, 1.0);
    REQUIRE_EQ(history.of(4).size(), TrafficHistory::kKept);

    // A port that is gone is forgotten.
    history.sample({}, 1.0);
    REQUIRE(history.of(4).empty());
}

TEST_CASE("inspector: the graph shows both lines when a port sends as much as "
          "it receives")
{
    TrafficGraph graph;
    graph.resize(240, 40);
    graph.set_samples(std::deque<traffic_sample>(TrafficHistory::kKept,
                                                 traffic_sample{100.0, 100.0}));
    QImage image(graph.size(), QImage::Format_ARGB32);
    image.fill(Qt::transparent);
    graph.render(&image, QPoint(), QRegion(), QWidget::RenderFlags());

    // The edges of a line are blended with what is under it, so a pixel is of
    // the line whose colour it is nearer to.
    const QColor in = Theme::instance().colour(colour_role::plot1);
    const QColor out = Theme::instance().colour(colour_role::plot2);
    const auto distance = [](const QColor& left, const QColor& right)
    {
        return std::abs(left.red() - right.red()) +
               std::abs(left.green() - right.green()) +
               std::abs(left.blue() - right.blue());
    };
    int of_in = 0;
    int of_out = 0;
    for (int y = 0; y < image.height(); ++y)
    {
        for (int x = 0; x < image.width(); ++x)
        {
            const QColor found = image.pixelColor(x, y);
            if (found.alpha() < 100)
                continue;
            ++(distance(found, in) < distance(found, out) ? of_in : of_out);
        }
    }
    // The dashes are longer than the gaps between them.
    REQUIRE(of_in > 60);
    REQUIRE(of_out > 60);
}

TEST_CASE("inspector: a section opens and closes from the keyboard, says so, "
          "and stays that way for every port")
{
    QSettings().clear();
    FakeStudioBackend backend;
    const auto port = backend.create_virtual_port(
        QStringLiteral("bus"), vss::virtual_port_kind::pty, true);
    REQUIRE(port.has_value());
    {
        InspectorPanel panel(backend);
        panel.set_advanced(true);
        panel.set_selected_port(*port);
        panel.show();
        QApplication::processEvents();
        Section* links = section(panel, "inspectorLinks");
        REQUIRE(links != nullptr);
        REQUIRE(!links->is_expanded());
        REQUIRE(!links->body()->isVisible());
        REQUIRE_EQ(links->summary(), QStringLiteral("None"));
        REQUIRE(links->header()->accessibleName().startsWith(
            QStringLiteral("Links")));
        links->header()->setFocus();
        links->header()->click();
        REQUIRE(links->is_expanded());
        REQUIRE(links->body()->isVisible());
    }
    InspectorPanel again(backend);
    again.set_advanced(true);
    again.set_selected_port(*port);
    REQUIRE(section(again, "inspectorLinks")->is_expanded());
    QSettings().clear();
}

TEST_CASE("inspector: a lost connection is said first, with the way to its "
          "cause, and goes when the connection is back")
{
    FakeStudioBackend backend;
    const auto port = backend.create_virtual_port(
        QStringLiteral("client"), vss::virtual_port_kind::loopback, true);
    REQUIRE(port.has_value());
    connection_view connection;
    connection.target = QStringLiteral("tcp://10.0.0.9:9001");
    connection.phase = connect_phase::retrying;
    connection.reason = QStringLiteral("Connection refused");
    connection.next_try_at = QDateTime::currentDateTime().addSecs(5);
    backend.set_connection(*port, connection);
    InspectorPanel panel(backend);
    panel.set_selected_port(*port);
    panel.show();
    QApplication::processEvents();

    auto* problem =
        panel.findChild<NoteBanner*>(QStringLiteral("inspectorProblem"));
    REQUIRE(problem != nullptr);
    REQUIRE(problem->isVisible());
    REQUIRE(problem->text().contains(
        QStringLiteral("Links and decoding are kept.")));
    int asked = 0;
    QObject::connect(&panel, &InspectorPanel::troubleshoot_requested,
                     [&asked] { ++asked; });
    auto* cause = problem->findChild<QPushButton*>();
    REQUIRE(cause != nullptr);
    REQUIRE_EQ(cause->text(), QStringLiteral("Find the cause"));
    cause->click();
    REQUIRE_EQ(asked, 1);

    connection.phase = connect_phase::connected;
    connection.connected_at = QDateTime::currentDateTime();
    backend.set_connection(*port, connection);
    QApplication::processEvents();
    REQUIRE(!problem->isVisible());
}

TEST_CASE("inspector: a tool that looks at a whole line has a switch, and "
          "opens its panel while it is on")
{
    FakeStudioBackend backend;
    FakePluginBackend plugins;
    const auto port = backend.create_virtual_port(
        QStringLiteral("bus"), vss::virtual_port_kind::pty, true);
    REQUIRE(port.has_value());
    plugins.set_plugins({line_tool()});
    plugins.set_place_names({QStringLiteral("bus")});
    plugins.flush();
    InspectorPanel panel(backend);
    panel.set_plugin_backend(&plugins);
    panel.set_advanced(true);
    panel.set_selected_port(*port);
    panel.show();
    QApplication::processEvents();

    Section* analyse = section(panel, "inspectorAnalyse");
    REQUIRE(analyse != nullptr);
    REQUIRE(analyse->isVisible());
    REQUIRE_EQ(analyse->summary(), QStringLiteral("Off"));
    const auto tool_switch = [&panel] {
        return panel.findChild<QCheckBox*>(
            QStringLiteral("inspectorToolSwitch"));
    };
    REQUIRE(tool_switch() != nullptr);
    REQUIRE(!tool_switch()->isChecked());
    REQUIRE(panel.findChild<QPushButton*>(
                QStringLiteral("inspectorToolOpen")) == nullptr);

    // The panel asks; whoever owns it starts the tool.
    QStringList asked;
    QObject::connect(&panel, &InspectorPanel::tool_switched,
                     [&](vss::endpoint_id id, const QString& plugin_id,
                         const QString& type_id, bool on)
                     {
                         REQUIRE_EQ(id, *port);
                         REQUIRE_EQ(plugin_id,
                                    QStringLiteral("com.example.health"));
                         asked << type_id + (on ? QStringLiteral(" on")
                                                : QStringLiteral(" off"));
                     });
    tool_switch()->click();
    REQUIRE_EQ(asked, QStringList{QStringLiteral("bus-health on")});

    plugins.add_instance(QStringLiteral("com.example.health"),
                         QStringLiteral("bus-health"),
                         {{QStringLiteral("place"), QStringLiteral("bus")}});
    plugins.flush();
    QApplication::processEvents();
    REQUIRE(tool_switch()->isChecked());
    REQUIRE_EQ(analyse->summary(), QStringLiteral("Bus health on"));
    QString opened;
    QObject::connect(&panel, &InspectorPanel::tool_open_requested,
                     [&opened](vss::endpoint_id, const QString&,
                               const QString& panel_id) { opened = panel_id; });
    auto* open =
        panel.findChild<QPushButton*>(QStringLiteral("inspectorToolOpen"));
    REQUIRE(open != nullptr);
    open->click();
    REQUIRE_EQ(opened, QStringLiteral("overview"));

    // In Simple mode a tool shows only while it is on.
    panel.set_advanced(false);
    QApplication::processEvents();
    REQUIRE(analyse->isVisible());
    plugins.remove_instance(
        QStringLiteral("com.example.health"),
        plugins.snapshot()->plugins.front().instances.front().number);
    plugins.flush();
    QApplication::processEvents();
    REQUIRE(!analyse->isVisible());
}

TEST_CASE("inspector: the ports at the other end of the links are shown and "
          "can be gone to, and More asks for the port's menu")
{
    FakeStudioBackend backend;
    const auto first = backend.create_virtual_port(
        QStringLiteral("bus"), vss::virtual_port_kind::pty, true);
    const auto second = backend.create_virtual_port(
        QStringLiteral("program"), vss::virtual_port_kind::pty, true);
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    REQUIRE(backend.connect_ports(*first, *second, {}));
    InspectorPanel panel(backend);
    panel.set_advanced(true);
    panel.set_selected_port(*first);
    QApplication::processEvents();

    vss::endpoint_id gone_to = 0;
    QObject::connect(&panel, &InspectorPanel::port_requested,
                     [&gone_to](vss::endpoint_id id) { gone_to = id; });
    const auto ends =
        panel.findChildren<QPushButton*>(QStringLiteral("inspectorLinkPort"));
    REQUIRE_EQ(ends.size(), qsizetype{1});
    REQUIRE_EQ(ends.front()->text(), QStringLiteral("program"));
    ends.front()->click();
    REQUIRE_EQ(gone_to, *second);

    vss::endpoint_id menu_for = 0;
    QObject::connect(&panel, &InspectorPanel::menu_requested,
                     [&menu_for](vss::endpoint_id id, const QPoint&)
                     { menu_for = id; });
    panel.findChild<QPushButton*>(QStringLiteral("inspectorMore"))->click();
    REQUIRE_EQ(menu_for, *first);
}

TEST_CASE("inspector: nothing in it is wider than the narrow pane")
{
    FakeStudioBackend backend;
    FakePluginBackend plugins;
    const auto port = backend.create_mock_port(QStringLiteral("bus"), {},
                                               QStringLiteral("x"));
    REQUIRE(port.has_value());
    plugin_view decoder = line_tool();
    decoder.theme = plugin_theme::decode;
    plugin_setting_view setting;
    setting.id = QStringLiteral("rate");
    setting.label = QStringLiteral("Rate");
    decoder.adds.front().options.push_back(setting);
    plugins.set_plugins({decoder});
    plugins.set_place_names({QStringLiteral("bus")});
    plugins.flush();
    plugins.add_instance(QStringLiteral("com.example.health"),
                         QStringLiteral("bus-health"),
                         {{QStringLiteral("place"), QStringLiteral("bus")}});
    plugins.flush();
    InspectorPanel panel(backend);
    panel.set_plugin_backend(&plugins);
    panel.set_advanced(true);
    panel.set_selected_port(*port);
    // `layout.inspector.min`, less the scroll bar.
    panel.resize(260, 900);
    panel.show();
    QApplication::processEvents();
    for (const QPushButton* each : panel.findChildren<QPushButton*>())
    {
        if (each->isVisible())
            REQUIRE(each->mapTo(&panel, QPoint(each->width(), 0)).x() <= 248);
    }
}
