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

#include <QString>
#include <QStringList>

#include <functional>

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
