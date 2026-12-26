//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include "backend/capabilities.hpp"
#include "backend/plugin_view.hpp"
#include "backend/studio_backend.hpp"
#include "backend/view_types.hpp"

#include <vss/config/document.hpp>
#include <vss/core/serial_settings.hpp>

#include <QMap>
#include <QString>
#include <QStringList>
#include <QVector>

#include <optional>
#include <vector>

namespace vss::gui
{

/// What a toolbox tile on the Advanced canvas adds.  See
/// `docs/gui-design/docs/screens/07-canvas-editor.md`.
enum class canvas_item
{
    port,
    fixture,
    loopback,
    device,
    network,
    pair,
    split,
    join,
    bus,
    switch_link,
    redirect,
    monitor,
    share,
    bench
};

/// What fills one end of a bundle.
enum class slot_kind
{
    new_port,
    new_fixture,
    new_loopback,
    /// A fixture type of a plugin: a mock port with the plugin's part named
    /// on it, which the plugin then stands in for at that port
    /// (capability `plugin_fixtures`).
    plugin_fixture,
    existing
};

struct bundle_slot
{
    slot_kind kind = slot_kind::new_port;
    /// The name of a new port, or of the existing port it refers to.
    QString name;
    /// The COM number asked of the driver for a new port, or 0 for Automatic.
    unsigned com_number = 0;
    /// For a plugin fixture: which plugin, and which of its fixture types.
    QString plugin_id{};
    QString plugin_name{};
    QString type_id{};
    /// For a plugin fixture: the settings the sheet asked, besides the one
    /// that names the port, as the text of one JSON object, or empty for
    /// none. A setup records them in the port's binding, so that opening
    /// the setup again asks the plugin for the same instance.
    QString params_json{};

    friend bool operator==(const bundle_slot&, const bundle_slot&) = default;
};

/// One setting of a fixture type besides the one that names the port: what the
/// Add sheet asks for.
struct plugin_fixture_setting
{
    plugin_setting_view setting;
    /// It has no default and the plugin does not say it may be left out: the
    /// sheet will not add until it has a value.
    bool required = false;
    /// For a `path` setting that the plugin is not allowed to use, because
    /// the person turned down its `fs.read` or `fs.write`: the sentence the
    /// sheet says once a path is chosen. The plugin will turn the path down
    /// when it makes its instance, and the sheet does not stop the add. Empty
    /// for any other setting, and when the plugin may use paths.
    QString denied_note{};
};

/// A fixture type of a plugin the canvas can place: what the Add sheet shows,
/// and what makes the port and the instance.  Built from the plugin host's
/// snapshot by `support::plugin_fixture_choices`, which leaves out every type
/// it cannot place by naming the port alone.
struct plugin_fixture_choice
{
    QString plugin_id{};
    /// The plugin's name, for the setup and for the words of the sheet.
    QString plugin_name{};
    /// The type's id in the plugin's description, which a setup records.
    QString type_id{};
    /// The type's own name, for the sheet and the entry.
    QString type_name{};
    /// The id of the instance setting that names the port.
    QString place_setting{};
    /// "Provided by the plugin <name> (<trust line>)."
    QString provided_by{};
    /// The other settings the sheet asks, the ones with no default first.
    std::vector<plugin_fixture_setting> settings{};
};

/// A request to add a tile's ports and link in one step.
///
/// The slots are in the order `bundle_roles` names them.  For the bundles
/// with one hub end (split, join, switch, redirect, monitor) the first slot
/// is that end.  A bench is fixture and port slots in turn, one pair each.
/// Everything is by name, so the request can be made again for a redo.
struct bundle_request
{
    canvas_item item = canvas_item::pair;
    QVector<bundle_slot> slots;
    vss::serial_settings settings;
};

/// What `build_bundle` made.
struct bundle_made
{
    QStringList created;
    QVector<vss::link_id> links;
};

/// True when a port has a baud rate and framing of its own to compare: a real
/// device, an RFC 2217 client, a Studio port and a fixture.  A TCP or UDP pipe,
/// a listener and a monitor's copy have none.
bool has_line_format(const port_view& port);

/// The ports that run as one with `port`: every port reached over links that
/// carry its data, both ways or from it (a two-way link, a one-way link, a
/// split, a join, a bus), as far as they go, that has a line format.  A
/// monitor link carries a copy only and is not followed.  `port` is not in
/// the answer.
QVector<vss::endpoint_id> connected_set(const StudioBackend& backend,
                                        vss::endpoint_id port);

/// True when what `port` sends goes over a shared bus and gets to a real
/// device or a network port, directly or over other links.  An echo there
/// repeats the traffic of the bus on the wire of real equipment.
bool sends_to_equipment_on_bus(const StudioBackend& backend,
                               vss::endpoint_id port);

/// True when every port in `ports` that has a line format runs at the same
/// baud rate, data bits, parity and stop bits.
bool same_line_format(const StudioBackend& backend,
                      const QVector<vss::endpoint_id>& ports);

/// The tiles that are bundles the canvas builds itself (not Device, Network
/// or Share, which open their own dialogs).
bool is_bundle(canvas_item item);

/// True when the build can make this tile; false means the tile is shown
/// disabled with "Not available in this build".
bool item_available(const capabilities& caps, canvas_item item);

/// How many slots a bundle starts with, and its smallest and largest count.
/// For a bench the count is the number of fixture and port pairs.
int default_count(canvas_item item);
int minimum_count(canvas_item item);
int maximum_count(canvas_item item);
/// The number of slots for `count` (a bench has two per pair, the hub
/// bundles have one more than the count).
int slot_count(canvas_item item, int count);

/// The kind of port a slot starts as: New fixture for a bench's fixtures and
/// a Fixture tile, New loopback for a Loopback tile, otherwise New port.
slot_kind default_slot_kind(canvas_item item, int index);

/// The name a new port of `slot` starts from, before a number is put on it:
/// "port", "fixture", "loopback", or the plugin type's id.
QString slot_name_base(const bundle_slot& slot);

/// What a setup records on the port of `slot`, so that a setup shared says
/// which plugin it needs: kind `fixture`, the plugin's id and name, and the
/// type's id.
vss::config::plugin_binding binding_for(const bundle_slot& slot);

/// The settings of a binding's `params` (or of the sheet's), as the text an
/// instance is asked with: a check box as `true` or `false`, a number as its
/// digits, a text as it is, and a list of names as a JSON array. Empty when
/// `json` is not an object.
QMap<QString, QString> instance_values_from_params(const QString& json);

/// A name no port uses and `taken` does not hold: `base-N`, counting from 1.
QString next_free_name(const std::vector<port_view>& ports, const QString& base,
                       const QStringList& taken = {});

/// Fills a request for a tile with fresh names, ready for the Add sheet.
bundle_request default_request(canvas_item item,
                               const std::vector<port_view>& ports,
                               int count = 0);

/// Makes every new port, then the link.  When any step fails the steps
/// already made are undone, so the setup is as it was.
vss::result<bundle_made> build_bundle(StudioBackend& backend,
                                      const bundle_request& request);

/// A bus a monitor can watch.  The hub has no monitor of a whole bus.  A
/// monitor of one member copies what the member's own device sends and what
/// every other member sends to it, which is every byte on the bus, so Studio
/// hangs the monitor off the first member and the bus is watched as a whole.
struct bus_watch
{
    vss::link_id bus = 0;
    /// The member the monitor is made from: the first one the bus lists.
    vss::endpoint_id port = 0;
    /// "Bus of a, b, c", with the first three members named.
    QString label;
};

/// The bus `bus` as a monitor sees it, or nothing when `bus` is not a bus or
/// its first member is not a port.
std::optional<bus_watch> bus_watch_of(const StudioBackend& backend,
                                      vss::link_id bus);

/// Every bus in the setup, in the order the links are listed.
std::vector<bus_watch> watchable_buses(const StudioBackend& backend);

/// The link a canvas wire makes.
enum class wire_kind
{
    two_way,
    one_way,
    monitor
};

/// Links `from` to `to` as a wire chose.
vss::result<vss::link_id> make_wire(StudioBackend& backend,
                                    vss::endpoint_id from, vss::endpoint_id to,
                                    wire_kind kind);

/// A link described by the names of its ports, so it can be made again after
/// the ports were.
struct link_recipe
{
    link_shape shape = link_shape::two_way;
    QStringList sources;
    QStringList targets;
    vss::link_options options;
    QString owner;
};

link_recipe recipe_of(const std::vector<port_view>& ports,
                      const link_view& link);
/// Makes the link again; ports are found by name.
vss::result<vss::link_id> make_link(StudioBackend& backend,
                                    const link_recipe& recipe);
/// The link with the same shape and ends, if there is one.
std::optional<link_view> find_link(const StudioBackend& backend,
                                   const link_recipe& recipe);

/// The saved description of a port (kind, address, settings, COM number),
/// from the backend's snapshot.
std::optional<vss::config::port_entry>
port_entry_of(const StudioBackend& backend, const QString& name);

/// Makes a port from its saved description, with `name`.
vss::result<vss::endpoint_id> make_port(StudioBackend& backend,
                                        const vss::config::port_entry& entry,
                                        const QString& name);

/// False for a port only one program can open (a real device, a network
/// client), which cannot be duplicated.
bool can_duplicate(const port_view& port);

/// Copies the ports and the links between them.  Each copy has the same
/// kind and settings and the next free name.  Fails, and makes nothing, when
/// any of the ports cannot be duplicated.
vss::result<bundle_made> duplicate_ports(StudioBackend& backend,
                                         const QVector<vss::endpoint_id>& ids);

/// A link that some of its ports leave and that carries on with the others.
struct link_departure
{
    /// The link as it was, with every port on it.
    link_recipe before;
    /// The ports that leave: members of a bus, sources of a join, or targets of
    /// a two-way link.
    QStringList leaving;
    /// The id the link had.  Undo may have made the link again since, so it
    /// only decides between links with the same ends.
    vss::link_id id = 0;
};

/// Everything needed to make removed ports and links again.
struct removal
{
    QVector<vss::config::port_entry> ports;
    /// The links that go.
    QVector<link_recipe> links;
    /// The links that stay, without the ports that are removed.
    QVector<link_departure> departures;
    /// The paths the ports had, by name, so a different new path can be named.
    QVector<QPair<QString, QString>> paths;
};

/// Describes what removing these ports and links takes away: the ports, the
/// links given and every link that cannot go on without a removed port.  A bus
/// goes on while two members stay, a join goes on while its target and one
/// source stay, and a two-way link with several targets (a share) goes on while
/// its source and one target stay.
removal describe_removal(const StudioBackend& backend,
                         const QVector<vss::endpoint_id>& ports,
                         const QVector<vss::link_id>& links);

/// Removes them, and takes the removed ports off the links that stay.  Those
/// links keep their ids, options and counters.  Stops at the first failure.
vss::result<void> apply_removal(StudioBackend& backend, const removal& what);

/// Makes the ports and links again and puts the ports back on the links they
/// left.  Returns, for each port whose path
/// changed, its name, the old path and the new one.
vss::result<QVector<QStringList>> restore_removal(StudioBackend& backend,
                                                  const removal& what);

/// Changes the options of a link in place (delay, jitter, policy, modem lines):
/// the link keeps its id, ports, counters and, unless the policy leaves
/// `owner`, its owner.  A delayed link discards the bytes its delay still holds
/// when the delay changes.  Nothing is changed when the engine refuses.
vss::result<void> change_link_options(StudioBackend& backend, vss::link_id id,
                                      const vss::link_options& options);

} // namespace vss::gui
