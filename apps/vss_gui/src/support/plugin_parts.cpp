//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "support/plugin_parts.hpp"

#include "support/licence_text.hpp"
#include "support/plugin_text.hpp"

#include <vss/core/profile.hpp>

#include <QCoreApplication>
#include <QDateTime>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

namespace vss::gui::support
{
namespace
{

/// The plugin as the part names it: the host's name when it is installed, else
/// what the setup recorded, else the id.
QString shown_name(const plugin_part& part, const plugin_view* plugin)
{
    if (plugin != nullptr && !plain_text(plugin->name).isEmpty())
        return plain_text(plugin->name);
    if (!plain_text(part.plugin_name).isEmpty())
        return plain_text(part.plugin_name);
    return plain_text(part.plugin_id);
}

bool is_running(const plugin_view* plugin)
{
    return plugin != nullptr && (plugin->state == plugin_state::available ||
                                 plugin->state == plugin_state::starting);
}

} // namespace

QString part_action_text(part_action action)
{
    switch (action)
    {
    case part_action::none:
        return {};
    case part_action::switch_on:
        return QCoreApplication::translate("PluginPart", "Switch on");
    case part_action::review_and_decide:
        return QCoreApplication::translate("PluginPart", "Review and decide");
    case part_action::show_in_plugins:
        return QCoreApplication::translate("PluginPart", "Show in Plugins");
    case part_action::licence:
        return QCoreApplication::translate("PluginPart", "Licence");
    case part_action::start_again:
        return QCoreApplication::translate("PluginPart", "Start again");
    }
    return {};
}

part_description describe_part(const plugin_part& part,
                               const plugin_view* plugin)
{
    // A null plugin means the plugin is not installed. Start with the fields
    // that are true whatever the state is.
    part_description out;
    out.plugin_id = part.plugin_id;
    const QString name = shown_name(part, plugin);
    const QString type = plain_text(part.type_name);
    out.state = plugin != nullptr ? plugin->state : plugin_state::not_installed;
    out.state_text = state_text(out.state);

    // The line saying where the part comes from adds the trust level only
    // when the plugin is known.
    if (plugin != nullptr)
    {
        out.provided_by = QCoreApplication::translate(
                              "PluginPart", "%1, from the plugin %2 (%3)")
                              .arg(type, name, trust_line(*plugin));
    }
    else
    {
        out.provided_by =
            QCoreApplication::translate("PluginPart", "%1, from the plugin %2")
                .arg(type, name);
    }
    // A running plugin needs no badge, action or note, so return early with
    // only the accessible name filled in.
    out.running = is_running(plugin);
    if (out.running)
    {
        out.accessible_name =
            QCoreApplication::translate("PluginPart", "%1, %2")
                .arg(plain_text(part.target_name), type);
        return out;
    }
    // From here the plugin is not running: mark the part with a badge and a
    // matching accessible name.
    out.badge =
        QCoreApplication::translate("PluginPart", "Plugin not available");
    out.accessible_name = QCoreApplication::translate(
                              "PluginPart", "%1, %2, plugin not available")
                              .arg(plain_text(part.target_name), type);

    // The action and how serious it is follow the plugin's state; the
    // sentence follows what the part is.
    const auto act = [&out](part_action action, part_tone tone)
    {
        out.action = action;
        out.tone = tone;
        out.action_text = part_action_text(action);
    };
    // The groups pick the wording of the note. Several plugin states share
    // one group when the note would say the same thing.
    enum class group
    {
        off,
        decision,
        blocked,
        licence,
        stopped,
        cannot,
        missing
    };
    // Map the plugin state to a group and to the action offered. A missing
    // plugin is the default.
    group which = group::missing;
    if (plugin != nullptr)
    {
        switch (plugin->state)
        {
        case plugin_state::off:
            which = group::off;
            act(part_action::switch_on, part_tone::info);
            break;
        case plugin_state::needs_decision:
            which = group::decision;
            act(part_action::review_and_decide, part_tone::warn);
            break;
        case plugin_state::blocked:
        case plugin_state::needs_isolation:
            which = group::blocked;
            act(part_action::show_in_plugins, part_tone::info);
            break;
        case plugin_state::needs_licence:
            which = group::licence;
            act(part_action::licence, part_tone::warn);
            break;
        case plugin_state::stopped:
            // A stopped plugin that still has fixed replies is less serious
            // than one that has nothing to send.
            which = group::stopped;
            act(part_action::start_again,
                part.fixed_replies ? part_tone::warn : part_tone::danger);
            break;
        case plugin_state::needs_newer_studio:
        case plugin_state::cannot_be_used:
        case plugin_state::not_used:
            which = group::cannot;
            act(part_action::show_in_plugins, part_tone::info);
            break;
        case plugin_state::not_installed:
            which = group::missing;
            act(part_action::show_in_plugins, part_tone::info);
            break;
        case plugin_state::available:
        case plugin_state::starting:
            // These states are not described as unavailable here.
            break;
        }
    }
    else
    {
        // No plugin record at all: the only help is the plugins page.
        act(part_action::show_in_plugins, part_tone::info);
    }

    // The note depends first on the kind of part. Generators and link
    // behaviours have their own wording; fixtures use the group below.
    out.note_shown = true;
    if (part.kind == part_kind::generator)
    {
        out.note = QCoreApplication::translate(
                       "PluginPart", "The generator %1 is not running.")
                       .arg(type);
        return out;
    }
    // A link behaviour that is not running either drops data or passes it
    // on unchanged, and the note says which.
    if (part.kind == part_kind::link_behaviour)
    {
        out.note =
            part.drops_on_timeout
                ? QCoreApplication::translate(
                      "PluginPart",
                      "The link behaviour %1 is not running, so data on this "
                      "link is being dropped.")
                      .arg(type)
                : QCoreApplication::translate(
                      "PluginPart",
                      "The link behaviour %1 is not running, so data on this "
                      "link passes unchanged.")
                      .arg(type);
        return out;
    }
    // A fixture note: why the plugin is not running and what the port does
    // meanwhile.
    switch (which)
    {
    case group::off:
        out.note = QCoreApplication::translate(
                       "PluginPart",
                       "This fixture comes from the plugin %1, which is "
                       "switched off. The port stays open and sends nothing.")
                       .arg(name);
        break;
    case group::decision:
        out.note = QCoreApplication::translate(
                       "PluginPart",
                       "This fixture comes from the plugin %1, which is "
                       "waiting for your decision. The port stays open and "
                       "sends nothing.")
                       .arg(name);
        break;
    case group::blocked:
        out.note = QCoreApplication::translate(
                       "PluginPart",
                       "This fixture comes from the plugin %1, which your "
                       "administrator has blocked. The port stays open and "
                       "sends nothing.")
                       .arg(name);
        break;
    case group::licence:
        // The licence reason comes from the plugin's own licence state.
        out.note = QCoreApplication::translate(
                       "PluginPart",
                       "This fixture comes from the plugin %1. %2 The port "
                       "stays open and sends nothing.")
                       .arg(name, reason_sentence(plugin->licence_reason,
                                                  plugin->licence_status));
        break;
    case group::stopped:
        // With fixed replies the fixture keeps answering without the plugin.
        out.note =
            part.fixed_replies
                ? QCoreApplication::translate(
                      "PluginPart",
                      "The plugin %1 has stopped. This fixture still sends "
                      "its fixed replies. Anything the plugin worked out "
                      "itself has stopped.")
                      .arg(name)
                : QCoreApplication::translate(
                      "PluginPart",
                      "The plugin %1 has stopped, so this fixture sends "
                      "nothing.")
                      .arg(name);
        break;
    case group::cannot:
        out.note = QCoreApplication::translate(
                       "PluginPart",
                       "This fixture comes from the plugin %1, which cannot "
                       "run in this version of Studio. The port stays open "
                       "and sends nothing.")
                       .arg(name);
        break;
    case group::missing:
        out.note = QCoreApplication::translate(
                       "PluginPart",
                       "This fixture needs the plugin %1, which is not "
                       "installed on this computer. The port stays open and "
                       "sends nothing.")
                       .arg(name);
        break;
    }
    return out;
}

namespace
{

/// The path settings of a point, with how each is used: its id, and whether it
/// is a folder and is read or written.
std::vector<plugin_setting_view> path_settings_of(const plugin_addition& add)
{
    std::vector<plugin_setting_view> out;
    for (const plugin_parameter_ask& ask : add.asks)
    {
        if (ask.has_typed && ask.typed.type == plugin_setting_type::path)
            out.push_back(ask.typed);
    }
    for (const plugin_setting_view& option : add.options)
    {
        if (option.type == plugin_setting_type::path)
            out.push_back(option);
    }
    return out;
}

/// What the sheet of a fixture type says, once a path is chosen for `setting`,
/// when the person turned down the permission that lets the plugin use it
/// (`fs.read` for a file or folder it reads, `fs.write` for one it writes).
/// The plugin cannot read or write the path without it, so it will turn the
/// path down when it makes its instance. Empty when the plugin may use paths.
QString path_denied_note(const plugin_view& plugin,
                         const plugin_setting_view& setting)
{
    if (setting.type != plugin_setting_type::path)
        return {};
    const bool writes = setting.path_access == plugin_path_access::write;
    const QString needed =
        writes ? QStringLiteral("fs.write") : QStringLiteral("fs.read");
    const bool turned_down =
        std::any_of(plugin.permissions.begin(), plugin.permissions.end(),
                    [&needed](const plugin_permission_view& each)
                    { return each.id == needed && each.turned_down; });
    if (!turned_down)
        return {};
    const QString change = quoted(QCoreApplication::translate(
        "PluginsDialog", "Change what it may do..."));
    const QString name = plain_text(plugin.name);
    return writes
               ? QCoreApplication::translate(
                     "PluginToolbox",
                     "%1 is not allowed to write files, so it will turn down "
                     "what you choose here. To change that, open Plugins and "
                     "choose %2.")
                     .arg(name, change)
               : QCoreApplication::translate(
                     "PluginToolbox",
                     "%1 is not allowed to read files, so it will turn down "
                     "what you choose here. To change that, open Plugins and "
                     "choose %2.")
                     .arg(name, change);
}

/// Whether a path a setup names can be used now. It is looked at as often as
/// the window is told of a change, so the answer is kept for a moment: a path
/// on a share that has gone does not make the window wait each time.
bool path_usable(const QString& path, const plugin_setting_view& setting)
{
    struct kept
    {
        bool usable = false;
        qint64 at = 0;
    };
    static QHash<QString, kept> cache;
    const QString key =
        path + QLatin1Char('|') +
        QString::number(static_cast<int>(setting.path_kind)) +
        QString::number(static_cast<int>(setting.path_access));
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const auto found = cache.constFind(key);
    if (found != cache.constEnd() && now - found->at < 2000)
        return found->usable;
    const QFileInfo info(path);
    bool usable = false;
    if (setting.path_kind == plugin_path_kind::directory)
        usable = info.isDir();
    else if (setting.path_access == plugin_path_access::write)
        usable = info.isFile() || QFileInfo(info.absolutePath()).isDir();
    else
        usable = info.isFile() && info.isReadable();
    if (cache.size() > 256)
        cache.clear();
    cache.insert(key, {usable, now});
    return usable;
}

} // namespace

void note_missing_file(part_description& out,
                       const vss::config::plugin_binding& binding,
                       const plugin_part& part, const plugin_view& plugin)
{
    if (binding.params.empty())
        return;
    const plugin_addition* point = nullptr;
    for (const plugin_addition& each : plugin.adds)
    {
        if (each.type_id == QString::fromStdString(binding.type))
            point = &each;
    }
    if (point == nullptr)
        return;
    const QJsonObject params =
        QJsonDocument::fromJson(QByteArray::fromStdString(binding.params))
            .object();
    for (const plugin_setting_view& setting : path_settings_of(*point))
    {
        const QString path = params.value(setting.id).toString();
        if (path.isEmpty() || path_usable(path, setting))
            continue;
        const QString type = plain_text(part.type_name);
        // The same kind of banner as a plugin that is not there: the port
        // stays, and says what it waits for.
        out.running = false;
        out.badge = QCoreApplication::translate("PluginPart", "File missing");
        out.accessible_name =
            QCoreApplication::translate("PluginPart",
                                        "%1, %2, file missing")
                .arg(plain_text(part.target_name), type);
        out.state_text = QCoreApplication::translate("PluginPart",
                                                     "File missing");
        out.note_shown = true;
        out.tone = part_tone::warn;
        out.note =
            setting.path_kind == plugin_path_kind::directory
                ? QCoreApplication::translate(
                      "PluginPart",
                      "The folder %1 that this fixture needs is missing or "
                      "cannot be read. The port stays open and sends nothing "
                      "until it can. Remove the port and add the fixture "
                      "again to choose another folder.")
                      .arg(plain_text(path))
                : QCoreApplication::translate(
                      "PluginPart",
                      "The file %1 that this fixture needs is missing or "
                      "cannot be read. The port stays open and sends nothing "
                      "until it can. Remove the port and add the fixture "
                      "again to choose another file.")
                      .arg(plain_text(path));
        out.action = part_action::none;
        out.action_text.clear();
        return;
    }
}

QHash<vss::endpoint_id, part_description>
describe_port_parts(const std::vector<port_view>& ports,
                    const vss::config::document& setup,
                    const plugin_snapshot& snapshot)
{
    VSS_PROFILE_ZONE("gui.support.plugin_parts.port_parts");
    QHash<vss::endpoint_id, part_description> out;
    for (const vss::config::port_entry& entry : setup.ports)
    {
        for (const vss::config::plugin_binding& binding : entry.plugins)
        {
            if (binding.kind != "fixture" && binding.kind != "generator")
                continue;
            const QString name = QString::fromStdString(entry.name);
            const auto port = std::find_if(ports.begin(), ports.end(),
                                           [&name](const port_view& each)
                                           { return each.name == name; });
            if (port == ports.end())
                continue;
            plugin_part part;
            part.plugin_id = QString::fromStdString(binding.id);
            part.plugin_name = QString::fromStdString(binding.name);
            part.target_name = name;
            part.kind = binding.kind == "generator" ? part_kind::generator
                                                    : part_kind::fixture;
            part.type_name = QString::fromStdString(binding.type);
            // The copy that is used, not one that is shadowed.
            const plugin_view* found = nullptr;
            for (const plugin_view& each : snapshot.plugins)
            {
                if (each.id == part.plugin_id &&
                    (found == nullptr ||
                     found->state == plugin_state::not_used))
                    found = &each;
            }
            if (found != nullptr)
            {
                for (const plugin_addition& add : found->adds)
                {
                    if (add.type_id == part.type_name)
                        part.type_name = add.type_name;
                }
            }
            part_description described = describe_part(part, found);
            if (described.running && found != nullptr)
                note_missing_file(described, binding, part, *found);
            out.insert(port->id, std::move(described));
        }
    }
    return out;
}

void warn_of_equipment(QHash<vss::endpoint_id, part_description>& parts,
                       const StudioBackend& backend)
{
    VSS_PROFILE_ZONE("gui.support.plugin_parts.warn_of_equipment");
    for (auto part = parts.begin(); part != parts.end(); ++part)
    {
        if (part->running && sends_to_equipment_on_bus(backend, part.key()))
        {
            part->bus_warning = QCoreApplication::translate(
                "PluginPart",
                "What this plugin sends goes out to real equipment on the bus. "
                "It can go over the replies of other devices. Take the port "
                "off the bus if the equipment is in use.");
        }
    }
}

// -- the toolbox --------------------------------------------------------------

std::vector<plugin_tile_text>
plugin_toolbox_tiles(const plugin_snapshot& snapshot, bool fixtures_can_run)
{
    VSS_PROFILE_ZONE("gui.support.plugin_parts.tiles");
    // Collect one tile per fixture type a plugin adds, keeping the plugin's
    // name beside it so the tiles can be sorted afterwards.
    struct entry
    {
        QString plugin_name;
        plugin_tile_text tile;
    };
    std::vector<entry> entries;
    for (const plugin_view& plugin : snapshot.plugins)
    {
        // The plugin's state decides whether its tiles can be used and, if
        // not, what the tile says about why.
        QString reason;
        bool enabled = false;
        const QString name = plain_text(plugin.name);
        switch (plugin.state)
        {
        case plugin_state::available:
            enabled = true;
            break;
        case plugin_state::starting:
            reason =
                QCoreApplication::translate("PluginToolbox", "%1 is starting.")
                    .arg(name);
            break;
        case plugin_state::needs_licence:
            reason =
                reason_sentence(plugin.licence_reason, plugin.licence_status);
            break;
        case plugin_state::stopped:
            reason = QCoreApplication::translate(
                         "PluginToolbox",
                         "%1 has stopped. Open Plugins to start it again.")
                         .arg(name);
            break;
        case plugin_state::off:
        case plugin_state::needs_decision:
        case plugin_state::blocked:
        case plugin_state::needs_isolation:
        case plugin_state::not_used:
        case plugin_state::needs_newer_studio:
        case plugin_state::cannot_be_used:
        case plugin_state::not_installed:
            continue;
        }
        for (const plugin_addition& addition : plugin.adds)
        {
            // Only fixtures become toolbox tiles; other additions are placed
            // elsewhere.
            if (addition.kind != plugin_addition_kind::fixture ||
                !addition.panel_id.isEmpty())
                continue;
            plugin_tile_text tile;
            tile.plugin_id = plugin.id;
            tile.type_id = addition.type_id;
            tile.label = plain_text(addition.type_name);
            // A plugin that is available still cannot stand in for a device
            // until this build's plugin host takes the messages of a fixture.
            const QString no_fixture = QCoreApplication::translate(
                "PluginToolbox",
                "%1 cannot be placed yet. This build of Studio does not take "
                "the messages of a fixture, so a plugin cannot stand in for a "
                "device at a port.");
            const bool usable = enabled && fixtures_can_run;
            const QString why =
                enabled && !fixtures_can_run
                    ? no_fixture.arg(plain_text(addition.type_name))
                    : reason;
            // A tile that cannot be used shows the reason where a
            // description would otherwise be.
            tile.enabled = usable;
            tile.reason = why;
            tile.accessible_name =
                QCoreApplication::translate("PluginToolbox", "%1, plugin")
                    .arg(tile.label);
            QString description =
                QCoreApplication::translate("PluginToolbox",
                                            "Fixture from the plugin %1. %2.")
                    .arg(name, trust_line(plugin));
            // The plugin's own description is appended after the trust line.
            const QString own = plain_text(addition.description);
            if (!own.isEmpty())
                description += QLatin1Char(' ') + own;
            tile.accessible_description = usable ? description : why;
            tile.tooltip =
                usable ? QCoreApplication::translate(
                              "PluginToolbox", "%1\nFrom the plugin %2\n%3")
                              .arg(tile.label, name, trust_line(plugin))
                        : why;
            entries.push_back({name, tile});
        }
    }
    // Order by plugin name, then by tile label, ignoring case. A stable sort
    // keeps equal entries in the order the plugins listed them.
    std::stable_sort(
        entries.begin(), entries.end(),
        [](const entry& left, const entry& right)
        {
            const int by_plugin = QString::compare(
                left.plugin_name, right.plugin_name, Qt::CaseInsensitive);
            if (by_plugin != 0)
                return by_plugin < 0;
            return QString::compare(left.tile.label, right.tile.label,
                                    Qt::CaseInsensitive) < 0;
        });
    std::vector<plugin_tile_text> tiles;
    tiles.reserve(entries.size());
    for (entry& each : entries)
        tiles.push_back(std::move(each.tile));
    return tiles;
}

// -- decoders -----------------------------------------------------------------

namespace
{

/// The decoders of the plugins that are on: the tools of `analyse` plugins, or
/// the protocols of all the others.
std::vector<decoder_choice> choices_of(const plugin_snapshot& snapshot,
                                       bool tools)
{
    std::vector<decoder_choice> out;
    for (const plugin_view& plugin : snapshot.plugins)
    {
        if ((plugin.theme == plugin_theme::analyse) != tools)
            continue;
        QString reason;
        bool enabled = false;
        const QString name = plain_text(plugin.name);
        switch (plugin.state)
        {
        case plugin_state::available:
            enabled = true;
            break;
        case plugin_state::starting:
            reason =
                QCoreApplication::translate("PluginToolbox", "%1 is starting.")
                    .arg(name);
            break;
        case plugin_state::needs_licence:
            reason =
                reason_sentence(plugin.licence_reason, plugin.licence_status);
            break;
        case plugin_state::stopped:
            reason = QCoreApplication::translate(
                         "PluginToolbox",
                         "%1 has stopped. Open Plugins to start it again.")
                         .arg(name);
            break;
        case plugin_state::off:
        case plugin_state::needs_decision:
        case plugin_state::blocked:
        case plugin_state::needs_isolation:
        case plugin_state::not_used:
        case plugin_state::needs_newer_studio:
        case plugin_state::cannot_be_used:
        case plugin_state::not_installed:
            continue;
        }
        for (const plugin_addition& addition : plugin.adds)
        {
            if (!addition.decoder || !addition.panel_id.isEmpty())
                continue;
            decoder_choice choice;
            choice.plugin_id = plugin.id;
            choice.plugin_name = name;
            choice.type_id = addition.type_id;
            choice.type_name = plain_text(addition.type_name);
            choice.description = plain_text(addition.description);
            choice.summary = plain_text(addition.summary);
            choice.official = plugin.trust == plugin_trust::official;
            // The first setting that names a place is the port to read, and
            // the port is known. Every other one is asked for.
            for (const plugin_parameter_ask& ask : addition.asks)
            {
                if (ask.place_name && choice.place_setting.isEmpty())
                {
                    choice.place_setting = ask.id;
                    choice.place_multiple = ask.multiple;
                    continue;
                }
                plugin_setting_view asked;
                if (ask.has_typed)
                    asked = ask.typed;
                else
                {
                    asked.id = ask.id;
                    asked.label = ask.label;
                    asked.help = ask.help;
                    asked.type = ask.place_name ? plugin_setting_type::place
                                                : plugin_setting_type::text;
                }
                asked.required = true;
                choice.settings.push_back(std::move(asked));
            }
            for (const plugin_setting_view& option : addition.options)
            {
                const bool place = option.type == plugin_setting_type::place ||
                                   option.type == plugin_setting_type::places;
                if (place && choice.place_setting.isEmpty())
                {
                    choice.place_setting = option.id;
                    choice.place_multiple =
                        option.type == plugin_setting_type::places;
                    continue;
                }
                choice.settings.push_back(option);
            }
            // A decoder that does not name a setting for the place is given
            // the place as `place`, which the host adds to its settings.
            if (choice.place_setting.isEmpty())
                choice.place_setting = QStringLiteral("place");
            choice.usable = enabled && !addition.needs_settings;
            choice.reason = reason;
            if (enabled && addition.needs_settings)
                choice.reason = QCoreApplication::translate(
                                    "PluginToolbox",
                                    "%1 needs settings that are set in Plugins.")
                                    .arg(choice.type_name);
            out.push_back(std::move(choice));
        }
    }
    std::stable_sort(
        out.begin(), out.end(),
        [](const decoder_choice& left, const decoder_choice& right)
        {
            const int by_plugin = QString::compare(
                left.plugin_name, right.plugin_name, Qt::CaseInsensitive);
            if (by_plugin != 0)
                return by_plugin < 0;
            return QString::compare(left.type_name, right.type_name,
                                    Qt::CaseInsensitive) < 0;
        });
    return out;
}

/// What reads `place`, of the plugins whose theme is `analyse` or of the
/// others.
std::vector<decoder_in_use> readers_of(const plugin_snapshot& snapshot,
                                       const QString& place, bool tools)
{
    std::vector<decoder_in_use> out;
    if (place.isEmpty())
        return out;
    for (const plugin_view& plugin : snapshot.plugins)
    {
        if ((plugin.theme == plugin_theme::analyse) != tools)
            continue;
        for (const plugin_instance_view& instance : plugin.instances)
        {
            if (!instance.decoder || !instance.places.contains(place))
                continue;
            decoder_in_use use;
            use.plugin_id = plugin.id;
            use.plugin_name = plain_text(plugin.name);
            use.type_id = instance.point_id;
            use.type_name = plain_text(instance.point_name);
            use.values = instance.values;
            use.instance = instance.number;
            use.state = instance.state;
            for (const plugin_addition& each : plugin.adds)
            {
                if (each.type_id == instance.point_id)
                    use.has_settings = std::any_of(
                        each.options.begin(), each.options.end(),
                        [](const plugin_setting_view& option)
                        {
                            return option.type != plugin_setting_type::place &&
                                   option.type != plugin_setting_type::places;
                        });
            }
            out.push_back(std::move(use));
        }
    }
    return out;
}

/// A plugin says how many places one of its decoders reads at a time. Those
/// that have no room for one more cannot be used, and say so.
void limit_choices(std::vector<decoder_choice>& choices,
                   const plugin_snapshot& snapshot,
                   const QString& replaced_plugin, quint64 replaced_instance)
{
    for (decoder_choice& choice : choices)
    {
        if (!choice.usable)
            continue;
        const auto plugin =
            std::find_if(snapshot.plugins.begin(), snapshot.plugins.end(),
                         [&choice](const plugin_view& each)
                         { return each.id == choice.plugin_id; });
        if (plugin == snapshot.plugins.end())
            continue;
        const auto type = std::find_if(
            plugin->adds.begin(), plugin->adds.end(),
            [&choice](const plugin_addition& each)
            { return each.decoder && each.type_id == choice.type_id; });
        const auto running =
            std::count_if(plugin->instances.begin(), plugin->instances.end(),
                          [&](const plugin_instance_view& each)
                          {
                              return each.point_id == choice.type_id &&
                                     !each.transient &&
                                     !(choice.plugin_id == replaced_plugin &&
                                       each.number == replaced_instance);
                          });
        if (type == plugin->adds.end() || running < type->max_instances)
            continue;
        choice.usable = false;
        choice.reason =
            QCoreApplication::translate(
                "PluginToolbox", "%1 reads as many ports as it can at a time.")
                .arg(choice.type_name);
    }
}

} // namespace

std::vector<decoder_choice> decoder_choices(const plugin_snapshot& snapshot)
{
    return choices_of(snapshot, false);
}

QString decoder_key(const decoder_choice& choice)
{
    return choice.plugin_id + QLatin1Char('/') + choice.type_id;
}

decode_availability decode_availability_of(const plugin_snapshot& snapshot)
{
    decode_availability out;
    const std::vector<decoder_choice> choices = decoder_choices(snapshot);
    out.shown = !choices.empty();
    for (const decoder_choice& each : choices)
    {
        if (each.usable)
            out.enabled = true;
    }
    if (out.shown && !out.enabled)
        out.reason = choices.front().reason;
    return out;
}

std::vector<decoder_in_use> decoders_reading(const plugin_snapshot& snapshot,
                                             const QString& place)
{
    return readers_of(snapshot, place, false);
}

std::vector<decoder_choice> decoder_choices_for(const plugin_snapshot& snapshot,
                                                const QString& place,
                                                const QString& replaced_plugin,
                                                quint64 replaced_instance)
{
    std::vector<decoder_choice> out = decoder_choices(snapshot);
    for (const decoder_in_use& use : decoders_reading(snapshot, place))
    {
        if (use.plugin_id == replaced_plugin &&
            use.instance == replaced_instance)
            continue;
        for (decoder_choice& choice : out)
        {
            // A decoder that cannot be used for another reason keeps it.
            if (!choice.usable || choice.plugin_id != use.plugin_id ||
                choice.type_id != use.type_id)
                continue;
            choice.usable = false;
            choice.reason = QCoreApplication::translate(
                                "PluginToolbox", "%1 is already decoded as %2.")
                                .arg(place, choice.type_name);
        }
    }
    limit_choices(out, snapshot, replaced_plugin, replaced_instance);
    return out;
}

// -- tools that look at a whole port or link ----------------------------------

std::vector<analysis_tool> analysis_tools_for(const plugin_snapshot& snapshot,
                                              const QString& place)
{
    std::vector<decoder_choice> choices = choices_of(snapshot, true);
    limit_choices(choices, snapshot, {}, 0);
    const std::vector<decoder_in_use> reading =
        readers_of(snapshot, place, true);
    std::vector<analysis_tool> out;
    for (decoder_choice& choice : choices)
    {
        analysis_tool tool;
        for (const plugin_view& plugin : snapshot.plugins)
        {
            if (plugin.id == choice.plugin_id && !plugin.panels.empty())
                tool.panel_id = plugin.panels.front().id;
        }
        const auto use =
            std::find_if(reading.begin(), reading.end(),
                         [&choice](const decoder_in_use& each)
                         {
                             return each.plugin_id == choice.plugin_id &&
                                    each.type_id == choice.type_id;
                         });
        if (use != reading.end())
        {
            tool.on = true;
            tool.instance = use->instance;
            tool.state = use->state;
            tool.values = use->values;
            // What runs can always be switched off.
            choice.usable = true;
            choice.reason.clear();
        }
        tool.choice = std::move(choice);
        out.push_back(std::move(tool));
    }
    return out;
}

QString tool_purpose(const decoder_choice& tool)
{
    return tool.summary.isEmpty() ? tool.description : tool.summary;
}

QString tool_finding(const plugin_snapshot& snapshot, const analysis_tool& tool)
{
    for (const plugin_view& plugin : snapshot.plugins)
    {
        if (plugin.id != tool.choice.plugin_id)
            continue;
        qsizetype places = 0;
        for (const plugin_instance_view& each : plugin.instances)
        {
            if (each.decoder)
                places += each.places.size();
        }
        if (places != 1)
            return {};
        for (const plugin_panel_decl& panel : plugin.panels)
        {
            if (panel.id != tool.panel_id)
                continue;
            for (const plugin_panel_note& note : panel.view.notes)
            {
                if (note.finding)
                    return plain_text(note.label);
            }
        }
    }
    return {};
}

const std::vector<plugin_theme>& plugin_themes()
{
    static const std::vector<plugin_theme> themes = {
        plugin_theme::decode,   plugin_theme::analyse, plugin_theme::record,
        plugin_theme::simulate, plugin_theme::remote,  plugin_theme::other};
    return themes;
}

QString theme_name(plugin_theme theme)
{
    switch (theme)
    {
    case plugin_theme::decode:
        return QCoreApplication::translate("PluginTheme", "Decode");
    case plugin_theme::analyse:
        return QCoreApplication::translate("PluginTheme", "Analyse");
    case plugin_theme::record:
        return QCoreApplication::translate("PluginTheme", "Record and replay");
    case plugin_theme::simulate:
        return QCoreApplication::translate("PluginTheme", "Simulate");
    case plugin_theme::remote:
        return QCoreApplication::translate("PluginTheme", "Other computers");
    case plugin_theme::other:
        break;
    }
    return QCoreApplication::translate("PluginTheme", "Other");
}

QString theme_summary(plugin_theme theme)
{
    switch (theme)
    {
    case plugin_theme::decode:
        return QCoreApplication::translate("PluginTheme",
                                           "Read the traffic as messages");
    case plugin_theme::analyse:
        return QCoreApplication::translate("PluginTheme",
                                           "Look at a whole line");
    case plugin_theme::record:
        return QCoreApplication::translate(
            "PluginTheme", "Keep the traffic and play it again");
    case plugin_theme::simulate:
        return QCoreApplication::translate("PluginTheme",
                                           "Stand in for a device");
    case plugin_theme::remote:
        return QCoreApplication::translate("PluginTheme",
                                           "Reach a second Studio");
    case plugin_theme::other:
        break;
    }
    return {};
}

bool panel_in_use(const plugin_view& plugin)
{
    return plugin.adds.empty() || !plugin.instances.empty();
}

std::vector<place_panel_entry>
panel_entries_for(const plugin_snapshot& snapshot, bool for_link,
                  const QString& place)
{
    std::vector<place_panel_entry> out;
    for (const plugin_view& plugin : snapshot.plugins)
    {
        if (plugin.state != plugin_state::available)
            continue;
        // The tools of a port have their own menu, "Analyse", which leads to
        // their panels.
        if (!for_link && plugin.theme == plugin_theme::analyse)
            continue;
        // The panel of a decoder has nothing to show about a place that the
        // plugin does not decode.
        if (plugin.theme == plugin_theme::decode && !place.isEmpty() &&
            std::none_of(plugin.instances.begin(), plugin.instances.end(),
                         [&place](const plugin_instance_view& each) {
                             return each.decoder && each.places.contains(place);
                         }))
            continue;
        for (const plugin_panel_decl& panel : plugin.panels)
        {
            for (const plugin_place_action& each : panel.place_actions)
            {
                const bool fits =
                    each.kinds == plugin_place_kind::any ||
                    each.kinds == (for_link ? plugin_place_kind::link
                                            : plugin_place_kind::port);
                if (!fits)
                    continue;
                place_panel_entry made;
                made.entry.plugin_id = plugin.id;
                made.entry.panel_id = panel.id;
                made.entry.action_id = each.id;
                made.entry.label = plain_text(each.label);
                made.entry.plugin_name = plain_text(plugin.name);
                made.theme = plugin.theme;
                out.push_back(std::move(made));
            }
        }
    }
    return out;
}

std::optional<analysis_tool>
unknown_protocol_tool(const plugin_snapshot& snapshot, const QString& place)
{
    const std::vector<analysis_tool> tools =
        analysis_tools_for(snapshot, place);
    const auto found = std::find_if(
        tools.begin(), tools.end(),
        [](const analysis_tool& each)
        {
            return each.choice.usable &&
                   each.choice.plugin_id ==
                       QLatin1String("com.virtualserialstudio.detective");
        });
    if (found == tools.end())
        return std::nullopt;
    return *found;
}

std::optional<decoder_to_change> find_decoder(const plugin_snapshot& snapshot,
                                              const QString& plugin_id,
                                              const QString& type_id,
                                              quint64 instance)
{
    decoder_to_change out;
    bool found = false;
    for (const bool tools : {false, true})
    {
        for (decoder_choice& each : choices_of(snapshot, tools))
        {
            if (each.plugin_id != plugin_id || each.type_id != type_id)
                continue;
            out.choice = std::move(each);
            found = true;
        }
    }
    if (!found)
        return std::nullopt;
    for (const plugin_view& plugin : snapshot.plugins)
    {
        if (plugin.id != plugin_id)
            continue;
        for (const plugin_instance_view& each : plugin.instances)
        {
            if (each.number != instance || each.point_id != type_id)
                continue;
            out.values = each.values;
            return out;
        }
    }
    return std::nullopt;
}

QMap<QString, QString>
suggested_values(const std::vector<plugin_setting_view>& settings,
                 const plugin_snapshot& snapshot, const QString& place)
{
    QMap<QString, QString> out;
    const std::vector<decoder_in_use> decoders =
        decoders_reading(snapshot, place);
    for (const plugin_setting_view& each : settings)
    {
        if (each.type != plugin_setting_type::choice)
            continue;
        for (const decoder_in_use& decoder : decoders)
        {
            const bool known =
                std::any_of(each.choices.begin(), each.choices.end(),
                            [&decoder](const plugin_setting_choice& option)
                            { return option.value == decoder.type_id; });
            if (!known)
                continue;
            if (each.default_text != decoder.type_id)
                out.insert(each.id, decoder.type_id);
            break;
        }
    }
    return out;
}

void start_decoder(PluginBackend& host, const decoder_choice& choice,
                   const QString& place, QMap<QString, QString> values)
{
    if (!choice.place_setting.isEmpty())
        values.insert(choice.place_setting,
                      choice.place_multiple
                          ? plugin_list_value(QStringList{place})
                          : place);
    host.add_instance(choice.plugin_id, choice.type_id, values);
}

void switch_analysis(PluginBackend& host, const plugin_snapshot& snapshot,
                     const QString& plugin_id, const QString& type_id,
                     const QString& place, bool on)
{
    for (const analysis_tool& each : analysis_tools_for(snapshot, place))
    {
        if (each.choice.plugin_id != plugin_id ||
            each.choice.type_id != type_id || each.on == on)
            continue;
        if (!on)
            host.remove_instance(plugin_id, each.instance);
        else if (each.choice.usable)
            start_decoder(
                host, each.choice, place,
                suggested_values(each.choice.settings, snapshot, place));
    }
}

// -- placing a plugin's fixture type ------------------------------------------

std::vector<plugin_fixture_choice>
plugin_fixture_choices(const plugin_snapshot& snapshot)
{
    VSS_PROFILE_ZONE("gui.support.plugin_parts.fixture_choices");
    std::vector<plugin_fixture_choice> out;
    for (const plugin_view& plugin : snapshot.plugins)
    {
        // Only a plugin that runs now.  An entry that cannot be filled this
        // moment would say something false: the tile of a plugin that is
        // starting, has stopped or needs a licence stays, disabled, and says
        // why, and Plugins is where its instance is added.
        if (plugin.state != plugin_state::available)
            continue;
        const QString name = plain_text(plugin.name);
        for (const plugin_addition& addition : plugin.adds)
        {
            if (addition.kind != plugin_addition_kind::fixture ||
                addition.decoder || addition.needs_settings ||
                !addition.panel_id.isEmpty())
                continue;
            // The port of a fixture is one of the instance's settings: the
            // host sends `fixture.create` with the name it finds there.  A
            // type that asks for one place and for settings the sheet can
            // draw is one Studio can place: the port is the slot's port, and
            // the sheet asks for the rest (a file to play, a choice, a
            // number).  A type that asks for two places is not, because the
            // slot has one port.
            QString place;
            bool placeable = true;
            std::vector<plugin_fixture_setting> others;
            for (const plugin_parameter_ask& ask : addition.asks)
            {
                if (ask.place_name)
                {
                    // The port of a fixture is one place: a setting that
                    // names several does not fit the slot.
                    if (!place.isEmpty() || ask.multiple)
                    {
                        placeable = false;
                        break;
                    }
                    place = ask.id;
                    continue;
                }
                plugin_fixture_setting other;
                other.required = true;
                if (ask.has_typed)
                {
                    other.setting = ask.typed;
                    other.denied_note = path_denied_note(plugin, ask.typed);
                }
                else
                {
                    other.setting.id = ask.id;
                    other.setting.label = ask.label;
                    other.setting.help = ask.help;
                    other.setting.type = plugin_setting_type::text;
                }
                others.push_back(std::move(other));
            }
            if (!placeable || place.isEmpty())
                continue;
            for (const plugin_setting_view& option : addition.options)
            {
                if (option.id == place)
                    continue;
                plugin_fixture_setting other;
                other.setting = option;
                other.denied_note = path_denied_note(plugin, option);
                others.push_back(std::move(other));
            }
            // No room for one more instance of the type: nothing would be
            // made, so the entry would promise what does not happen.
            const int held = static_cast<int>(
                std::count_if(plugin.instances.begin(), plugin.instances.end(),
                              [&addition](const plugin_instance_view& each)
                              { return each.point_id == addition.type_id; }));
            if (held >= addition.max_instances)
                continue;
            plugin_fixture_choice choice;
            choice.plugin_id = plugin.id;
            choice.plugin_name = name;
            choice.type_id = addition.type_id;
            choice.type_name = plain_text(addition.type_name);
            choice.place_setting = place;
            choice.settings = std::move(others);
            choice.provided_by =
                QCoreApplication::translate("PluginToolbox",
                                            "Provided by the plugin %1 (%2).")
                    .arg(name, trust_line(plugin));
            out.push_back(std::move(choice));
        }
    }
    std::stable_sort(
        out.begin(), out.end(),
        [](const plugin_fixture_choice& left,
           const plugin_fixture_choice& right)
        {
            const int by_plugin = QString::compare(
                left.plugin_name, right.plugin_name, Qt::CaseInsensitive);
            if (by_plugin != 0)
                return by_plugin < 0;
            return QString::compare(left.type_name, right.type_name,
                                    Qt::CaseInsensitive) < 0;
        });
    return out;
}

void ask_fixture_instances(
    PluginBackend& host, const plugin_snapshot& snapshot,
    std::span<const vss::config::port_entry> ports)
{
    const auto choices = plugin_fixture_choices(snapshot);
    for (const vss::config::port_entry& entry : ports)
    {
        // Only a mock port can have a device standing in for it, so only
        // such a port names a plugin's fixture part.
        if (entry.kind != "mock")
            continue;
        const QString port_name = QString::fromStdString(entry.name);
        for (const vss::config::plugin_binding& binding : entry.plugins)
        {
            if (binding.kind != "fixture")
                continue;
            const QString plugin_id = QString::fromStdString(binding.id);
            const QString type_id = QString::fromStdString(binding.type);
            const auto wanted = [&](const plugin_fixture_choice& each)
            {
                return each.plugin_id == plugin_id &&
                       each.type_id == type_id;
            };
            const auto choice =
                std::find_if(choices.begin(), choices.end(), wanted);
            if (choice == choices.end())
                continue;
            // The same values the Plugins page gives an instance: the
            // setting that names the port, with the port's name; the rest
            // are the plugin's own defaults.
            // What the sheet asked, which the setup recorded, comes first: the
            // setting that names the port is always the port's own name.
            QMap<QString, QString> values = instance_values_from_params(
                QString::fromStdString(binding.params));
            values.insert(choice->place_setting, port_name);
            host.add_instance(plugin_id, type_id, values);
        }
    }
}

void drop_fixture_instances(
    PluginBackend& host, std::span<const vss::config::port_entry> ports)
{
    for (const vss::config::port_entry& entry : ports)
    {
        const QString port_name = QString::fromStdString(entry.name);
        for (const vss::config::plugin_binding& binding : entry.plugins)
        {
            if (binding.kind != "fixture")
                continue;
            // By the port's name, because that is all the canvas knows of
            // the instance it asked for.
            host.drop_instance(QString::fromStdString(binding.id),
                               QString::fromStdString(binding.type),
                               port_name);
        }
    }
}

// -- the chip in the status bar -----------------------------------------------

traffic_chip_text traffic_chip(const std::vector<plugin_reader>& readers)
{
    traffic_chip_text out;
    if (readers.empty())
        return out;
    out.shown = true;
    out.recording =
        std::any_of(readers.begin(), readers.end(),
                    [](const plugin_reader& each) { return each.recording; });
    out.playing =
        !out.recording &&
        std::any_of(readers.begin(), readers.end(),
                    [](const plugin_reader& each) { return each.playing; });
    out.text =
        out.recording
            ? QCoreApplication::translate("PluginTrafficChip", "Recording")
            : (out.playing ? QCoreApplication::translate("PluginTrafficChip",
                                                         "Playing")
                           : QCoreApplication::translate("PluginTrafficChip",
                                                         "Reading data"));
    if (readers.size() > 1)
    {
        out.accessible_name = QCoreApplication::translate(
            "PluginTrafficChip", "%n plugins are reading data. Open Plugins.",
            nullptr, static_cast<int>(readers.size()));
        return out;
    }
    const plugin_reader& one = readers.front();
    const QString name = plain_text(one.plugin_name);
    if (!one.panel_id.isEmpty())
    {
        // It comes from a panel, which the chip opens.
        out.panel_plugin_id = one.plugin_id;
        out.panel_id = one.panel_id;
        out.accessible_name =
            one.recording
                ? QCoreApplication::translate(
                      "PluginTrafficChip",
                      "%1 is recording. Open its panel.")
                      .arg(name)
                : QCoreApplication::translate(
                      "PluginTrafficChip",
                      "%1 is playing a recording. Open its panel.")
                      .arg(name);
        return out;
    }
    if (one.recording)
    {
        out.accessible_name =
            one.port_count == 1
                ? QCoreApplication::translate(
                      "PluginTrafficChip",
                      "%1 is recording data on 1 port. Open Plugins.")
                      .arg(name)
                : QCoreApplication::translate(
                      "PluginTrafficChip",
                      "%1 is recording data on %n ports. Open Plugins.",
                      nullptr, one.port_count)
                      .arg(name);
    }
    else
    {
        out.accessible_name =
            one.port_count == 1
                ? QCoreApplication::translate(
                      "PluginTrafficChip",
                      "%1 is reading data on 1 port. Open Plugins.")
                      .arg(name)
                : QCoreApplication::translate(
                      "PluginTrafficChip",
                      "%1 is reading data on %n ports. Open Plugins.", nullptr,
                      one.port_count)
                      .arg(name);
    }
    return out;
}

std::vector<plugin_reader> plugin_readers(const plugin_snapshot& snapshot)
{
    std::vector<plugin_reader> out = snapshot.readers;
    for (const plugin_view& plugin : snapshot.plugins)
    {
        // A panel that belongs to a plugin that is not running says nothing:
        // its last view is old.
        if (plugin.state != plugin_state::available)
            continue;
        for (const plugin_panel_decl& panel : plugin.panels)
        {
            if (!panel.has_view ||
                panel.view.activity == plugin_panel_activity::idle)
                continue;
            plugin_reader each;
            each.plugin_name = plugin.name;
            each.plugin_id = plugin.id;
            each.panel_id = panel.id;
            each.recording =
                panel.view.activity == plugin_panel_activity::recording;
            each.playing =
                panel.view.activity == plugin_panel_activity::playing;
            out.push_back(std::move(each));
        }
    }
    return out;
}

// -- notices ------------------------------------------------------------------

std::vector<plugin_notice_text> plugin_notices(const plugin_snapshot& before,
                                               const plugin_snapshot& after,
                                               const QStringList& used)
{
    // Compare two snapshots and raise a notice for each plugin that changed
    // in a way the person should hear about.
    std::vector<plugin_notice_text> out;
    // Plugins are matched by id and folder, because one id can be installed
    // in more than one folder.
    const auto find = [](const plugin_snapshot& snapshot,
                         const plugin_view& like) -> const plugin_view*
    {
        for (const plugin_view& each : snapshot.plugins)
        {
            if (each.id == like.id && each.folder == like.folder)
                return &each;
        }
        return nullptr;
    };
    // A plugin counts as used when the setup lists it or the caller says so.
    const auto is_used = [&used](const plugin_view& plugin)
    { return !plugin.used_in.empty() || used.contains(plugin.id); };
    // States in which the plugin has been started at some point.
    const auto running = [](plugin_state state)
    {
        return state == plugin_state::available ||
               state == plugin_state::starting ||
               state == plugin_state::stopped;
    };

    // Walk the new snapshot and look each plugin up in the old one.
    for (const plugin_view& now : after.plugins)
    {
        const QString name = plain_text(now.name);
        const plugin_view* was = find(before, now);
        plugin_notice_text notice;
        notice.plugin_id = now.id;
        notice.folder = now.folder;
        if (was == nullptr)
        {
            // A plugin found that was not there, which has to be decided.
            if (now.state != plugin_state::needs_decision)
                continue;
            notice.kind = plugin_notice_kind::new_plugin;
            notice.text =
                QCoreApplication::translate(
                    "PluginNotice",
                    "A new plugin was found: %1. It will not run until you "
                    "decide.")
                    .arg(name);
            notice.action = QCoreApplication::translate("PluginNotice",
                                                        "Review and decide");
            notice.action_decides = true;
            out.push_back(notice);
            continue;
        }
        // Nothing changed that matters, so say nothing.
        if (was->state == now.state && was->hash == now.hash)
            continue;
        // Changed after approval: the content hash differs and the plugin
        // was put back to waiting for a decision.
        if (now.state == plugin_state::needs_decision &&
            now.note == plugin_note::decision_changed && was->hash != now.hash)
        {
            notice.kind = plugin_notice_kind::changed;
            notice.warn = true;
            notice.text =
                QCoreApplication::translate(
                    "PluginNotice",
                    "%1 changed since you approved it and has been stopped.")
                    .arg(name);
            notice.action = QCoreApplication::translate("PluginNotice",
                                                        "Review and decide");
            notice.action_decides = true;
            out.push_back(notice);
        }
        else if (now.state == plugin_state::stopped &&
                 was->state != plugin_state::stopped && is_used(now))
        {
            // Only a plugin that the open setup uses is worth a notice.
            notice.kind = plugin_notice_kind::stopped;
            notice.warn = true;
            notice.text =
                QCoreApplication::translate(
                    "PluginNotice",
                    "The plugin %1 has stopped. Parts of this setup that use "
                    "it are not running.")
                    .arg(name);
            notice.action =
                QCoreApplication::translate("PluginNotice", "Plugins");
            notice.second =
                QCoreApplication::translate("PluginNotice", "Start again");
            out.push_back(notice);
        }
        else if (now.state == plugin_state::cannot_be_used &&
                 now.note == plugin_note::withdrawn && running(was->state))
        {
            // The publisher withdrew a plugin that was running.
            notice.kind = plugin_notice_kind::withdrawn;
            notice.warn = true;
            notice.text =
                QCoreApplication::translate(
                    "PluginNotice",
                    "%1 was withdrawn by Virtual Serial Studio and has been "
                    "stopped.")
                    .arg(name);
            notice.action =
                QCoreApplication::translate("PluginNotice", "Plugins");
            out.push_back(notice);
        }
    }
    return out;
}

} // namespace vss::gui::support
