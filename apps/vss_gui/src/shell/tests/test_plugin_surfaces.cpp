//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Where the rest of Studio shows plugins
// (docs/gui-design/docs/screens/10-plugins.md): the toolbox tiles, the notes
// on the ports that a plugin provides, the notices at the top of the window,
// the chip in the status bar and the link in the Licence dialog. Every state
// is made with the fake plugin backend.  The last group is a plugin's fixture
// type on the canvas: what is offered, what a port is told about its part, and
// what a setup makes when it is read.
//

#include "qt_wait.hpp"
#include "test_framework.hpp"

#include "backend/fake_plugin_backend.hpp"
#include "backend/fake_studio_backend.hpp"
#include "backend/plugin_backend.hpp"
#include "flows/decode_dialog.hpp"
#include "panes/inspector_panel.hpp"
#include "panes/ports_panel.hpp"
#include "shell/canvas_controller.hpp"
#include "shell/plugin_notice.hpp"
#include "shell/shell_window.hpp"
#include "shell/status_bar.hpp"
#include "support/analysis_strip.hpp"
#include "support/bundle_settings_form.hpp"
#include "support/licence_dialog.hpp"
#include "support/licence_text.hpp"
#include "support/plugin_panel.hpp"
#include "support/plugin_parts.hpp"
#include "support/plugins_dialog.hpp"
#include "support/running_setup.hpp"
#include "topology/toolbox.hpp"
#include "topology/topology_view.hpp"
#include "widgets/controls.hpp"
#include "widgets/notes.hpp"
#include "widgets/port_menu.hpp"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QJsonArray>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>

#include <cmath>
#include <optional>
#include <vector>

using namespace vss::gui;
using namespace vss::gui::support;

namespace
{

void settle()
{
    for (int round = 0; round < 4; ++round)
        QApplication::processEvents();
}

plugin_view sample_of(const char* id)
{
    for (const plugin_view& each : fake_plugin_samples())
    {
        if (each.id == QString::fromLatin1(id))
            return each;
    }
    return {};
}

plugin_snapshot all_samples()
{
    plugin_snapshot snapshot;
    snapshot.plugins = fake_plugin_samples();
    return snapshot;
}

plugin_part fixture_part(const char* id)
{
    plugin_part part;
    part.plugin_id = QString::fromLatin1(id);
    part.type_name = QStringLiteral("Meter");
    part.target_name = QStringLiteral("meter-1");
    return part;
}

QString licence_sentence()
{
    return reason_sentence(vss::license::reason::no_licence,
                           vss::license::no_licence());
}

} // namespace

// -- toolbox ------------------------------------------------------------------

TEST_CASE("plugin tiles: a host that takes the messages of a fixture enables "
          "the tile, and one that does not says why")
{
    // The host serves the messages of a fixture: the tile of a fixture type
    // that is available can be used, and says what it is.
    const std::vector<plugin_tile_text> ready =
        plugin_toolbox_tiles(all_samples(), true);
    REQUIRE(!ready.empty());
    bool usable = false;
    for (const plugin_tile_text& each : ready)
    {
        if (!each.enabled)
            continue;
        usable = true;
        REQUIRE(each.reason.isEmpty());
        REQUIRE(each.tooltip.contains(each.label));
        REQUIRE(each.accessible_description.contains(QStringLiteral("plugin")));
        REQUIRE(each.accessible_name ==
                each.label + QStringLiteral(", plugin"));
    }
    // One of the samples is available, so its tile is enabled.
    REQUIRE(usable);

    // Without it the same tiles are there, each with the reason where its
    // description would be: what the user chose to have is never hidden.
    const std::vector<plugin_tile_text> off =
        plugin_toolbox_tiles(all_samples(), false);
    REQUIRE_EQ(off.size(), ready.size());
    bool told = false;
    for (std::size_t i = 0; i < off.size(); ++i)
    {
        REQUIRE_EQ(off[i].label, ready[i].label);
        if (ready[i].enabled)
        {
            REQUIRE(!off[i].enabled);
            REQUIRE(!off[i].reason.isEmpty());
            REQUIRE_EQ(off[i].tooltip, off[i].reason);
            REQUIRE_EQ(off[i].accessible_description, off[i].reason);
            told = told || off[i].reason.contains(QStringLiteral("fixture"));
        }
    }
    // The tile that would have been enabled names the missing host.
    REQUIRE(told);
}

TEST_CASE("decoders: a decoder is offered with its place and a plugin that "
          "cannot run now is listed with the reason")
{
    plugin_snapshot snapshot = all_samples();
    plugin_view decoder = snapshot.plugins.front();
    decoder.state = plugin_state::available;
    decoder.adds.clear();
    plugin_addition one;
    one.kind = plugin_addition_kind::link_behaviour;
    one.type_name = QStringLiteral("Modbus RTU");
    one.type_id = QStringLiteral("modbus-rtu");
    one.decoder = true;
    plugin_parameter_ask place;
    place.id = QStringLiteral("place");
    place.label = QStringLiteral("Place");
    place.place_name = true;
    one.asks.push_back(place);
    decoder.adds.push_back(one);
    plugin_addition other = one;
    other.type_name = QStringLiteral("Needs more");
    other.type_id = QStringLiteral("more");
    plugin_parameter_ask extra;
    extra.id = QStringLiteral("file");
    extra.label = QStringLiteral("File");
    other.asks.push_back(extra);
    decoder.adds.push_back(other);
    snapshot.plugins = {decoder};

    const auto choices = decoder_choices(snapshot);
    REQUIRE_EQ(choices.size(), std::size_t{2});
    REQUIRE_EQ(choices[0].type_name, QStringLiteral("Modbus RTU"));
    REQUIRE(choices[0].usable);
    REQUIRE_EQ(choices[0].place_setting, QStringLiteral("place"));
    REQUIRE(choices[0].settings.empty());
    // Another setting with no default is asked for, and must be given.
    REQUIRE_EQ(choices[1].type_name, QStringLiteral("Needs more"));
    REQUIRE(choices[1].usable);
    REQUIRE_EQ(choices[1].settings.size(), std::size_t{1});
    REQUIRE_EQ(choices[1].settings[0].id, QStringLiteral("file"));
    REQUIRE(choices[1].settings[0].required);

    // One that Studio cannot ask for is set up in Plugins.
    snapshot.plugins[0].adds[1].needs_settings = true;
    REQUIRE(!decoder_choices(snapshot)[1].usable);
    REQUIRE(decoder_choices(snapshot)[1].reason.contains(
        QStringLiteral("Plugins")));

    snapshot.plugins[0].state = plugin_state::starting;
    const auto starting = decoder_choices(snapshot);
    REQUIRE_EQ(starting.size(), std::size_t{2});
    REQUIRE(!starting[0].usable);
    REQUIRE(starting[0].reason.contains(QStringLiteral("starting")));

    snapshot.plugins[0].state = plugin_state::off;
    REQUIRE(decoder_choices(snapshot).empty());
}

TEST_CASE("decoders: a decoder that names no place setting is given `place`")
{
    plugin_snapshot snapshot = all_samples();
    plugin_view decoder = snapshot.plugins.front();
    decoder.state = plugin_state::available;
    decoder.adds.clear();
    plugin_addition one;
    one.kind = plugin_addition_kind::link_behaviour;
    one.type_name = QStringLiteral("Modbus RTU");
    one.type_id = QStringLiteral("modbus-rtu");
    one.decoder = true;
    decoder.adds.push_back(one);
    snapshot.plugins = {decoder};

    const auto choices = decoder_choices(snapshot);
    REQUIRE_EQ(choices.size(), std::size_t{1});
    REQUIRE(choices[0].usable);
    REQUIRE_EQ(choices[0].place_setting, QStringLiteral("place"));
}

TEST_CASE("decoders: a decoder that reads the port already is not offered for "
          "it again, and another decoder is")
{
    plugin_view plugin = all_samples().plugins.front();
    plugin.state = plugin_state::available;
    plugin.adds.clear();
    plugin.instances.clear();
    for (const char* name : {"Aqualink", "Modbus"})
    {
        plugin_addition one;
        one.kind = plugin_addition_kind::link_behaviour;
        one.type_name = QString::fromLatin1(name);
        one.type_id = one.type_name.toLower();
        one.decoder = true;
        one.max_instances = 2;
        plugin.adds.push_back(one);
    }
    plugin_instance_view reading;
    reading.number = 7;
    reading.point_id = QStringLiteral("aqualink");
    reading.point_name = QStringLiteral("Aqualink");
    reading.places = {QStringLiteral("bus")};
    reading.state = plugin_instance_state::running;
    reading.decoder = true;
    plugin.instances.push_back(reading);
    plugin_snapshot snapshot;
    snapshot.plugins = {plugin};

    const auto again = decoder_choices_for(snapshot, QStringLiteral("bus"));
    REQUIRE_EQ(again.size(), std::size_t{2});
    REQUIRE(!again[0].usable);
    REQUIRE_EQ(again[0].reason,
               QStringLiteral("bus is already decoded as Aqualink."));
    REQUIRE(again[1].usable);

    // The question starts on the decoder that can be started.
    vss::gui::decode_question question;
    question.place = QStringLiteral("bus");
    question.choices = again;
    vss::gui::DecodeDialog dialog(question);
    REQUIRE(dialog.chosen() != nullptr);
    REQUIRE_EQ(dialog.chosen()->type_id, QStringLiteral("modbus"));
    // The other one is there, cannot be chosen and says why.
    REQUIRE(!dialog.select(plugin.id + QStringLiteral("/aqualink")));
    REQUIRE_EQ(dialog.chosen()->type_id, QStringLiteral("modbus"));
    REQUIRE(dialog.start_button()->isEnabled());
    // With nothing left to start, the window says why.
    question.choices.pop_back();
    vss::gui::DecodeDialog none(question);
    REQUIRE(none.chosen() == nullptr);
    REQUIRE(!none.start_button()->isEnabled());

    // Another port has no decoder yet.
    REQUIRE(decoder_choices_for(snapshot, QStringLiteral("spare"))[0].usable);

    // "Change..." takes the decoder away first, so it may be chosen again,
    // unless a second one reads the port too.
    REQUIRE(
        decoder_choices_for(snapshot, QStringLiteral("bus"), plugin.id, 7)[0]
            .usable);
    reading.number = 8;
    snapshot.plugins[0].instances.push_back(reading);
    REQUIRE(
        !decoder_choices_for(snapshot, QStringLiteral("bus"), plugin.id, 7)[0]
             .usable);
}

namespace
{

plugin_addition decoder_named(const char* id, const char* name,
                              const char* about)
{
    plugin_addition one;
    one.kind = plugin_addition_kind::link_behaviour;
    one.type_id = QString::fromLatin1(id);
    one.type_name = QString::fromLatin1(name);
    one.description = QString::fromLatin1(about);
    one.decoder = true;
    one.max_instances = 4;
    return one;
}

plugin_view decoders_of(const char* id, const char* name,
                        std::vector<plugin_addition> adds)
{
    plugin_view plugin;
    plugin.id = QString::fromLatin1(id);
    plugin.name = QString::fromLatin1(name);
    plugin.state = plugin_state::available;
    plugin.theme = plugin_theme::decode;
    plugin.adds = std::move(adds);
    return plugin;
}

/// A plugin whose tool looks at a whole port, with a panel and a protocol to
/// choose.
plugin_view tool_plugin()
{
    plugin_addition tool =
        decoder_named("bus-health", "Bus health", "Measures each device");
    plugin_setting_view protocol;
    protocol.id = QStringLiteral("protocol");
    protocol.label = QStringLiteral("Protocol");
    protocol.type = plugin_setting_type::choice;
    protocol.default_text = QStringLiteral("modbus-rtu");
    protocol.choices = {
        {QStringLiteral("modbus-rtu"), QStringLiteral("Modbus RTU")},
        {QStringLiteral("aqualink"), QStringLiteral("AquaLink")}};
    tool.options.push_back(protocol);
    plugin_view plugin =
        decoders_of("org.example.health", "Bus health", {tool});
    plugin.theme = plugin_theme::analyse;
    plugin_panel_decl panel;
    panel.id = QStringLiteral("overview");
    panel.title = QStringLiteral("Bus health");
    panel.place_actions.push_back({QStringLiteral("show-health"),
                                   QStringLiteral("Show Bus health"),
                                   plugin_place_kind::any});
    plugin.panels.push_back(panel);
    return plugin;
}

} // namespace

TEST_CASE("decode dialog: protocols are found by family and by any word, those "
          "used before come first, and settings are taken")
{
    plugin_addition modbus =
        decoder_named("modbus-rtu", "Modbus RTU", "Binary Modbus");
    plugin_setting_view silence;
    silence.id = QStringLiteral("silence");
    silence.label = QStringLiteral("Silence");
    silence.type = plugin_setting_type::duration;
    silence.default_number = 1.75;
    modbus.options.push_back(silence);
    plugin_addition described = decoder_named(
        "protocol-description", "Protocol from a description", "A file");
    plugin_parameter_ask file;
    file.id = QStringLiteral("description");
    file.label = QStringLiteral("Description file");
    file.has_typed = true;
    file.typed.id = file.id;
    file.typed.label = file.label;
    file.typed.type = plugin_setting_type::path;
    described.asks.push_back(file);
    plugin_snapshot snapshot;
    snapshot.plugins = {
        decoders_of("org.example.meters", "Meters",
                    {decoder_named("m-bus", "M-Bus", "Heat and water meters")}),
        decoders_of("org.example.general", "General", {modbus, described}),
        tool_plugin()};

    decode_question question;
    question.place = QStringLiteral("bus");
    question.choices = decoder_choices_for(snapshot, QStringLiteral("bus"));
    question.used_before = {QStringLiteral("org.example.meters/m-bus")};
    question.can_work_out = true;
    // A tool is no protocol.
    REQUIRE_EQ(question.choices.size(), std::size_t{3});
    DecodeDialog dialog(question);
    const auto rows = [&dialog]
    {
        QStringList out;
        for (int row = 0; row < dialog.protocol_list()->count(); ++row)
            out << dialog.protocol_list()->item(row)->text();
        return out;
    };
    // The one used before is first, and is not listed again below.
    REQUIRE_EQ(
        rows(),
        (QStringList{QStringLiteral("Used before"), QStringLiteral("M-Bus"),
                     QStringLiteral("General"), QStringLiteral("Modbus RTU"),
                     QStringLiteral("Protocol from a description")}));
    REQUIRE(dialog.chosen() != nullptr);
    REQUIRE_EQ(dialog.chosen()->type_id, QStringLiteral("m-bus"));
    REQUIRE_EQ(dialog.family_list()->count(), 3);

    // A word of the description finds it too.
    dialog.search_box()->setText(QStringLiteral("water"));
    REQUIRE_EQ(rows(), (QStringList{QStringLiteral("Meters"),
                                    QStringLiteral("M-Bus")}));
    dialog.search_box()->setText(QStringLiteral("nothing like it"));
    REQUIRE(rows().isEmpty());
    REQUIRE(dialog.chosen() == nullptr);
    REQUIRE(!dialog.start_button()->isEnabled());
    dialog.search_box()->clear();
    REQUIRE_EQ(dialog.chosen()->type_id, QStringLiteral("m-bus"));

    // One family alone has no headings.
    dialog.family_list()->setCurrentRow(1);
    REQUIRE_EQ(rows(),
               (QStringList{QStringLiteral("Modbus RTU"),
                            QStringLiteral("Protocol from a description")}));
    REQUIRE(dialog.select(QStringLiteral("org.example.general/modbus-rtu")));
    REQUIRE(dialog.values().isEmpty());
    auto* spin = dialog.settings_form()->findChild<QDoubleSpinBox*>();
    REQUIRE(spin != nullptr);
    spin->setValue(2.5);
    REQUIRE_EQ(dialog.values().value(QStringLiteral("silence")),
               QStringLiteral("2500us"));

    // A file that must be given holds the start back.
    REQUIRE(dialog.select(
        QStringLiteral("org.example.general/protocol-description")));
    REQUIRE(!dialog.start_button()->isEnabled());
    dialog.settings_form()->findChild<QLineEdit*>()->setText(
        QStringLiteral("/tmp/device.json"));
    REQUIRE(dialog.start_button()->isEnabled());
    // What was typed for the other one is still there.
    REQUIRE(dialog.select(QStringLiteral("org.example.general/modbus-rtu")));
    REQUIRE_EQ(dialog.values().value(QStringLiteral("silence")),
               QStringLiteral("2500us"));

    REQUIRE(dialog.work_out_button() != nullptr);
    dialog.work_out_button()->click();
    REQUIRE(dialog.wants_work_out());
}

TEST_CASE("analysis tools: the panel's switch starts the tool on the port that "
          "is shown, as it is decoded, and the port's menu has a check mark")
{
    QSettings().clear();
    FakeStudioBackend backend;
    capabilities caps;
    caps.plugins = true;
    backend.set_capabilities(caps);
    const auto bus = backend.create_mock_port(QStringLiteral("bus"), {},
                                              QStringLiteral("x"));
    REQUIRE(bus.has_value());
    REQUIRE(backend.create_mock_port(QStringLiteral("a-spare"), {},
                                     QStringLiteral("x")));
    const plugin_view tool = tool_plugin();
    FakePluginBackend& host = backend.fake_plugins();
    host.set_plugins({decoders_of("org.example.pool", "Pool",
                                  {decoder_named("aqualink", "AquaLink", "")}),
                      tool});
    host.set_place_names({QStringLiteral("a-spare"), QStringLiteral("bus")});
    host.flush();
    ShellWindow window(backend);
    window.show();
    auto* advanced =
        window.findChild<QAction*>(QStringLiteral("view.advanced"));
    if (!advanced->isChecked())
        advanced->trigger();
    settle();
    host.add_instance(QStringLiteral("org.example.pool"),
                      QStringLiteral("aqualink"),
                      {{QStringLiteral("place"), QStringLiteral("bus")}});
    host.flush();
    settle();

    window.open_tool(tool.id, QStringLiteral("overview"),
                     QStringLiteral("bus"));
    settle();
    PluginPanel* page =
        window.plugin_panel_page(tool.id, QStringLiteral("overview"));
    REQUIRE(page != nullptr);
    AnalysisStrip* strip = page->tool_strip();
    REQUIRE(strip != nullptr);
    REQUIRE_EQ(strip->place(), QStringLiteral("bus"));
    REQUIRE(!strip->tool_switch()->isChecked());
    REQUIRE(!strip->settings_button()->isEnabled());
    // The plugin was told which place its panel shows.
    REQUIRE(!host.panel_events().empty());
    REQUIRE_EQ(host.panel_events().back().value.toArray().at(0).toString(),
               QStringLiteral("bus"));

    host.clear_requests();
    strip->tool_switch()->click();
    host.flush();
    settle();
    REQUIRE_EQ(host.count_of(plugin_request_kind::add_instance), 1);
    const auto& asked = host.requests().back();
    REQUIRE_EQ(asked.plugin_id, tool.id);
    REQUIRE_EQ(asked.values.value(QStringLiteral("place")),
               QStringLiteral("bus"));
    // The protocol is the one the port is decoded as.
    REQUIRE_EQ(asked.values.value(QStringLiteral("protocol")),
               QStringLiteral("aqualink"));
    REQUIRE(strip->tool_switch()->isChecked());
    auto* word =
        strip->findChild<QLabel*>(QStringLiteral("analysisSwitchWord"));
    REQUIRE(word != nullptr);
    REQUIRE_EQ(word->text(), QStringLiteral("On"));
    REQUIRE(strip->settings_button()->isEnabled());
    // A tool is not what the port is decoded as.
    REQUIRE_EQ(decoders_reading(*host.snapshot(), QStringLiteral("bus")).size(),
               std::size_t{1});

    const port_menu_state state = window.port_menu_state_for(*bus);
    REQUIRE_EQ(state.decoded_as, QStringLiteral("AquaLink"));
    REQUIRE_EQ(state.tools.size(), std::size_t{1});
    REQUIRE(state.tools[0].on);
    // Its panel's own entry is not in the menu of a port a second time.
    REQUIRE(state.panel_entries.empty());
    QMenu menu;
    add_port_menu_actions(&menu, &menu, state, [](port_menu_action) {});
    QMenu* analyse = nullptr;
    for (QAction* each : menu.actions())
    {
        if (each->menu() != nullptr &&
            each->text() == QStringLiteral("Analyse"))
            analyse = each->menu();
        if (each->text().startsWith(QStringLiteral("Decode as...")))
        {
            REQUIRE(each->isChecked());
        }
    }
    REQUIRE(analyse != nullptr);
    REQUIRE(analyse->actions().front()->isChecked());
    REQUIRE_EQ(analyse->actions().back()->text(),
               QStringLiteral("Open the Bus health panel"));

    // The same entry switches it off again.
    host.clear_requests();
    analyse->actions().front()->trigger();
    host.flush();
    settle();
    REQUIRE_EQ(host.count_of(plugin_request_kind::remove_instance), 1);
    REQUIRE(!strip->tool_switch()->isChecked());

    // The Inspector's switch does the same, and its tab goes with the tool:
    // it is not the front tab.
    window.findChild<PortsPanel*>()->select_port(*bus);
    settle();
    auto* inspector = window.findChild<InspectorPanel*>();
    REQUIRE(inspector != nullptr);
    const auto inspector_switch = [inspector]
    {
        return inspector->findChild<QCheckBox*>(
            QStringLiteral("inspectorToolSwitch"));
    };
    REQUIRE(inspector_switch() != nullptr);
    host.clear_requests();
    inspector_switch()->click();
    host.flush();
    settle();
    REQUIRE_EQ(host.count_of(plugin_request_kind::add_instance), 1);
    REQUIRE(strip->tool_switch()->isChecked());
    inspector_switch()->click();
    host.flush();
    settle();
    REQUIRE(!strip->tool_switch()->isChecked());

    // The other port is off, and choosing it tells the plugin.
    strip->place_combo()->setCurrentIndex(
        strip->place_combo()->findData(QStringLiteral("a-spare")));
    REQUIRE_EQ(host.panel_events().back().value.toArray().at(0).toString(),
               QStringLiteral("a-spare"));
}

TEST_CASE("plugin tiles: only what the user switched on shows, enabled only "
          "while it runs, and a disabled tile says why")
{
    const std::vector<plugin_tile_text> tiles =
        plugin_toolbox_tiles(all_samples());
    // Switched off, waiting for a decision, blocked, not compatible, not
    // installed and the rest have no tile. The four that are on have one,
    // ordered by plugin name.
    QStringList labels;
    for (const plugin_tile_text& each : tiles)
        labels << each.label;
    REQUIRE_EQ(labels, (QStringList{QStringLiteral("Crashy device"),
                                    QStringLiteral("Modbus fixture device"),
                                    QStringLiteral("Protocol decoding device"),
                                    QStringLiteral("Replay device")}));

    const auto tile = [&](const QString& label)
    {
        for (const plugin_tile_text& each : tiles)
        {
            if (each.label == label)
                return each;
        }
        return plugin_tile_text{};
    };
    const plugin_tile_text modbus =
        tile(QStringLiteral("Modbus fixture device"));
    REQUIRE(modbus.enabled);
    REQUIRE(modbus.reason.isEmpty());
    REQUIRE_EQ(modbus.accessible_name,
               QStringLiteral("Modbus fixture device, plugin"));
    REQUIRE_EQ(modbus.accessible_description,
               QStringLiteral("Fixture from the plugin Modbus fixture. "
                              "Official."));
    REQUIRE_EQ(modbus.tooltip,
               QStringLiteral("Modbus fixture device\nFrom the plugin Modbus "
                              "fixture\nOfficial"));

    const plugin_tile_text replay = tile(QStringLiteral("Replay device"));
    REQUIRE(!replay.enabled);
    REQUIRE_EQ(replay.reason, QStringLiteral("Replay is starting."));
    REQUIRE_EQ(replay.tooltip, replay.reason);
    REQUIRE_EQ(replay.accessible_description, replay.reason);
    const plugin_tile_text crashy = tile(QStringLiteral("Crashy device"));
    REQUIRE(!crashy.enabled);
    REQUIRE_EQ(crashy.reason,
               QStringLiteral("Crashy has stopped. Open Plugins to start it "
                              "again."));
    const plugin_tile_text decode =
        tile(QStringLiteral("Protocol decoding device"));
    REQUIRE(!decode.enabled);
    REQUIRE_EQ(decode.reason, licence_sentence());

    // A plugin that gives no fixture gives no tile; a hostile name is plain.
    plugin_snapshot odd;
    plugin_view hostile = fake_hostile_plugin();
    hostile.state = plugin_state::available;
    hostile.adds = {
        {plugin_addition_kind::fixture, hostile.name, QStringLiteral("x"), {}}};
    odd.plugins = {hostile};
    const auto hostile_tiles = plugin_toolbox_tiles(odd);
    REQUIRE_EQ(hostile_tiles.size(), std::size_t{1});
    REQUIRE(!hostile_tiles[0].label.contains(QChar(0x202e)));
    REQUIRE(!hostile_tiles[0].tooltip.contains(QChar(0x202e)));
}

TEST_CASE("plugin tiles: the toolbox has a third group only while there is a "
          "tile, a disabled tile takes focus, and an enabled one is added "
          "with Enter or Space")
{
    topology::Toolbox toolbox;
    toolbox.show();
    settle();
    REQUIRE(!toolbox.has_plugin_group());
    int groups = 0;
    for (int row = 0; row < toolbox.count(); ++row)
        groups +=
            toolbox.item(row)->text() == QStringLiteral("Plugins") ? 1 : 0;
    REQUIRE_EQ(groups, 0);

    std::vector<topology::plugin_tile> tiles;
    for (const plugin_tile_text& each : plugin_toolbox_tiles(all_samples()))
    {
        topology::plugin_tile tile;
        tile.plugin_id = each.plugin_id;
        tile.type_id = each.type_id;
        tile.label = each.label;
        tile.accessible_name = each.accessible_name;
        tile.accessible_description = each.accessible_description;
        tile.tooltip = each.tooltip;
        tile.enabled = each.enabled;
        tiles.push_back(tile);
    }
    toolbox.set_plugin_tiles(tiles);
    settle();
    REQUIRE(toolbox.has_plugin_group());
    // The group label follows the group, after Ports and Bundles.
    QStringList order;
    for (int row = 0; row < toolbox.count(); ++row)
    {
        const QString text = toolbox.item(row)->text();
        if (text == QStringLiteral("Ports") ||
            text == QStringLiteral("Bundles") ||
            text == QStringLiteral("Plugins"))
            order << text;
    }
    REQUIRE_EQ(order,
               (QStringList{QStringLiteral("Ports"), QStringLiteral("Bundles"),
                            QStringLiteral("Plugins")}));
    REQUIRE_EQ(toolbox.plugin_tile_labels().size(), 4);
    REQUIRE(toolbox.plugin_tile_enabled(tiles[1].plugin_id, tiles[1].type_id));
    REQUIRE(!toolbox.plugin_tile_enabled(tiles[0].plugin_id, tiles[0].type_id));

    QStringList added;
    QObject::connect(&toolbox, &topology::Toolbox::plugin_add_requested,
                     [&added](const QString& plugin, const QString& type)
                     { added << plugin + QLatin1Char('/') + type; });
    // Space on an enabled tile adds it.
    toolbox.focus_plugin_tile(tiles[1].plugin_id, tiles[1].type_id);
    REQUIRE(tiles[1].enabled);
    QKeyEvent space(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
    QApplication::sendEvent(&toolbox, &space);
    REQUIRE_EQ(added.size(), 1);
    // A disabled tile takes focus, so its reason can be read, and adds
    // nothing.
    toolbox.focus_plugin_tile(tiles[0].plugin_id, tiles[0].type_id);
    REQUIRE(!tiles[0].enabled);
    REQUIRE_EQ(
        toolbox.currentItem()->data(Qt::AccessibleDescriptionRole).toString(),
        tiles[0].accessible_description);
    QApplication::sendEvent(&toolbox, &space);
    REQUIRE_EQ(added.size(), 1);
    REQUIRE_EQ(toolbox.currentItem()->toolTip(),
               tiles[0].label + QLatin1Char('\n') + tiles[0].tooltip);

    // Switching a plugin off takes its tiles away at once.
    toolbox.set_plugin_tiles({});
    REQUIRE(!toolbox.has_plugin_group());
    REQUIRE_EQ(toolbox.plugin_tile_labels().size(), 0);
}

// -- parts on the canvas ------------------------------------------------------

TEST_CASE("plugin parts: a fixture whose plugin cannot run says so, in the "
          "words of the spec, and offers the action")
{
    struct row
    {
        const char* id = nullptr;
        part_action action;
        const char* action_text = nullptr;
        part_tone tone;
        QString note;
    };
    const QString licence_note =
        QStringLiteral(
            "This fixture comes from the plugin Protocol decoding. ") +
        licence_sentence() +
        QStringLiteral(" The port stays open and sends nothing.");
    const std::vector<row> rows = {
        {"org.example.noise", part_action::switch_on, "Switch on",
         part_tone::info,
         QStringLiteral("This fixture comes from the plugin Line noise, which "
                        "is switched off. The port stays open and sends "
                        "nothing.")},
        {"org.hobby.scanner", part_action::review_and_decide,
         "Review and decide", part_tone::warn,
         QStringLiteral("This fixture comes from the plugin Barcode scanner, "
                        "which is waiting for your decision. The port stays "
                        "open and sends nothing.")},
        {"org.example.blocked", part_action::show_in_plugins, "Show in Plugins",
         part_tone::info,
         QStringLiteral("This fixture comes from the plugin Blocked tool, "
                        "which your administrator has blocked. The port stays "
                        "open and sends nothing.")},
        {"com.virtualserialstudio.decode", part_action::licence, "Licence",
         part_tone::warn, licence_note},
        {"org.example.crashy", part_action::start_again, "Start again",
         part_tone::danger,
         QStringLiteral("The plugin Crashy has stopped, so this fixture sends "
                        "nothing.")},
        {"org.example.future", part_action::show_in_plugins, "Show in Plugins",
         part_tone::info,
         QStringLiteral("This fixture comes from the plugin Future plugin, "
                        "which cannot run in this version of Studio. The port "
                        "stays open and sends nothing.")},
        {"org.example.broken", part_action::show_in_plugins, "Show in Plugins",
         part_tone::info,
         QStringLiteral("This fixture comes from the plugin Broken plugin, "
                        "which cannot run in this version of Studio. The port "
                        "stays open and sends nothing.")},
    };
    for (const row& each : rows)
    {
        const plugin_view plugin = sample_of(each.id);
        const part_description text =
            describe_part(fixture_part(each.id), &plugin);
        REQUIRE(!text.running);
        REQUIRE(text.note_shown);
        REQUIRE_EQ(text.note, each.note);
        REQUIRE(text.action == each.action);
        REQUIRE_EQ(text.action_text, QString::fromLatin1(each.action_text));
        REQUIRE(text.tone == each.tone);
        REQUIRE_EQ(text.badge, QStringLiteral("Plugin not available"));
        REQUIRE_EQ(text.accessible_name,
                   QStringLiteral("meter-1, Meter, plugin not available"));
    }

    // A plugin that stopped but whose fixture has fixed replies.
    plugin_part with_replies = fixture_part("org.example.crashy");
    with_replies.fixed_replies = true;
    const plugin_view crashy = sample_of("org.example.crashy");
    const part_description kept = describe_part(with_replies, &crashy);
    REQUIRE_EQ(kept.note,
               QStringLiteral("The plugin Crashy has stopped. This fixture "
                              "still sends its fixed replies. Anything the "
                              "plugin worked out itself has stopped."));
    REQUIRE(kept.tone == part_tone::warn);

    // A plugin that is not installed: the name the setup recorded.
    plugin_part missing = fixture_part("org.example.gone");
    missing.plugin_name = QStringLiteral("Gone tool");
    const part_description gone = describe_part(missing, nullptr);
    REQUIRE_EQ(gone.note,
               QStringLiteral("This fixture needs the plugin Gone tool, which "
                              "is not installed on this computer. The port "
                              "stays open and sends nothing."));
    REQUIRE_EQ(gone.provided_by,
               QStringLiteral("Meter, from the plugin Gone tool"));
    REQUIRE(gone.action == part_action::show_in_plugins);

    // A plugin that runs says nothing.
    const plugin_view modbus = sample_of("com.virtualserialstudio.modbus");
    const part_description fine =
        describe_part(fixture_part("com.virtualserialstudio.modbus"), &modbus);
    REQUIRE(fine.running);
    REQUIRE(!fine.note_shown);
    REQUIRE(fine.badge.isEmpty());
    REQUIRE_EQ(fine.provided_by,
               QStringLiteral("Meter, from the plugin Modbus fixture "
                              "(Official)"));

    // A link behaviour and a generator.
    plugin_part behaviour = fixture_part("org.example.noise");
    behaviour.kind = part_kind::link_behaviour;
    const plugin_view noise = sample_of("org.example.noise");
    REQUIRE_EQ(describe_part(behaviour, &noise).note,
               QStringLiteral("The link behaviour Meter is not running, so "
                              "data on this link passes unchanged."));
    behaviour.drops_on_timeout = true;
    REQUIRE_EQ(describe_part(behaviour, &noise).note,
               QStringLiteral("The link behaviour Meter is not running, so "
                              "data on this link is being dropped."));
    plugin_part generator = fixture_part("org.example.noise");
    generator.kind = part_kind::generator;
    REQUIRE_EQ(describe_part(generator, &noise).note,
               QStringLiteral("The generator Meter is not running."));
}

TEST_CASE("plugin parts: the setup's ports are matched to their plugins, and "
          "the canvas and the Inspector show the note")
{
    FakeStudioBackend backend;
    const auto port = backend.create_virtual_port(
        QStringLiteral("meter-1"), vss::virtual_port_kind::loopback, true);
    REQUIRE(port.has_value());

    vss::config::document setup;
    vss::config::port_entry entry;
    entry.name = "meter-1";
    vss::config::plugin_binding binding;
    binding.id = "org.example.noise";
    binding.kind = "fixture";
    binding.type = "noise-device";
    binding.name = "Line noise";
    entry.plugins.push_back(binding);
    setup.ports.push_back(entry);
    // A port with no plugin binding is not mentioned.
    vss::config::port_entry plain;
    plain.name = "other";
    setup.ports.push_back(plain);

    plugin_snapshot snapshot = all_samples();
    const auto parts = describe_port_parts(backend.ports(), setup, snapshot);
    REQUIRE_EQ(parts.size(), 1);
    REQUIRE(parts.contains(*port));
    REQUIRE(!parts.value(*port).running);
    REQUIRE_EQ(parts.value(*port).badge,
               QStringLiteral("Plugin not available"));

    // The canvas: the node carries the badge and the accessible name.
    topology::TopologyView view;
    view.resize(800, 500);
    view.show();
    view.set_topology(backend.ports(), backend.links());
    settle();
    REQUIRE_EQ(view.node_badges(*port).size() > 0 ? 1 : 0, 1);
    view.set_plugin_parts(parts);
    settle();
    REQUIRE(view.node_badges(*port).contains(
        QStringLiteral("Plugin not available")));
    REQUIRE_EQ(view.node_accessible_name(*port),
               QStringLiteral("meter-1, noise-device, plugin not available"));
    view.set_plugin_parts({});
    settle();
    REQUIRE(!view.node_badges(*port).contains(
        QStringLiteral("Plugin not available")));
    REQUIRE_EQ(view.node_accessible_name(*port), QStringLiteral("meter-1"));

    // The Inspector: "Provided by", the state, the note, the settings line and
    // the actions.
    InspectorPanel inspector(backend);
    inspector.resize(360, 700);
    inspector.show();
    inspector.set_selected_port(*port);
    settle();
    REQUIRE(!inspector.plugin_block()->isVisibleTo(&inspector));
    inspector.set_plugin_parts(parts);
    settle();
    REQUIRE(inspector.plugin_block()->isVisibleTo(&inspector));
    REQUIRE_EQ(
        inspector.findChild<QLabel*>(QStringLiteral("inspectorPluginProvided"))
            ->text(),
        QStringLiteral("noise-device, from the plugin Line noise "
                       "(Signed by Example Instruments)"));
    REQUIRE_EQ(inspector.plugin_note()->text(),
               QStringLiteral("This fixture comes from the plugin Line noise, "
                              "which is switched off. The port stays open and "
                              "sends nothing."));
    REQUIRE_EQ(inspector.plugin_note()->action_button()->text(),
               QStringLiteral("Switch on"));
    REQUIRE_EQ(
        inspector.findChild<QLabel*>(QStringLiteral("inspectorPluginKept"))
            ->text(),
        QStringLiteral("These settings are kept. They apply again when "
                       "the plugin is available."));
    QString asked;
    int action = -1;
    QObject::connect(&inspector, &InspectorPanel::plugin_action_requested,
                     [&](const QString& id, int what)
                     {
                         asked = id;
                         action = what;
                     });
    inspector.plugin_note()->action_button()->click();
    REQUIRE_EQ(asked, QStringLiteral("org.example.noise"));
    REQUIRE_EQ(action, static_cast<int>(part_action::switch_on));
    inspector.plugin_show_button()->click();
    REQUIRE_EQ(action, static_cast<int>(part_action::show_in_plugins));
    // Plain text only.
    REQUIRE_EQ(inspector.plugin_note()->text().contains(QLatin1Char('<')),
               false);
}

TEST_CASE("plugin parts: a plugin that sends to real equipment on a bus warns")
{
    FakeStudioBackend backend;
    capabilities caps = backend.caps();
    caps.plugins = true;
    caps.shared_bus = true;
    backend.set_capabilities(caps);
    backend.fake_plugins().set_plugins(fake_plugin_samples());
    backend.fake_plugins().flush();
    const auto mock = [&](const QString& name)
    {
        return *backend.create_mock_port(name, vss::serial_settings{},
                                         QStringLiteral("scripted"));
    };
    const auto fixture = mock(QStringLiteral("meter-1"));
    const auto other = mock(QStringLiteral("other"));
    const auto server = backend.attach_serial(
        QStringLiteral("server"), QStringLiteral("rfc2217://192.0.2.1:4001"),
        {}, false);
    REQUIRE(server.has_value());
    vss::config::plugin_binding binding;
    binding.id = "com.virtualserialstudio.modbus";
    binding.kind = "fixture";
    binding.type = "meter";
    binding.name = "Modbus";
    backend.set_port_plugins(QStringLiteral("meter-1"), {binding});

    ShellWindow window(backend);
    window.show();
    settle();
    auto* inspector = window.findChild<InspectorPanel*>();
    auto* canvas = window.findChild<CanvasController*>();
    REQUIRE(inspector != nullptr);
    REQUIRE(canvas != nullptr);
    inspector->set_selected_port(fixture);
    const auto warned = [&]
    {
        settle();
        return inspector->plugin_bus_note()->isVisibleTo(inspector);
    };
    QString said;
    QObject::connect(canvas, &CanvasController::message, canvas,
                     [&said](const QString& text) { said = text; });
    REQUIRE(inspector->plugin_block()->isVisibleTo(inspector));
    REQUIRE(!warned());

    // One device with no bus is what a fixture is for.
    const auto pair = backend.connect_ports(fixture, *server, {});
    REQUIRE(pair.has_value());
    REQUIRE(!warned());
    REQUIRE(backend.disconnect(*pair).has_value());

    // The window follows a change of the links by itself.
    const auto bus = backend.bus({other, *server}, {});
    REQUIRE(bus.has_value());
    REQUIRE(!warned());
    REQUIRE(canvas->extend_bus(fixture, *bus));
    REQUIRE(said.contains(QStringLiteral("real equipment")));
    REQUIRE(warned());
    REQUIRE(inspector->plugin_bus_note()->text().contains(
        QStringLiteral("real equipment")));

    // A plugin that is off sends nothing, and says so in its own note.
    const auto set_state = [&](plugin_state state)
    {
        backend.fake_plugins().change(
            QStringLiteral("com.virtualserialstudio.modbus"),
            [state](plugin_view& each) { each.state = state; });
        backend.fake_plugins().flush();
    };
    set_state(plugin_state::off);
    REQUIRE(!warned());
    REQUIRE(inspector->plugin_note()->isVisibleTo(inspector));
    set_state(plugin_state::available);
    REQUIRE(warned());

    // Without the network port the bus has fixtures only.
    REQUIRE(backend.remove_member(*bus, *server).has_value());
    REQUIRE(!warned());
}

// -- the chip in the status bar -----------------------------------------------

TEST_CASE("plugin chip: Recording or Reading data, named for a screen reader, "
          "and there only while a plugin reads")
{
    REQUIRE(!traffic_chip({}).shown);
    plugin_reader reading;
    reading.plugin_name = QStringLiteral("Wire tap");
    reading.port_count = 1;
    const traffic_chip_text one = traffic_chip({reading});
    REQUIRE(one.shown);
    REQUIRE_EQ(one.text, QStringLiteral("Reading data"));
    REQUIRE_EQ(one.accessible_name,
               QStringLiteral("Wire tap is reading data on 1 port. Open "
                              "Plugins."));
    reading.port_count = 3;
    REQUIRE_EQ(traffic_chip({reading}).accessible_name,
               QStringLiteral("Wire tap is reading data on 3 ports. Open "
                              "Plugins."));
    reading.recording = true;
    const traffic_chip_text recording = traffic_chip({reading});
    REQUIRE_EQ(recording.text, QStringLiteral("Recording"));
    REQUIRE(recording.recording);
    REQUIRE_EQ(recording.accessible_name,
               QStringLiteral("Wire tap is recording data on 3 ports. Open "
                              "Plugins."));
    plugin_reader other = reading;
    other.plugin_name = QStringLiteral("Logger");
    REQUIRE_EQ(traffic_chip({reading, other}).accessible_name,
               QStringLiteral("2 plugins are reading data. Open Plugins."));

    // In the window: the chip shows while a plugin reads, opens Plugins, and
    // goes when the reading stops. It cannot be dismissed.
    FakeStudioBackend backend;
    capabilities caps;
    caps.plugins = true;
    backend.set_capabilities(caps);
    backend.fake_plugins().set_plugins(fake_plugin_samples());
    backend.fake_plugins().flush();
    ShellWindow window(backend);
    window.show();
    settle();
    auto* bar = window.findChild<StatusBar*>();
    REQUIRE(bar != nullptr);
    REQUIRE(!bar->plugin_chip()->isVisibleTo(&window));
    plugin_snapshot snapshot = *backend.fake_plugins().snapshot();
    snapshot.readers = {reading};
    backend.fake_plugins().set_snapshot(snapshot);
    backend.fake_plugins().flush();
    settle();
    REQUIRE(bar->plugin_chip()->isVisibleTo(&window));
    REQUIRE_EQ(bar->plugin_chip()->chip()->text(), QStringLiteral("Recording"));
    REQUIRE_EQ(bar->plugin_chip()->accessibleName(),
               QStringLiteral("Wire tap is recording data on 3 ports. Open "
                              "Plugins."));
    REQUIRE(bar->plugin_chip()->minimumSizeHint().height() >= 24);
    snapshot.readers.clear();
    backend.fake_plugins().set_snapshot(snapshot);
    backend.fake_plugins().flush();
    settle();
    REQUIRE(!bar->plugin_chip()->isVisibleTo(&window));

    // On a bar of its own, pressing the chip asks for Plugins. (In the window
    // that opens a modal dialog.)
    StatusBar alone(backend);
    alone.set_plugin_backend(backend.plugin_backend());
    alone.show();
    snapshot.readers = {reading};
    backend.fake_plugins().set_snapshot(snapshot);
    backend.fake_plugins().flush();
    settle();
    REQUIRE(alone.plugin_chip()->isVisibleTo(&alone));
    int pressed = 0;
    QObject::connect(&alone, &StatusBar::plugins_requested, &alone,
                     [&pressed] { ++pressed; });
    alone.plugin_chip()->click();
    REQUIRE_EQ(pressed, 1);
}

// -- notices ------------------------------------------------------------------

TEST_CASE("plugin notices: what follows from a change, in the words of the "
          "spec")
{
    plugin_snapshot before;
    before.plugins = {sample_of("com.virtualserialstudio.modbus"),
                      sample_of("org.example.replay"),
                      sample_of("org.example.crashy")};
    before.plugins[2].state = plugin_state::available;
    plugin_snapshot after = before;
    // A new plugin, a plugin whose files changed, one that stopped while the
    // setup used it, one that was withdrawn while it ran.
    plugin_view fresh = sample_of("org.hobby.scanner");
    after.plugins.push_back(fresh);
    after.plugins[0].state = plugin_state::cannot_be_used;
    after.plugins[0].note = plugin_note::withdrawn;
    after.plugins[1].state = plugin_state::needs_decision;
    after.plugins[1].note = plugin_note::decision_changed;
    after.plugins[1].hash = QString(128, QLatin1Char('f'));
    after.plugins[2].state = plugin_state::stopped;

    const auto notices =
        plugin_notices(before, after, {QStringLiteral("org.example.crashy")});
    REQUIRE_EQ(notices.size(), std::size_t{4});
    const auto find = [&](plugin_notice_kind kind)
    {
        for (const plugin_notice_text& each : notices)
        {
            if (each.kind == kind)
                return each;
        }
        return plugin_notice_text{};
    };
    REQUIRE_EQ(find(plugin_notice_kind::new_plugin).text,
               QStringLiteral("A new plugin was found: Barcode scanner. It "
                              "will not run until you decide."));
    REQUIRE(!find(plugin_notice_kind::new_plugin).warn);
    REQUIRE_EQ(find(plugin_notice_kind::new_plugin).action,
               QStringLiteral("Review and decide"));
    REQUIRE_EQ(find(plugin_notice_kind::changed).text,
               QStringLiteral("Replay changed since you approved it and has "
                              "been stopped."));
    REQUIRE(find(plugin_notice_kind::changed).warn);
    REQUIRE_EQ(find(plugin_notice_kind::stopped).text,
               QStringLiteral("The plugin Crashy has stopped. Parts of this "
                              "setup that use it are not running."));
    REQUIRE_EQ(find(plugin_notice_kind::stopped).second,
               QStringLiteral("Start again"));
    REQUIRE_EQ(find(plugin_notice_kind::stopped).action,
               QStringLiteral("Plugins"));
    REQUIRE_EQ(find(plugin_notice_kind::withdrawn).text,
               QStringLiteral("Modbus fixture was withdrawn by Virtual Serial "
                              "Studio and has been stopped."));

    // A plugin the setup does not use that stops is not worth a notice, and a
    // change that did not alter anything says nothing.
    REQUIRE(plugin_notices(before, before, {}).empty());
    REQUIRE(plugin_notices(before, after, {}).size() == 3);
}

TEST_CASE("plugin notice: one at a time, never modal, never taking focus, "
          "plain text, and the first snapshot says nothing")
{
    FakePluginBackend host;
    host.set_plugins(fake_plugin_samples());
    host.flush();
    QWidget parent;
    PluginNotice notice(&parent);
    parent.resize(800, 100);
    parent.show();
    notice.set_backend(&host);
    // What was there when the window opened is the baseline.
    host.set_plugins(fake_plugin_samples());
    host.flush();
    settle();
    REQUIRE(!notice.shown().has_value());
    REQUIRE(!notice.isVisible());

    // Two new plugins at once: one shows, the other waits.
    std::vector<plugin_view> more = fake_plugin_samples();
    plugin_view first = sample_of("org.hobby.scanner");
    first.id = QStringLiteral("org.new.one");
    first.folder = QStringLiteral("C:/x/one");
    first.name = QStringLiteral("One <b>bold</b>");
    plugin_view second = first;
    second.id = QStringLiteral("org.new.two");
    second.folder = QStringLiteral("C:/x/two");
    second.name = QStringLiteral("Two");
    more.push_back(first);
    more.push_back(second);
    QWidget* before_focus = QApplication::focusWidget();
    host.set_plugins(more);
    host.flush();
    settle();
    REQUIRE(notice.isVisible());
    REQUIRE(notice.shown().has_value());
    REQUIRE_EQ(notice.text(),
               QStringLiteral("A new plugin was found: One <b>bold</b>. It "
                              "will not run until you decide."));
    REQUIRE_EQ(notice.waiting(), 1);
    // It never takes the focus, and what the plugin is called is not markup.
    REQUIRE(QApplication::focusWidget() == before_focus);
    REQUIRE(!notice.hasFocus());
    REQUIRE(notice.get_kind() == NoteBanner::kind::info);
    REQUIRE_EQ(notice.action_button()->text(),
               QStringLiteral("Review and decide"));
    REQUIRE(!notice.second_button()->isVisibleTo(&parent));
    REQUIRE_EQ(notice.dismiss_button()->text(), QStringLiteral("Dismiss"));

    QString decided;
    QObject::connect(&notice, &PluginNotice::decision_requested, &notice,
                     [&decided](const QString& id, const QString& folder)
                     { decided = id + QLatin1Char('|') + folder; });
    notice.action_button()->click();
    REQUIRE_EQ(decided, QStringLiteral("org.new.one|C:/x/one"));

    // Dismiss shows the next; dismissing that hides the banner.
    notice.dismiss_button()->click();
    REQUIRE(notice.isVisible());
    REQUIRE_EQ(notice.text(),
               QStringLiteral("A new plugin was found: Two. It will not run "
                              "until you decide."));
    notice.dismiss_button()->click();
    REQUIRE(!notice.isVisible());

    // A plugin that stopped: Plugins and Start again.
    std::vector<plugin_view> stopped = more;
    for (plugin_view& each : stopped)
    {
        if (each.id == QStringLiteral("org.example.replay"))
        {
            each.state = plugin_state::stopped;
            each.used_in = {
                {QStringLiteral("Replay on COM3"), QStringLiteral("port:3")}};
        }
    }
    host.set_plugins(stopped);
    host.flush();
    settle();
    REQUIRE(notice.isVisible());
    REQUIRE(notice.get_kind() == NoteBanner::kind::warn);
    REQUIRE(notice.second_button()->isVisibleTo(&parent));
    QString again;
    QObject::connect(&notice, &PluginNotice::start_again_requested, &notice,
                     [&again](const QString& id) { again = id; });
    notice.second_button()->click();
    REQUIRE_EQ(again, QStringLiteral("org.example.replay"));
}

// -- the Licence dialog -------------------------------------------------------

TEST_CASE("licence dialog: the row of the official plugins links to Plugins")
{
    FakeStudioBackend backend;
    LicenceDialog dialog(backend);
    dialog.show();
    settle();
    REQUIRE(dialog.plugins_link() != nullptr);
    REQUIRE(dialog.plugins_link()->isVisibleTo(&dialog));
    REQUIRE_EQ(dialog.plugins_link()->text(), QStringLiteral("Plugins"));
    REQUIRE_EQ(dialog.plugins_link()->accessibleName(),
               QStringLiteral("Plugins"));
    REQUIRE(dialog.plugins_link()->height() >= 24);
    int asked = 0;
    QObject::connect(&dialog, &LicenceDialog::plugins_requested, &dialog,
                     [&asked] { ++asked; });
    dialog.plugins_link()->click();
    REQUIRE_EQ(asked, 1);
}

// -- the window ---------------------------------------------------------------

TEST_CASE("plugin surfaces: the window shows the toolbox group, and without a "
          "host shows none of it")
{
    for (const bool with_host : {false, true})
    {
        FakeStudioBackend backend;
        capabilities caps;
        caps.plugins = with_host;
        backend.set_capabilities(caps);
        backend.fake_plugins().set_plugins(fake_plugin_samples());
        backend.fake_plugins().flush();
        ShellWindow window(backend);
        window.show();
        settle();
        auto* toolbox = window.findChild<topology::Toolbox*>(
            QStringLiteral("canvasToolbox"));
        REQUIRE(toolbox != nullptr);
        auto* bar = window.findChild<StatusBar*>();
        REQUIRE(bar != nullptr);
        REQUIRE_EQ(toolbox->has_plugin_group(), with_host);
        REQUIRE(!bar->plugin_chip()->isVisibleTo(&window));
        REQUIRE(window.plugin_notice() != nullptr);
        REQUIRE(!window.plugin_notice()->isVisibleTo(&window));
        if (with_host)
        {
            // A decision that switches the Modbus plugin off takes its tile
            // away at once, and on brings it back.
            REQUIRE_EQ(toolbox->plugin_tile_labels().size(), 4);
            backend.fake_plugins().change(
                QStringLiteral("com.virtualserialstudio.modbus"),
                [](plugin_view& each) { each.state = plugin_state::off; });
            backend.fake_plugins().flush();
            settle();
            REQUIRE_EQ(toolbox->plugin_tile_labels().size(), 3);
            backend.fake_plugins().change(
                QStringLiteral("com.virtualserialstudio.modbus"),
                [](plugin_view& each)
                { each.state = plugin_state::available; });
            backend.fake_plugins().flush();
            settle();
            REQUIRE_EQ(toolbox->plugin_tile_labels().size(), 4);
        }
    }
}

// -- a plugin's fixture type on the canvas ------------------------------------

namespace
{

/// A plugin whose fixture type names the port it stands at, which is the one
/// kind the canvas can place.
plugin_view placeable_sample()
{
    plugin_view view = sample_of("com.virtualserialstudio.modbus");
    view.adds[0].type_id = QStringLiteral("meter");
    view.adds[0].type_name = QStringLiteral("Meter device");
    plugin_parameter_ask ask;
    ask.id = QStringLiteral("places");
    ask.label = QStringLiteral("Port the fixture stands at");
    ask.place_name = true;
    view.adds[0].asks = {ask};
    return view;
}

/// A build whose plugin host takes the messages of a fixture.
capabilities canvas_caps()
{
    capabilities caps;
    caps.create_ports = true;
    caps.fixtures = true;
    caps.links = true;
    caps.plugins = true;
    caps.plugin_fixtures = true;
    return caps;
}

/// A request for the fixture type `meter` of the plugin, as the Add sheet of
/// that type makes it.
bundle_request meter_request()
{
    bundle_request request;
    request.item = canvas_item::fixture;
    bundle_slot slot;
    slot.kind = slot_kind::plugin_fixture;
    slot.name = QStringLiteral("meter-1");
    slot.plugin_id = QStringLiteral("com.virtualserialstudio.modbus");
    slot.plugin_name = QStringLiteral("Modbus fixture");
    slot.type_id = QStringLiteral("meter");
    request.slots = {slot};
    return request;
}

/// The one add_instance the plugin host was asked for.
std::optional<fake_plugin_request> instance_ask(FakeStudioBackend& backend)
{
    for (const fake_plugin_request& each : backend.fake_plugins().requests())
    {
        if (each.kind == plugin_request_kind::add_instance)
            return each;
    }
    return std::nullopt;
}

/// Every add_instance the plugin host was asked for, in the order they came.
std::vector<fake_plugin_request> instance_asks(FakeStudioBackend& backend)
{
    std::vector<fake_plugin_request> asked;
    for (const fake_plugin_request& each : backend.fake_plugins().requests())
    {
        if (each.kind == plugin_request_kind::add_instance)
            asked.push_back(each);
    }
    return asked;
}

/// The take-back of an instance, when the host was asked for one.
std::optional<fake_plugin_request>
instance_removal(FakeStudioBackend& backend)
{
    const auto& seen = backend.fake_plugins().requests();
    for (auto last = seen.rbegin(); last != seen.rend(); ++last)
    {
        if (last->kind == plugin_request_kind::remove_instance)
            return *last;
    }
    return std::nullopt;
}

/// True while the plugin still has an instance of this extension point.
bool plugin_holds(FakeStudioBackend& backend, const QString& plugin_id,
                  const QString& type_id)
{
    const plugin_snapshot_ptr view = backend.fake_plugins().snapshot();
    for (const plugin_view& plugin : view->plugins)
    {
        if (plugin.id != plugin_id)
            continue;
        for (const plugin_instance_view& one : plugin.instances)
        {
            if (one.point_id == type_id)
                return true;
        }
    }
    return false;
}

/// Places the type the way its toolbox tile does: the sheet of that one type
/// answers with a port named for the type, and the tile sends its own signal.
/// The words the attempt gave back come back; empty words mean the port was
/// made.
QStringList place_from_tile(ShellWindow& window, CanvasController* canvas,
                            const plugin_fixture_choice& choice)
{
    auto* toolbox =
        window.findChild<topology::Toolbox*>(QStringLiteral("canvasToolbox"));
    REQUIRE(toolbox != nullptr);
    QStringList errors;
    canvas->set_sheet(
        [&](canvas_item item, const CanvasController::attempt_function& attempt)
        {
            REQUIRE(item == canvas_item::fixture);
            bundle_request request;
            request.item = item;
            bundle_slot slot;
            slot.kind = slot_kind::plugin_fixture;
            slot.name = QStringLiteral("meter-1");
            slot.plugin_id = choice.plugin_id;
            slot.plugin_name = choice.plugin_name;
            slot.type_id = choice.type_id;
            request.slots = {slot};
            errors.append(attempt(request));
            return errors.back().isEmpty();
        });
    Q_EMIT toolbox->plugin_add_requested(choice.plugin_id, choice.type_id);
    settle();
    return errors;
}

/// What the setup says provides what at this port.
std::vector<vss::config::plugin_binding>
provided_at(const FakeStudioBackend& backend, const QString& name)
{
    for (const auto& entry : backend.snapshot().ports)
    {
        if (QString::fromStdString(entry.name) == name)
            return entry.plugins;
    }
    return {};
}

/// A running-setup file naming one mock port whose part a plugin provides.
QString saved_meter_setup(const QTemporaryDir& directory)
{
    vss::config::document document;
    vss::config::port_entry port;
    port.name = "meter-1";
    port.kind = "mock";
    port.mock_target = "scripted";
    vss::config::plugin_binding binding;
    binding.id = "com.virtualserialstudio.modbus";
    binding.kind = "fixture";
    binding.type = "meter";
    binding.name = "Modbus fixture";
    port.plugins.push_back(binding);
    document.ports.push_back(port);
    const QString path =
        directory.filePath(QStringLiteral("meter-running.json"));
    REQUIRE(vss::gui::support::save_running_setup(
        path, document, {QStringLiteral("C:/setups/meter.json"), true, false}));
    return path;
}

} // namespace

TEST_CASE("plugin fixtures: only a type that names its port, is available and "
          "has room is offered")
{
    // The samples as they are name no port, so the canvas offers nothing.
    REQUIRE(plugin_fixture_choices(all_samples()).empty());

    plugin_snapshot snapshot;
    snapshot.plugins.push_back(placeable_sample());

    plugin_view switched_off = placeable_sample();
    switched_off.state = plugin_state::off;
    snapshot.plugins.push_back(switched_off);

    plugin_view needs_more = placeable_sample();
    needs_more.adds[0].needs_settings = true;
    snapshot.plugins.push_back(needs_more);

    plugin_view no_place = placeable_sample();
    no_place.adds[0].asks = {};
    snapshot.plugins.push_back(no_place);

    plugin_view two_places = placeable_sample();
    plugin_parameter_ask other;
    other.id = QStringLiteral("place");
    other.place_name = true;
    two_places.adds[0].asks.push_back(other);
    snapshot.plugins.push_back(two_places);

    plugin_view full = placeable_sample();
    plugin_instance_view running;
    running.point_id = QStringLiteral("meter");
    running.state = plugin_instance_state::running;
    full.instances.push_back(running);
    snapshot.plugins.push_back(full);

    const auto choices = plugin_fixture_choices(snapshot);
    REQUIRE_EQ(choices.size(), std::size_t{1});
    REQUIRE_EQ(choices[0].type_id, QStringLiteral("meter"));
    REQUIRE_EQ(choices[0].type_name, QStringLiteral("Meter device"));
    REQUIRE_EQ(choices[0].place_setting, QStringLiteral("places"));
    REQUIRE(choices[0].provided_by.startsWith(
        QStringLiteral("Provided by the plugin ")));
}

TEST_CASE("plugin fixtures: the tile of a type makes a mock port, names its "
          "part and asks for the instance")
{
    FakeStudioBackend backend;
    backend.set_capabilities(canvas_caps());
    const plugin_view host = placeable_sample();
    backend.fake_plugins().set_plugins({host});
    backend.fake_plugins().flush();
    ShellWindow window(backend);
    window.show();
    settle();

    auto* canvas = window.findChild<CanvasController*>();
    auto* toolbox =
        window.findChild<topology::Toolbox*>(QStringLiteral("canvasToolbox"));
    auto* view = window.findChild<topology::TopologyView*>();
    REQUIRE(canvas != nullptr);
    REQUIRE(toolbox != nullptr);
    REQUIRE(view != nullptr);
    const auto choice =
        canvas->placeable_fixture_type(host.id, QStringLiteral("meter"));
    REQUIRE(choice.has_value());

    QStringList errors;
    canvas->set_sheet(
        [&](canvas_item item, const CanvasController::attempt_function& attempt)
        {
            // The sheet of that one type: a port for it, named for the type.
            REQUIRE(item == canvas_item::fixture);
            bundle_request request;
            request.item = item;
            bundle_slot slot;
            slot.kind = slot_kind::plugin_fixture;
            slot.name = QStringLiteral("meter-1");
            slot.plugin_id = choice->plugin_id;
            slot.plugin_name = choice->plugin_name;
            slot.type_id = choice->type_id;
            request.slots = {slot};
            const QString error = attempt(request);
            errors.append(error);
            return error.isEmpty();
        });
    Q_EMIT toolbox->plugin_add_requested(host.id, QStringLiteral("meter"));
    settle();

    REQUIRE_EQ(errors.size(), 1);
    REQUIRE(errors.front().isEmpty());
    // A mock port, with the plugin's part named on it, as a setup holds it.
    REQUIRE_EQ(backend.ports().size(), std::size_t{1});
    REQUIRE(backend.ports().front().kind == vss::endpoint_kind::mock);
    const auto recorded = provided_at(backend, QStringLiteral("meter-1"));
    REQUIRE_EQ(recorded.size(), std::size_t{1});
    REQUIRE(recorded[0].id == host.id.toStdString());
    REQUIRE(recorded[0].kind == "fixture");
    REQUIRE(recorded[0].type == "meter");
    // The instance was asked of the plugin with the port's name, the same
    // values the Plugins page gives.
    const auto asked = instance_ask(backend);
    REQUIRE(asked.has_value());
    REQUIRE_EQ(asked->plugin_id, host.id);
    REQUIRE_EQ(asked->path, QStringLiteral("meter"));
    REQUIRE_EQ(asked->values.value(QStringLiteral("places")),
               QStringLiteral("meter-1"));
    // The canvas says what stands at the port.
    settle();
    REQUIRE(view->node_accessible_name(backend.ports().front().id)
                .contains(QStringLiteral("Meter device")));
}

TEST_CASE("plugin fixtures: without the capability, or without the plugin, "
          "nothing is offered and nothing is made")
{
    for (const int reason : {0, 1})
    {
        FakeStudioBackend backend;
        capabilities caps = canvas_caps();
        plugin_view host = placeable_sample();
        if (reason == 0)
        {
            // This build does not take the messages of a fixture.
            caps.plugin_fixtures = false;
        }
        else
        {
            // The plugin is there but not running: it cannot stand at a port.
            host.state = plugin_state::off;
        }
        backend.set_capabilities(caps);
        backend.fake_plugins().set_plugins({host});
        backend.fake_plugins().flush();
        ShellWindow window(backend);
        window.show();
        settle();
        auto* canvas = window.findChild<CanvasController*>();
        REQUIRE(canvas != nullptr);
        // No entry on the Add sheet, and no place to name it from.
        REQUIRE(
            !canvas->placeable_fixture_type(host.id, QStringLiteral("meter"))
                 .has_value());
        // A request naming the type anyway is refused before anything is
        // made, so no port stands there with a part that cannot run.
        REQUIRE(!canvas->add_request(meter_request()));
        REQUIRE(backend.ports().empty());
        REQUIRE(!instance_ask(backend).has_value());
    }
}

TEST_CASE("plugin fixtures: a setup naming a type asks the plugin on load")
{
    QSettings settings;
    settings.clear();
    QTemporaryDir directory;
    const QString path = saved_meter_setup(directory);

    FakeStudioBackend backend;
    backend.set_capabilities(canvas_caps());
    const plugin_view host = placeable_sample();
    backend.fake_plugins().set_plugins({host});
    backend.fake_plugins().flush();
    ShellWindow window(backend);
    window.enable_background(path, false);
    REQUIRE(vss_test::wait_until([&backend]
                                 { return backend.ports().size() == 1; }));
    std::optional<fake_plugin_request> asked;
    REQUIRE(vss_test::wait_until(
        [&backend, &asked]
        {
            asked = instance_ask(backend);
            return asked.has_value();
        }));
    REQUIRE(asked.has_value());
    REQUIRE_EQ(asked->plugin_id, host.id);
    REQUIRE_EQ(asked->path, QStringLiteral("meter"));
    REQUIRE_EQ(asked->values.value(QStringLiteral("places")),
               QStringLiteral("meter-1"));
    // The port keeps the part it was read with, whatever the plugin answers.
    REQUIRE_EQ(provided_at(backend, QStringLiteral("meter-1")).size(),
               std::size_t{1});
    settings.clear();
}

TEST_CASE("plugin fixtures: a plugin that is not running keeps its part and "
          "says so, and no instance is asked")
{
    QSettings settings;
    settings.clear();
    QTemporaryDir directory;
    const QString path = saved_meter_setup(directory);

    FakeStudioBackend backend;
    backend.set_capabilities(canvas_caps());
    plugin_view host = placeable_sample();
    host.state = plugin_state::off;
    backend.fake_plugins().set_plugins({host});
    backend.fake_plugins().flush();
    ShellWindow window(backend);
    window.enable_background(path, false);
    REQUIRE(vss_test::wait_until([&backend]
                                 { return backend.ports().size() == 1; }));
    settle();
    // The part is kept and shown, as it is today, and nothing is claimed: no
    // instance was asked of a plugin that is not running.
    REQUIRE_EQ(provided_at(backend, QStringLiteral("meter-1")).size(),
               std::size_t{1});
    REQUIRE(!instance_ask(backend).has_value());
    settings.clear();
}

TEST_CASE("plugin fixtures: undoing the placement takes the port, the part "
          "and the instance back")
{
    FakeStudioBackend backend;
    capabilities caps = canvas_caps();
    // The step is in the Edit menu, as every canvas change is.
    caps.undo = true;
    backend.set_capabilities(caps);
    const plugin_view host = placeable_sample();
    backend.fake_plugins().set_plugins({host});
    backend.fake_plugins().flush();
    ShellWindow window(backend);
    window.show();
    settle();

    auto* canvas = window.findChild<CanvasController*>();
    REQUIRE(canvas != nullptr);
    const auto choice =
        canvas->placeable_fixture_type(host.id, QStringLiteral("meter"));
    REQUIRE(choice.has_value());
    REQUIRE_EQ(place_from_tile(window, canvas, *choice).size(), 1);
    REQUIRE_EQ(backend.ports().size(), std::size_t{1});
    const auto asked = instance_ask(backend);
    REQUIRE(asked.has_value());
    // The ask names the instance it asked for, which is how the take-back can
    // name the same one.
    REQUIRE(asked->number > 0);

    QAction* undo = window.findChild<QAction*>(QStringLiteral("edit.undo"));
    REQUIRE(undo != nullptr);
    REQUIRE(undo->isEnabled());
    undo->trigger();
    settle();

    // The port and the part named on it are gone, as before the Add.
    REQUIRE(backend.ports().empty());
    // And the instance goes with them: the same request the Plugins page
    // makes, for the number the ask was given, so no part of a plugin is left
    // standing at a port that is gone and the plugin has room again.
    const auto taken = instance_removal(backend);
    REQUIRE(taken.has_value());
    REQUIRE_EQ(taken->plugin_id, host.id);
    REQUIRE_EQ(taken->number, asked->number);
    REQUIRE(!plugin_holds(backend, host.id, QStringLiteral("meter")));
}

TEST_CASE("plugin fixtures: a tile dragged onto the canvas adds the port and "
          "the instance at the drop point, with one undo step")
{
    // The canvas is on show only at the Advanced level.
    QSettings settings;
    settings.clear();
    settings.setValue(QStringLiteral("ui/advanced"), true);
    FakeStudioBackend backend;
    capabilities caps = canvas_caps();
    caps.undo = true;
    backend.set_capabilities(caps);
    // A port already stands there, so the canvas keeps its view while the new
    // node is placed.
    REQUIRE(backend.create_mock_port(QStringLiteral("first"), {},
                                     QStringLiteral("scripted")));
    const plugin_view host = placeable_sample();
    backend.fake_plugins().set_plugins({host});
    backend.fake_plugins().flush();
    ShellWindow window(backend);
    window.show();
    settle();

    auto* canvas = window.findChild<CanvasController*>();
    auto* view = window.findChild<topology::TopologyView*>();
    auto* toolbox =
        window.findChild<topology::Toolbox*>(QStringLiteral("canvasToolbox"));
    REQUIRE(canvas != nullptr);
    REQUIRE(view != nullptr);
    REQUIRE(toolbox != nullptr);
    const auto choice =
        canvas->placeable_fixture_type(host.id, QStringLiteral("meter"));
    REQUIRE(choice.has_value());
    REQUIRE(toolbox->plugin_tile_enabled(host.id, QStringLiteral("meter")));
    canvas->set_sheet(
        [&](canvas_item item, const CanvasController::attempt_function& attempt)
        {
            bundle_request request;
            request.item = item;
            bundle_slot slot;
            slot.kind = slot_kind::plugin_fixture;
            slot.name = QStringLiteral("meter-1");
            slot.plugin_id = choice->plugin_id;
            slot.plugin_name = choice->plugin_name;
            slot.type_id = choice->type_id;
            request.slots = {slot};
            return attempt(request).isEmpty();
        });

    // What the drag of the tile carries, dropped on the canvas.
    view->set_editing(true);
    QMimeData data;
    data.setData(topology::plugin_tile_mime_type(),
                 topology::plugin_tile_payload(
                     {choice->plugin_id, choice->type_id}));
    const QPointF where(300.0, 200.0);
    const QPointF dropped = view->mapToScene(where.toPoint());
    QDragEnterEvent enter(where, Qt::CopyAction, &data, Qt::LeftButton,
                          Qt::NoModifier);
    QApplication::sendEvent(view->viewport(), &enter);
    REQUIRE(enter.isAccepted());
    QDropEvent drop(where, Qt::CopyAction, &data, Qt::LeftButton,
                    Qt::NoModifier);
    QApplication::sendEvent(view->viewport(), &drop);
    settle();

    REQUIRE_EQ(backend.ports().size(), std::size_t{2});
    REQUIRE_EQ(provided_at(backend, QStringLiteral("meter-1")).size(),
               std::size_t{1});
    const auto asked = instance_ask(backend);
    REQUIRE(asked.has_value());
    REQUIRE_EQ(asked->plugin_id, host.id);
    REQUIRE_EQ(asked->values.value(QStringLiteral("places")),
               QStringLiteral("meter-1"));
    // The node stands near the drop point.
    std::optional<vss::endpoint_id> made;
    for (const auto& port : backend.ports())
    {
        if (port.name == QStringLiteral("meter-1"))
            made = port.id;
    }
    REQUIRE(made.has_value());
    const QRectF rect = view->node_rect(*made);
    REQUIRE(std::abs(rect.left() - dropped.x()) < 80.0);
    REQUIRE(std::abs(rect.top() - dropped.y()) < 120.0);

    // One undo step takes the port, the part and the instance back.
    QAction* undo = window.findChild<QAction*>(QStringLiteral("edit.undo"));
    REQUIRE(undo != nullptr);
    REQUIRE(undo->isEnabled());
    undo->trigger();
    settle();
    REQUIRE_EQ(backend.ports().size(), std::size_t{1});
    REQUIRE(instance_removal(backend).has_value());
    REQUIRE(!plugin_holds(backend, host.id, QStringLiteral("meter")));
    REQUIRE(!undo->isEnabled());
    settings.clear();
}

TEST_CASE("plugin fixtures: redo of the placement asks the plugin for one "
          "instance again")
{
    FakeStudioBackend backend;
    capabilities caps = canvas_caps();
    caps.undo = true;
    backend.set_capabilities(caps);
    const plugin_view host = placeable_sample();
    backend.fake_plugins().set_plugins({host});
    backend.fake_plugins().flush();
    ShellWindow window(backend);
    window.show();
    settle();

    auto* canvas = window.findChild<CanvasController*>();
    REQUIRE(canvas != nullptr);
    const auto choice =
        canvas->placeable_fixture_type(host.id, QStringLiteral("meter"));
    REQUIRE(choice.has_value());
    static_cast<void>(place_from_tile(window, canvas, *choice));
    REQUIRE_EQ(instance_asks(backend).size(), std::size_t{1});

    QAction* undo = window.findChild<QAction*>(QStringLiteral("edit.undo"));
    REQUIRE(undo != nullptr);
    undo->trigger();
    settle();
    REQUIRE(backend.ports().empty());
    REQUIRE(!plugin_holds(backend, host.id, QStringLiteral("meter")));

    QAction* redo = window.findChild<QAction*>(QStringLiteral("edit.redo"));
    REQUIRE(redo != nullptr);
    REQUIRE(redo->isEnabled());
    redo->trigger();
    settle();

    // The port and its part are back, and the plugin is asked for one
    // instance again, with the same port's name in the same setting: undo
    // undid the ask, so redo asks.
    REQUIRE_EQ(backend.ports().size(), std::size_t{1});
    REQUIRE_EQ(provided_at(backend, QStringLiteral("meter-1")).size(),
               std::size_t{1});
    const auto asks = instance_asks(backend);
    REQUIRE_EQ(asks.size(), std::size_t{2});
    REQUIRE_EQ(asks[1].plugin_id, host.id);
    REQUIRE_EQ(asks[1].path, QStringLiteral("meter"));
    REQUIRE_EQ(asks[1].values.value(QStringLiteral("places")),
               QStringLiteral("meter-1"));
    REQUIRE(asks[1].number > 0);
    REQUIRE(plugin_holds(backend, host.id, QStringLiteral("meter")));
}

TEST_CASE("plugin fixtures: deleting the port from the canvas takes the "
          "instance back, and Undo asks for it again")
{
    FakeStudioBackend backend;
    auto caps = canvas_caps();
    caps.undo = true;
    backend.set_capabilities(caps);
    const plugin_view host = placeable_sample();
    backend.fake_plugins().set_plugins({host});
    backend.fake_plugins().flush();
    ShellWindow window(backend);
    window.show();
    settle();

    auto* canvas = window.findChild<CanvasController*>();
    REQUIRE(canvas != nullptr);
    const auto choice =
        canvas->placeable_fixture_type(host.id, QStringLiteral("meter"));
    REQUIRE(choice.has_value());
    REQUIRE_EQ(place_from_tile(window, canvas, *choice).size(), 1);
    REQUIRE(instance_ask(backend).has_value());

    canvas->set_confirm([](const QString&, const QString&) { return true; });
    const vss::endpoint_id port = backend.ports().front().id;
    REQUIRE(canvas->remove({port}, {}));
    settle();
    REQUIRE(backend.ports().empty());
    // A port that is made later with this name must not have a device at it
    // that nobody asked for.
    REQUIRE(instance_removal(backend).has_value());
    REQUIRE(!plugin_holds(backend, host.id, QStringLiteral("meter")));

    const std::size_t asked = instance_asks(backend).size();
    QAction* undo = window.findChild<QAction*>(QStringLiteral("edit.undo"));
    REQUIRE(undo != nullptr);
    undo->trigger();
    settle();
    REQUIRE_EQ(backend.ports().size(), std::size_t{1});
    const std::vector<fake_plugin_request> asks = instance_asks(backend);
    REQUIRE_EQ(asks.size(), asked + 1);
    REQUIRE((asks.back().values == asks.front().values));
    REQUIRE(plugin_holds(backend, host.id, QStringLiteral("meter")));
}

// -- a fixture type with settings besides its port ----------------------------

namespace
{

/// A plugin whose fixture type plays a recording: the port, a file that must
/// be given, a choice and a number that have defaults.
plugin_view replay_sample(const QString& file_kind = {})
{
    static_cast<void>(file_kind);
    plugin_view view = sample_of("com.virtualserialstudio.modbus");
    view.id = QStringLiteral("com.virtualserialstudio.recorder");
    view.name = QStringLiteral("Diagnostics and replay");
    view.adds.resize(1);
    plugin_addition& point = view.adds[0];
    point.type_id = QStringLiteral("replay");
    point.type_name = QStringLiteral("Recorded device");
    point.kind = plugin_addition_kind::fixture;
    point.max_instances = 4;
    plugin_parameter_ask port;
    port.id = QStringLiteral("port");
    port.label = QStringLiteral("Port");
    port.place_name = true;
    plugin_parameter_ask file;
    file.id = QStringLiteral("recording");
    file.label = QStringLiteral("Recording to play");
    file.has_typed = true;
    file.typed.id = file.id;
    file.typed.label = file.label;
    file.typed.type = plugin_setting_type::path;
    point.asks = {port, file};
    plugin_setting_view timing;
    timing.id = QStringLiteral("timing");
    timing.label = QStringLiteral("Timing");
    timing.type = plugin_setting_type::choice;
    timing.choices = {{QStringLiteral("recorded"), QStringLiteral("As recorded")},
                      {QStringLiteral("fast"), QStringLiteral("As fast")}};
    timing.default_text = QStringLiteral("recorded");
    plugin_setting_view speed;
    speed.id = QStringLiteral("speed");
    speed.label = QStringLiteral("Speed");
    speed.type = plugin_setting_type::number;
    speed.default_number = 1;
    point.options = {timing, speed};
    return view;
}

} // namespace

TEST_CASE("plugin fixtures: a type that needs its port and other settings is "
          "placeable, with the other settings listed for the sheet")
{
    plugin_snapshot snapshot;
    snapshot.plugins.push_back(replay_sample());
    const auto choices = plugin_fixture_choices(snapshot);
    REQUIRE_EQ(choices.size(), std::size_t{1});
    REQUIRE_EQ(choices[0].place_setting, QStringLiteral("port"));
    // The setting with no default first, then the ones that have one.
    REQUIRE_EQ(choices[0].settings.size(), std::size_t{3});
    REQUIRE_EQ(choices[0].settings[0].setting.id, QStringLiteral("recording"));
    REQUIRE(choices[0].settings[0].required);
    REQUIRE(choices[0].settings[0].setting.type == plugin_setting_type::path);
    REQUIRE_EQ(choices[0].settings[1].setting.id, QStringLiteral("timing"));
    REQUIRE(!choices[0].settings[1].required);
    REQUIRE_EQ(choices[0].settings[2].setting.id, QStringLiteral("speed"));

    // A type that a panel manages is not a tile, and not placed.
    plugin_snapshot managed;
    plugin_view by_panel = replay_sample();
    by_panel.adds[0].panel_id = QStringLiteral("recorder");
    managed.plugins.push_back(by_panel);
    REQUIRE(plugin_fixture_choices(managed).empty());
    REQUIRE(plugin_toolbox_tiles(managed).empty());
}

TEST_CASE("plugin fixtures: an optional setting is listed after the ones that "
          "must be given, and is not required")
{
    plugin_view view = replay_sample();
    plugin_setting_view scenario;
    scenario.id = QStringLiteral("scenario");
    scenario.label = QStringLiteral("Scenario file");
    scenario.type = plugin_setting_type::path;
    scenario.optional = true;
    // The mapping puts it among the options in the manifest's order, here
    // between the choice and the number.
    view.adds[0].options.insert(view.adds[0].options.begin() + 1, scenario);
    plugin_snapshot snapshot;
    snapshot.plugins.push_back(view);
    const auto choices = plugin_fixture_choices(snapshot);
    REQUIRE_EQ(choices.size(), std::size_t{1});
    REQUIRE_EQ(choices[0].settings.size(), std::size_t{4});
    REQUIRE_EQ(choices[0].settings[0].setting.id, QStringLiteral("recording"));
    REQUIRE(choices[0].settings[0].required);
    REQUIRE_EQ(choices[0].settings[1].setting.id, QStringLiteral("timing"));
    REQUIRE_EQ(choices[0].settings[2].setting.id, QStringLiteral("scenario"));
    REQUIRE(!choices[0].settings[2].required);
    REQUIRE(choices[0].settings[2].setting.optional);
    REQUIRE(choices[0].settings[2].denied_note.isEmpty());
    REQUIRE_EQ(choices[0].settings[3].setting.id, QStringLiteral("speed"));

    // A type whose only other setting is an optional one still gets a sheet
    // form, so the person can give it.
    plugin_view only = replay_sample();
    only.adds[0].asks.erase(only.adds[0].asks.begin() + 1);
    only.adds[0].options = {scenario};
    plugin_snapshot alone;
    alone.plugins.push_back(only);
    const auto one_choice = plugin_fixture_choices(alone);
    REQUIRE_EQ(one_choice.size(), std::size_t{1});
    REQUIRE_EQ(one_choice[0].settings.size(), std::size_t{1});
    REQUIRE_EQ(one_choice[0].settings[0].setting.id,
               QStringLiteral("scenario"));
}

TEST_CASE("plugin fixtures: a path setting says so when the person turned down "
          "the permission that lets the plugin use it")
{
    plugin_view view = replay_sample();
    plugin_setting_view reads;
    reads.id = QStringLiteral("scenario");
    reads.label = QStringLiteral("Scenario file");
    reads.type = plugin_setting_type::path;
    reads.optional = true;
    plugin_setting_view writes;
    writes.id = QStringLiteral("log");
    writes.label = QStringLiteral("Log folder");
    writes.type = plugin_setting_type::path;
    writes.path_kind = plugin_path_kind::directory;
    writes.path_access = plugin_path_access::write;
    writes.optional = true;
    view.adds[0].options = {reads, writes};
    plugin_permission_view read_permission;
    read_permission.id = QStringLiteral("fs.read");
    read_permission.required = false;
    plugin_permission_view write_permission;
    write_permission.id = QStringLiteral("fs.write");
    write_permission.required = false;
    view.permissions = {read_permission, write_permission};

    // Both allowed: nothing to say, for the required file as for the others.
    plugin_snapshot allowed;
    allowed.plugins.push_back(view);
    // The choices are kept in a variable: a range-for over a member of an
    // element of a temporary reads memory that is already freed.
    const auto allowed_choices = plugin_fixture_choices(allowed);
    for (const auto& each : allowed_choices.front().settings)
        REQUIRE(each.denied_note.isEmpty());

    // Reading turned down: the file settings say so, the folder it writes to
    // does not, and the plugin's name and the way to change it are in the
    // sentence.
    view.permissions[0].turned_down = true;
    plugin_snapshot no_reading;
    no_reading.plugins.push_back(view);
    const auto settings = plugin_fixture_choices(no_reading).front().settings;
    REQUIRE_EQ(settings.size(), std::size_t{3});
    REQUIRE_EQ(settings[0].setting.id, QStringLiteral("recording"));
    REQUIRE(settings[0].denied_note.contains(
        QStringLiteral("is not allowed to read files")));
    REQUIRE(settings[0].denied_note.contains(view.name));
    REQUIRE(settings[0].denied_note.contains(
        QStringLiteral("Change what it may do...")));
    REQUIRE_EQ(settings[1].setting.id, QStringLiteral("scenario"));
    REQUIRE(settings[1].denied_note.contains(
        QStringLiteral("is not allowed to read files")));
    REQUIRE_EQ(settings[2].setting.id, QStringLiteral("log"));
    REQUIRE(settings[2].denied_note.isEmpty());

    // Writing turned down: only the setting that writes says so.
    view.permissions[0].turned_down = false;
    view.permissions[1].turned_down = true;
    plugin_snapshot no_writing;
    no_writing.plugins.push_back(view);
    const auto others = plugin_fixture_choices(no_writing).front().settings;
    REQUIRE(others[0].denied_note.isEmpty());
    REQUIRE(others[1].denied_note.isEmpty());
    REQUIRE(others[2].denied_note.contains(
        QStringLiteral("is not allowed to write files")));
}

TEST_CASE("plugin fixtures: the settings chosen go to the binding and to the "
          "instance, and a saved setup asks for the same instance")
{
    FakeStudioBackend backend;
    backend.set_capabilities(canvas_caps());
    const plugin_view host = replay_sample();
    backend.fake_plugins().set_plugins({host});
    backend.fake_plugins().flush();
    ShellWindow window(backend);
    window.show();
    settle();
    auto* canvas = window.findChild<CanvasController*>();
    auto* toolbox =
        window.findChild<topology::Toolbox*>(QStringLiteral("canvasToolbox"));
    REQUIRE(canvas != nullptr);
    REQUIRE(toolbox != nullptr);

    canvas->set_sheet(
        [&](canvas_item item, const CanvasController::attempt_function& attempt)
        {
            bundle_request request;
            request.item = item;
            bundle_slot slot;
            slot.kind = slot_kind::plugin_fixture;
            slot.name = QStringLiteral("replay-1");
            slot.plugin_id = host.id;
            slot.plugin_name = host.name;
            slot.type_id = QStringLiteral("replay");
            slot.params_json = QStringLiteral(
                "{\"recording\":\"C:/rec/one.vssrec\",\"speed\":2,"
                "\"timing\":\"fast\"}");
            request.slots = {slot};
            return attempt(request).isEmpty();
        });
    Q_EMIT toolbox->plugin_add_requested(host.id, QStringLiteral("replay"));
    settle();

    // The binding keeps what was chosen, without the port.
    const auto recorded = provided_at(backend, QStringLiteral("replay-1"));
    REQUIRE_EQ(recorded.size(), std::size_t{1});
    REQUIRE(recorded[0].params.find("C:/rec/one.vssrec") != std::string::npos);
    REQUIRE(recorded[0].params.find("port") == std::string::npos);
    // The instance is asked with the port and the chosen settings.
    const auto asked = instance_ask(backend);
    REQUIRE(asked.has_value());
    REQUIRE_EQ(asked->values.value(QStringLiteral("port")),
               QStringLiteral("replay-1"));
    REQUIRE_EQ(asked->values.value(QStringLiteral("recording")),
               QStringLiteral("C:/rec/one.vssrec"));
    REQUIRE_EQ(asked->values.value(QStringLiteral("timing")),
               QStringLiteral("fast"));
    REQUIRE_EQ(asked->values.value(QStringLiteral("speed")),
               QStringLiteral("2"));

    // Opening the setup again asks for the same instance.
    backend.fake_plugins().clear_requests();
    plugin_snapshot snapshot = *backend.fake_plugins().snapshot();
    snapshot.plugins[0].instances.clear();
    backend.fake_plugins().set_snapshot(snapshot);
    backend.fake_plugins().flush();
    ask_fixture_instances(*backend.plugin_backend(),
                          *backend.fake_plugins().snapshot(),
                          backend.snapshot().ports);
    const auto again = instance_ask(backend);
    REQUIRE(again.has_value());
    REQUIRE_EQ(again->values.value(QStringLiteral("recording")),
               QStringLiteral("C:/rec/one.vssrec"));
    REQUIRE_EQ(again->values.value(QStringLiteral("port")),
               QStringLiteral("replay-1"));
}

TEST_CASE("plugin fixtures: a missing file leaves the port with a note, not a "
          "crash")
{
    const plugin_view host = replay_sample();
    plugin_snapshot snapshot;
    snapshot.plugins.push_back(host);
    vss::config::port_entry entry;
    entry.name = "replay-1";
    entry.kind = "mock";
    vss::config::plugin_binding binding;
    binding.id = host.id.toStdString();
    binding.kind = "fixture";
    binding.type = "replay";
    binding.name = host.name.toStdString();
    binding.params = "{\"recording\":\"Z:/no/such/file.vssrec\"}";
    entry.plugins.push_back(binding);
    vss::config::document setup;
    setup.ports.push_back(entry);
    port_view port;
    port.id = 7;
    port.name = QStringLiteral("replay-1");
    const auto parts = describe_port_parts({port}, setup, snapshot);
    REQUIRE_EQ(parts.size(), 1);
    const part_description& note = parts.value(7);
    REQUIRE(!note.running);
    REQUIRE(note.note_shown);
    REQUIRE_EQ(note.badge, QStringLiteral("File missing"));
    REQUIRE(note.note.contains(QStringLiteral("Z:/no/such/file.vssrec")));
    REQUIRE(note.tone == part_tone::warn);

    // A file that is there leaves the part running with nothing said.
    QTemporaryDir directory;
    REQUIRE(directory.isValid());
    const QString file = directory.filePath(QStringLiteral("one.vssrec"));
    {
        QFile made(file);
        REQUIRE(made.open(QIODevice::WriteOnly));
        made.write("x");
    }
    setup.ports[0].plugins[0].params =
        "{\"recording\":\"" + file.toStdString() + "\"}";
    const auto fine = describe_port_parts({port}, setup, snapshot);
    REQUIRE(fine.value(7).running);
    REQUIRE(!fine.value(7).note_shown);
}

// -- panels: the chip and the menus -------------------------------------------

TEST_CASE("plugin chip: a panel that records or plays is named, and its chip "
          "opens the panel")
{
    // The readers: what the host says, and one for each panel at work.
    plugin_snapshot snapshot;
    plugin_view recorder = fake_recorder_plugin();
    snapshot.plugins.push_back(recorder);
    REQUIRE(plugin_readers(snapshot).empty());
    REQUIRE(!traffic_chip(plugin_readers(snapshot)).shown);

    snapshot.plugins[0].panels[0].has_view = true;
    snapshot.plugins[0].panels[0].view.activity =
        plugin_panel_activity::recording;
    traffic_chip_text chip = traffic_chip(plugin_readers(snapshot));
    REQUIRE(chip.shown);
    REQUIRE(chip.recording);
    REQUIRE_EQ(chip.text, QStringLiteral("Recording"));
    REQUIRE_EQ(chip.panel_plugin_id, recorder.id);
    REQUIRE_EQ(chip.panel_id, QStringLiteral("recorder"));
    REQUIRE_EQ(chip.accessible_name,
               QStringLiteral("Diagnostics and replay is recording. Open its "
                              "panel."));
    snapshot.plugins[0].panels[0].view.activity = plugin_panel_activity::playing;
    chip = traffic_chip(plugin_readers(snapshot));
    REQUIRE_EQ(chip.text, QStringLiteral("Playing"));
    REQUIRE(!chip.recording);
    REQUIRE(chip.playing);
    REQUIRE_EQ(chip.accessible_name,
               QStringLiteral("Diagnostics and replay is playing a recording. "
                              "Open its panel."));
    // A plugin that is not running says nothing, whatever its last view said.
    snapshot.plugins[0].state = plugin_state::stopped;
    REQUIRE(plugin_readers(snapshot).empty());
    // A reader the host reports has no panel, and the chip opens Plugins.
    snapshot.plugins[0].state = plugin_state::available;
    snapshot.plugins[0].panels[0].view.activity = plugin_panel_activity::idle;
    plugin_reader host_reader;
    host_reader.plugin_name = QStringLiteral("Wire tap");
    host_reader.port_count = 2;
    snapshot.readers = {host_reader};
    chip = traffic_chip(plugin_readers(snapshot));
    REQUIRE(chip.panel_id.isEmpty());

    // In the window.
    FakeStudioBackend backend;
    capabilities caps;
    caps.plugins = true;
    backend.set_capabilities(caps);
    backend.fake_plugins().set_plugins({recorder});
    backend.fake_plugins().flush();
    ShellWindow window(backend);
    window.show();
    settle();
    auto* bar = window.findChild<StatusBar*>();
    REQUIRE(bar != nullptr);
    REQUIRE(!bar->plugin_chip()->isVisibleTo(&window));

    plugin_panel_view view;
    view.activity = plugin_panel_activity::recording;
    view.status = QStringLiteral("Recording");
    backend.fake_plugins().set_panel_view(recorder.id, QStringLiteral("recorder"),
                                          view);
    backend.fake_plugins().flush();
    settle();
    REQUIRE(bar->plugin_chip()->isVisibleTo(&window));
    REQUIRE_EQ(bar->plugin_chip()->chip()->text(), QStringLiteral("Recording"));
    REQUIRE(bar->plugin_chip()->accessibleName().contains(
        QStringLiteral("Diagnostics and replay")));
    REQUIRE(bar->plugin_chip()->minimumSizeHint().height() >= 24);

    // Pressing it opens the panel's tab, not the Plugins page.
    QDockWidget* dock = window.plugin_panel_dock(recorder.id,
                                                 QStringLiteral("recorder"));
    REQUIRE(dock != nullptr);
    REQUIRE(!dock->isVisible());
    bar->plugin_chip()->click();
    settle();
    REQUIRE(dock->isVisible());
    REQUIRE(backend.fake_plugins().panel_open(recorder.id,
                                              QStringLiteral("recorder")));

    // Playing, then idle: the chip says so and goes.
    view.activity = plugin_panel_activity::playing;
    backend.fake_plugins().set_panel_view(recorder.id, QStringLiteral("recorder"),
                                          view);
    backend.fake_plugins().flush();
    settle();
    REQUIRE_EQ(bar->plugin_chip()->chip()->text(), QStringLiteral("Playing"));
    view.activity = plugin_panel_activity::idle;
    backend.fake_plugins().set_panel_view(recorder.id, QStringLiteral("recorder"),
                                          view);
    backend.fake_plugins().flush();
    settle();
    REQUIRE(!bar->plugin_chip()->isVisibleTo(&window));
}

TEST_CASE("plugin panels: the entries are in the menus of ports and links, "
          "filtered by kind, and choosing one opens the panel and sends place")
{
    // A panel that an earlier test closed would stay closed.
    QSettings().clear();
    FakeStudioBackend backend;
    capabilities caps;
    caps.plugins = true;
    backend.set_capabilities(caps);
    const plugin_view recorder = fake_recorder_plugin();
    backend.fake_plugins().set_plugins({recorder});
    backend.fake_plugins().flush();
    const auto left = backend.create_mock_port(QStringLiteral("left"), {},
                                               QStringLiteral("scripted"));
    const auto right = backend.create_mock_port(QStringLiteral("right"), {},
                                                QStringLiteral("scripted"));
    REQUIRE(left.has_value());
    REQUIRE(right.has_value());
    REQUIRE(backend.connect_ports(*left, *right, {}));

    ShellWindow window(backend);
    window.show();
    auto* advanced = window.findChild<QAction*>(QStringLiteral("view.advanced"));
    REQUIRE(advanced != nullptr);
    if (!advanced->isChecked())
        advanced->trigger();
    settle();

    // A port takes both entries (one is for any place, one for a port), a link
    // only the first.
    const auto for_port = window.panel_menu_entries(false);
    REQUIRE_EQ(for_port.size(), std::size_t{2});
    REQUIRE_EQ(for_port[0].label, QStringLiteral("Record this"));
    REQUIRE_EQ(for_port[1].label, QStringLiteral("Play a recording here"));
    const auto for_link = window.panel_menu_entries(true);
    REQUIRE_EQ(for_link.size(), std::size_t{1});
    REQUIRE_EQ(for_link[0].action_id, QStringLiteral("record-place"));

    // The panel of a decoder is offered where the plugin decodes, only.
    plugin_view decoder = recorder;
    decoder.theme = plugin_theme::decode;
    plugin_instance_view reads;
    reads.number = 7;
    reads.decoder = true;
    reads.places = {QStringLiteral("right")};
    decoder.instances = {reads};
    backend.fake_plugins().set_plugins({decoder});
    backend.fake_plugins().flush();
    REQUIRE(window.panel_menu_entries(false, QStringLiteral("left")).empty());
    REQUIRE_EQ(window.panel_menu_entries(false, QStringLiteral("right")).size(),
               std::size_t{2});
    backend.fake_plugins().set_plugins({recorder});
    backend.fake_plugins().flush();
    settle();

    auto* view = window.findChild<topology::TopologyView*>();
    REQUIRE(view != nullptr);
    REQUIRE(view->node_menu_labels(*left).contains(
        QStringLiteral("Play a recording here")));
    const vss::link_id link = backend.links().front().id;
    REQUIRE(view->link_menu_labels(link).contains(QStringLiteral("Record this")));
    REQUIRE(!view->link_menu_labels(link).contains(
        QStringLiteral("Play a recording here")));
    // In edit mode too.
    view->set_editing(true);
    REQUIRE(view->link_menu_labels(link).contains(QStringLiteral("Record this")));
    REQUIRE(view->node_menu_labels(*left).contains(QStringLiteral("Record this")));
    view->set_editing(false);

    // The panel is closed, because nothing feeds it. Choosing the entry of a
    // port opens it once and sends the place.
    REQUIRE(!backend.fake_plugins().panel_open(recorder.id,
                                               QStringLiteral("recorder")));
    backend.fake_plugins().clear_panel_requests();
    window.run_panel_place(for_port[0], QStringLiteral("left"));
    settle();
    const auto events = backend.fake_plugins().panel_events();
    REQUIRE_EQ(events.size(), std::size_t{1});
    REQUIRE(events[0].event == plugin_panel_event_kind::place);
    REQUIRE_EQ(events[0].id, QStringLiteral("record-place"));
    REQUIRE(events[0].value.isArray());
    REQUIRE_EQ(events[0].value.toArray().at(0).toString(),
               QStringLiteral("left"));
    const auto requests = backend.fake_plugins().panel_requests();
    REQUIRE_EQ(std::count_if(requests.begin(), requests.end(),
                             [](const fake_panel_request& each) {
                                 return each.kind ==
                                        fake_panel_request::kind_of::open;
                             }),
               std::ptrdiff_t{1});
    QDockWidget* dock =
        window.plugin_panel_dock(recorder.id, QStringLiteral("recorder"));
    REQUIRE(dock != nullptr);
    REQUIRE(dock->isVisible());

    // In Simple mode there are none: the panels are an Advanced tool.
    advanced->trigger();
    settle();
    REQUIRE(!advanced->isChecked());
    REQUIRE(window.panel_menu_entries(false).empty());
}

TEST_CASE("plugins page: Show closes the page and selects the port that the "
          "decoder reads")
{
    QSettings().clear();
    FakeStudioBackend backend;
    capabilities caps;
    caps.plugins = true;
    backend.set_capabilities(caps);
    const auto bus = backend.create_mock_port(QStringLiteral("bus"), {},
                                              QStringLiteral("x"));
    REQUIRE(bus.has_value());
    const auto spare = backend.create_mock_port(QStringLiteral("a-spare"), {},
                                                QStringLiteral("x"));
    REQUIRE(spare.has_value());
    const plugin_view pool =
        decoders_of("org.example.pool", "Pool",
                    {decoder_named("aqualink", "AquaLink", "")});
    FakePluginBackend& host = backend.fake_plugins();
    host.set_plugins({pool});
    host.set_place_names({QStringLiteral("a-spare"), QStringLiteral("bus")});
    host.flush();
    ShellWindow window(backend);
    window.show();
    auto* advanced =
        window.findChild<QAction*>(QStringLiteral("view.advanced"));
    if (!advanced->isChecked())
        advanced->trigger();
    settle();
    host.add_instance(pool.id, QStringLiteral("aqualink"),
                      {{QStringLiteral("place"), QStringLiteral("bus")}});
    host.flush();
    settle();
    auto* ports = window.findChild<PortsPanel*>();
    REQUIRE(ports != nullptr);
    ports->select_port(*spare);
    REQUIRE_EQ(ports->selected_port(), *spare);

    // The page is modal, so what happens on it is arranged before it opens.
    bool pressed = false;
    QTimer::singleShot(
        0, &window,
        [&]
        {
            auto* page =
                qobject_cast<PluginsDialog*>(QApplication::activeModalWidget());
            if (page == nullptr)
                return;
            page->select(pool.id);
            settle();
            auto* show = page->detail()->findChild<QPushButton*>(
                QStringLiteral("pluginDetailShowUse"));
            if (show != nullptr)
            {
                pressed = true;
                show->click();
            }
            else
                page->reject();
        });
    auto* open = window.findChild<QAction*>(QStringLiteral("tools.plugins"));
    REQUIRE(open != nullptr);
    open->trigger();
    settle();
    REQUIRE(pressed);
    REQUIRE_EQ(ports->selected_port(), *bus);
}
