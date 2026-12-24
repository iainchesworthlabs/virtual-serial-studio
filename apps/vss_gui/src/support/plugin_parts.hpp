//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the rest of Studio says about plugins
// (docs/gui-design/docs/screens/10-plugins.md, sections "Toolbox", "A plugin's
// parts on the canvas and in the lists", "Plugin notices" and "A plugin is
// reading traffic"): the toolbox tiles of a plugin's fixture types, the note
// for a port, a link or a generator whose plugin is not available, and the
// chip that says a plugin reads data. These are pure functions of what the
// host reported, so every state can be read in a test.
//

#pragma once

#include "backend/canvas_edit.hpp"
#include "backend/plugin_backend.hpp"
#include "backend/plugin_part_view.hpp"
#include "backend/plugin_view.hpp"

#include "backend/view_types.hpp"

#include <vss/config/document.hpp>

#include <QHash>
#include <QString>

#include <span>
#include <vector>

namespace vss::gui::support
{

// -- the toolbox --------------------------------------------------------------

/// One tile of the Plugins group: a fixture type of a plugin that is on.
struct plugin_tile_text
{
    QString plugin_id;
    QString type_id;
    /// The type's name, which is the tile's label.
    QString label;
    /// "<type name>, plugin".
    QString accessible_name;
    /// "Fixture from the plugin <plugin name>. <trust line>." and the type's
    /// own description.
    QString accessible_description;
    /// Three lines when the tile is enabled, the reason when it is not.
    QString tooltip;
    /// Why the tile is disabled, or empty.
    QString reason;
    bool enabled = false;
};

/// The tiles of the Plugins group, ordered by plugin name and then type name.
/// A plugin the user switched off, or cannot switch on, has none: the rule of
/// the spec is to hide what the user did not choose and to show, disabled
/// and with its reason, what they did choose and cannot use now.
/// `fixtures_can_run` is `capabilities::plugin_fixtures`: without it a tile of
/// a fixture type is disabled, with the reason, however well the plugin is.
std::vector<plugin_tile_text>
plugin_toolbox_tiles(const plugin_snapshot& snapshot,
                     bool fixtures_can_run = true);

// -- decoders -----------------------------------------------------------------

/// One decoder type of a plugin, as "Decode as..." offers it.
struct decoder_choice
{
    QString plugin_id;
    QString plugin_name;
    QString type_id;
    QString type_name;
    /// The id of the setting that names the place to read, or empty.
    QString place_setting;
    /// That setting names several places, so its value is a list that
    /// `plugin_list_value` writes, here with the one place.
    bool place_multiple = false;
    /// It can be started from "Decode as...". When not, `reason` says why.
    bool usable = false;
    QString reason;
};

/// The decoder types of the plugins that are on, ordered by plugin name and
/// then type name. A plugin that is off or cannot be switched on has none, as
/// for the toolbox; one that is on and cannot be used now is listed with the
/// reason. A decoder with a setting other than the place to read is listed
/// as one to set up in Plugins.
std::vector<decoder_choice> decoder_choices(const plugin_snapshot& snapshot);

/// Whether "Decode as..." can be offered, for the port menu and the
/// Inspector alike.
struct decode_availability
{
    /// A plugin with a decoder is installed and on, or was and cannot be used
    /// now.
    bool shown = false;
    /// At least one decoder can be started now.
    bool enabled = false;
    /// Why none can, when `shown` and not `enabled`: the first decoder's
    /// reason. Otherwise empty.
    QString reason;
};

decode_availability decode_availability_of(const plugin_snapshot& snapshot);

/// A decoder instance that reads one port or link.
struct decoder_in_use
{
    QString plugin_id;
    QString plugin_name;
    /// The id of the decoder's extension point.
    QString type_id;
    /// The decoder's own name, as the plugin declares it.
    QString type_name;
    /// Studio's number for the instance.
    quint64 instance = 0;
    plugin_instance_state state = plugin_instance_state::not_running;
};

/// The decoder instances whose settings name `place`, in the order the host
/// lists them: those of the first plugin first. A place nothing reads has
/// none.
std::vector<decoder_in_use> decoders_reading(const plugin_snapshot& snapshot,
                                             const QString& place);

/// The decoder types as "Decode as..." offers them for `place`. A decoder that
/// reads the place already cannot be started there again: a second one would
/// find the same frames, and the Monitor would show each of them twice. It is
/// listed as not usable, with that as the reason. Another decoder can read the
/// place beside it. For "Change...", `replaced_plugin` and `replaced_instance`
/// name the instance that goes, which does not count.
std::vector<decoder_choice>
decoder_choices_for(const plugin_snapshot& snapshot, const QString& place,
                    const QString& replaced_plugin = {},
                    quint64 replaced_instance = 0);

// -- the canvas: placing a plugin's fixture type ------------------------------

// A fixture type that needs one place and other settings (a file to play, a
// choice, a number) is placed too: the port is the slot's port, and the Add
// sheet asks for the rest.

/// The fixture types of the plugins that a port can be made for, in the order
/// the toolbox tiles are: by plugin name, then type name.  A type is here only
/// when Studio can make its instance by naming the port and nothing else: its
/// settings have one place to name and no other setting that must be typed.
/// A type with more to set is not offered, as an entry that could not be
/// filled would say something false; Plugins is where such a type is added.
/// A plugin that is not available has no entry, and neither has a type that
/// has no room for one more instance.
std::vector<plugin_fixture_choice>
plugin_fixture_choices(const plugin_snapshot& snapshot);

/// Asks the plugin for one instance of every fixture part on these ports,
/// with the setting that names the port and the settings the setup recorded
/// in the part's `params`; the plugin's own defaults are the rest.  Only the types Studio can place by naming the port, and only
/// where the plugin has room for one more: a part whose plugin is missing,
/// switched off, not running or full keeps what the port says about it, and
/// nothing here says otherwise.
void ask_fixture_instances(
    PluginBackend& host, const plugin_snapshot& snapshot,
    std::span<const vss::config::port_entry> ports);

/// Takes back the instance of every fixture part on these ports, by the
/// name of the port it was made for.  A port that names no part, and a
/// plugin that has nothing to take back, change nothing.
void drop_fixture_instances(
    PluginBackend& host, std::span<const vss::config::port_entry> ports);

// -- parts on the canvas ------------------------------------------------------

enum class part_kind
{
    fixture,
    generator,
    link_behaviour
};

/// What a saved setup records about one thing a plugin provides.
struct plugin_part
{
    QString plugin_id;
    /// The plugin's name as the setup recorded it, for when it is not
    /// installed. Plain text.
    QString plugin_name;
    QString type_name;
    /// The port's or the link's name.
    QString target_name;
    part_kind kind = part_kind::fixture;
    /// The fixture answers with fixed replies of its own when its plugin
    /// stops.
    bool fixed_replies = false;
    /// A link behaviour that was set to stop data when the plugin does not
    /// answer.
    bool drops_on_timeout = false;
};

using vss::gui::part_action;
using vss::gui::part_description;
using vss::gui::part_tone;

/// Turns `out` (the description of a part whose plugin runs) into a note that
/// a file or folder its settings name is missing or cannot be read, when one
/// is. The port keeps its place on the canvas: nothing is thrown away.
void note_missing_file(part_description& out,
                       const vss::config::plugin_binding& binding,
                       const plugin_part& part, const plugin_view& plugin);

/// `plugin` is the plugin the part names, or null when none with that id is
/// installed.
part_description describe_part(const plugin_part& part,
                               const plugin_view* plugin);

QString part_action_text(part_action action);

/// The plugin parts of the ports of a setup: for each port that has a fixture
/// or a generator from a plugin, what it says about that plugin now. A port
/// whose plugin is available is in the result too, with `running` set.
QHash<vss::endpoint_id, part_description>
describe_port_parts(const std::vector<port_view>& ports,
                    const vss::config::document& setup,
                    const plugin_snapshot& snapshot);

// -- the chip in the status bar -----------------------------------------------

struct traffic_chip_text
{
    bool shown = false;
    /// "Recording", "Playing" or "Reading data".
    QString text;
    bool recording = false;
    bool playing = false;
    QString accessible_name;
    /// The one panel the chip comes from, when the chip says one plugin is
    /// recording or playing for a panel. Pressing the chip then opens that
    /// panel instead of the Plugins page. Both empty otherwise.
    QString panel_plugin_id;
    QString panel_id;
};

traffic_chip_text traffic_chip(const std::vector<plugin_reader>& readers);

/// What reads or plays now: the readers the host reports, and one for each
/// panel of a plugin that can run whose latest view says it records or plays.
/// A plugin cannot read traffic without a sign on the screen.
std::vector<plugin_reader> plugin_readers(const plugin_snapshot& snapshot);

// -- notices in the main window -----------------------------------------------

enum class plugin_notice_kind
{
    new_plugin,
    changed,
    stopped,
    withdrawn
};

struct plugin_notice_text
{
    plugin_notice_kind kind = plugin_notice_kind::new_plugin;
    /// "info" and "warn" as the banner kinds.
    bool warn = false;
    QString plugin_id;
    QString folder;
    QString text;
    /// The first action, which opens Plugins or the decision.
    QString action;
    bool action_decides = false;
    /// "Start again", for a stopped plugin; empty otherwise.
    QString second;
};

/// The notices that follow from the host's snapshot changing from `before` to
/// `after`. Nothing is said about a plugin that was already known and did not
/// change. `used` is the set of plugin ids this setup uses.
std::vector<plugin_notice_text> plugin_notices(const plugin_snapshot& before,
                                               const plugin_snapshot& after,
                                               const QStringList& used);

} // namespace vss::gui::support
