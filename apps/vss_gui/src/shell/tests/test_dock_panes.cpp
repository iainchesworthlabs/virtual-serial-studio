//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "test_framework.hpp"

#include "advanced/plot_panel.hpp"
#include "backend/fake_plugin_backend.hpp"
#include "backend/fake_studio_backend.hpp"
#include "shell/dock_panes.hpp"
#include "shell/dock_zones.hpp"
#include "shell/shell_window.hpp"
#include "theme/theme.hpp"

#include <QAccessible>
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QDockWidget>
#include <QMainWindow>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QSettings>
#include <QTabBar>
#include <QToolButton>




namespace
{

using vss::gui::drop_zone;

void clear_settings()
{
    QSettings settings;
    settings.clear();
}

struct Panes
{
    QDockWidget* monitor = nullptr;
    QDockWidget* log = nullptr;
    QDockWidget* json = nullptr;
    QAction* advanced = nullptr;
};

Panes find_panes(vss::gui::ShellWindow& window)
{
    Panes panes;
    panes.monitor =
        window.findChild<QDockWidget*>(QStringLiteral("monitorDock"));
    panes.log = window.findChild<QDockWidget*>(QStringLiteral("logDock"));
    panes.json = window.findChild<QDockWidget*>(QStringLiteral("jsonDock"));
    panes.advanced =
        window.findChild<QAction*>(QStringLiteral("view.advanced"));
    REQUIRE(panes.monitor != nullptr);
    REQUIRE(panes.log != nullptr);
    REQUIRE(panes.json != nullptr);
    REQUIRE(panes.advanced != nullptr);
    return panes;
}

void show_advanced(vss::gui::ShellWindow& window, const Panes& panes)
{
    window.resize(1280, 800);
    window.show();
    QApplication::processEvents();
    if (!panes.advanced->isChecked())
        panes.advanced->trigger();
    QApplication::processEvents();
}

QPoint centre_of(const QWidget& window, const QRect& rect)
{
    return window.mapToGlobal(rect.center());
}

QRect rect_in(const QWidget& window, const QDockWidget* dock)
{
    return QRect(dock->mapTo(&window, QPoint(0, 0)), dock->size());
}

void save_shot(QWidget& window, const QString& name)
{
    const QString directory = qEnvironmentVariable("VSS_DOCK_SHOTS");
    if (directory.isEmpty())
        return;
    QDir().mkpath(directory);
    REQUIRE(window.grab().save(QDir(directory).filePath(name)));
}

} // namespace

TEST_CASE("dock zones: guides, hit test and preview")
{
    const QRect pane(100, 100, 400, 300);
    const QRect area(0, 0, 1000, 700);
    const int size = 36;
    const int gap = 4;
    const int margin = 8;

    const auto guides = vss::gui::pane_guides(pane, size, gap);
    REQUIRE_EQ(guides.size(), std::size_t{5});
    // The centre guide sits at the middle of the pane.
    REQUIRE_EQ(guides.front().zone, drop_zone::centre);
    REQUIRE((guides.front().rect.center() - pane.center()).manhattanLength() <=
            2);

    REQUIRE_EQ(vss::gui::zone_at(pane.center(), pane, area, size, gap, margin),
               drop_zone::centre);
    for (const auto& guide : guides)
    {
        REQUIRE_EQ(vss::gui::zone_at(guide.rect.center(), pane, area, size,
                                     gap, margin),
                   guide.zone);
    }
    // Over the pane but on no guide, there is no zone.
    REQUIRE_EQ(vss::gui::zone_at(pane.topLeft() + QPoint(5, 5), pane, area,
                                 size, gap, margin),
               drop_zone::none);
    // The guide to the right of the centre is the right zone.
    REQUIRE_EQ(vss::gui::zone_at(pane.center() + QPoint(size + gap, 0), pane,
                                 area, size, gap, margin),
               drop_zone::right);
    REQUIRE_EQ(vss::gui::zone_at(pane.center() - QPoint(0, size + gap), pane,
                                 area, size, gap, margin),
               drop_zone::top);

    // The window edges win over a pane under them.
    const auto edges = vss::gui::window_guides(area, size, margin);
    REQUIRE_EQ(edges.size(), std::size_t{4});
    for (const auto& guide : edges)
    {
        REQUIRE(vss::gui::is_window_zone(guide.zone));
        REQUIRE_EQ(vss::gui::zone_at(guide.rect.center(), pane, area, size,
                                     gap, margin),
                   guide.zone);
        REQUIRE(area.contains(guide.rect));
    }

    // A pane too small for the cross gets the centre guide only.
    const QRect small(0, 0, 60, 60);
    REQUIRE_EQ(vss::gui::pane_guides(small, size, gap).size(), std::size_t{1});
    REQUIRE(vss::gui::pane_guides(QRect(), size, gap).empty());

    // Previews: half the pane, all of it for the centre, a strip at the edge.
    REQUIRE_EQ(vss::gui::preview_rect(drop_zone::centre, pane, area), pane);
    REQUIRE_EQ(vss::gui::preview_rect(drop_zone::left, pane, area).width(),
               200);
    REQUIRE_EQ(vss::gui::preview_rect(drop_zone::right, pane, area).left(),
               300);
    REQUIRE_EQ(vss::gui::preview_rect(drop_zone::top, pane, area).height(),
               150);
    REQUIRE_EQ(vss::gui::preview_rect(drop_zone::bottom, pane, area).top(),
               250);
    REQUIRE_EQ(vss::gui::preview_rect(drop_zone::window_bottom, pane, area)
                   .bottom(),
               area.bottom());
    REQUIRE(vss::gui::preview_rect(drop_zone::none, pane, area).isNull());
}

TEST_CASE("dock panes: default layout is the bottom tabs")
{
    clear_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::ShellWindow window(backend);
    const Panes panes = find_panes(window);
    show_advanced(window, panes);

    REQUIRE(window.dock_panes() != nullptr);
    REQUIRE_EQ(window.dockWidgetArea(panes.monitor),
               Qt::BottomDockWidgetArea);
    REQUIRE_EQ(window.dockWidgetArea(panes.log), Qt::BottomDockWidgetArea);
    REQUIRE_EQ(window.dockWidgetArea(panes.json), Qt::BottomDockWidgetArea);
    // One tab group, the Monitor in front.
    REQUIRE(window.tabifiedDockWidgets(panes.monitor).contains(panes.log));
    REQUIRE(window.tabifiedDockWidgets(panes.monitor).contains(panes.json));
    REQUIRE(panes.monitor->isVisible());

    // All four panes are movable, floatable and closable, with a title bar
    // that has names for assistive technology.
    for (QDockWidget* dock : {panes.monitor, panes.log, panes.json})
    {
        REQUIRE(dock->features().testFlag(QDockWidget::DockWidgetMovable));
        REQUIRE(dock->features().testFlag(QDockWidget::DockWidgetFloatable));
        REQUIRE(dock->features().testFlag(QDockWidget::DockWidgetClosable));
        auto* bar = qobject_cast<vss::gui::DockTitleBar*>(dock->titleBarWidget());
        REQUIRE(bar != nullptr);
        REQUIRE(!bar->accessibleName().isEmpty());
        REQUIRE(!bar->menu_button()->accessibleName().isEmpty());
        REQUIRE(!bar->close_button()->accessibleName().isEmpty());
        REQUIRE(bar->menu_button()->focusPolicy() != Qt::NoFocus);
        REQUIRE(bar->menu_button()->width() >= 24);
        REQUIRE(bar->close_button()->height() >= 24);
    }

    // The View menu entries are checked while the panes are open, including
    // the ones behind a tab.
    QAction* log_action = window.findChild<QAction*>(QStringLiteral("view.log"));
    QAction* json_action =
        window.findChild<QAction*>(QStringLiteral("view.json"));
    QAction* monitor_action =
        window.findChild<QAction*>(QStringLiteral("view.monitor"));
    REQUIRE(log_action->isChecked());
    REQUIRE(json_action->isChecked());
    REQUIRE(monitor_action->isChecked());
    save_shot(window, QStringLiteral("default-light.png"));
}

TEST_CASE("dock panes: close and open again from the View menu")
{
    clear_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::ShellWindow window(backend);
    const Panes panes = find_panes(window);
    show_advanced(window, panes);

    QAction* monitor_action =
        window.findChild<QAction*>(QStringLiteral("view.monitor"));
    auto* bar =
        qobject_cast<vss::gui::DockTitleBar*>(panes.monitor->titleBarWidget());
    REQUIRE(bar != nullptr);
    bar->close_button()->click();
    QApplication::processEvents();
    REQUIRE(!panes.monitor->isVisible());
    REQUIRE(!monitor_action->isChecked());

    // Something else updating the window does not bring it back.
    window.resize(1200, 760);
    QApplication::processEvents();
    REQUIRE(!panes.monitor->isVisible());

    monitor_action->trigger();
    QApplication::processEvents();
    REQUIRE(monitor_action->isChecked());
    REQUIRE(panes.monitor->isVisible());

    // Simple mode hides the panes without clearing the check marks.
    panes.advanced->trigger();
    QApplication::processEvents();
    REQUIRE(!panes.monitor->isVisible());
    REQUIRE(monitor_action->isChecked());
    panes.advanced->trigger();
    QApplication::processEvents();
    REQUIRE(panes.monitor->isVisible());

    // The Panes menu is under View and holds the four panes.
    QMenu* panes_menu = window.findChild<QMenu*>(QStringLiteral("panesMenu"));
    REQUIRE(panes_menu != nullptr);
    REQUIRE(panes_menu->actions().contains(monitor_action));
    REQUIRE(monitor_action->isCheckable());
}

TEST_CASE("dock panes: side by side, stacked and floating")
{
    clear_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::ShellWindow window(backend);
    const Panes panes = find_panes(window);
    show_advanced(window, panes);
    vss::gui::DockPanes* docks = window.dock_panes();

    // Log to the right of the Monitor.
    docks->split_beside(panes.log, panes.monitor, drop_zone::right);
    QApplication::processEvents();
    REQUIRE(panes.monitor->isVisible());
    REQUIRE(panes.log->isVisible());
    REQUIRE(!window.tabifiedDockWidgets(panes.monitor).contains(panes.log));
    REQUIRE(rect_in(window, panes.log).left() >
            rect_in(window, panes.monitor).left());
    REQUIRE_EQ(rect_in(window, panes.log).top(),
               rect_in(window, panes.monitor).top());
    save_shot(window, QStringLiteral("side-by-side-light.png"));

    // Log to the left puts it before the Monitor.
    docks->split_beside(panes.log, panes.monitor, drop_zone::left);
    QApplication::processEvents();
    REQUIRE(rect_in(window, panes.log).left() <
            rect_in(window, panes.monitor).left());

    // Above stacks them.
    docks->split_beside(panes.log, panes.monitor, drop_zone::top);
    QApplication::processEvents();
    REQUIRE(rect_in(window, panes.log).top() <
            rect_in(window, panes.monitor).top());

    // The JSON pane tabs with the Log.
    docks->tab_with(panes.json, panes.log);
    QApplication::processEvents();
    REQUIRE(window.tabifiedDockWidgets(panes.log).contains(panes.json));

    // Float and dock again.
    docks->float_pane(panes.json);
    QApplication::processEvents();
    REQUIRE(panes.json->isFloating());
    docks->move_to_edge(panes.json, Qt::RightDockWidgetArea);
    QApplication::processEvents();
    REQUIRE(!panes.json->isFloating());
    REQUIRE_EQ(window.dockWidgetArea(panes.json), Qt::RightDockWidgetArea);
}

TEST_CASE("dock panes: dragging shows the guides and a drop lands the pane")
{
    clear_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::ShellWindow window(backend);
    const Panes panes = find_panes(window);
    show_advanced(window, panes);
    vss::gui::DockPanes* docks = window.dock_panes();

    // Tab the Log out of the group first so the Monitor is not shared.
    docks->begin_drag(panes.log, window.mapToGlobal(QPoint(10, 10)));
    REQUIRE(docks->dragging());
    REQUIRE(docks->overlay()->isVisible());

    // Over the right guide of the Monitor, the preview is its right half.
    const QRect monitor = rect_in(window, panes.monitor);
    const int size = vss::gui::DockDropOverlay::guide_size();
    const int gap = vss::gui::DockDropOverlay::guide_gap();
    const auto guides = vss::gui::pane_guides(monitor, size, gap);
    QRect right_guide;
    for (const auto& guide : guides)
    {
        if (guide.zone == drop_zone::right)
            right_guide = guide.rect;
    }
    REQUIRE(right_guide.isValid());
    docks->update_drag(centre_of(window, right_guide));
    REQUIRE_EQ(docks->current_zone(), drop_zone::right);
    REQUIRE_EQ(docks->overlay()->preview(),
               vss::gui::preview_rect(drop_zone::right, monitor,
                                      docks->drop_area()));
    save_shot(window, QStringLiteral("guides-light.png"));
    docks->finish_drag(centre_of(window, right_guide));
    QApplication::processEvents();
    REQUIRE(!docks->dragging());
    REQUIRE(!docks->overlay()->isVisible());
    REQUIRE(panes.log->isVisible());
    REQUIRE(rect_in(window, panes.log).left() >
            rect_in(window, panes.monitor).left());

    // Escape-style cancel changes nothing.
    docks->begin_drag(panes.log, window.mapToGlobal(QPoint(10, 10)));
    docks->cancel_drag();
    REQUIRE(!docks->dragging());
    REQUIRE(!docks->overlay()->isVisible());

    // Dropping outside the window floats the pane there.
    docks->begin_drag(panes.json, window.mapToGlobal(QPoint(10, 10)));
    docks->finish_drag(QPoint(-400, -400));
    QApplication::processEvents();
    REQUIRE(panes.json->isFloating());

    // Dropping on a window edge guide docks it at that edge.
    docks->begin_drag(panes.json, QPoint(-400, -400));
    const auto edges = vss::gui::window_guides(
        docks->drop_area(), size, vss::gui::DockDropOverlay::guide_margin());
    QRect left_edge;
    for (const auto& guide : edges)
    {
        if (guide.zone == drop_zone::window_left)
            left_edge = guide.rect;
    }
    docks->update_drag(centre_of(window, left_edge));
    REQUIRE(left_edge.isValid());
    REQUIRE_EQ(docks->current_zone(), drop_zone::window_left);
    docks->finish_drag(centre_of(window, left_edge));
    QApplication::processEvents();
    REQUIRE(!panes.json->isFloating());
    REQUIRE_EQ(window.dockWidgetArea(panes.json), Qt::LeftDockWidgetArea);
}

TEST_CASE("dock panes: the pane menu has every move command")
{
    clear_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::ShellWindow window(backend);
    const Panes panes = find_panes(window);
    show_advanced(window, panes);

    auto* bar =
        qobject_cast<vss::gui::DockTitleBar*>(panes.monitor->titleBarWidget());
    REQUIRE(bar != nullptr);
    bar->menu()->aboutToShow();
    QStringList texts;
    for (QAction* action : bar->menu()->actions())
        texts.push_back(action->text());
    REQUIRE(texts.contains(QStringLiteral("Float")));
    REQUIRE(texts.contains(QStringLiteral("Move to the window edge")));
    REQUIRE(texts.contains(QStringLiteral("Close")));
    // The other panes behind the tab are not on screen, so the Monitor has no
    // neighbour to go beside until the Log is split out.
    window.dock_panes()->split_beside(panes.log, panes.monitor,
                                      drop_zone::right);
    QApplication::processEvents();
    bar->menu()->aboutToShow();
    texts.clear();
    for (QAction* action : bar->menu()->actions())
    {
        texts.push_back(action->text());
        if (action->menu() != nullptr)
        {
            for (QAction* sub : action->menu()->actions())
                texts.push_back(sub->text());
        }
    }
    REQUIRE(texts.contains(QStringLiteral("Beside Log")));
    REQUIRE(texts.contains(QStringLiteral("Tab with Log")));
    REQUIRE(texts.contains(QStringLiteral("Right of Log")));

    // Next pane moves focus between the open panes.
    QAction* next = window.findChild<QAction*>(QStringLiteral("view.nextPane"));
    REQUIRE(next != nullptr);
    next->trigger();
    QApplication::processEvents();
}

TEST_CASE("dock panes: the layout is saved, restored and reset")
{
    clear_settings();
    {
        vss::gui::FakeStudioBackend backend;
        vss::gui::ShellWindow window(backend);
        const Panes panes = find_panes(window);
        show_advanced(window, panes);
        window.dock_panes()->split_beside(panes.log, panes.monitor,
                                          drop_zone::right);
        QAction* json_action =
            window.findChild<QAction*>(QStringLiteral("view.json"));
        // Behind a tab, the first choice brings the pane forward and the
        // second closes it.
        json_action->trigger();
        QApplication::processEvents();
        json_action->trigger();
        QApplication::processEvents();
        REQUIRE(!panes.json->isVisible());
        REQUIRE(!window.layout_state().isEmpty());
        window.close();
        QApplication::processEvents();
    }

    {
        vss::gui::FakeStudioBackend backend;
        vss::gui::ShellWindow window(backend);
        const Panes panes = find_panes(window);
        show_advanced(window, panes);
        // The saved layout came back: Log beside the Monitor, JSON closed.
        REQUIRE(panes.log->isVisible());
        REQUIRE(!window.tabifiedDockWidgets(panes.monitor).contains(panes.log));
        REQUIRE(rect_in(window, panes.log).left() >
                rect_in(window, panes.monitor).left());
        REQUIRE(!panes.json->isVisible());

        // Reset puts the three back in one tab group, Monitor in front.
        QAction* reset =
            window.findChild<QAction*>(QStringLiteral("view.resetLayout"));
        REQUIRE(reset != nullptr);
        reset->trigger();
        QApplication::processEvents();
        REQUIRE(window.tabifiedDockWidgets(panes.monitor).contains(panes.log));
        REQUIRE(panes.monitor->isVisible());
        window.close();
    }

    // A damaged or old state is refused and the default layout stays.
    {
        QSettings settings;
        settings.setValue(QStringLiteral("ui/windowState"),
                          QByteArray("not a layout"));
        vss::gui::FakeStudioBackend backend;
        vss::gui::ShellWindow window(backend);
        const Panes panes = find_panes(window);
        show_advanced(window, panes);
        REQUIRE(!window.apply_layout_state(QByteArray("junk")));
        REQUIRE(!window.apply_layout_state(QByteArray()));
        REQUIRE(window.tabifiedDockWidgets(panes.monitor).contains(panes.log));
        REQUIRE(panes.monitor->isVisible());
        // A state saved without the version is refused too.
        REQUIRE(!window.apply_layout_state(window.saveState(0)));
        window.close();
    }
}

TEST_CASE("dock panes: a floating pane saved off screen is docked again")
{
    clear_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::ShellWindow window(backend);
    const Panes panes = find_panes(window);
    show_advanced(window, panes);
    window.dock_panes()->float_pane(panes.json);
    QApplication::processEvents();
    REQUIRE(panes.json->isFloating());
    panes.json->move(-50000, -50000);
    QApplication::processEvents();
    REQUIRE_EQ(window.dock_panes()->rescue_offscreen(), 1);
    REQUIRE(!panes.json->isFloating());
}

TEST_CASE("dock panes: pictures in both themes")
{
    if (qEnvironmentVariable("VSS_DOCK_SHOTS").isEmpty())
        VSS_SKIP("VSS_DOCK_SHOTS is not set");
    clear_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::ShellWindow window(backend);
    const Panes panes = find_panes(window);
    show_advanced(window, panes);
    for (const auto mode :
         {vss::gui::theme_mode::light, vss::gui::theme_mode::dark})
    {
        vss::gui::Theme::instance().set_mode(mode);
        QApplication::processEvents();
        const QString suffix = mode == vss::gui::theme_mode::light
                                   ? QStringLiteral("light")
                                   : QStringLiteral("dark");
        window.reset_layout();
        QApplication::processEvents();
        save_shot(window, QStringLiteral("default-%1.png").arg(suffix));
        vss::gui::DockPanes* docks = window.dock_panes();
        docks->split_beside(panes.log, panes.monitor, drop_zone::right);
        QApplication::processEvents();
        // No tab bar from a group that no longer exists is left showing.
        for (QTabBar* bar : window.findChildren<QTabBar*>())
        {
            if (bar->isVisible() && bar->count() == 3)
                REQUIRE(false);
        }
        save_shot(window, QStringLiteral("side-by-side-%1.png").arg(suffix));
        docks->begin_drag(panes.log, window.mapToGlobal(QPoint(10, 10)));
        const QRect monitor = rect_in(window, panes.monitor);
        const auto guides = vss::gui::pane_guides(
            monitor, vss::gui::DockDropOverlay::guide_size(),
            vss::gui::DockDropOverlay::guide_gap());
        docks->update_drag(centre_of(window, guides[2].rect));
        QApplication::processEvents();
        save_shot(window, QStringLiteral("guides-%1.png").arg(suffix));
        docks->cancel_drag();
    }
    vss::gui::Theme::instance().set_mode(vss::gui::theme_mode::system);
}

TEST_CASE("dock panes: Ports, Inspector and Send move, close and reset too")
{
    clear_settings();
    {
        vss::gui::FakeStudioBackend backend;
        vss::gui::ShellWindow window(backend);
        const Panes panes = find_panes(window);
        show_advanced(window, panes);
        auto* ports = window.findChild<QDockWidget*>(QStringLiteral("portsDock"));
        auto* inspector =
            window.findChild<QDockWidget*>(QStringLiteral("inspectorDock"));
        auto* send = window.findChild<QDockWidget*>(QStringLiteral("sendDock"));
        REQUIRE(ports != nullptr);
        REQUIRE(inspector != nullptr);
        REQUIRE(send != nullptr);
        vss::gui::DockPanes* docks = window.dock_panes();
        for (QDockWidget* dock : {ports, inspector, send})
        {
            REQUIRE(dock->features().testFlag(QDockWidget::DockWidgetMovable));
            auto* bar =
                qobject_cast<vss::gui::DockTitleBar*>(dock->titleBarWidget());
            REQUIRE(bar != nullptr);
            REQUIRE(!bar->accessibleName().isEmpty());
            REQUIRE(docks->docks().contains(dock));
        }
        // The View menu lists them, checked.
        for (const char* name : {"view.ports", "view.inspector", "view.send"})
        {
            QAction* action =
                window.findChild<QAction*>(QString::fromLatin1(name));
            REQUIRE(action != nullptr);
            REQUIRE(action->isChecked());
        }

        // Close Ports from its title bar; it stays closed, then comes back.
        auto* bar = qobject_cast<vss::gui::DockTitleBar*>(ports->titleBarWidget());
        bar->close_button()->click();
        QApplication::processEvents();
        QAction* ports_action =
            window.findChild<QAction*>(QStringLiteral("view.ports"));
        REQUIRE(!ports->isVisible());
        REQUIRE(!ports_action->isChecked());
        window.resize(1200, 760);
        QApplication::processEvents();
        REQUIRE(!ports->isVisible());
        ports_action->trigger();
        QApplication::processEvents();
        REQUIRE(ports->isVisible());

        // Send is a tab behind the Inspector until it is moved. It goes to
        // the left of the Monitor, and no window size puts it back.
        REQUIRE(window.tabifiedDockWidgets(inspector).contains(send));
        docks->split_beside(send, panes.monitor, drop_zone::left);
        QApplication::processEvents();
        REQUIRE(!window.tabifiedDockWidgets(inspector).contains(send));
        window.resize(980, 660);
        QApplication::processEvents();
        window.resize(1280, 800);
        QApplication::processEvents();
        REQUIRE(!window.tabifiedDockWidgets(inspector).contains(send));
        REQUIRE(rect_in(window, send).bottom() > rect_in(window, ports).bottom() -
                                                     10);

        // Inspector tabs with Ports.
        docks->tab_with(inspector, ports);
        QApplication::processEvents();
        REQUIRE(window.tabifiedDockWidgets(ports).contains(inspector));
        save_shot(window, QStringLiteral("all-panes-light.png"));
        window.close();
    }
    {
        // The arrangement comes back, and Reset layout restores the default.
        vss::gui::FakeStudioBackend backend;
        vss::gui::ShellWindow window(backend);
        const Panes panes = find_panes(window);
        show_advanced(window, panes);
        auto* ports = window.findChild<QDockWidget*>(QStringLiteral("portsDock"));
        auto* inspector =
            window.findChild<QDockWidget*>(QStringLiteral("inspectorDock"));
        auto* send = window.findChild<QDockWidget*>(QStringLiteral("sendDock"));
        REQUIRE(window.tabifiedDockWidgets(ports).contains(inspector));
        QAction* reset =
            window.findChild<QAction*>(QStringLiteral("view.resetLayout"));
        reset->trigger();
        QApplication::processEvents();
        REQUIRE(!window.tabifiedDockWidgets(ports).contains(inspector));
        REQUIRE_EQ(window.dockWidgetArea(ports), Qt::LeftDockWidgetArea);
        REQUIRE_EQ(window.dockWidgetArea(inspector), Qt::RightDockWidgetArea);
        REQUIRE_EQ(window.dockWidgetArea(send), Qt::RightDockWidgetArea);
        REQUIRE(ports->isVisible());
        REQUIRE(inspector->isVisible());
        REQUIRE(send->isVisible());
        // The Inspector has the full height, with Send as a tab behind it.
        REQUIRE(window.tabifiedDockWidgets(inspector).contains(send));
        REQUIRE(!inspector->visibleRegion().isEmpty());
        window.close();
    }
}

TEST_CASE("dock panes: dragging a tab of Qt's tab bar shows the guides too")
{
    clear_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::ShellWindow window(backend);
    const Panes panes = find_panes(window);
    show_advanced(window, panes);
    vss::gui::DockPanes* docks = window.dock_panes();
    auto* ports = window.findChild<QDockWidget*>(QStringLiteral("portsDock"));
    REQUIRE(ports != nullptr);

    // Find the tab of the Log in the bottom tab bar.
    QTabBar* bar = nullptr;
    int index = -1;
    for (QTabBar* candidate : window.findChildren<QTabBar*>())
    {
        if (!candidate->isVisible())
            continue;
        for (int tab = 0; tab < candidate->count(); ++tab)
        {
            if (candidate->tabText(tab) == QStringLiteral("Log"))
            {
                bar = candidate;
                index = tab;
            }
        }
    }
    REQUIRE(bar != nullptr);
    const QPoint local = bar->tabRect(index).center();
    const QPoint press = bar->mapToGlobal(local);
    const auto send_mouse = [&](QEvent::Type type, const QPoint& global)
    {
        QMouseEvent event(type, bar->mapFromGlobal(global), global,
                          Qt::LeftButton,
                          type == QEvent::MouseButtonRelease ? Qt::NoButton
                                                             : Qt::LeftButton,
                          Qt::NoModifier);
        QApplication::sendEvent(bar, &event);
    };
    send_mouse(QEvent::MouseButtonPress, press);
    send_mouse(QEvent::MouseMove, press + QPoint(0, -40));
    REQUIRE(docks->dragging());
    REQUIRE(docks->overlay()->isVisible());

    // Over the right guide of the Ports pane.
    const QRect rect = rect_in(window, ports);
    QRect right_guide;
    for (const auto& guide : vss::gui::pane_guides(
             rect, vss::gui::DockDropOverlay::guide_size(),
             vss::gui::DockDropOverlay::guide_gap()))
    {
        if (guide.zone == drop_zone::right)
            right_guide = guide.rect;
    }
    REQUIRE(right_guide.isValid());
    const QPoint target = centre_of(window, right_guide);
    send_mouse(QEvent::MouseMove, target);
    REQUIRE_EQ(docks->current_zone(), drop_zone::right);
    send_mouse(QEvent::MouseButtonRelease, target);
    QApplication::processEvents();
    REQUIRE(!docks->dragging());
    REQUIRE(panes.log->isVisible());
    REQUIRE(!window.tabifiedDockWidgets(ports).contains(panes.log));
    REQUIRE(rect_in(window, panes.log).left() > rect_in(window, ports).left());
}

TEST_CASE("dock panes: choosing a pane behind a tab brings it forward")
{
    clear_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::ShellWindow window(backend);
    const Panes panes = find_panes(window);
    show_advanced(window, panes);
    window.dock_panes()->tab_with(panes.log, panes.monitor);
    panes.monitor->raise();
    QApplication::processEvents();
    QAction* log_action = window.findChild<QAction*>(QStringLiteral("view.log"));
    REQUIRE(log_action->isChecked());
    REQUIRE(panes.log->visibleRegion().isEmpty());
    // It is open but behind the Monitor: the entry brings it forward.
    log_action->trigger();
    QApplication::processEvents();
    REQUIRE(log_action->isChecked());
    REQUIRE(!panes.log->visibleRegion().isEmpty());
    // Now it is showing, so the same entry closes it.
    log_action->trigger();
    QApplication::processEvents();
    REQUIRE(!log_action->isChecked());
    REQUIRE(!panes.log->isVisible());
}

TEST_CASE("dock panes: the Plot is closed until it is asked for")
{
    clear_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::ShellWindow window(backend);
    const Panes panes = find_panes(window);
    show_advanced(window, panes);
    auto* plot = window.findChild<QDockWidget*>(QStringLiteral("plotDock"));
    auto* panel = window.findChild<vss::gui::PlotPanel*>();
    QAction* action = window.findChild<QAction*>(QStringLiteral("view.plot"));
    REQUIRE(plot != nullptr);
    REQUIRE(panel != nullptr);
    REQUIRE(action != nullptr);
    REQUIRE(plot->isHidden());
    REQUIRE(!action->isChecked());

    vss::gui::gui_event event;
    event.kind = vss::event_kind::data;
    event.endpoint = 7;
    event.data = vss::gui::event_payload(QByteArrayLiteral("1\n2\n"));
    Q_EMIT backend.batch_ready({event});
    REQUIRE(panel->numbers().empty());

    action->trigger();
    QApplication::processEvents();
    REQUIRE(plot->isVisible());
    REQUIRE(!plot->visibleRegion().isEmpty());
    // The first line may have begun while the pane was closed.
    Q_EMIT backend.batch_ready({event});
    REQUIRE(!panel->numbers().empty());
    REQUIRE_EQ(panel->numbers().series().front().points.size(), std::size_t{1});
    save_shot(window, QStringLiteral("plot-light.png"));

    // Reset layout closes it again.
    window.findChild<QAction*>(QStringLiteral("view.resetLayout"))->trigger();
    QApplication::processEvents();
    REQUIRE(plot->isHidden());
    REQUIRE(!action->isChecked());
}

TEST_CASE("dock panes: no pane is squeezed below what its controls need")
{
    clear_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::ShellWindow window(backend);
    const Panes panes = find_panes(window);
    for (const QSize size : {QSize(1280, 800), QSize(960, 640)})
    {
        window.resize(size);
        window.show();
        QApplication::processEvents();
        if (!panes.advanced->isChecked())
            panes.advanced->trigger();
        QApplication::processEvents();
        // A dock given less room than its minimum spills over its neighbour,
        // which is how a title bar once covered the Stop repeat button.
        for (const char* name :
             {"portsDock", "inspectorDock", "sendDock", "monitorDock"})
        {
            auto* dock = window.findChild<QDockWidget*>(QString::fromLatin1(name));
            REQUIRE(dock != nullptr);
            REQUIRE(dock->isVisible());
            REQUIRE(dock->height() >= dock->minimumSizeHint().height());
            REQUIRE(dock->width() >= dock->minimumSizeHint().width());
        }
        // The right column has the Inspector with Send as a tab, and does not
        // overlap the Monitor.
        auto* inspector =
            window.findChild<QDockWidget*>(QStringLiteral("inspectorDock"));
        auto* send = window.findChild<QDockWidget*>(QStringLiteral("sendDock"));
        REQUIRE(window.tabifiedDockWidgets(inspector).contains(send));
        REQUIRE(!rect_in(window, inspector)
                     .intersects(rect_in(window, panes.monitor)));
    }
}

// -- the tabs of plugin panels ------------------------------------------------

namespace
{

// NOLINTNEXTLINE(bugprone-throwing-static-initialization,cert-err58-cpp)
const QString kRecorder = QStringLiteral("com.virtualserialstudio.recorder");
// NOLINTNEXTLINE(bugprone-throwing-static-initialization,cert-err58-cpp)
const QString kRecorderPanel = QStringLiteral("recorder");

void allow_plugins(vss::gui::FakeStudioBackend& backend)
{
    vss::gui::capabilities caps = backend.caps();
    caps.plugins = true;
    backend.set_capabilities(caps);
}

/// The plugin of the recorder panel while it records: something feeds it.
vss::gui::plugin_view recording_plugin()
{
    vss::gui::plugin_view plugin = vss::gui::fake_recorder_plugin();
    vss::gui::plugin_instance_view running;
    running.number = 1;
    running.point_id = plugin.adds.front().type_id;
    plugin.instances.push_back(running);
    return plugin;
}

QMenu* panes_menu(vss::gui::ShellWindow& window)
{
    return window.findChild<QMenu*>(QStringLiteral("panesMenu"));
}

} // namespace

TEST_CASE("plugin panel docks: only an available plugin that declares a panel "
          "has a tab and a View entry")
{
    clear_settings();
    vss::gui::FakeStudioBackend backend;
    allow_plugins(backend);
    auto& host = backend.fake_plugins();
    vss::gui::plugin_view plain = vss::gui::fake_plugin_samples().front();
    plain.state = vss::gui::plugin_state::available;
    host.set_plugins({plain, recording_plugin()});
    host.flush();
    vss::gui::ShellWindow window(backend);
    const Panes panes = find_panes(window);
    show_advanced(window, panes);

    QDockWidget* dock = window.plugin_panel_dock(kRecorder, kRecorderPanel);
    REQUIRE(dock != nullptr);
    // In the bottom area with the Monitor, moved like any pane, and open
    // while something feeds it: nobody has to find it in Plugins first.
    REQUIRE_EQ(window.dockWidgetArea(dock),
               window.dockWidgetArea(panes.monitor));
    REQUIRE(window.dock_panes()->docks().contains(dock));
    REQUIRE_EQ(dock->windowTitle(), QStringLiteral("Recorder"));
    REQUIRE(dock->isVisible());
    // It is a tab beside the Monitor, and the Monitor stays in front.
    REQUIRE(window.tabifiedDockWidgets(panes.monitor).contains(dock));
    REQUIRE(!panes.monitor->visibleRegion().isEmpty());
    QAction* action = window.plugin_panel_action(kRecorder, kRecorderPanel);
    REQUIRE(action != nullptr);
    REQUIRE(action->isCheckable());
    REQUIRE(action->isChecked());
    REQUIRE_EQ(action->text(), QStringLiteral("Recorder"));
    REQUIRE(panes_menu(window)->actions().contains(action));
    // The plugin is told once that its panel is open.
    REQUIRE(host.panel_open(kRecorder, kRecorderPanel));
    REQUIRE_EQ(host.panel_requests().size(), std::size_t{1});
    // The plugin with no panel has no tab.
    REQUIRE(window.plugin_panel_dock(plain.id, kRecorderPanel) == nullptr);
    REQUIRE(window.plugin_panel_page(kRecorder, kRecorderPanel) != nullptr);

    // Closing it from its title bar sends panel.close.
    auto* bar = qobject_cast<vss::gui::DockTitleBar*>(dock->titleBarWidget());
    REQUIRE(bar != nullptr);
    bar->close_button()->click();
    QApplication::processEvents();
    REQUIRE(!dock->isVisible());
    REQUIRE(!action->isChecked());
    REQUIRE(!host.panel_open(kRecorder, kRecorderPanel));

    // The plugin stops: the tab and the entry go. They return with it, and a
    // panel the user closed stays closed.
    host.change(kRecorder, [](vss::gui::plugin_view& plugin)
                { plugin.state = vss::gui::plugin_state::stopped; });
    host.flush();
    QApplication::processEvents();
    REQUIRE(window.plugin_panel_dock(kRecorder, kRecorderPanel) == nullptr);
    REQUIRE(!panes_menu(window)->actions().contains(action));
    host.change(kRecorder, [](vss::gui::plugin_view& plugin)
                { plugin.state = vss::gui::plugin_state::available; });
    host.flush();
    QApplication::processEvents();
    dock = window.plugin_panel_dock(kRecorder, kRecorderPanel);
    REQUIRE(dock != nullptr);
    REQUIRE(panes_menu(window)->actions().contains(action));
    REQUIRE(!action->isChecked());
    REQUIRE(!dock->isVisible());
    REQUIRE(!host.panel_open(kRecorder, kRecorderPanel));

    // The View entry opens it again.
    action->trigger();
    QApplication::processEvents();
    REQUIRE(dock->isVisible());
    REQUIRE(host.panel_open(kRecorder, kRecorderPanel));
    window.close();
}

TEST_CASE("plugin panel docks: a panel has a tab while something feeds it or "
          "the user keeps it open, and the Panels button lists every panel")
{
    clear_settings();
    const auto feed = [](vss::gui::FakePluginBackend& host, bool on)
    {
        host.change(kRecorder,
                    [on](vss::gui::plugin_view& plugin)
                    {
                        plugin.instances.clear();
                        if (on)
                            plugin.instances = recording_plugin().instances;
                    });
        host.flush();
        QApplication::processEvents();
    };
    {
        vss::gui::FakeStudioBackend backend;
        allow_plugins(backend);
        auto& host = backend.fake_plugins();
        host.set_plugins({vss::gui::fake_recorder_plugin()});
        host.flush();
        vss::gui::ShellWindow window(backend);
        const Panes panes = find_panes(window);
        show_advanced(window, panes);
        QDockWidget* dock = window.plugin_panel_dock(kRecorder, kRecorderPanel);
        QAction* action = window.plugin_panel_action(kRecorder, kRecorderPanel);
        REQUIRE(dock != nullptr);
        REQUIRE(action != nullptr);

        // Nothing feeds it: no tab, and the plugin is not asked for a view.
        REQUIRE(!action->isChecked());
        REQUIRE(!dock->isVisible());
        REQUIRE(!host.panel_open(kRecorder, kRecorderPanel));

        // It comes with the first part, behind the front tab, and goes with
        // the last one.
        feed(host, true);
        REQUIRE(action->isChecked());
        REQUIRE(dock->isVisible());
        REQUIRE(!panes.monitor->visibleRegion().isEmpty());
        REQUIRE(host.panel_open(kRecorder, kRecorderPanel));
        feed(host, false);
        REQUIRE(!action->isChecked());
        REQUIRE(!dock->isVisible());
        REQUIRE(!host.panel_open(kRecorder, kRecorderPanel));

        // While it is looked at, it does not go.
        feed(host, true);
        dock->raise();
        QApplication::processEvents();
        feed(host, false);
        REQUIRE(dock->isVisible());
        action->trigger();
        QApplication::processEvents();
        REQUIRE(!dock->isVisible());

        // The Panels button has it under the kind of its plugin, and what is
        // opened there stays without anything that feeds it.
        // It stands after the last tab, and the one of the status bar is only
        // there while the row of tabs has no room for it.
        auto* button =
            window.findChild<QToolButton*>(QStringLiteral("tabPanelsButton"));
        auto* spare =
            window.findChild<QPushButton*>(QStringLiteral("panelsButton"));
        REQUIRE(button != nullptr);
        REQUIRE(spare != nullptr);
        QApplication::processEvents();
        REQUIRE(button->isVisible());
        REQUIRE(!spare->isVisible());
        Q_EMIT button->menu()->aboutToShow();
        REQUIRE_EQ(button->menu()->actions().size(), qsizetype{2});
        REQUIRE(button->menu()->actions().front()->isSeparator());
        REQUIRE(button->menu()->actions().back() == action);
        action->trigger();
        QApplication::processEvents();
        REQUIRE(dock->isVisible());
        panes.advanced->trigger();
        // The button follows the row of tabs in the next round.
        QApplication::processEvents();
        QApplication::processEvents();
        REQUIRE(!button->isVisible());
        REQUIRE(!spare->isVisible());
        panes.advanced->trigger();
        QApplication::processEvents();
        window.close();
    }
    {
        // The next run has it open again, and Reset layout closes it.
        vss::gui::FakeStudioBackend backend;
        allow_plugins(backend);
        auto& host = backend.fake_plugins();
        host.set_plugins({vss::gui::fake_recorder_plugin()});
        host.flush();
        vss::gui::ShellWindow window(backend);
        const Panes panes = find_panes(window);
        show_advanced(window, panes);
        QDockWidget* dock = window.plugin_panel_dock(kRecorder, kRecorderPanel);
        REQUIRE(dock != nullptr);
        REQUIRE(dock->isVisible());
        window.findChild<QAction*>(QStringLiteral("view.resetLayout"))
            ->trigger();
        QApplication::processEvents();
        REQUIRE(!dock->isVisible());
        REQUIRE(!host.panel_open(kRecorder, kRecorderPanel));
        window.close();
    }
}

TEST_CASE("plugin panel docks: opening a panel from Simple mode goes to "
          "Advanced and the tab is hidden again in Simple")
{
    clear_settings();
    vss::gui::FakeStudioBackend backend;
    allow_plugins(backend);
    backend.fake_plugins().set_plugins({recording_plugin()});
    backend.fake_plugins().flush();
    vss::gui::ShellWindow window(backend);
    const Panes panes = find_panes(window);
    window.resize(1280, 800);
    window.show();
    QApplication::processEvents();
    REQUIRE(!panes.advanced->isChecked());
    // The panel is open from the start, but Simple mode shows no tabs.
    QDockWidget* dock = window.plugin_panel_dock(kRecorder, kRecorderPanel);
    REQUIRE(dock != nullptr);
    REQUIRE(!dock->isVisible());
    REQUIRE(backend.fake_plugins().panel_open(kRecorder, kRecorderPanel));

    window.open_plugin_panel(kRecorder, kRecorderPanel);
    QApplication::processEvents();
    REQUIRE(panes.advanced->isChecked());
    REQUIRE(dock->isVisible());
    REQUIRE(backend.fake_plugins().panel_open(kRecorder, kRecorderPanel));

    // Back in Simple the tab is hidden, but the panel was not closed: the
    // plugin is not told, and the tab returns in Advanced.
    panes.advanced->trigger();
    QApplication::processEvents();
    REQUIRE(!panes.advanced->isChecked());
    REQUIRE(!dock->isVisible());
    REQUIRE(backend.fake_plugins().panel_open(kRecorder, kRecorderPanel));
    panes.advanced->trigger();
    QApplication::processEvents();
    REQUIRE(dock->isVisible());

    // A panel that does not exist says so and changes nothing.
    window.open_plugin_panel(kRecorder, QStringLiteral("nothing"));
    REQUIRE_EQ(backend.fake_plugins().panel_requests().size(), std::size_t{1});
    window.close();
}

TEST_CASE("plugin panel docks: the closed panels are saved with the layout and "
          "Reset layout opens them")
{
    clear_settings();
    {
        vss::gui::FakeStudioBackend backend;
        allow_plugins(backend);
        backend.fake_plugins().set_plugins({recording_plugin()});
        backend.fake_plugins().flush();
        vss::gui::ShellWindow window(backend);
        const Panes panes = find_panes(window);
        show_advanced(window, panes);
        window.open_plugin_panel(kRecorder, kRecorderPanel);
        QApplication::processEvents();
        QDockWidget* dock = window.plugin_panel_dock(kRecorder, kRecorderPanel);
        REQUIRE(dock != nullptr);
        window.dock_panes()->split_beside(dock, panes.monitor,
                                          drop_zone::right);
        QApplication::processEvents();
        // Beside the Monitor, not behind it, so its View entry closes it.
        QAction* action = window.plugin_panel_action(kRecorder, kRecorderPanel);
        REQUIRE(action != nullptr);
        action->trigger();
        QApplication::processEvents();
        REQUIRE(!dock->isVisible());
        window.close();
        QApplication::processEvents();
    }
    {
        // The next run: the plugin is seen after the window, as it is in
        // life, and the panel that was closed stays closed.
        vss::gui::FakeStudioBackend backend;
        allow_plugins(backend);
        vss::gui::ShellWindow window(backend);
        const Panes panes = find_panes(window);
        show_advanced(window, panes);
        REQUIRE(window.plugin_panel_dock(kRecorder, kRecorderPanel) == nullptr);
        backend.fake_plugins().set_plugins({recording_plugin()});
        backend.fake_plugins().flush();
        QApplication::processEvents();
        QDockWidget* dock = window.plugin_panel_dock(kRecorder, kRecorderPanel);
        REQUIRE(dock != nullptr);
        REQUIRE(!dock->isVisible());
        REQUIRE(!backend.fake_plugins().panel_open(kRecorder, kRecorderPanel));

        // Reset layout puts it back as a tab beside the Monitor, open.
        QAction* reset =
            window.findChild<QAction*>(QStringLiteral("view.resetLayout"));
        reset->trigger();
        QApplication::processEvents();
        REQUIRE_EQ(window.dockWidgetArea(dock),
                   window.dockWidgetArea(panes.monitor));
        REQUIRE(window.tabifiedDockWidgets(panes.monitor).contains(dock));
        REQUIRE(dock->isVisible());
        REQUIRE(backend.fake_plugins().panel_open(kRecorder, kRecorderPanel));
        window.close();
    }
    // A layout that names a panel whose plugin is gone is applied without it.
    {
        vss::gui::FakeStudioBackend backend;
        vss::gui::ShellWindow window(backend);
        const Panes panes = find_panes(window);
        show_advanced(window, panes);
        REQUIRE(window.tabifiedDockWidgets(panes.monitor).contains(panes.log));
        window.close();
    }
}
