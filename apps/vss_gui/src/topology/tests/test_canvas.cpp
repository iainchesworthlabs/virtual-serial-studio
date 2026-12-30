//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

// The Advanced canvas editor: toolbox, Add sheet, wiring, multi-select,
// Settings, Duplicate, Delete and undo.  See
// docs/gui-design/docs/screens/07-canvas-editor.md.

#include "test_framework.hpp"

#include "advanced/link_settings_dialog.hpp"
#include "advanced/port_settings_dialog.hpp"
#include "backend/canvas_edit.hpp"
#include "backend/com_number_uses.hpp"
#include "backend/driver_error.hpp"
#include "backend/fake_studio_backend.hpp"
#include "shell/canvas_controller.hpp"
#include "shell/shell_window.hpp"
#include "shell/undo_service.hpp"
#include "support/bundle_settings_form.hpp"
#include "support/driver_setup_dialog.hpp"
#include "theme/theme.hpp"
#include "topology/add_sheet.hpp"
#include "widgets/controls.hpp"
#include "topology/node_item.hpp"
#include "topology/toolbox.hpp"
#include "topology/topology_view.hpp"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDialog>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QHelpEvent>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QTimer>
#include <QToolTip>

#include <algorithm>
#include <memory>

namespace topo = vss::gui::topology;
using vss::gui::canvas_item;
using vss::gui::slot_kind;
using vss::gui::wire_kind;

namespace
{

void clear_canvas_settings()
{
    QSettings settings;
    settings.clear();
}

void mouse(QWidget* target, QEvent::Type type, const QPoint& position,
           Qt::MouseButton button, Qt::MouseButtons buttons,
           Qt::KeyboardModifiers modifiers = Qt::NoModifier)
{
    QMouseEvent event(type, QPointF(position),
                      QPointF(target->mapToGlobal(position)), button, buttons,
                      modifiers);
    QApplication::sendEvent(target, &event);
    QApplication::processEvents();
}

void press_key(QWidget* target, int key,
               Qt::KeyboardModifiers modifiers = Qt::NoModifier)
{
    QKeyEvent press(QEvent::KeyPress, key, modifiers);
    QApplication::sendEvent(target, &press);
    QKeyEvent release(QEvent::KeyRelease, key, modifiers);
    QApplication::sendEvent(target, &release);
    QApplication::processEvents();
}

QStringList action_texts(const QMenu* menu)
{
    QStringList out;
    for (const QAction* action : menu->actions())
    {
        if (!action->isSeparator())
            out.append(action->text());
    }
    return out;
}

/// Two linked fixtures and a lone port.
struct canvas_fixture
{
    vss::gui::FakeStudioBackend backend;
    vss::endpoint_id rx = 0;
    vss::endpoint_id tx = 0;
    vss::endpoint_id lone = 0;

    canvas_fixture()
    {
        vss::gui::capabilities caps = backend.caps();
        caps.port_settings = true;
        backend.set_capabilities(caps);
        rx = *backend.create_mock_port(QStringLiteral("rx-sim"), {},
                                       QStringLiteral("scripted"));
        tx = *backend.create_mock_port(QStringLiteral("tx-sim"), {},
                                       QStringLiteral("scripted"));
        lone = *backend.create_auto_port(QStringLiteral("port-1"), true);
        REQUIRE(backend.connect_ports(rx, tx, {}));
    }
};

std::optional<vss::gui::port_view> named(const vss::gui::StudioBackend& backend,
                                         const QString& name)
{
    for (const auto& port : backend.ports())
    {
        if (port.name == name)
            return port;
    }
    return std::nullopt;
}

/// A fixture type of a plugin, as the plugin host's snapshot gives it.
vss::gui::plugin_fixture_choice meter_choice()
{
    vss::gui::plugin_fixture_choice choice;
    choice.plugin_id = QStringLiteral("org.example.acme");
    choice.plugin_name = QStringLiteral("Acme Meters");
    choice.type_id = QStringLiteral("meter");
    choice.type_name = QStringLiteral("Meter device");
    choice.place_setting = QStringLiteral("places");
    choice.provided_by = QStringLiteral(
        "Provided by the plugin Acme Meters (Unsigned, by you only).");
    return choice;
}

} // namespace

TEST_CASE("canvas: editing adds Settings, Duplicate and Delete to the menus")
{
    canvas_fixture fixture;
    topo::TopologyView view;
    view.resize(1000, 700);
    view.show();
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();

    REQUIRE(!view.node_menu_labels(fixture.rx)
                 .contains(QStringLiteral("Settings...")));
    view.set_editing(true);
    const QStringList labels = view.node_menu_labels(fixture.rx);
    REQUIRE_EQ(labels.first(), QStringLiteral("Inspect"));
    REQUIRE_EQ(labels.at(1), QStringLiteral("Settings..."));
    REQUIRE(labels.contains(QStringLiteral("Duplicate")));
    REQUIRE(labels.contains(QStringLiteral("Connect from here")));
    REQUIRE_EQ(labels.last(), QStringLiteral("Delete"));

    const QStringList canvas = view.canvas_menu_labels();
    REQUIRE_EQ(canvas.first(), QStringLiteral("Add port"));
    REQUIRE(canvas.contains(QStringLiteral("Add bundle")));
    REQUIRE(canvas.contains(QStringLiteral("Select all")));
    REQUIRE_EQ(canvas.last(), QStringLiteral("Fit"));

    const vss::link_id link = fixture.backend.links().front().id;
    REQUIRE(
        view.link_menu_labels(link).contains(QStringLiteral("Settings...")));

    // Right-click a node, choose Settings: the canvas asks for its settings.
    QVector<vss::endpoint_id> asked;
    QObject::connect(&view, &topo::TopologyView::settings_requested,
                     [&asked](const QVector<vss::endpoint_id>& ports)
                     { asked = ports; });
    const QPoint at = view.mapFromScene(view.node_rect(fixture.tx).center());
    QContextMenuEvent context(QContextMenuEvent::Mouse, at,
                              view.viewport()->mapToGlobal(at));
    QApplication::sendEvent(view.viewport(), &context);
    QApplication::processEvents();
    QMenu* menu = view.findChild<QMenu*>();
    REQUIRE(menu != nullptr);
    for (QAction* action : menu->actions())
    {
        if (action->text() == QStringLiteral("Settings..."))
            action->trigger();
    }
    menu->close();
    REQUIRE_EQ(asked, QVector<vss::endpoint_id>{fixture.tx});
}

TEST_CASE("canvas: select several with Ctrl+click, the band and Ctrl+A")
{
    canvas_fixture fixture;
    topo::TopologyView view;
    view.resize(1000, 700);
    view.show();
    view.set_editing(true);
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();

    const QPoint rx = view.mapFromScene(view.node_rect(fixture.rx).center());
    const QPoint lone =
        view.mapFromScene(view.node_rect(fixture.lone).center());
    mouse(view.viewport(), QEvent::MouseButtonPress, rx, Qt::LeftButton,
          Qt::LeftButton);
    mouse(view.viewport(), QEvent::MouseButtonRelease, rx, Qt::LeftButton,
          Qt::NoButton);
    mouse(view.viewport(), QEvent::MouseButtonPress, lone, Qt::LeftButton,
          Qt::LeftButton, Qt::ControlModifier);
    mouse(view.viewport(), QEvent::MouseButtonRelease, lone, Qt::LeftButton,
          Qt::NoButton, Qt::ControlModifier);
    REQUIRE_EQ(view.selected_ports().size(), 2);
    REQUIRE(view.summary().contains(QStringLiteral("2 selected")));

    QVector<vss::endpoint_id> deleted;
    QObject::connect(&view, &topo::TopologyView::delete_requested,
                     [&deleted](const QVector<vss::endpoint_id>& ports,
                                const QVector<vss::link_id>&)
                     { deleted = ports; });
    press_key(&view, Qt::Key_Delete);
    REQUIRE_EQ(deleted.size(), 2);

    press_key(&view, Qt::Key_Escape);
    REQUIRE(view.selected_ports().isEmpty());

    press_key(&view, Qt::Key_A, Qt::ControlModifier);
    REQUIRE_EQ(view.selected_ports().size(), 3);
    REQUIRE_EQ(view.selected_links().size(), 1);
    press_key(&view, Qt::Key_Escape);

    // A rubber band round every node from empty canvas.
    QRectF all = view.node_rect(fixture.rx)
                     .united(view.node_rect(fixture.tx))
                     .united(view.node_rect(fixture.lone));
    const QPoint start = view.mapFromScene(all.topLeft() - QPointF(10, 10));
    const QPoint end = view.mapFromScene(all.bottomRight() + QPointF(10, 10));
    mouse(view.viewport(), QEvent::MouseButtonPress, start, Qt::LeftButton,
          Qt::LeftButton);
    mouse(view.viewport(), QEvent::MouseMove, end, Qt::NoButton,
          Qt::LeftButton);
    mouse(view.viewport(), QEvent::MouseButtonRelease, end, Qt::LeftButton,
          Qt::NoButton);
    REQUIRE_EQ(view.selected_ports().size(), 3);
}

TEST_CASE("canvas: a link keeps to the connector its wire was dragged from")
{
    canvas_fixture fixture;
    topo::TopologyView view;
    view.resize(1000, 700);
    view.show();
    view.set_editing(true);
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();

    // Drag from the connector that does not face the other port.
    const QRectF from = view.node_rect(fixture.lone);
    const QRectF to = view.node_rect(fixture.tx);
    const bool facing_right =
        topo::facing_sides(from, to).from == topo::link_side::right;
    const qreal edge = facing_right ? from.left() : from.right();
    // The automatic layout moves the nodes once they are linked, so what the
    // link must keep to is the side, not the old position.
    const bool dragged_left = facing_right;
    const QPoint handle =
        view.mapFromScene(QPointF(edge, from.center().y()));
    const QPoint target = view.mapFromScene(to.center());
    mouse(view.viewport(), QEvent::MouseButtonPress, handle, Qt::LeftButton,
          Qt::LeftButton);
    REQUIRE(view.is_wiring());
    mouse(view.viewport(), QEvent::MouseMove, target, Qt::NoButton,
          Qt::LeftButton);
    mouse(view.viewport(), QEvent::MouseButtonRelease, target, Qt::LeftButton,
          Qt::NoButton);
    QMenu* chooser = view.findChild<QMenu*>();
    REQUIRE(chooser != nullptr);
    chooser->actions().first()->trigger();
    chooser->close();
    QApplication::processEvents();

    REQUIRE(fixture.backend.connect_ports(fixture.lone, fixture.tx, {}));
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();

    vss::link_id made = 0;
    for (const auto& link : fixture.backend.links())
    {
        if (link.sources.contains(fixture.lone) ||
            link.targets.contains(fixture.lone))
            made = link.id;
    }
    REQUIRE(made != 0);
    const QPainterPath stroke = view.link_stroke(made);
    const QPointF first = stroke.pointAtPercent(0.0);
    const QPointF last = stroke.pointAtPercent(1.0);
    const QRectF now = view.node_rect(fixture.lone);
    const qreal edge_now = dragged_left ? now.left() : now.right();
    const auto on_edge = [&](const QPointF& point)
    {
        return std::abs(point.x() - edge_now) < 1e-6 &&
               std::abs(point.y() - now.center().y()) < 1e-6;
    };
    REQUIRE(on_edge(first) || on_edge(last));
}

TEST_CASE("canvas: a wire dragged from a handle opens the link chooser")
{
    canvas_fixture fixture;
    topo::TopologyView view;
    view.resize(1000, 700);
    view.show();
    view.set_editing(true);
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();

    // rx and tx are linked both ways, so any second link between them closes
    // a loop, as the engine says.
    REQUIRE(view.would_loop(fixture.rx, fixture.tx));
    REQUIRE(view.would_loop(fixture.rx, fixture.tx, wire_kind::one_way));
    REQUIRE(!view.would_loop(fixture.lone, fixture.tx));

    const QRectF from = view.node_rect(fixture.lone);
    const QPoint handle =
        view.mapFromScene(QPointF(from.right(), from.center().y()));
    const QPoint target =
        view.mapFromScene(view.node_rect(fixture.tx).center());
    mouse(view.viewport(), QEvent::MouseButtonPress, handle, Qt::LeftButton,
          Qt::LeftButton);
    REQUIRE(view.is_wiring());
    REQUIRE_EQ(view.wire_source(), fixture.lone);
    mouse(view.viewport(), QEvent::MouseMove, target, Qt::NoButton,
          Qt::LeftButton);

    vss::endpoint_id wired_from = 0;
    vss::endpoint_id wired_to = 0;
    wire_kind wired = wire_kind::monitor;
    QObject::connect(&view, &topo::TopologyView::wire_requested,
                     [&](vss::endpoint_id a, vss::endpoint_id b, wire_kind k)
                     {
                         wired_from = a;
                         wired_to = b;
                         wired = k;
                     });
    mouse(view.viewport(), QEvent::MouseButtonRelease, target, Qt::LeftButton,
          Qt::NoButton);
    QMenu* chooser = view.findChild<QMenu*>();
    REQUIRE(chooser != nullptr);
    REQUIRE_EQ(action_texts(chooser),
               view.wire_menu_labels(fixture.lone, fixture.tx));
    REQUIRE_EQ(action_texts(chooser).first(), QStringLiteral("Two-way"));
    chooser->actions().first()->trigger();
    chooser->close();
    QApplication::processEvents();
    REQUIRE_EQ(wired_from, fixture.lone);
    REQUIRE_EQ(wired_to, fixture.tx);
    REQUIRE(wired == wire_kind::two_way);
    REQUIRE(!view.is_wiring());

    // The keyboard: Ctrl+L, then finish on a port.
    view.setFocus(Qt::TabFocusReason);
    view.begin_wire(fixture.lone);
    REQUIRE(view.is_wiring());
    press_key(&view, Qt::Key_Escape);
    REQUIRE(!view.is_wiring());
    view.begin_wire(fixture.lone);
    view.finish_wire(fixture.rx, wire_kind::one_way);
    REQUIRE_EQ(wired_to, fixture.rx);
    REQUIRE(wired == wire_kind::one_way);
}

TEST_CASE("canvas: the toolbox lists every tile and degrades a missing one")
{
    topo::Toolbox toolbox;
    vss::gui::capabilities caps;
    caps.shared_bus = false;
    toolbox.set_capabilities(caps);
    const QStringList labels = toolbox.tile_labels();
    REQUIRE_EQ(labels.size(), 14);
    REQUIRE_EQ(labels.first(), QStringLiteral("Port"));
    REQUIRE(labels.contains(QStringLiteral("Pair")));
    REQUIRE(labels.contains(QStringLiteral("Bench")));
    REQUIRE(!toolbox.tile_enabled(canvas_item::bus));
    REQUIRE(toolbox.tile_enabled(canvas_item::pair));

    canvas_item added = canvas_item::port;
    QObject::connect(&toolbox, &topo::Toolbox::add_requested,
                     [&added](canvas_item item) { added = item; });
    toolbox.show();
    toolbox.setFocus();
    toolbox.focus_item(canvas_item::pair);
    press_key(&toolbox, Qt::Key_Space);
    REQUIRE(added == canvas_item::pair);

    QMimeData data;
    data.setData(topo::toolbox_mime_type(),
                 QByteArray::number(static_cast<int>(canvas_item::bench)));
    REQUIRE(topo::item_from_mime(&data) == canvas_item::bench);
}

TEST_CASE("canvas: a tile dropped on the canvas asks to add it there")
{
    topo::TopologyView view;
    view.resize(800, 600);
    view.show();
    view.set_editing(true);
    QApplication::processEvents();

    canvas_item item = canvas_item::port;
    bool at_point = false;
    QObject::connect(&view, &topo::TopologyView::add_requested,
                     [&](canvas_item value, const QPointF&, bool at)
                     {
                         item = value;
                         at_point = at;
                     });
    QMimeData data;
    data.setData(topo::toolbox_mime_type(),
                 QByteArray::number(static_cast<int>(canvas_item::pair)));
    const QPointF where(200.0, 150.0);
    QDragEnterEvent enter(where, Qt::CopyAction, &data, Qt::LeftButton,
                          Qt::NoModifier);
    QApplication::sendEvent(view.viewport(), &enter);
    REQUIRE(enter.isAccepted());
    QDropEvent drop(where, Qt::CopyAction, &data, Qt::LeftButton,
                    Qt::NoModifier);
    QApplication::sendEvent(view.viewport(), &drop);
    REQUIRE(item == canvas_item::pair);
    REQUIRE(at_point);

    // Not editing: the canvas takes no drops.
    view.set_editing(false);
    QDragEnterEvent refused(where, Qt::CopyAction, &data, Qt::LeftButton,
                            Qt::NoModifier);
    QApplication::sendEvent(view.viewport(), &refused);
    REQUIRE(!refused.isAccepted());
}

namespace
{

topo::plugin_tile plugin_tile_for(const QString& label, bool enabled)
{
    topo::plugin_tile tile;
    tile.plugin_id = QStringLiteral("com.example.recorder");
    tile.type_id = label.toLower();
    tile.label = label;
    tile.accessible_name = label;
    tile.accessible_description = label;
    tile.tooltip = enabled ? QStringLiteral("Ready")
                           : QStringLiteral("Switched off");
    tile.enabled = enabled;
    return tile;
}

QListWidgetItem* tile_named(topo::Toolbox& toolbox, const QString& label)
{
    for (int row = 0; row < toolbox.count(); ++row)
    {
        if (toolbox.item(row)->text() == label)
            return toolbox.item(row);
    }
    return nullptr;
}

} // namespace

TEST_CASE("canvas: a long tile name goes on to a second line")
{
    topo::Toolbox toolbox;
    toolbox.set_plugin_tiles(
        {plugin_tile_for(QStringLiteral("Advanced fixture"), true),
         plugin_tile_for(QStringLiteral("Recorded device"), false)});
    toolbox.resize(toolbox.width_for_columns(1), 1200);
    toolbox.show();
    QApplication::processEvents();

    const QListWidgetItem* pair = tile_named(toolbox, QStringLiteral("Pair"));
    const QListWidgetItem* advanced =
        tile_named(toolbox, QStringLiteral("Advanced fixture"));
    const QListWidgetItem* recorded =
        tile_named(toolbox, QStringLiteral("Recorded device"));
    REQUIRE(pair != nullptr);
    REQUIRE(advanced != nullptr);
    REQUIRE(recorded != nullptr);
    REQUIRE(advanced->sizeHint().height() > pair->sizeHint().height());
    REQUIRE_EQ(recorded->sizeHint().height(), advanced->sizeHint().height());

    // The tooltip has the whole name, also on a tile that is not enabled.
    for (const QListWidgetItem* tile : {pair, advanced, recorded})
    {
        REQUIRE(tile->toolTip().startsWith(tile->text()));
        const QPoint where = toolbox.visualItemRect(tile).center();
        QHelpEvent help(QEvent::ToolTip, where,
                        toolbox.viewport()->mapToGlobal(where));
        QApplication::sendEvent(toolbox.viewport(), &help);
        REQUIRE_EQ(QToolTip::text(), tile->toolTip());
    }
    QToolTip::hideText();
}

TEST_CASE("canvas: a wider toolbox puts its tiles in more columns")
{
    topo::Toolbox toolbox;
    toolbox.resize(toolbox.width_for_columns(1), 400);
    toolbox.show();
    const QListWidgetItem* pair = tile_named(toolbox, QStringLiteral("Pair"));
    const QListWidgetItem* split = tile_named(toolbox, QStringLiteral("Split"));
    const QListWidgetItem* join = tile_named(toolbox, QStringLiteral("Join"));
    REQUIRE(pair != nullptr);
    REQUIRE(split != nullptr);
    REQUIRE(join != nullptr);
    const auto top = [&toolbox](const QListWidgetItem* tile)
    {
        QApplication::processEvents();
        return toolbox.visualItemRect(tile).top();
    };

    REQUIRE_EQ(toolbox.columns(), 1);
    REQUIRE(top(split) > top(pair));
    // Up to the next column, the tiles get wider.
    const int narrow = pair->sizeHint().width();
    toolbox.resize(toolbox.width_for_columns(2) - 1, 400);
    REQUIRE_EQ(toolbox.columns(), 1);
    REQUIRE(top(split) > top(pair));
    REQUIRE(pair->sizeHint().width() > narrow);

    toolbox.resize(toolbox.width_for_columns(2), 400);
    REQUIRE_EQ(toolbox.columns(), 2);
    REQUIRE_EQ(top(split), top(pair));
    REQUIRE(top(join) > top(pair));

    toolbox.resize(toolbox.width_for_columns(3), 400);
    REQUIRE_EQ(toolbox.columns(), 3);
    REQUIRE_EQ(top(join), top(pair));
    // A heading keeps a row to itself.
    REQUIRE(top(tile_named(toolbox, QStringLiteral("Bundles"))) < top(pair));
    REQUIRE(top(tile_named(toolbox, QStringLiteral("Bundles"))) >
            top(tile_named(toolbox, QStringLiteral("Network"))));

    toolbox.resize(toolbox.width_for_columns(1), 400);
    REQUIRE(top(split) > top(pair));
}

TEST_CASE("canvas: the toolbox can be made wider and stays that wide")
{
    clear_canvas_settings();
    const auto width_in = [](int drag_by)
    {
        vss::gui::FakeStudioBackend backend;
        vss::gui::ShellWindow window(backend);
        window.resize(1280, 800);
        window.show();
        QAction* advanced =
            window.findChild<QAction*>(QStringLiteral("view.advanced"));
        REQUIRE(advanced != nullptr);
        if (!advanced->isChecked())
            advanced->trigger();
        QApplication::processEvents();
        auto* split =
            window.findChild<QSplitter*>(QStringLiteral("canvasSplit"));
        REQUIRE(split != nullptr);
        if (drag_by != 0)
        {
            QWidget* handle = split->handle(1);
            const QPoint from = handle->rect().center();
            const QPoint to = from + QPoint(drag_by, 0);
            mouse(handle, QEvent::MouseButtonPress, from, Qt::LeftButton,
                  Qt::LeftButton);
            mouse(handle, QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton);
            mouse(handle, QEvent::MouseButtonRelease, to, Qt::LeftButton,
                  Qt::NoButton);
            QApplication::processEvents();
        }
        const int width = window.findChild<topo::Toolbox*>()->width();
        window.close();
        return width;
    };
    const int before = width_in(0);
    REQUIRE_EQ(before, topo::Toolbox().width_for_columns(1));
    const int dragged = width_in(80);
    REQUIRE_EQ(dragged, before + 80);
    REQUIRE_EQ(width_in(0), dragged);
    clear_canvas_settings();
}

TEST_CASE("canvas: an enabled plugin tile can be dragged and carries its ids")
{
    topo::Toolbox toolbox;
    toolbox.set_plugin_tiles({plugin_tile_for(QStringLiteral("Recorded"), true),
                              plugin_tile_for(QStringLiteral("Off"), false)});
    QListWidgetItem* ready = tile_named(toolbox, QStringLiteral("Recorded"));
    QListWidgetItem* off = tile_named(toolbox, QStringLiteral("Off"));
    REQUIRE(ready != nullptr);
    REQUIRE(off != nullptr);

    // Only the enabled tile can be dragged.  The disabled one still takes
    // focus, and keeps the reason in its tooltip.
    REQUIRE((ready->flags() & Qt::ItemIsDragEnabled) != 0);
    REQUIRE((off->flags() & Qt::ItemIsDragEnabled) == 0);
    REQUIRE((off->flags() & Qt::ItemIsSelectable) != 0);
    REQUIRE_EQ(off->toolTip(), QStringLiteral("Off\nSwitched off"));
    // A built-in tile is still draggable.
    REQUIRE((tile_named(toolbox, QStringLiteral("Pair"))->flags() &
             Qt::ItemIsDragEnabled) != 0);

    const QModelIndex index = toolbox.model()->index(toolbox.row(ready), 0);
    std::unique_ptr<QMimeData> data(toolbox.model()->mimeData({index}));
    REQUIRE(data != nullptr);
    const auto carried = topo::plugin_tile_from_mime(data.get());
    REQUIRE(carried.has_value());
    REQUIRE_EQ(carried->plugin_id, QStringLiteral("com.example.recorder"));
    REQUIRE_EQ(carried->type_id, QStringLiteral("recorded"));
    // It is not a built-in tile, and a built-in tile is not a plugin tile.
    REQUIRE(!topo::item_from_mime(data.get()).has_value());
    QMimeData built_in;
    built_in.setData(topo::toolbox_mime_type(),
                     QByteArray::number(static_cast<int>(canvas_item::pair)));
    REQUIRE(!topo::plugin_tile_from_mime(&built_in).has_value());

    // A tile that is not enabled carries nothing, even if it is asked.
    const QModelIndex off_index = toolbox.model()->index(toolbox.row(off), 0);
    std::unique_ptr<QMimeData> none(toolbox.model()->mimeData({off_index}));
    REQUIRE(none == nullptr);

    // A payload that is not a plugin tile is not taken.
    QMimeData broken;
    broken.setData(topo::plugin_tile_mime_type(), QByteArray("not json"));
    REQUIRE(!topo::plugin_tile_from_mime(&broken).has_value());
    QMimeData empty_id;
    empty_id.setData(
        topo::plugin_tile_mime_type(),
        topo::plugin_tile_payload({QStringLiteral("a"), QString()}));
    REQUIRE(!topo::plugin_tile_from_mime(&empty_id).has_value());
}

TEST_CASE("canvas: a plugin tile dropped on the canvas asks to add it there")
{
    topo::TopologyView view;
    view.resize(800, 600);
    view.show();
    view.set_editing(true);
    QApplication::processEvents();

    int asked = 0;
    QString plugin;
    QString type;
    QPointF where_scene;
    int built_in = 0;
    QObject::connect(&view, &topo::TopologyView::plugin_fixture_requested,
                     [&](const QString& plugin_id, const QString& type_id,
                         const QPointF& point)
                     {
                         ++asked;
                         plugin = plugin_id;
                         type = type_id;
                         where_scene = point;
                     });
    QObject::connect(&view, &topo::TopologyView::add_requested,
                     [&](canvas_item, const QPointF&, bool) { ++built_in; });
    QMimeData data;
    data.setData(topo::plugin_tile_mime_type(),
                 topo::plugin_tile_payload({QStringLiteral("com.example.a"),
                                            QStringLiteral("recorded")}));
    const QPointF where(200.0, 150.0);
    QDragEnterEvent enter(where, Qt::CopyAction, &data, Qt::LeftButton,
                          Qt::NoModifier);
    QApplication::sendEvent(view.viewport(), &enter);
    REQUIRE(enter.isAccepted());
    QDropEvent drop(where, Qt::CopyAction, &data, Qt::LeftButton,
                    Qt::NoModifier);
    QApplication::sendEvent(view.viewport(), &drop);
    REQUIRE_EQ(asked, 1);
    REQUIRE_EQ(plugin, QStringLiteral("com.example.a"));
    REQUIRE_EQ(type, QStringLiteral("recorded"));
    REQUIRE_EQ(built_in, 0);
    REQUIRE(where_scene == view.mapToScene(where.toPoint()));

    // Not editing: the canvas takes no drops, and nothing is asked.
    view.set_editing(false);
    QDragEnterEvent refused(where, Qt::CopyAction, &data, Qt::LeftButton,
                            Qt::NoModifier);
    QApplication::sendEvent(view.viewport(), &refused);
    REQUIRE(!refused.isAccepted());
    QDropEvent refused_drop(where, Qt::CopyAction, &data, Qt::LeftButton,
                            Qt::NoModifier);
    QApplication::sendEvent(view.viewport(), &refused_drop);
    REQUIRE_EQ(asked, 1);
}

TEST_CASE("canvas: a plugin tile of a type that cannot be placed says so and "
          "adds nothing")
{
    clear_canvas_settings();
    vss::gui::FakeStudioBackend backend;
    topo::TopologyView view;
    view.resize(800, 600);
    view.show();
    view.set_editing(true);
    vss::gui::UndoService undo;
    vss::gui::CanvasController canvas(backend, undo, &view, nullptr, nullptr);
    QStringList said;
    QObject::connect(&canvas, &vss::gui::CanvasController::message,
                     [&said](const QString& text) { said << text; });

    QMimeData data;
    data.setData(topo::plugin_tile_mime_type(),
                 topo::plugin_tile_payload({QStringLiteral("com.example.gone"),
                                            QStringLiteral("recorded")}));
    const QPointF where(200.0, 150.0);
    QDragEnterEvent enter(where, Qt::CopyAction, &data, Qt::LeftButton,
                          Qt::NoModifier);
    QApplication::sendEvent(view.viewport(), &enter);
    QDropEvent drop(where, Qt::CopyAction, &data, Qt::LeftButton,
                    Qt::NoModifier);
    QApplication::sendEvent(view.viewport(), &drop);
    QApplication::processEvents();

    REQUIRE_EQ(said.size(), 1);
    REQUIRE(said.front().contains(QStringLiteral("com.example.gone")));
    REQUIRE(backend.ports().empty());
    REQUIRE(!undo.undo());
}

TEST_CASE("canvas: new nodes go where the tile was dropped")
{
    vss::gui::FakeStudioBackend backend;
    topo::TopologyView view;
    view.resize(1000, 700);
    view.show();
    view.set_editing(true);
    REQUIRE(backend.create_auto_port(QStringLiteral("first"), true));
    view.set_topology(backend.ports(), backend.links());

    const auto made = vss::gui::build_bundle(
        backend, vss::gui::default_request(canvas_item::pair, backend.ports()));
    REQUIRE(made.has_value());
    view.place_next_at(QPointF(400.0, 300.0));
    view.set_topology(backend.ports(), backend.links());
    const auto port = named(backend, made->created.first());
    REQUIRE(port.has_value());
    const QRectF rect = view.node_rect(port->id);
    REQUIRE(std::abs(rect.left() - 400.0) < 40.0);
    REQUIRE(std::abs(rect.top() - 300.0) < 80.0);
    REQUIRE(view.is_arranged());
}

TEST_CASE("canvas: the Add sheet for a Port offers a COM number")
{
    vss::gui::FakeStudioBackend backend;
    vss::gui::capabilities caps;
    caps.com_numbers = true;
    backend.set_capabilities(caps);
    REQUIRE(backend.create_driver_port(QStringLiteral("meter"), true, 5));

    topo::AddSheet port(canvas_item::port, backend.ports());
    port.show();
    // Hidden until the window says Windows can give a number.
    REQUIRE(port.com_number_row()->isHidden());
    port.set_com_numbers(vss::gui::com_number_uses(backend));
    REQUIRE(!port.com_number_row()->isHidden());
    REQUIRE_EQ(port.com_number_combo()->currentText(),
               QStringLiteral("Automatic"));
    REQUIRE_EQ(port.request().slots.at(0).com_number, 0U);
    REQUIRE(port.add_button()->isEnabled());
    REQUIRE(port.com_number_combo()->findText(QStringLiteral("COM5")) < 0);

    port.com_number_combo()->setEditText(QStringLiteral("COM9"));
    REQUIRE_EQ(port.request().slots.at(0).com_number, 9U);
    REQUIRE(port.add_button()->isEnabled());
    port.com_number_combo()->setEditText(QStringLiteral("COM5"));
    REQUIRE(!port.add_button()->isEnabled());
    REQUIRE(port.com_number_combo()->accessibleDescription().contains(
        QStringLiteral("COM5 is used by Studio port meter")));
    // COM1 and COM2 are free numbers like any other.
    port.com_number_combo()->setEditText(QStringLiteral("COM2"));
    REQUIRE(port.add_button()->isEnabled());
    REQUIRE_EQ(port.request().slots.at(0).com_number, 2U);
    REQUIRE(port.com_number_combo()->findText(QStringLiteral("COM1")) >= 0);

    // Other tiles have no such row.
    topo::AddSheet fixture(canvas_item::fixture, backend.ports());
    fixture.set_com_numbers(vss::gui::com_number_uses(backend));
    REQUIRE(fixture.com_number_row()->isHidden());
}

TEST_CASE("canvas: the Add sheet names its slots and refuses a clash")
{
    vss::gui::FakeStudioBackend backend;
    REQUIRE(backend.create_auto_port(QStringLiteral("port-1"), true));

    topo::AddSheet pair(canvas_item::pair, backend.ports());
    REQUIRE_EQ(pair.slot_rows(), 2);
    REQUIRE_EQ(pair.slot_row_label(0), QStringLiteral("End A"));
    pair.set_slot_kind(0, slot_kind::new_fixture);
    // A made-up name follows the kind.
    REQUIRE_EQ(pair.request().slots.at(0).name, QStringLiteral("fixture-1"));
    pair.set_slot_kind(1, slot_kind::new_fixture);
    pair.set_slot_name(0, QStringLiteral("rx-sim"));
    pair.set_slot_name(1, QStringLiteral("tx-sim"));
    const auto request = pair.request();
    REQUIRE(request.slots.at(0).kind == slot_kind::new_fixture);
    REQUIRE_EQ(request.slots.at(1).name, QStringLiteral("tx-sim"));
    REQUIRE(pair.add_button()->isEnabled());

    pair.set_slot_name(1, QStringLiteral("rx-sim"));
    REQUIRE(!pair.add_button()->isEnabled());
    pair.set_slot_name(1, QStringLiteral("port-1"));
    REQUIRE(!pair.add_button()->isEnabled());
    pair.set_slot_kind(1, slot_kind::existing, QStringLiteral("port-1"));
    REQUIRE(pair.add_button()->isEnabled());

    topo::AddSheet split(canvas_item::split, backend.ports());
    REQUIRE_EQ(split.slot_rows(), 3);
    split.set_count(4);
    REQUIRE_EQ(split.slot_rows(), 5);
    REQUIRE_EQ(split.slot_row_label(4), QStringLiteral("Target 4"));
}

TEST_CASE("canvas: the Add sheet offers a plugin's fixture type and names the "
          "port for it")
{
    vss::gui::FakeStudioBackend backend;
    topo::AddSheet split(canvas_item::split, backend.ports());
    // Without a type that can be placed, the entry is not there at all: never
    // a disabled entry that says something untrue.
    REQUIRE(!split.slot_kind_entries(0).contains(
        QStringLiteral("Meter device (plugin)")));
    split.set_plugin_fixture_choices({meter_choice()});
    REQUIRE(split.slot_kind_entries(0).contains(
        QStringLiteral("Meter device (plugin)")));

    // Choosing it names the port for the type and remembers whose it is.
    split.set_slot_kind(0, slot_kind::plugin_fixture);
    const auto slot = split.request().slots.at(0);
    REQUIRE(slot.kind == slot_kind::plugin_fixture);
    REQUIRE_EQ(slot.plugin_id, QStringLiteral("org.example.acme"));
    REQUIRE_EQ(slot.type_id, QStringLiteral("meter"));
    REQUIRE_EQ(slot.name, QStringLiteral("meter-1"));
    REQUIRE(split.add_button()->isEnabled());

    // A second row of the same type takes the next number, and a name that is
    // taken refuses the add, as for any other new port.
    split.set_count(2);
    split.set_slot_kind(1, slot_kind::plugin_fixture);
    REQUIRE_EQ(split.request().slots.at(1).name, QStringLiteral("meter-2"));
    split.set_slot_name(1, QStringLiteral("meter-1"));
    REQUIRE(!split.add_button()->isEnabled());
}

TEST_CASE("canvas: a plugin's tile opens the Add sheet of that fixture type")
{
    vss::gui::FakeStudioBackend backend;
    topo::AddSheet sheet(canvas_item::fixture, backend.ports());
    sheet.set_plugin_fixture_choices({meter_choice()});
    sheet.set_plugin_fixture_placed(meter_choice().plugin_id,
                                    meter_choice().type_id);
    // Named for the type, and saying which plugin provides it
    // (docs/gui-design/docs/screens/10-plugins.md, "Toolbox").
    REQUIRE_EQ(sheet.windowTitle(), QStringLiteral("Add Meter device"));
    REQUIRE_EQ(sheet.plugin_note_text(),
               QStringLiteral("Provided by the plugin Acme Meters (Unsigned, "
                              "by you only)."));
    // The row adds that type without the user choosing it.
    const auto slot = sheet.request().slots.at(0);
    REQUIRE(slot.kind == slot_kind::plugin_fixture);
    REQUIRE_EQ(slot.plugin_id, QStringLiteral("org.example.acme"));
    REQUIRE_EQ(slot.name, QStringLiteral("meter-1"));
    REQUIRE(sheet.add_button()->isEnabled());
}

TEST_CASE("canvas: port Settings change a fixture and say what they do")
{
    canvas_fixture fixture;
    vss::gui::PortSettingsDialog dialog(fixture.backend, {fixture.rx});
    REQUIRE(dialog.note_text().contains(QStringLiteral("fixture")));
    REQUIRE_EQ(dialog.apply_button()->text(),
               QStringLiteral("Apply and restart"));
    REQUIRE(dialog.fields_enabled());
    REQUIRE(!dialog.timeouts_enabled());
    REQUIRE(dialog.summary_text().startsWith(QStringLiteral("115200 8N1")));

    vss::serial_settings slow;
    slow.baud_rate = 9600;
    slow.data_bits = 7;
    slow.parity = vss::parity_mode::even;
    dialog.set_settings(slow);
    REQUIRE(dialog.summary_text().startsWith(QStringLiteral("9600 7E1")));

    // The top of the range is accepted, as a typed rate.
    vss::serial_settings top;
    top.baud_rate = 12'000'000;
    dialog.set_settings(top);
    REQUIRE(dialog.summary_text().startsWith(QStringLiteral("12000000 8N1")));
    dialog.set_settings(slow);
    dialog.show();
    dialog.apply();
    QElapsedTimer timer;
    timer.start();
    while (dialog.isVisible() && timer.elapsed() < 5000)
        QApplication::processEvents();
    REQUIRE(dialog.result() == QDialog::Accepted);
    REQUIRE(vss_test::require_value(fixture.backend.port(fixture.rx)).serial == slow);

    vss::gui::PortSettingsDialog virtual_port(fixture.backend, {fixture.lone});
    REQUIRE(virtual_port.note_text().contains(QStringLiteral("own speed")));
    REQUIRE_EQ(virtual_port.apply_button()->text(), QStringLiteral("Apply"));

    vss::gui::FakeStudioBackend limited;
    vss::gui::capabilities caps = limited.caps();
    caps.port_settings = false;
    limited.set_capabilities(caps);
    const auto fixture_id = limited.create_mock_port(
        QStringLiteral("m"), {}, QStringLiteral("scripted"));
    vss::gui::PortSettingsDialog degraded(limited, {*fixture_id});
    REQUIRE(!degraded.apply_button()->isEnabled());
}

TEST_CASE("canvas: an RFC 2217 server is told apart from an RFC 2217 client")
{
    vss::gui::port_view client;
    client.kind = vss::endpoint_kind::rfc2217;
    REQUIRE(vss::gui::settings_kind_of(client) ==
            vss::gui::settings_kind::remote);

    // Only a listener has a count of connected clients, even when it is zero.
    vss::gui::port_view server = client;
    server.clients = std::size_t{0};
    REQUIRE(vss::gui::settings_kind_of(server) ==
            vss::gui::settings_kind::server);

    // Both restart when the settings are applied; the server keeps its
    // address, which the engine test covers.
    REQUIRE(vss::gui::settings_restart(vss::gui::settings_kind::server));
    REQUIRE(vss::gui::settings_restart(vss::gui::settings_kind::remote));
}

TEST_CASE("canvas: port Settings can give the same settings to every port "
          "linked to this one")
{
    canvas_fixture fixture;
    {
        vss::gui::PortSettingsDialog dialog(fixture.backend, {fixture.rx});
        // rx and tx are linked and agree, so the set stays one line.
        REQUIRE(dialog.whole_set_check() != nullptr);
        REQUIRE(dialog.whole_set_check()->isChecked());
        vss::serial_settings slow;
        slow.baud_rate = 9600;
        dialog.set_settings(slow);
        dialog.show();
        dialog.apply();
        QElapsedTimer timer;
        timer.start();
        while (dialog.isVisible() && timer.elapsed() < 5000)
            QApplication::processEvents();
        REQUIRE(dialog.result() == QDialog::Accepted);
        // The undo step knows both ports.
        REQUIRE_EQ(dialog.before().size(), 2);
    }
    REQUIRE_EQ(vss_test::require_value(fixture.backend.port(fixture.rx))
                   .serial.baud_rate,
               9600u);
    REQUIRE_EQ(vss_test::require_value(fixture.backend.port(fixture.tx))
                   .serial.baud_rate,
               9600u);

    // When the set differs now, nothing is changed that was not asked for.
    vss::serial_settings fast;
    fast.baud_rate = 57600;
    REQUIRE(fixture.backend.set_port_settings(fixture.tx, fast).has_value());
    vss::gui::PortSettingsDialog differs(fixture.backend, {fixture.rx});
    REQUIRE(differs.whole_set_check() != nullptr);
    REQUIRE(!differs.whole_set_check()->isChecked());

    // A port with nothing linked has no such choice.
    vss::gui::PortSettingsDialog lone(fixture.backend, {fixture.lone});
    REQUIRE(lone.whole_set_check() == nullptr);
}

TEST_CASE("canvas: a port's menu offers the network and a bus, and a line to a "
          "bus member offers the bus")
{
    canvas_fixture fixture;
    vss::gui::capabilities caps = fixture.backend.caps();
    caps.shared_bus = true;
    caps.network_server = true;
    fixture.backend.set_capabilities(caps);
    const auto bus_a = *fixture.backend.create_mock_port(
        QStringLiteral("bus-a"), {}, QStringLiteral("scripted"));
    const auto bus_b = *fixture.backend.create_mock_port(
        QStringLiteral("bus-b"), {}, QStringLiteral("scripted"));
    const auto bus = fixture.backend.bus({bus_a, bus_b}, {});
    REQUIRE(bus.has_value());

    topo::TopologyView view;
    view.resize(1000, 700);
    view.show();
    view.set_capabilities(caps);
    view.set_editing(true);
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    QApplication::processEvents();

    const QStringList labels = view.node_menu_labels(fixture.lone);
    REQUIRE(labels.contains(QStringLiteral("Share over the network...")));
    REQUIRE(labels.contains(QStringLiteral("Connect to a server...")));
    REQUIRE(labels.contains(QStringLiteral("Make a bus with...")));

    vss::endpoint_id network_port = 0;
    bool network_server = false;
    vss::endpoint_id bus_port = 0;
    vss::link_id bus_link = 0;
    QObject::connect(&view, &topo::TopologyView::network_requested,
                     [&](vss::endpoint_id port, bool server)
                     {
                         network_port = port;
                         network_server = server;
                     });
    QObject::connect(&view, &topo::TopologyView::bus_extend_requested,
                     [&](vss::endpoint_id port, vss::link_id link)
                     {
                         bus_port = port;
                         bus_link = link;
                     });

    // A line drawn from one port's handle to another port.
    const auto draw = [&view](vss::endpoint_id from, vss::endpoint_id to)
    {
        const QRectF rect = view.node_rect(from);
        const QPoint handle =
            view.mapFromScene(QPointF(rect.right(), rect.center().y()));
        const QPoint target = view.mapFromScene(view.node_rect(to).center());
        mouse(view.viewport(), QEvent::MouseButtonPress, handle,
              Qt::LeftButton, Qt::LeftButton);
        mouse(view.viewport(), QEvent::MouseMove, target, Qt::NoButton,
              Qt::LeftButton);
        mouse(view.viewport(), QEvent::MouseButtonRelease, target,
              Qt::LeftButton, Qt::NoButton);
        QApplication::processEvents();
    };
    // A line from the lone port to a member of the bus.
    draw(fixture.lone, bus_a);
    QMenu* chooser = view.findChild<QMenu*>();
    REQUIRE(chooser != nullptr);
    QAction* extend = nullptr;
    QAction* make = nullptr;
    for (QAction* action : chooser->actions())
    {
        if (action->text() ==
            QStringLiteral("Add port-1 to the bus with bus-a"))
            extend = action;
        if (action->text().startsWith(QStringLiteral("Shared bus for")))
            make = action;
    }
    REQUIRE(extend != nullptr);
    REQUIRE(make == nullptr);
    extend->trigger();
    chooser->close();
    QApplication::processEvents();
    REQUIRE_EQ(bus_port, fixture.lone);
    REQUIRE_EQ(bus_link, *bus);

    // Between two ports that are on no bus, the chooser offers to make one.
    draw(fixture.lone, fixture.rx);
    chooser = view.findChild<QMenu*>();
    REQUIRE(chooser != nullptr);
    bool offered = false;
    for (QAction* action : chooser->actions())
        offered = offered ||
                  action->text().startsWith(QStringLiteral("Shared bus for"));
    REQUIRE(offered);
    chooser->close();
    REQUIRE_EQ(network_port, vss::endpoint_id{0});
    REQUIRE(!network_server);
}

TEST_CASE("canvas: an echoing fixture put on a bus with equipment is said")
{
    clear_canvas_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::capabilities caps = backend.caps();
    caps.shared_bus = true;
    caps.fixture_echo = true;
    backend.set_capabilities(caps);
    const auto a = *backend.create_mock_port(QStringLiteral("a"), {},
                                             QStringLiteral("scripted"));
    const auto echo = *backend.create_mock_port(QStringLiteral("echo"), {},
                                                QStringLiteral("scripted"));
    const auto server = *backend.attach_serial(
        QStringLiteral("server"), QStringLiteral("rfc2217://192.0.2.1:4001"),
        {}, false);
    const auto bus = backend.bus({a, server}, {});
    REQUIRE(bus.has_value());
    REQUIRE(backend.set_echo(echo, true).has_value());

    vss::gui::UndoService undo;
    vss::gui::CanvasController canvas(backend, undo, nullptr, nullptr, nullptr);
    QString said;
    QObject::connect(&canvas, &vss::gui::CanvasController::message,
                     [&said](const QString& text) { said = text; });
    REQUIRE(canvas.extend_bus(echo, *bus));
    REQUIRE(said.contains(QStringLiteral("echo echoes.")));
}

TEST_CASE("canvas: a bus is extended in place and the step is undone")
{
    clear_canvas_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::capabilities caps = backend.caps();
    caps.shared_bus = true;
    backend.set_capabilities(caps);
    const auto a = *backend.create_mock_port(QStringLiteral("a"), {},
                                             QStringLiteral("scripted"));
    const auto b = *backend.create_mock_port(QStringLiteral("b"), {},
                                             QStringLiteral("scripted"));
    const auto c = *backend.create_mock_port(QStringLiteral("c"), {},
                                             QStringLiteral("scripted"));
    const auto bus = backend.bus({a, b}, {});
    REQUIRE(bus.has_value());

    vss::gui::UndoService undo;
    vss::gui::CanvasController canvas(backend, undo, nullptr, nullptr, nullptr);
    REQUIRE(canvas.extend_bus(c, *bus));
    REQUIRE_EQ(backend.links().size(), std::size_t{1});
    REQUIRE_EQ(backend.links().front().sources.size(), 3);
    REQUIRE_EQ(backend.links().front().id, *bus);

    // A port can be on one bus only, and nothing changes when it is refused.
    REQUIRE(!canvas.extend_bus(c, *bus));
    REQUIRE_EQ(backend.links().front().sources.size(), 3);

    REQUIRE(undo.undo());
    REQUIRE_EQ(backend.links().front().sources.size(), 2);
    REQUIRE(undo.redo());
    REQUIRE_EQ(backend.links().front().sources.size(), 3);
}

TEST_CASE("canvas: a port is taken off a bus in place and the step is undone")
{
    clear_canvas_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::capabilities caps = backend.caps();
    caps.shared_bus = true;
    backend.set_capabilities(caps);
    const auto a = *backend.create_mock_port(QStringLiteral("a"), {},
                                             QStringLiteral("scripted"));
    const auto b = *backend.create_mock_port(QStringLiteral("b"), {},
                                             QStringLiteral("scripted"));
    const auto c = *backend.create_mock_port(QStringLiteral("c"), {},
                                             QStringLiteral("scripted"));
    const auto bus = backend.bus({a, b, c}, {});
    REQUIRE(bus.has_value());

    vss::gui::UndoService undo;
    vss::gui::CanvasController canvas(backend, undo, nullptr, nullptr, nullptr);
    REQUIRE(canvas.remove_bus_member(c, *bus));
    // The bus is the same link, with the two ports that stayed on it.
    REQUIRE_EQ(backend.links().size(), std::size_t{1});
    REQUIRE_EQ(backend.links().front().id, *bus);
    REQUIRE_EQ(backend.links().front().sources.size(), 2);
    REQUIRE(!backend.links().front().sources.contains(c));
    // Taking a port off never takes the port away.
    REQUIRE(backend.port(c).has_value());
    REQUIRE_EQ(backend.ports().size(), std::size_t{3});

    // A bus of two members is not reduced, and the reason comes from the
    // backend, which is where that rule lives.
    REQUIRE(!canvas.remove_bus_member(a, *bus));
    REQUIRE_EQ(backend.links().front().sources.size(), 2);
    REQUIRE(backend.links().front().sources.contains(a));

    // Undo puts the port back on the bus; redo takes it off again.
    REQUIRE(undo.undo());
    REQUIRE_EQ(backend.links().front().sources.size(), 3);
    REQUIRE(backend.links().front().sources.contains(c));
    REQUIRE(undo.redo());
    REQUIRE_EQ(backend.links().front().sources.size(), 2);
    REQUIRE(!backend.links().front().sources.contains(c));
    REQUIRE(backend.port(c).has_value());
}

TEST_CASE("canvas: the bus menu and a member's menu offer to take a port off")
{
    clear_canvas_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::capabilities caps = backend.caps();
    caps.shared_bus = true;
    backend.set_capabilities(caps);
    const auto a = *backend.create_mock_port(QStringLiteral("a"), {},
                                             QStringLiteral("scripted"));
    const auto b = *backend.create_mock_port(QStringLiteral("b"), {},
                                             QStringLiteral("scripted"));
    const auto c = *backend.create_mock_port(QStringLiteral("c"), {},
                                             QStringLiteral("scripted"));
    const auto d = *backend.create_mock_port(QStringLiteral("d"), {},
                                             QStringLiteral("scripted"));
    const auto e = *backend.create_mock_port(QStringLiteral("e"), {},
                                             QStringLiteral("scripted"));
    const auto three = backend.bus({a, b, c}, {});
    const auto two = backend.bus({d, e}, {});
    REQUIRE(three.has_value());
    REQUIRE(two.has_value());

    topo::TopologyView view;
    view.resize(1000, 700);
    view.show();
    view.set_capabilities(caps);
    view.set_editing(true);
    view.set_topology(backend.ports(), backend.links());
    QApplication::processEvents();

    // Every member of a bus of three is on the menu of the bus itself.
    const QStringList bus_labels = view.link_menu_labels(*three);
    REQUIRE(bus_labels.contains(QStringLiteral("Take a off the bus")));
    REQUIRE(bus_labels.contains(QStringLiteral("Take b off the bus")));
    REQUIRE(bus_labels.contains(QStringLiteral("Take c off the bus")));
    // A member's own menu says the same about itself.
    REQUIRE(view.node_menu_labels(b)
                .contains(QStringLiteral("Take b off the bus")));

    // A bus of two has no member to spare, so neither menu offers it.
    for (const QString& label : view.link_menu_labels(*two))
        REQUIRE(!label.contains(QStringLiteral("off the bus")));
    for (const QString& label : view.node_menu_labels(d))
        REQUIRE(!label.contains(QStringLiteral("off the bus")));

    // The menu of a member asks for that port and the bus it is on.
    vss::endpoint_id taken = 0;
    vss::link_id off = 0;
    QObject::connect(&view, &topo::TopologyView::bus_remove_requested,
                     [&](vss::endpoint_id port, vss::link_id bus)
                     {
                         taken = port;
                         off = bus;
                     });
    const QPoint at = view.mapFromScene(view.node_rect(a).center());
    QContextMenuEvent context(QContextMenuEvent::Mouse, at,
                              view.viewport()->mapToGlobal(at));
    QApplication::sendEvent(view.viewport(), &context);
    QApplication::processEvents();
    QMenu* menu = view.findChild<QMenu*>();
    REQUIRE(menu != nullptr);
    for (QAction* action : menu->actions())
    {
        if (action->text() == QStringLiteral("Take a off the bus"))
            action->trigger();
    }
    menu->close();
    QApplication::processEvents();
    REQUIRE_EQ(taken, a);
    REQUIRE_EQ(off, *three);
}

TEST_CASE("canvas: the bus menu and a free port's menu name a member to add")
{
    clear_canvas_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::capabilities caps = backend.caps();
    caps.shared_bus = true;
    backend.set_capabilities(caps);
    const auto a = *backend.create_mock_port(QStringLiteral("a"), {},
                                             QStringLiteral("scripted"));
    const auto b = *backend.create_mock_port(QStringLiteral("b"), {},
                                             QStringLiteral("scripted"));
    const auto c = *backend.create_mock_port(QStringLiteral("c"), {},
                                             QStringLiteral("scripted"));
    const auto d = *backend.create_mock_port(QStringLiteral("d"), {},
                                             QStringLiteral("scripted"));
    const auto e = *backend.create_mock_port(QStringLiteral("e"), {},
                                             QStringLiteral("scripted"));
    const auto spare_one = *backend.create_mock_port(
        QStringLiteral("spare-1"), {}, QStringLiteral("scripted"));
    const auto spare_two = *backend.create_mock_port(
        QStringLiteral("spare-2"), {}, QStringLiteral("scripted"));
    const auto three = backend.bus({a, b, c}, {});
    const auto two = backend.bus({d, e}, {});
    REQUIRE(three.has_value());
    REQUIRE(two.has_value());

    topo::TopologyView view;
    view.resize(1000, 700);
    view.show();
    view.set_capabilities(caps);
    view.set_editing(true);
    view.set_topology(backend.ports(), backend.links());
    QApplication::processEvents();

    // The menu of a bus names every port that is on no bus.  Its own members
    // are not candidates, because a port can be on one bus only, and the
    // taking-off rows stay beside these.
    const QStringList bus_labels = view.link_menu_labels(*three);
    REQUIRE(bus_labels.contains(QStringLiteral("Add spare-1 to the bus")));
    REQUIRE(bus_labels.contains(QStringLiteral("Add spare-2 to the bus")));
    REQUIRE(!bus_labels.contains(QStringLiteral("Add a to the bus")));
    REQUIRE(!bus_labels.contains(QStringLiteral("Add d to the bus")));
    REQUIRE(bus_labels.contains(QStringLiteral("Take a off the bus")));
    // A bus of two still has nothing to take off, and it does not offer its own
    // members as something to add.
    const QStringList small_labels = view.link_menu_labels(*two);
    REQUIRE(small_labels.contains(QStringLiteral("Add spare-1 to the bus")));
    REQUIRE(!small_labels.contains(QStringLiteral("Take d off the bus")));
    REQUIRE(!small_labels.contains(QStringLiteral("Add d to the bus")));
    REQUIRE(!small_labels.contains(QStringLiteral("Add e to the bus")));

    // A port on no bus is asked which bus to join.  With two buses the choice
    // is a submenu, and each row names its bus by a member that stays on it.
    const QStringList port_labels = view.node_menu_labels(spare_one);
    REQUIRE(port_labels.contains(QStringLiteral("Add to a bus")));
    // The other port on no bus is asked the same, because every one of them is
    // a candidate on the menu of every bus.
    REQUIRE(view.node_menu_labels(spare_two).contains(
        QStringLiteral("Add to a bus")));
    // A port that is already on a bus is not asked, whatever buses there are.
    for (const QString& label : view.node_menu_labels(b))
        REQUIRE(!label.startsWith(QStringLiteral("Add to")));

    vss::endpoint_id joining = 0;
    vss::link_id into = 0;
    QObject::connect(&view, &topo::TopologyView::bus_extend_requested,
                     [&](vss::endpoint_id port, vss::link_id bus)
                     {
                         joining = port;
                         into = bus;
                     });
    const QPoint at = view.mapFromScene(view.node_rect(spare_one).center());
    QContextMenuEvent context(QContextMenuEvent::Mouse, at,
                              view.viewport()->mapToGlobal(at));
    QApplication::sendEvent(view.viewport(), &context);
    QApplication::processEvents();
    QMenu* menu = view.findChild<QMenu*>();
    REQUIRE(menu != nullptr);
    QMenu* buses = nullptr;
    for (QAction* action : menu->actions())
    {
        if (action->text() == QStringLiteral("Add to a bus"))
            buses = action->menu();
    }
    REQUIRE(buses != nullptr);
    const QStringList choices = action_texts(buses);
    REQUIRE(choices.contains(QStringLiteral("Add to the bus with a")));
    REQUIRE(choices.contains(QStringLiteral("Add to the bus with d")));
    for (QAction* action : buses->actions())
    {
        if (action->text() == QStringLiteral("Add to the bus with a"))
            action->trigger();
    }
    menu->close();
    QApplication::processEvents();
    REQUIRE_EQ(joining, spare_one);
    REQUIRE_EQ(into, *three);
}

TEST_CASE("canvas: a port joins the only bus from its own menu, and undo takes "
          "it off again")
{
    clear_canvas_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::capabilities caps = backend.caps();
    caps.shared_bus = true;
    backend.set_capabilities(caps);
    const auto a = *backend.create_mock_port(QStringLiteral("a"), {},
                                             QStringLiteral("scripted"));
    const auto b = *backend.create_mock_port(QStringLiteral("b"), {},
                                             QStringLiteral("scripted"));
    const auto spare = *backend.create_mock_port(QStringLiteral("spare"), {},
                                                 QStringLiteral("scripted"));
    const auto bus = backend.bus({a, b}, {});
    REQUIRE(bus.has_value());

    topo::TopologyView view;
    view.resize(1000, 700);
    view.show();
    view.set_capabilities(caps);
    view.set_editing(true);
    view.set_topology(backend.ports(), backend.links());
    QApplication::processEvents();

    // With one bus there is nothing to choose between, so the row stands on its
    // own and there is no submenu.
    const QStringList labels = view.node_menu_labels(spare);
    REQUIRE(labels.contains(QStringLiteral("Add to the bus with a")));
    REQUIRE(!labels.contains(QStringLiteral("Add to a bus")));

    // The row goes through the canvas controller, which stays the one thing
    // that edits a bus: the link keeps its id, the members grow by one, and
    // undo takes the new member off again.
    vss::gui::UndoService undo;
    vss::gui::CanvasController canvas(backend, undo, &view, nullptr, nullptr);
    const QPoint at = view.mapFromScene(view.node_rect(spare).center());
    QContextMenuEvent context(QContextMenuEvent::Mouse, at,
                              view.viewport()->mapToGlobal(at));
    QApplication::sendEvent(view.viewport(), &context);
    QApplication::processEvents();
    QMenu* menu = view.findChild<QMenu*>();
    REQUIRE(menu != nullptr);
    QAction* join = nullptr;
    for (QAction* action : menu->actions())
    {
        if (action->text() == QStringLiteral("Add to the bus with a"))
            join = action;
    }
    REQUIRE(join != nullptr);
    join->trigger();
    menu->close();
    QApplication::processEvents();
    REQUIRE_EQ(backend.links().size(), std::size_t{1});
    REQUIRE_EQ(backend.links().front().id, *bus);
    REQUIRE_EQ(backend.links().front().sources.size(), 3);
    REQUIRE(backend.links().front().sources.contains(spare));
    REQUIRE(undo.undo());
    REQUIRE_EQ(backend.links().front().sources.size(), 2);
    REQUIRE(!backend.links().front().sources.contains(spare));
    REQUIRE(undo.redo());
    REQUIRE_EQ(backend.links().front().sources.size(), 3);
    // Joining a bus never takes the port itself away.
    REQUIRE(backend.port(spare).has_value());
}

TEST_CASE("canvas: a bus that is full still names what it cannot take")
{
    clear_canvas_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::capabilities caps = backend.caps();
    caps.shared_bus = true;
    backend.set_capabilities(caps);
    std::vector<vss::endpoint_id> members;
    for (std::size_t index = 1; index <= vss::max_bus_members; ++index)
    {
        const auto member = backend.create_mock_port(
            QStringLiteral("m%1").arg(static_cast<qlonglong>(index)), {},
            QStringLiteral("scripted"));
        REQUIRE(member.has_value());
        members.push_back(*member);
    }
    const auto spare = *backend.create_mock_port(QStringLiteral("spare"), {},
                                                 QStringLiteral("scripted"));
    const auto bus = backend.bus(members, {});
    REQUIRE(bus.has_value());

    topo::TopologyView view;
    view.resize(1000, 700);
    view.show();
    view.set_capabilities(caps);
    view.set_editing(true);
    view.set_topology(backend.ports(), backend.links());
    QApplication::processEvents();

    // The rows are there, because the reason a port cannot join is the count of
    // members, not a shortage of candidates: each row is disabled with that
    // count as its reason, which is why the menu says it instead of showing
    // nothing at all.
    REQUIRE(view.link_menu_labels(*bus).contains(
        QStringLiteral("Add spare to the bus")));
    const QStringList labels = view.node_menu_labels(spare);
    REQUIRE(labels.contains(QStringLiteral("Add to the bus with m1")));

    // The count itself stays the backend's rule: asking for one more member is
    // refused, the bus is left as it was, and nothing is recorded to undo.
    vss::gui::UndoService undo;
    vss::gui::CanvasController canvas(backend, undo, nullptr, nullptr, nullptr);
    REQUIRE(!canvas.extend_bus(spare, *bus));
    REQUIRE_EQ(backend.links().front().sources.size(),
               static_cast<qsizetype>(vss::max_bus_members));
    REQUIRE(!undo.can_undo());
}

TEST_CASE("canvas: link Settings keep the jitter within the delay")
{
    canvas_fixture fixture;
    const auto link = fixture.backend.links().front();
    vss::gui::LinkSettingsDialog dialog(
        link, QStringLiteral("rx-sim and tx-sim"), false);
    REQUIRE(dialog.modem_lines_shown());
    REQUIRE(!dialog.policy_shown());
    dialog.set_delay(10);
    dialog.set_jitter(20);
    REQUIRE(!dialog.apply_button()->isEnabled());
    dialog.set_jitter(5);
    REQUIRE(dialog.apply_button()->isEnabled());
    REQUIRE_EQ(dialog.options().delay_ms, 10u);
}

TEST_CASE("canvas: a pair of two fixtures is built from the canvas and undone")
{
    clear_canvas_settings();
    vss::gui::FakeStudioBackend backend;
    {
        vss::gui::capabilities caps = backend.caps();
        caps.port_settings = true;
        caps.undo = true;
        backend.set_capabilities(caps);
    }
    vss::gui::ShellWindow window(backend);
    window.resize(1280, 800);
    window.show();
    QApplication::processEvents();

    QAction* advanced =
        window.findChild<QAction*>(QStringLiteral("view.advanced"));
    REQUIRE(advanced != nullptr);
    if (!advanced->isChecked())
        advanced->trigger();
    QApplication::processEvents();

    // An empty Advanced setup is the empty canvas with its toolbox.
    auto* view = window.findChild<topo::TopologyView*>();
    auto* toolbox = window.findChild<topo::Toolbox*>();
    auto* canvas = window.findChild<vss::gui::CanvasController*>();
    REQUIRE(view != nullptr);
    REQUIRE(toolbox != nullptr);
    REQUIRE(canvas != nullptr);
    REQUIRE(view->is_editing());
    REQUIRE(view->isVisible());
    REQUIRE(toolbox->isVisible());

    canvas->set_sheet(
        [](canvas_item item,
           const vss::gui::CanvasController::attempt_function& attempt)
        {
            vss::gui::bundle_request request;
            request.item = item;
            request.slots = {
                {slot_kind::new_fixture, QStringLiteral("rx-sim")},
                {slot_kind::new_fixture, QStringLiteral("tx-sim")}};
            return attempt(request).isEmpty();
        });
    Q_EMIT toolbox->add_requested(canvas_item::pair);
    QApplication::processEvents();
    REQUIRE_EQ(backend.ports().size(), std::size_t{2});
    REQUIRE_EQ(backend.links().size(), std::size_t{1});
    REQUIRE_EQ(view->node_count(), 2);
    REQUIRE_EQ(view->link_count(), 1);
    REQUIRE_EQ(view->selected_ports().size(), 2);
    REQUIRE(vss_test::require_value(named(backend, QStringLiteral("rx-sim"))).kind ==
            vss::endpoint_kind::mock);

    QAction* undo = window.findChild<QAction*>(QStringLiteral("edit.undo"));
    QAction* redo = window.findChild<QAction*>(QStringLiteral("edit.redo"));
    REQUIRE(undo != nullptr);
    REQUIRE(redo != nullptr);
    REQUIRE(undo->isEnabled());
    undo->trigger();
    QApplication::processEvents();
    REQUIRE(backend.ports().empty());
    REQUIRE(redo->isEnabled());
    redo->trigger();
    QApplication::processEvents();
    REQUIRE_EQ(backend.ports().size(), std::size_t{2});
    REQUIRE_EQ(backend.links().size(), std::size_t{1});
    REQUIRE_EQ(view->node_count(), 2);

    // Settings from the canvas, recorded for undo.
    const auto rx = named(backend, QStringLiteral("rx-sim"));
    REQUIRE(rx);
    vss::serial_settings slow;
    slow.baud_rate = 9600;
    REQUIRE(backend.set_port_settings(rx->id, slow));
    canvas->record_settings({{QStringLiteral("rx-sim"), rx->serial}}, slow);
    undo->trigger();
    QApplication::processEvents();
    REQUIRE_EQ(vss_test::require_value(named(backend, QStringLiteral("rx-sim")))
                   .serial.baud_rate,
               115200u);

    // Duplicate, then delete everything and bring it back.
    const auto ids = view->selected_ports();
    canvas->set_confirm([](const QString&, const QString&) { return true; });
    REQUIRE(canvas->duplicate({rx->id}));
    REQUIRE(named(backend, QStringLiteral("rx-sim-copy")).has_value());
    QVector<vss::endpoint_id> all;
    for (const auto& port : backend.ports())
        all.append(port.id);
    REQUIRE(canvas->remove(all, {}));
    REQUIRE(backend.ports().empty());
    undo->trigger();
    QApplication::processEvents();
    REQUIRE_EQ(backend.ports().size(), std::size_t{3});
    REQUIRE_EQ(backend.links().size(), std::size_t{1});
    static_cast<void>(ids);

    // Closing would ask about the unsaved changes; the window just goes.
    clear_canvas_settings();
}

TEST_CASE("canvas: a failed Add keeps its sheet open with the reason")
{
    // The bug: Add that failed closed the sheet and opened a new one with the
    // default names and a small caption, again and again, so it looked like
    // Add did nothing.  The sheet now stays, says why and keeps what was typed.
    clear_canvas_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::ShellWindow window(backend);
    window.resize(1280, 800);
    window.show();
    QApplication::processEvents();
    QAction* advanced =
        window.findChild<QAction*>(QStringLiteral("view.advanced"));
    REQUIRE(advanced != nullptr);
    if (!advanced->isChecked())
        advanced->trigger();
    QApplication::processEvents();
    auto* toolbox = window.findChild<topo::Toolbox*>();
    REQUIRE(toolbox != nullptr);

    struct drive
    {
        int sheets = 0;
        int step = 0;
        bool open_after_failure = false;
        bool sheet_same = false;
        QString error;
        QString typed_after_failure;
        std::size_t ports_after_failure = 99;
    } seen;
    QWidget* first_sheet = nullptr;

    QTimer driver;
    driver.setInterval(5);
    QObject::connect(
        &driver, &QTimer::timeout,
        [&]
        {
            auto* sheet = qobject_cast<topo::AddSheet*>(
                QApplication::activeModalWidget());
            if (sheet == nullptr)
                return;
            if (first_sheet == nullptr)
            {
                first_sheet = sheet;
                ++seen.sheets;
            }
            if (seen.step == 0)
            {
                sheet->set_slot_name(0, QStringLiteral("my-port"));
                backend.fail_next(vss::make_error_code(vss::errc::unsupported));
                sheet->add_button()->click();
                seen.open_after_failure = sheet->isVisible();
                seen.sheet_same = sheet == first_sheet;
                seen.error = sheet->error_text();
                seen.typed_after_failure = sheet->request().slots.at(0).name;
                seen.ports_after_failure = backend.ports().size();
                seen.step = 1;
            }
            else if (seen.step == 1)
            {
                // Same sheet, same text, second try with the backend well.
                seen.step = 2;
                sheet->add_button()->click();
            }
        });
    driver.start();
    // A hung sheet must not hang the suite.
    QTimer::singleShot(5000,
                       [&]
                       {
                           if (auto* modal = qobject_cast<QDialog*>(
                                   QApplication::activeModalWidget()))
                               modal->reject();
                       });

    Q_EMIT toolbox->add_requested(canvas_item::port);
    driver.stop();

    REQUIRE_EQ(seen.sheets, 1);
    REQUIRE(seen.open_after_failure);
    REQUIRE(seen.sheet_same);
    REQUIRE(seen.error.startsWith(QStringLiteral("Nothing was added")));
    REQUIRE_EQ(seen.typed_after_failure, QStringLiteral("my-port"));
    REQUIRE_EQ(seen.ports_after_failure, std::size_t{0});
    // The retry made exactly one port, with the typed name.
    REQUIRE_EQ(seen.step, 2);
    REQUIRE_EQ(backend.ports().size(), std::size_t{1});
    REQUIRE(named(backend, QStringLiteral("my-port")).has_value());
    clear_canvas_settings();
}

TEST_CASE("canvas: a refused driver port offers the set-up from the sheet")
{
    // The reported bug: a COM port dragged onto the Advanced canvas and Added
    // said only "permission denied".
    clear_canvas_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::setup_facts facts;
    facts.platform = QStringLiteral("windows");
    facts.driver.problem = vss::gui::driver_problem::helper_incompatible;
    backend.set_facts(facts);
    vss::gui::ShellWindow window(backend);
    window.resize(1280, 800);
    window.show();
    QApplication::processEvents();
    QAction* advanced =
        window.findChild<QAction*>(QStringLiteral("view.advanced"));
    REQUIRE(advanced != nullptr);
    if (!advanced->isChecked())
        advanced->trigger();
    QApplication::processEvents();
    auto* toolbox = window.findChild<topo::Toolbox*>();
    REQUIRE(toolbox != nullptr);

    struct drive
    {
        int step = 0;
        QString error;
        bool offered = false;
        bool set_up_opened = false;
    } seen;

    QTimer driver;
    driver.setInterval(5);
    QObject::connect(
        &driver, &QTimer::timeout,
        [&]
        {
            QWidget* modal = QApplication::activeModalWidget();
            if (auto* setup =
                    qobject_cast<vss::gui::support::DriverSetupDialog*>(modal))
            {
                seen.set_up_opened = true;
                setup->reject();
                return;
            }
            auto* sheet = qobject_cast<topo::AddSheet*>(modal);
            if (sheet == nullptr || seen.step != 0)
                return;
            seen.step = 1;
            backend.fail_next(
                vss::make_error_code(vss::errc::permission_denied));
            sheet->add_button()->click();
            seen.error = sheet->error_text();
            const auto buttons = sheet->findChildren<QPushButton*>();
            for (QPushButton* button : buttons)
            {
                if (button->text() ==
                        QStringLiteral("Set up Virtual Serial Studio") &&
                    button->isVisibleTo(sheet))
                {
                    seen.offered = true;
                    button->click();
                    return;
                }
            }
            sheet->reject();
        });
    driver.start();
    QTimer::singleShot(5000,
                       [&]
                       {
                           if (auto* modal = qobject_cast<QDialog*>(
                                   QApplication::activeModalWidget()))
                               modal->reject();
                       });

    Q_EMIT toolbox->add_requested(canvas_item::port);
    // The set-up dialog opens once the sheet has gone.
    QElapsedTimer wait;
    wait.start();
    while (!seen.set_up_opened && seen.offered && wait.elapsed() < 2000)
        QApplication::processEvents();
    driver.stop();

    REQUIRE_EQ(seen.error,
               vss::gui::driver_problem_body(
                   vss::gui::driver_problem::helper_incompatible));
    REQUIRE(!seen.error.contains(QStringLiteral("permission denied")));
    REQUIRE(seen.offered);
    REQUIRE(seen.set_up_opened);
    REQUIRE(backend.ports().empty());
    clear_canvas_settings();
}

TEST_CASE("canvas: Add that fails twice then is cancelled makes nothing")
{
    clear_canvas_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::UndoService undo;
    vss::gui::CanvasController canvas(backend, undo, nullptr, nullptr, nullptr);

    int attempts = 0;
    canvas.set_sheet(
        [&](canvas_item item,
            const vss::gui::CanvasController::attempt_function& attempt)
        {
            vss::gui::bundle_request request;
            request.item = item;
            request.slots = {{slot_kind::new_port, QStringLiteral("a")}};
            for (int tries = 0; tries < 2; ++tries)
            {
                backend.fail_next(vss::make_error_code(vss::errc::unsupported));
                ++attempts;
                if (attempt(request).isEmpty())
                    return true;
            }
            return false; // the user cancels
        });
    REQUIRE(!canvas.add_item(canvas_item::port));
    REQUIRE_EQ(attempts, 2);
    REQUIRE(backend.ports().empty());
    REQUIRE(!undo.can_undo());
}

TEST_CASE("canvas: wiring from the canvas links two ports and undoes it")
{
    clear_canvas_settings();
    canvas_fixture fixture;
    vss::gui::UndoService undo;
    topo::TopologyView view;
    view.set_editing(true);
    view.set_topology(fixture.backend.ports(), fixture.backend.links());
    vss::gui::CanvasController canvas(fixture.backend, undo, &view, nullptr,
                                      nullptr);
    REQUIRE(canvas.wire(fixture.lone, fixture.tx, wire_kind::one_way));
    REQUIRE_EQ(fixture.backend.links().size(), std::size_t{2});
    REQUIRE(undo.undo());
    REQUIRE_EQ(fixture.backend.links().size(), std::size_t{1});
    REQUIRE(undo.redo());
    REQUIRE_EQ(fixture.backend.links().size(), std::size_t{2});

    // A wire to empty canvas makes a new fixture and links it.
    REQUIRE(canvas.wire_new(fixture.lone, slot_kind::new_fixture,
                            wire_kind::two_way));
    REQUIRE(named(fixture.backend, QStringLiteral("fixture-1")).has_value());

    // Link selected: three fresh fixtures joined into the first.
    QVector<vss::endpoint_id> fresh;
    for (const QString& name :
         {QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")})
        fresh.append(*fixture.backend.create_mock_port(
            name, {}, QStringLiteral("scripted")));
    const std::size_t before = fixture.backend.links().size();
    REQUIRE(canvas.link_selected(fresh, fresh.first(), canvas_item::join));
    REQUIRE_EQ(fixture.backend.links().size(), before + 1);
    REQUIRE(fixture.backend.links().back().shape == vss::gui::link_shape::join);
    REQUIRE_EQ(fixture.backend.links().back().targets.first(), fresh.first());
}

TEST_CASE("canvas: link Settings change the link in place and undo it in place")
{
    clear_canvas_settings();
    canvas_fixture fixture;
    vss::gui::UndoService undo;
    vss::gui::CanvasController canvas(fixture.backend, undo, nullptr, nullptr,
                                      nullptr);
    const auto before = fixture.backend.links().front();

    vss::link_options options = before.options;
    options.delay_ms = 25;
    options.jitter_ms = 5;
    options.policy = vss::merge_policy::owner;
    REQUIRE(canvas.change_link(before.id, options));
    REQUIRE_EQ(fixture.backend.links().size(), std::size_t{1});
    // The same link, not one made again with another id.
    REQUIRE_EQ(fixture.backend.links().front().id, before.id);
    REQUIRE_EQ(fixture.backend.links().front().options.delay_ms, 25u);
    REQUIRE(undo.can_undo());

    // The owner policy gave the link an owner; undo gives the options back and
    // redo gives them again, each on the link that is there.
    REQUIRE(fixture.backend.set_owner(before.id, fixture.tx).has_value());
    REQUIRE(undo.undo());
    REQUIRE_EQ(fixture.backend.links().front().id, before.id);
    REQUIRE_EQ(fixture.backend.links().front().options.delay_ms, 0u);
    REQUIRE(fixture.backend.links().front().options.policy ==
            vss::merge_policy::interleave);
    REQUIRE_EQ(fixture.backend.links().front().owner, vss::endpoint_id{0});
    REQUIRE(undo.redo());
    REQUIRE_EQ(fixture.backend.links().front().id, before.id);
    REQUIRE_EQ(fixture.backend.links().front().options.delay_ms, 25u);

    // A refusal changes nothing and records nothing.
    vss::gui::UndoService other;
    vss::gui::CanvasController refused(fixture.backend, other, nullptr, nullptr,
                                       nullptr);
    options.jitter_ms = 26;
    REQUIRE(!refused.change_link(before.id, options));
    REQUIRE(!other.can_undo());
    REQUIRE_EQ(fixture.backend.links().front().options.jitter_ms, 5u);
}

TEST_CASE("canvas: a monitor of an existing port shows that port's settings "
          "and cannot change them")
{
    vss::gui::FakeStudioBackend backend;
    const auto slow = backend.create_virtual_port(
        QStringLiteral("slow"), vss::virtual_port_kind::pty, true);
    REQUIRE(slow.has_value());
    vss::serial_settings nine_six;
    nine_six.baud_rate = 9600;
    nine_six.parity = vss::parity_mode::even;
    REQUIRE(backend.set_port_settings(*slow, nine_six).has_value());

    topo::AddSheet sheet(canvas_item::monitor, backend.ports());
    // No source port yet: the settings are the user's to set.
    sheet.set_slot_kind(0, slot_kind::new_port);
    REQUIRE(sheet.settings_editable());
    REQUIRE(sheet.settings_note().isEmpty());

    sheet.set_slot_kind(0, slot_kind::existing, QStringLiteral("slow"));
    REQUIRE(!sheet.settings_editable());
    REQUIRE(sheet.settings_note().contains(QStringLiteral("slow")));
    REQUIRE_EQ(sheet.baud_combo()->currentText(), QStringLiteral("9600"));
    const auto request = sheet.request();
    REQUIRE_EQ(request.settings.baud_rate, 9600u);
    REQUIRE(request.settings.parity == vss::parity_mode::even);

    // Choosing a new port again gives the settings back.
    sheet.set_slot_kind(0, slot_kind::new_port);
    REQUIRE(sheet.settings_editable());
}

TEST_CASE("canvas: a monitor can watch a bus, and no other tile offers one")
{
    vss::gui::FakeStudioBackend backend;
    vss::gui::capabilities caps = backend.caps();
    caps.shared_bus = true;
    backend.set_capabilities(caps);
    const auto a = *backend.create_mock_port(QStringLiteral("a"), {},
                                             QStringLiteral("scripted"));
    const auto b = *backend.create_mock_port(QStringLiteral("b"), {},
                                             QStringLiteral("scripted"));
    const auto c = *backend.create_mock_port(QStringLiteral("c"), {},
                                             QStringLiteral("scripted"));
    const auto three = backend.bus({a, b, c}, {});
    REQUIRE(three.has_value());

    // The buses of the setup, each at its first member and named by the first
    // few of them.
    const auto buses = vss::gui::watchable_buses(backend);
    REQUIRE_EQ(buses.size(), std::size_t{1});
    REQUIRE_EQ(buses.front().bus, *three);
    REQUIRE_EQ(buses.front().port, a);
    REQUIRE_EQ(buses.front().label, QStringLiteral("Bus of a, b, c"));
    REQUIRE(!vss::gui::bus_watch_of(backend, 9999).has_value());

    topo::AddSheet sheet(canvas_item::monitor, backend.ports());
    sheet.set_bus_choices(buses);
    // Only the watched end can be a bus; the copy is a port of its own.
    REQUIRE(
        sheet.slot_kind_entries(0).contains(QStringLiteral("Bus of a, b, c")));
    REQUIRE(
        !sheet.slot_kind_entries(1).contains(QStringLiteral("Bus of a, b, c")));
    topo::AddSheet pair(canvas_item::pair, backend.ports());
    pair.set_bus_choices(buses);
    REQUIRE(
        !pair.slot_kind_entries(0).contains(QStringLiteral("Bus of a, b, c")));

    // The bus names its first member, and the monitor runs at that port's
    // speed like the monitor of any existing port.
    sheet.set_slot_bus(0, *three);
    const auto request = sheet.request();
    REQUIRE_EQ(request.slots.size(), 2);
    REQUIRE(request.slots[0].kind == slot_kind::existing);
    REQUIRE_EQ(request.slots[0].name, QStringLiteral("a"));
    REQUIRE(request.slots[1].kind == slot_kind::new_port);
    REQUIRE(!sheet.settings_editable());
    REQUIRE(sheet.add_button()->isEnabled());

    // Adding makes the copy port and a monitor from the first member.
    const auto made = vss::gui::build_bundle(backend, request);
    REQUIRE(made.has_value());
    REQUIRE_EQ(made->created.size(), 1);
    const auto links = backend.links();
    const auto monitor = std::find_if(
        links.begin(), links.end(), [](const vss::gui::link_view& link)
        { return link.shape == vss::gui::link_shape::monitor; });
    REQUIRE(monitor != links.end());
    REQUIRE_EQ(monitor->sources.size(), 1);
    REQUIRE_EQ(monitor->sources.front(), a);
    // The bus itself is as it was.
    REQUIRE_EQ(vss_test::require_value(backend.link(*three)).sources.size(), 3);
}

TEST_CASE("canvas: a bus with many members is named by its first three")
{
    vss::gui::FakeStudioBackend backend;
    vss::gui::capabilities caps = backend.caps();
    caps.shared_bus = true;
    backend.set_capabilities(caps);
    std::vector<vss::endpoint_id> members;
    for (const char* name : {"m1", "m2", "m3", "m4", "m5"})
        members.push_back(*backend.create_mock_port(
            QString::fromLatin1(name), {}, QStringLiteral("scripted")));
    const auto bus = backend.bus(members, {});
    REQUIRE(bus.has_value());
    const auto watch = vss::gui::bus_watch_of(backend, *bus);
    REQUIRE(watch.has_value());
    REQUIRE_EQ(watch->label, QStringLiteral("Bus of m1, m2, m3, ..."));
    REQUIRE_EQ(watch->port, members.front());
}

TEST_CASE("canvas: the bus menu and a member's menu offer a monitor")
{
    clear_canvas_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::capabilities caps = backend.caps();
    caps.shared_bus = true;
    backend.set_capabilities(caps);
    const auto a = *backend.create_mock_port(QStringLiteral("a"), {},
                                             QStringLiteral("scripted"));
    const auto b = *backend.create_mock_port(QStringLiteral("b"), {},
                                             QStringLiteral("scripted"));
    const auto lone = *backend.create_mock_port(QStringLiteral("lone"), {},
                                                QStringLiteral("scripted"));
    const auto bus = backend.bus({a, b}, {});
    REQUIRE(bus.has_value());

    topo::TopologyView view;
    view.resize(1000, 700);
    view.show();
    view.set_capabilities(caps);
    view.set_editing(true);
    view.set_topology(backend.ports(), backend.links());
    QApplication::processEvents();

    // A bus of two is offered it too: it has no member to spare, but it can be
    // watched.  A port on no bus has no bus to watch.
    const QString label = QStringLiteral("Add a monitor to the bus...");
    REQUIRE(view.link_menu_labels(*bus).contains(label));
    REQUIRE(view.node_menu_labels(b).contains(label));
    REQUIRE(!view.node_menu_labels(lone).contains(label));

    // The member's menu asks for the bus it is on.
    vss::link_id asked = 0;
    QObject::connect(&view, &topo::TopologyView::bus_watch_requested,
                     [&](vss::link_id watched) { asked = watched; });
    const QPoint at = view.mapFromScene(view.node_rect(b).center());
    QContextMenuEvent context(QContextMenuEvent::Mouse, at,
                              view.viewport()->mapToGlobal(at));
    QApplication::sendEvent(view.viewport(), &context);
    QApplication::processEvents();
    QMenu* menu = view.findChild<QMenu*>();
    REQUIRE(menu != nullptr);
    for (QAction* action : menu->actions())
    {
        if (action->text() == label)
        {
            REQUIRE(action->isEnabled());
            action->trigger();
        }
    }
    menu->close();
    QApplication::processEvents();
    REQUIRE_EQ(asked, *bus);

    // The canvas controller passes the request on to the window, which opens
    // Watch traffic with the bus chosen.
    vss::gui::UndoService undo;
    vss::gui::CanvasController canvas(backend, undo, &view, nullptr, nullptr);
    vss::link_id passed = 0;
    QObject::connect(&canvas, &vss::gui::CanvasController::bus_watch_requested,
                     [&](vss::link_id watched) { passed = watched; });
    Q_EMIT view.bus_watch_requested(*bus);
    REQUIRE_EQ(passed, *bus);

    // A build that cannot link ports keeps the row, off, and says why.
    caps.links = false;
    topo::TopologyView plain;
    plain.resize(1000, 700);
    plain.show();
    plain.set_capabilities(caps);
    plain.set_editing(true);
    plain.set_topology(backend.ports(), backend.links());
    QApplication::processEvents();
    const QPoint plain_at = plain.mapFromScene(plain.node_rect(b).center());
    QContextMenuEvent plain_context(QContextMenuEvent::Mouse, plain_at,
                                    plain.viewport()->mapToGlobal(plain_at));
    QApplication::sendEvent(plain.viewport(), &plain_context);
    QApplication::processEvents();
    menu = plain.findChild<QMenu*>();
    REQUIRE(menu != nullptr);
    bool seen = false;
    for (QAction* action : menu->actions())
    {
        if (action->text() != label)
            continue;
        seen = true;
        REQUIRE(!action->isEnabled());
        REQUIRE(!action->toolTip().isEmpty());
    }
    REQUIRE(seen);
    menu->close();
}

TEST_CASE("canvas: renders a review screenshot in both themes")
{
    clear_canvas_settings();
    vss::gui::FakeStudioBackend backend;
    {
        vss::gui::capabilities caps = backend.caps();
        caps.port_settings = true;
        caps.shared_bus = true;
        backend.set_capabilities(caps);
    }
    vss::gui::ShellWindow window(backend);
    window.resize(1280, 800);
    window.show();
    QAction* advanced =
        window.findChild<QAction*>(QStringLiteral("view.advanced"));
    if (!advanced->isChecked())
        advanced->trigger();
    QApplication::processEvents();

    auto* canvas = window.findChild<vss::gui::CanvasController*>();
    auto* view = window.findChild<topo::TopologyView*>();
    vss::gui::bundle_request pair;
    pair.item = canvas_item::pair;
    pair.slots = {{slot_kind::new_fixture, QStringLiteral("rx-sim")},
                  {slot_kind::new_fixture, QStringLiteral("tx-sim")}};
    REQUIRE(canvas->add_request(pair));
    vss::gui::bundle_request port;
    port.item = canvas_item::port;
    port.slots = {{slot_kind::new_port, QStringLiteral("port-1")}};
    REQUIRE(canvas->add_request(port));
    QApplication::processEvents();
    const auto lone = named(backend, QStringLiteral("port-1"));
    REQUIRE(lone);
    view->setFocus();
    view->begin_wire(lone->id);
    QApplication::processEvents();

    const QString directory = QDir(QCoreApplication::applicationDirPath())
                                  .filePath(QStringLiteral("../gui-shots"));
    REQUIRE(QDir().mkpath(directory));
    REQUIRE(window.grab().save(
        QDir(directory).filePath(QStringLiteral("canvas-light.png"))));
    vss::gui::Theme::instance().set_mode(vss::gui::theme_mode::dark);
    QApplication::processEvents();
    REQUIRE(window.grab().save(
        QDir(directory).filePath(QStringLiteral("canvas-dark.png"))));
    vss::gui::Theme::instance().set_mode(vss::gui::theme_mode::light);
    view->cancel_wire();

    vss::gui::PortSettingsDialog settings(backend, {lone->id}, &window);
    settings.show();
    QApplication::processEvents();
    REQUIRE(settings.grab().save(
        QDir(directory).filePath(QStringLiteral("canvas-settings.png"))));
    topo::AddSheet sheet(canvas_item::pair, backend.ports(), &window);
    sheet.set_slot_kind(0, slot_kind::new_fixture);
    sheet.show();
    QApplication::processEvents();
    REQUIRE(sheet.grab().save(
        QDir(directory).filePath(QStringLiteral("canvas-add-sheet.png"))));
    clear_canvas_settings();
}

TEST_CASE("add sheet: a plugin fixture type with settings asks them, and Add "
          "waits for the ones that have no default")
{
    clear_canvas_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::plugin_fixture_choice choice = meter_choice();
    choice.type_id = QStringLiteral("replay");
    choice.type_name = QStringLiteral("Recorded device");
    choice.place_setting = QStringLiteral("port");
    vss::gui::plugin_fixture_setting file;
    file.required = true;
    file.setting.id = QStringLiteral("recording");
    file.setting.label = QStringLiteral("Recording to play");
    file.setting.type = vss::gui::plugin_setting_type::path;
    vss::gui::plugin_fixture_setting timing;
    timing.setting.id = QStringLiteral("timing");
    timing.setting.label = QStringLiteral("Timing");
    timing.setting.type = vss::gui::plugin_setting_type::choice;
    timing.setting.choices = {{QStringLiteral("recorded"),
                               QStringLiteral("As recorded")},
                              {QStringLiteral("fast"), QStringLiteral("Fast")}};
    timing.setting.default_text = QStringLiteral("recorded");
    vss::gui::plugin_fixture_setting speed;
    speed.setting.id = QStringLiteral("speed");
    speed.setting.label = QStringLiteral("Speed");
    speed.setting.type = vss::gui::plugin_setting_type::number;
    speed.setting.default_number = 1;
    choice.settings = {file, timing, speed};

    topo::AddSheet sheet(canvas_item::fixture, backend.ports());
    sheet.set_plugin_fixture_choices({choice});
    sheet.set_plugin_fixture_placed(choice.plugin_id, choice.type_id);
    sheet.show();
    QApplication::processEvents();
    auto* form = sheet.plugin_settings_form();
    REQUIRE(form != nullptr);
    REQUIRE(form->isVisible());
    // The file has no default, so Add waits for it.
    REQUIRE(!sheet.add_button()->isEnabled());

    QString asked;
    form->set_path_picker([&asked](const QString& title,
                                   vss::gui::plugin_path_kind,
                                   vss::gui::plugin_path_access, const QString&)
                          {
                              asked = title;
                              return QStringLiteral("C:/rec/one.vssrec");
                          });
    REQUIRE(form->browse_button(QStringLiteral("recording")) != nullptr);
    form->browse_button(QStringLiteral("recording"))->click();
    QApplication::processEvents();
    REQUIRE_EQ(asked, QStringLiteral("Recording to play"));
    REQUIRE(sheet.add_button()->isEnabled());

    // The request carries what was chosen with the slot, not the port.
    const vss::gui::bundle_request request = sheet.request();
    REQUIRE_EQ(request.slots.size(), qsizetype{1});
    REQUIRE(request.slots[0].kind == slot_kind::plugin_fixture);
    REQUIRE(request.slots[0].params_json.contains(
        QStringLiteral("C:/rec/one.vssrec")));
    REQUIRE(request.slots[0].params_json.contains(QStringLiteral("recorded")));
    REQUIRE(!request.slots[0].params_json.contains(QStringLiteral("port")));
    const auto values =
        vss::gui::instance_values_from_params(request.slots[0].params_json);
    REQUIRE_EQ(values.value(QStringLiteral("recording")),
               QStringLiteral("C:/rec/one.vssrec"));
    REQUIRE_EQ(values.value(QStringLiteral("speed")), QStringLiteral("1"));
    // The setup's binding keeps them.
    const auto binding = vss::gui::binding_for(request.slots[0]);
    REQUIRE(binding.params.find("one.vssrec") != std::string::npos);
}

TEST_CASE("add sheet: an optional file setting has a Browse button, starts "
          "empty and leaves Add on")
{
    clear_canvas_settings();
    vss::gui::FakeStudioBackend backend;
    // The shape of the Advanced fixture: a preset with a default and a
    // scenario file that the person may give or leave out.
    vss::gui::plugin_fixture_choice choice = meter_choice();
    choice.type_id = QStringLiteral("advanced");
    choice.type_name = QStringLiteral("Advanced fixture");
    choice.place_setting = QStringLiteral("place");
    vss::gui::plugin_fixture_setting preset;
    preset.setting.id = QStringLiteral("preset");
    preset.setting.label = QStringLiteral("Preset");
    preset.setting.type = vss::gui::plugin_setting_type::choice;
    preset.setting.choices = {
        {QStringLiteral("echo"), QStringLiteral("Echo")},
        {QStringLiteral("modem"), QStringLiteral("Modem")}};
    preset.setting.default_text = QStringLiteral("echo");
    vss::gui::plugin_fixture_setting scenario;
    scenario.setting.id = QStringLiteral("scenario");
    scenario.setting.label = QStringLiteral("Scenario file");
    scenario.setting.type = vss::gui::plugin_setting_type::path;
    scenario.setting.optional = true;
    choice.settings = {preset, scenario};

    topo::AddSheet sheet(canvas_item::fixture, backend.ports());
    sheet.set_plugin_fixture_choices({choice});
    sheet.set_plugin_fixture_placed(choice.plugin_id, choice.type_id);
    sheet.show();
    QApplication::processEvents();
    auto* form = sheet.plugin_settings_form();
    REQUIRE(form != nullptr);
    REQUIRE(form->isVisible());
    // Nothing is missing, so Add is on, and an empty field sends no value.
    REQUIRE(sheet.add_button()->isEnabled());
    REQUIRE(form->browse_button(QStringLiteral("scenario")) != nullptr);
    REQUIRE(form->browse_button(QStringLiteral("scenario"))->isVisible());
    const QJsonObject empty =
        QJsonDocument::fromJson(sheet.request().slots[0].params_json.toUtf8())
            .object();
    REQUIRE(empty.contains(QLatin1String("preset")));
    REQUIRE(!empty.contains(QLatin1String("scenario")));
    // The plugin may use files, so the sheet has nothing to add about them.
    REQUIRE(sheet.files_note_text().isEmpty());

    QString asked;
    form->set_path_picker(
        [&asked](const QString& title, vss::gui::plugin_path_kind,
                 vss::gui::plugin_path_access, const QString&)
        {
            asked = title;
            return QStringLiteral("C:/scenarios/bench.json");
        });
    form->browse_button(QStringLiteral("scenario"))->click();
    QApplication::processEvents();
    REQUIRE_EQ(asked, QStringLiteral("Scenario file"));
    REQUIRE(sheet.add_button()->isEnabled());
    const vss::gui::bundle_request request = sheet.request();
    const auto values =
        vss::gui::instance_values_from_params(request.slots[0].params_json);
    REQUIRE_EQ(values.value(QStringLiteral("scenario")),
               QStringLiteral("C:/scenarios/bench.json"));
    REQUIRE_EQ(values.value(QStringLiteral("preset")), QStringLiteral("echo"));
    REQUIRE(!values.contains(QStringLiteral("place")));
}

TEST_CASE("add sheet: a file that the plugin may not use is said so once it is "
          "chosen, and Add stays on")
{
    clear_canvas_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::plugin_fixture_choice choice = meter_choice();
    choice.type_id = QStringLiteral("advanced");
    choice.type_name = QStringLiteral("Advanced fixture");
    choice.place_setting = QStringLiteral("place");
    vss::gui::plugin_fixture_setting scenario;
    scenario.setting.id = QStringLiteral("scenario");
    scenario.setting.label = QStringLiteral("Scenario file");
    scenario.setting.type = vss::gui::plugin_setting_type::path;
    scenario.setting.optional = true;
    scenario.denied_note = QStringLiteral("Acme Meters is not allowed to read "
                                          "files, so it will turn down what "
                                          "you choose here.");
    choice.settings = {scenario};

    topo::AddSheet sheet(canvas_item::fixture, backend.ports());
    sheet.set_plugin_fixture_choices({choice});
    sheet.set_plugin_fixture_placed(choice.plugin_id, choice.type_id);
    sheet.show();
    QApplication::processEvents();
    auto* form = sheet.plugin_settings_form();
    REQUIRE(form != nullptr);
    // Nothing is chosen yet, so there is nothing to say.
    REQUIRE(sheet.files_note_text().isEmpty());
    REQUIRE(sheet.add_button()->isEnabled());

    form->set_path_picker(
        [](const QString&, vss::gui::plugin_path_kind,
           vss::gui::plugin_path_access, const QString&)
        { return QStringLiteral("C:/scenarios/bench.json"); });
    form->browse_button(QStringLiteral("scenario"))->click();
    QApplication::processEvents();
    REQUIRE_EQ(sheet.files_note_text(), scenario.denied_note);
    // It tells, and does not stop: the plugin gives its own reason when it
    // turns the file down.
    REQUIRE(sheet.add_button()->isEnabled());

    // Clearing the field takes the line away.
    auto* line = qobject_cast<QLineEdit*>(form->controls().first());
    REQUIRE(line != nullptr);
    line->clear();
    QApplication::processEvents();
    REQUIRE(sheet.files_note_text().isEmpty());
}

TEST_CASE("add sheet: a type with several settings and long help is as tall as "
          "its rows need, so none is squeezed")
{
    clear_canvas_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::plugin_fixture_choice choice = meter_choice();
    choice.type_id = QStringLiteral("advanced");
    choice.type_name = QStringLiteral("Advanced fixture");
    choice.place_setting = QStringLiteral("place");
    // Help text that wraps to several lines at the width of the sheet.
    const QString help = QStringLiteral(
        "A JSON scenario. When it is given the fixture plays it in place of "
        "the preset, and the same seed and the same input give the same output "
        "every time it runs.");
    vss::gui::plugin_fixture_setting scenario;
    scenario.setting.id = QStringLiteral("scenario");
    scenario.setting.label = QStringLiteral("Scenario file");
    scenario.setting.help = help;
    scenario.setting.type = vss::gui::plugin_setting_type::path;
    scenario.setting.optional = true;
    vss::gui::plugin_fixture_setting note;
    note.setting.id = QStringLiteral("note");
    note.setting.label = QStringLiteral("Note");
    note.setting.help = help;
    note.setting.type = vss::gui::plugin_setting_type::text;
    note.setting.optional = true;
    choice.settings = {scenario, note};

    topo::AddSheet sheet(canvas_item::fixture, backend.ports());
    sheet.set_plugin_fixture_choices({choice});
    sheet.set_plugin_fixture_placed(choice.plugin_id, choice.type_id);
    sheet.show();
    QApplication::processEvents();
    REQUIRE(sheet.layout()->hasHeightForWidth());
    // Every wrapped line of help has the room it asks for, as far as the
    // screen allows.
    const int needed = sheet.layout()->totalHeightForWidth(sheet.width());
    const int room = sheet.screen()->availableGeometry().height() - 60;
    REQUIRE(sheet.height() >= std::min(needed, room));
    for (QLabel* label : sheet.findChildren<QLabel*>())
    {
        if (!label->isVisibleTo(&sheet) || !label->wordWrap())
            continue;
        REQUIRE(label->height() >=
                std::min(label->heightForWidth(label->width()), room));
    }
}

TEST_CASE("add sheet: a plugin type with no settings besides its port shows no "
          "settings form")
{
    clear_canvas_settings();
    vss::gui::FakeStudioBackend backend;
    topo::AddSheet sheet(canvas_item::fixture, backend.ports());
    sheet.set_plugin_fixture_choices({meter_choice()});
    sheet.set_plugin_fixture_placed(meter_choice().plugin_id,
                                    meter_choice().type_id);
    sheet.show();
    QApplication::processEvents();
    REQUIRE(sheet.plugin_settings_form() == nullptr);
    REQUIRE(sheet.add_button()->isEnabled());
    REQUIRE(sheet.request().slots[0].params_json.isEmpty());
}

TEST_CASE("canvas: a real device can take its speed from the program")
{
    canvas_fixture fixture;
    vss::gui::capabilities caps = fixture.backend.caps();
    caps.follow_program = true;
    fixture.backend.set_capabilities(caps);
    const auto device = vss_test::require_value(fixture.backend.attach_serial(
        QStringLiteral("scale"), QStringLiteral("serial://COM9"),
        vss::serial_settings{}, true));
    REQUIRE(fixture.backend.connect_ports(device, fixture.lone, {}));

    vss::gui::PortSettingsDialog dialog(fixture.backend, {device});
    auto* follow = dialog.follow_check();
    REQUIRE(follow != nullptr);
    REQUIRE(follow->isEnabled());
    REQUIRE(!follow->isChecked());
    follow->setChecked(true);
    REQUIRE(dialog.whole_set_check() != nullptr);
    dialog.whole_set_check()->setChecked(true);
    dialog.show();
    dialog.apply();
    QElapsedTimer timer;
    timer.start();
    while (dialog.isVisible() && timer.elapsed() < 5000)
        QApplication::processEvents();
    REQUIRE(dialog.result() == QDialog::Accepted);
    REQUIRE(vss_test::require_value(fixture.backend.port(device))
                .serial.follow_program);
    // The choice is the device's, not that of the ports linked to it.
    REQUIRE(!vss_test::require_value(fixture.backend.port(fixture.lone))
                 .serial.follow_program);

    // Only a real device has a speed to change.
    vss::gui::PortSettingsDialog other(fixture.backend, {fixture.rx});
    REQUIRE(other.follow_check() == nullptr);

    caps.follow_program = false;
    fixture.backend.set_capabilities(caps);
    vss::gui::PortSettingsDialog limited(fixture.backend, {device});
    REQUIRE(!limited.follow_check()->isEnabled());
}
