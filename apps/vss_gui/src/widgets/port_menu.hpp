//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include <QString>
#include <QStringList>

#include <functional>
#include <vector>

class QMenu;
class QObject;

namespace vss::gui
{

/// What the Send, Monitor and fixture actions of a port's menu can do.
enum class port_menu_action
{
    send_bytes,
    toggle_repeat,
    open_monitor,
    decode_as,
    edit_script,
    toggle_generator,
    toggle_echo
};

/// An entry that a plugin's panel adds to the menu of a port or a link
/// (`place_actions` of its manifest). The label is the plugin's, as plain
/// text.
struct panel_menu_entry
{
    QString plugin_id;
    QString panel_id;
    /// The id of the entry in the manifest, which the panel is sent.
    QString action_id;
    QString label;
    /// The plugin's name, for a tooltip.
    QString plugin_name;
};

/// A tool that looks at the whole traffic of a port, such as Bus health, in
/// the "Analyse" menu of the port. It has a check mark while it is on.
struct port_menu_tool
{
    QString plugin_id;
    QString type_id;
    /// The panel that shows what it found, or empty.
    QString panel_id;
    /// The tool's name, as plain text.
    QString name;
    /// Why it cannot be switched on now, or empty.
    QString reason;
    /// The second line of the entry: what it found while it is on, and else
    /// what it is for.
    QString line;
    bool on = false;
};

/// What decides which of those actions a port's menu shows and how they read.
/// The window fills it in; the Ports list and the Topology only draw it.
struct port_menu_state
{
    /// Advanced mode: the repeat is an Advanced control.
    bool advanced = false;
    /// The port is a mock fixture: it gets the generator and echo.
    bool fixture = false;
    /// A repeating send is running from this port.
    bool repeating = false;
    /// The byte generator of this fixture is running.
    bool generating = false;
    /// The fixture echoes what it receives.
    bool echoing = false;
    /// The build can echo (`Capabilities::fixture_echo`).
    bool echo_available = false;
    /// The build can answer with a script (`Capabilities::port_scripts`); an
    /// Advanced entry of every port.
    bool script_available = false;
    /// "Decode as..." is shown (Advanced): a plugin with a decoder is
    /// installed and on, or was and cannot be used now.
    bool decode_shown = false;
    /// "Decode as..." can be used now. When it cannot, `decode_reason` is its
    /// tooltip.
    bool decode_enabled = false;
    QString decode_reason;
    /// The protocol the port is decoded as now, or empty. The entry then has
    /// a check mark and says it.
    QString decoded_as;
    /// The tools of "Analyse" (Advanced), and what is called with the one
    /// that was chosen: `open` asks for its panel, and otherwise it is
    /// switched the other way.
    std::vector<port_menu_tool> tools;
    std::function<void(const port_menu_tool&, bool open)> tool_chosen;
    /// The entries of the panels of plugins that may be used on a port, in
    /// the order they are shown. Only in Advanced, as the panels are.
    std::vector<panel_menu_entry> panel_entries;
    /// Called with the entry that was chosen. Without it the entries are
    /// still drawn.
    std::function<void(const panel_menu_entry&)> panel_chosen;
};

/// The labels `add_port_menu_actions` adds to the menu itself, in order.  One
/// place for the strings; the translation context is "PortMenu".
QStringList port_menu_labels(const port_menu_state& state);

/// Adds `entries` to `menu` and calls `chosen` with the one that is picked.
void add_panel_menu_entries(
    QMenu* menu, QObject* context, const std::vector<panel_menu_entry>& entries,
    const std::function<void(const panel_menu_entry&)>& chosen);

/// Adds Send bytes, Start or Stop repeat (Advanced), Open in monitor, Decode
/// as, the menu "Analyse", Answer with a script, and for a fixture the menu
/// "Simulate" with the script, Start or Stop generator and Echo.  `trigger`
/// receives the action chosen.  Echo is disabled with "Not available in this
/// build" when the build cannot do it.
void add_port_menu_actions(QMenu* menu, QObject* context,
                           const port_menu_state& state,
                           std::function<void(port_menu_action)> trigger);

} // namespace vss::gui
