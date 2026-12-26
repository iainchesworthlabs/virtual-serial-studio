//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The `pro:` journeys: the window on the real engine and the real plugin host,
// with the Pro plugins built from source (pro_rig.hpp says how they are made
// official with a test key). They cover Part B of the end-to-end test script:
// the licence states first (B2, B7). Without VSS_UI_PRO_PLUGINS every journey
// here is skipped.
//

#include "pro_rig.hpp"
#include "ui_harness.hpp"

#include "backend/licence_view.hpp"
#include "shell/status_bar.hpp"
#include "support/plugins_dialog.hpp"
#include "widgets/chips.hpp"

#include <QHostAddress>
#include <QJsonArray>
#include <QString>
#include <QStringList>
#include <QTcpServer>
#include <QTimer>

#include <functional>
#include <initializer_list>

using namespace vss::gui;
using namespace vss::gui::ui;

namespace
{

/// A plugin starts, or is judged, on the host's own threads, and an official
/// one asks for the licence file first: give it time on a slow machine.
constexpr int plugin_wait_ms = 30000;

/// Waits until every plugin of the folder is in `state`, or fails with the
/// state of each.
void require_every_plugin(pro::Rig& rig, plugin_state state, const char* what)
{
    const QStringList ids = pro::plugin_ids();
    try
    {
        wait_for(
            what,
            [&rig, &ids, state]
            {
                for (const QString& id : ids)
                {
                    const auto view = rig.plugin(id);
                    if (!view || view->state != state)
                        return false;
                }
                return true;
            },
            plugin_wait_ms);
    }
    catch (const vss_test::failure&)
    {
        throw vss_test::failure(std::string(what) + ": " +
                                rig.describe_plugins().toStdString());
    }
}

void require_plugin(pro::Rig& rig, const QString& id, plugin_state state,
                    const char* what)
{
    try
    {
        wait_for(
            what,
            [&rig, &id, state]
            {
                const auto view = rig.plugin(id);
                return view && view->state == state;
            },
            plugin_wait_ms);
    }
    catch (const vss_test::failure&)
    {
        throw vss_test::failure(std::string(what) + ": " +
                                rig.describe_plugins().toStdString());
    }
}

/// Every plugin of the folder is official: the test key signed it, and the
/// host took that key as the official one.
void require_all_official(pro::Rig& rig)
{
    for (const QString& id : pro::plugin_ids())
    {
        const auto view = rig.plugin(id);
        if (!view || view->trust != plugin_trust::official)
            throw vss_test::failure(
                id.toStdString() + " is not official: " +
                rig.describe_plugins().toStdString());
    }
}

/// Opens Tools, Plugins and hands the page to `look`, then closes it.
void look_at_plugins_page(Session& s,
                          const std::function<void(support::PluginsDialog*)>&
                              look)
{
    s.pilot().expect_type<support::PluginsDialog>(
        "the Plugins page",
        [look](QWidget* widget)
        {
            auto* page = qobject_cast<support::PluginsDialog*>(widget);
            look(page);
            page->reject();
        });
    choose_menu(s, QStringLiteral("Tools"), QStringLiteral("Plugins..."));
    s.settle();
}

QString chip_text(support::PluginsDialog* page, const QString& id)
{
    StatusChip* chip = page->row_chip(id);
    return chip == nullptr ? QString() : chip->text();
}

} // namespace

TEST_CASE("pro: with no licence every Pro plugin waits for one")
{
    pro::skip_without_plugins();
    pro::Rig rig;
    Session s("pro: with no licence every Pro plugin waits for one",
              rig.backend(), Session::mode::advanced);

    s.step(QStringLiteral("the host reads the plugins: each is official"));
    require_every_plugin(rig, plugin_state::needs_licence,
                         "every plugin to need a licence");
    require_all_official(rig);

    s.step(QStringLiteral("the status bar says a licence is needed"));
    auto* bar = s.window().findChild<StatusBar*>();
    REQUIRE(bar != nullptr);
    s.settle();
    REQUIRE(bar->plugin_chip()->isVisibleTo(&s.window()));
    REQUIRE_EQ(bar->plugin_chip()->chip()->text(),
               QStringLiteral("Needs a licence"));

    s.step(QStringLiteral("open Tools, Plugins: each row says Needs a licence"));
    QStringList wrong;
    look_at_plugins_page(
        s,
        [&wrong](support::PluginsDialog* page)
        {
            for (const QString& id : pro::plugin_ids())
            {
                const QString text = chip_text(page, id);
                if (text != QStringLiteral("Needs a licence"))
                    wrong << id + QStringLiteral(": '") + text +
                                 QStringLiteral("'");
            }
        });
    if (!wrong.isEmpty())
        throw vss_test::failure("rows that do not say Needs a licence: " +
                                wrong.join(QStringLiteral(", ")).toStdString());
    s.finish();
}

TEST_CASE("pro: importing a licence starts every Pro plugin without a "
          "restart, and importing it again changes nothing")
{
    pro::skip_without_plugins();
    pro::Rig rig;
    Session s("pro: importing a licence starts every Pro plugin",
              rig.backend(), Session::mode::advanced);
    require_every_plugin(rig, plugin_state::needs_licence,
                         "every plugin to need a licence");

    s.step(QStringLiteral("import a full Pro licence"));
    const QString file =
        rig.licence_file(pro::full_licence(), "full.vsslicense");
    const licence_import_result first = rig.backend().import_licence(file);
    REQUIRE(first.outcome == licence_import_outcome::imported);
    s.settle();

    s.step(QStringLiteral("every plugin starts, with no restart"));
    require_every_plugin(rig, plugin_state::available,
                         "every plugin to start");
    auto* bar = s.window().findChild<StatusBar*>();
    REQUIRE(bar != nullptr);
    s.settle();
    REQUIRE(bar->plugin_chip()->chip()->text() !=
            QStringLiteral("Needs a licence"));

    s.step(QStringLiteral("import the same file again"));
    const licence_import_result again = rig.backend().import_licence(file);
    REQUIRE(again.outcome == licence_import_outcome::already_installed);
    s.settle();
    require_every_plugin(rig, plugin_state::available,
                         "every plugin to keep running");
    s.finish();
}

TEST_CASE("pro: a licence for one plugin starts that plugin only")
{
    pro::skip_without_plugins();
    const QStringList ids = pro::plugin_ids();
    const QString chosen = ids.front();
    pro::Rig rig;
    Session s("pro: a licence for one plugin starts that plugin only",
              rig.backend(), Session::mode::advanced);
    require_every_plugin(rig, plugin_state::needs_licence,
                         "every plugin to need a licence");

    s.step(QStringLiteral("import a licence that names one plugin"));
    const licence_import_result result = rig.backend().import_licence(
        rig.licence_file(pro::single_plugin_licence(chosen), "one.vsslicense"));
    REQUIRE(result.outcome == licence_import_outcome::imported);
    s.settle();

    s.step(QStringLiteral("that plugin starts; the others still wait"));
    require_plugin(rig, chosen, plugin_state::available,
                   "the licensed plugin to start");
    for (const QString& id : ids)
    {
        if (id != chosen)
            require_plugin(rig, id, plugin_state::needs_licence,
                           "the other plugins to keep waiting");
    }
    s.finish();
}

TEST_CASE("pro: a tampered licence is refused and starts nothing")
{
    pro::skip_without_plugins();
    pro::Rig rig;
    Session s("pro: a tampered licence is refused and starts nothing",
              rig.backend(), Session::mode::advanced);
    require_every_plugin(rig, plugin_state::needs_licence,
                         "every plugin to need a licence");

    s.step(QStringLiteral("import a licence changed after it was signed"));
    const licence_import_result result = rig.backend().import_licence(
        rig.licence_file(pro::full_licence(), "tampered.vsslicense", true));
    REQUIRE(result.outcome == licence_import_outcome::not_valid);
    s.settle();
    require_every_plugin(rig, plugin_state::needs_licence,
                         "every plugin to keep waiting");
    s.finish();
}

namespace
{

/// An address of this computer that nothing listens on now.
QString free_address()
{
    QTcpServer probe;
    REQUIRE(probe.listen(QHostAddress::LocalHost));
    return QStringLiteral("127.0.0.1:%1").arg(probe.serverPort());
}

/// One made-up Jandy AquaLink frame as it is on the wire.
QByteArray aqualink_frame(int to, int command,
                          std::initializer_list<int> data = {})
{
    QByteArray frame;
    int sum = 0;
    const auto add = [&frame, &sum](int byte)
    {
        frame.append(static_cast<char>(byte));
        sum += byte;
    };
    add(0x10);
    add(0x02);
    add(to);
    add(command);
    for (const int byte : data)
        add(byte);
    frame.append(static_cast<char>(sum & 0xFF));
    frame.append(static_cast<char>(0x10));
    frame.append(static_cast<char>(0x03));
    return frame;
}

/// The first panel of the plugin, as the host has it now.
plugin_panel_decl first_panel(pro::Rig& rig, const QString& id)
{
    const auto view = rig.plugin(id);
    REQUIRE(view.has_value());
    REQUIRE(!view->panels.empty());
    return view->panels.front();
}

/// How often the device in the first row was asked, as Bus health shows it.
int requests_shown(const plugin_panel_decl& panel)
{
    for (const plugin_panel_list& list : panel.view.lists)
    {
        if (list.id == QLatin1String("devices") && !list.rows.empty())
            return list.rows.front().cells.value(1).toInt();
    }
    return 0;
}

} // namespace

TEST_CASE("pro: Studio takes the first view of every panel")
{
    pro::skip_without_plugins();
    pro::Rig rig;
    REQUIRE(rig.backend()
                .import_licence(
                    rig.licence_file(pro::full_licence(), "pro.vsslicense"))
                .outcome == licence_import_outcome::imported);
    require_every_plugin(rig, plugin_state::available,
                         "every licensed plugin to start");
    for (const QString& id : pro::plugin_ids())
    {
        const auto view = rig.plugin(id);
        REQUIRE(view.has_value());
        for (const plugin_panel_decl& panel : view->panels)
            rig.plugins().open_panel(id, panel.id);
    }
    wait_for(
        "a view of every panel",
        [&rig]
        {
            for (const QString& id : pro::plugin_ids())
            {
                const auto view = rig.plugin(id);
                for (const plugin_panel_decl& panel : view->panels)
                {
                    if (!panel.refused.isEmpty())
                        throw vss_test::failure(
                            (id + QStringLiteral(": ") + panel.refused)
                                .toStdString());
                    if (!panel.has_view)
                        return false;
                }
            }
            return true;
        },
        plugin_wait_ms);
}

TEST_CASE("pro: Bus health measures an AquaLink bus, also after the port has "
          "another address and another name")
{
    pro::skip_without_plugins();
    const QString health = QStringLiteral("com.virtualserialstudio.bus-health");
    if (!pro::plugin_ids().contains(health))
        VSS_SKIP("Bus health is not in the plugin folder");

    // Two device servers with a made-up bus behind each.
    vss::studio devices{vss::studio_options{}};
    EngineStudioBackend servers(devices);
    const QString first = free_address();
    const auto one = servers.attach_network_alone(
        QStringLiteral("one"), QStringLiteral("rfc2217-listen://") + first, {},
        false);
    REQUIRE(one.has_value());
    const QString second = free_address();
    const auto two = servers.attach_network_alone(
        QStringLiteral("two"), QStringLiteral("rfc2217-listen://") + second, {},
        false);
    REQUIRE(two.has_value());

    pro::Rig rig;
    StudioBackend& studio = rig.backend();
    REQUIRE(studio
                .import_licence(
                    rig.licence_file(pro::full_licence(), "pro.vsslicense"))
                .outcome == licence_import_outcome::imported);
    require_plugin(rig, health, plugin_state::available, "Bus health to start");
    const auto port = studio.attach_network_alone(
        QStringLiteral("network"), QStringLiteral("rfc2217://") + first, {},
        false);
    REQUIRE(port.has_value());

    // The controller is at the device server, and the simulated device
    // answers through Studio's port.
    bool ask = true;
    int turn = 0;
    QTimer bus;
    QObject::connect(
        &bus, &QTimer::timeout, &studio,
        [&]
        {
            const int step = ++turn % 8;
            if (ask)
            {
                const QByteArray request =
                    aqualink_frame(0x33, 0x02, {step, 0x03});
                static_cast<void>(servers.send(one->port, request));
                static_cast<void>(servers.send(two->port, request));
            }
            else
            {
                static_cast<void>(studio.send(
                    port->port, aqualink_frame(0x00, 0x01, {0, step})));
            }
            ask = !ask;
        });
    bus.start(20);

    const plugin_panel_decl panel = first_panel(rig, health);
    const auto show = [&](const QString& name)
    {
        rig.plugins().panel_event(
            health, panel.id, plugin_panel_event_kind::place,
            panel.place_actions.front().id, QJsonArray{name}, {});
    };
    const auto counts_on = [&](const char* what)
    {
        const int before = requests_shown(first_panel(rig, health));
        wait_for(
            what,
            [&]
            {
                const plugin_panel_decl now = first_panel(rig, health);
                if (!now.refused.isEmpty())
                    throw vss_test::failure("Studio refused the view: " +
                                            now.refused.toStdString());
                return requests_shown(now) > before + 5;
            },
            plugin_wait_ms);
    };
    rig.plugins().open_panel(health, panel.id);
    show(QStringLiteral("network"));
    // The place is known to plugins a moment after the port is made.
    wait_for("the port to be a place",
             [&] {
                 return rig.plugins().place_names().contains(
                     QStringLiteral("network"));
             });
    rig.plugins().add_instance(
        health, QStringLiteral("bus-health"),
        {{QStringLiteral("place"), QStringLiteral("network")},
         {QStringLiteral("protocol"), QStringLiteral("aqualink")}});
    counts_on("Bus health to count the requests");

    REQUIRE(studio
                .set_network_address(
                    port->port, QStringLiteral("rfc2217://") + second, false)
                .has_value());
    counts_on("Bus health to go on at the new address");

    REQUIRE(studio.rename_port(port->port, QStringLiteral("pool")).has_value());
    show(QStringLiteral("pool"));
    wait_for(
        "Bus health to go on under the new name",
        [&]
        {
            const auto view = rig.plugin(health);
            return view && view->instances.size() == 1 &&
                   view->instances.front().places ==
                       QStringList{QStringLiteral("pool")} &&
                   requests_shown(view->panels.front()) > 5;
        },
        plugin_wait_ms);
    bus.stop();
}
