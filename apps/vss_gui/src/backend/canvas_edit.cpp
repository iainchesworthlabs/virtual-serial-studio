//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "backend/canvas_edit.hpp"
#include "backend/driver_error.hpp"

#include <vss/core/profile.hpp>

#include <QCoreApplication>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <utility>

namespace vss::gui
{
namespace
{

vss::error_code failure()
{
    return vss::make_error_code(vss::errc::internal);
}

std::optional<port_view> port_named(const StudioBackend& backend,
                                    const QString& name)
{
    for (const port_view& port : backend.ports())
    {
        if (port.name == name)
            return port;
    }
    return std::nullopt;
}

QString name_of(const std::vector<port_view>& ports, vss::endpoint_id id)
{
    for (const port_view& port : ports)
    {
        if (port.id == id)
            return port.name;
    }
    return {};
}

std::vector<vss::endpoint_id> to_vector(const QVector<vss::endpoint_id>& ids)
{
    return {ids.begin(), ids.end()};
}

QVector<vss::endpoint_id> sorted(QVector<vss::endpoint_id> ids)
{
    std::sort(ids.begin(), ids.end());
    return ids;
}

/// Ids for names, or empty when a name is not a port.
std::optional<QVector<vss::endpoint_id>> ids_of(const StudioBackend& backend,
                                                const QStringList& names)
{
    QVector<vss::endpoint_id> ids;
    for (const QString& name : names)
    {
        const auto port = port_named(backend, name);
        if (!port)
            return std::nullopt;
        ids.append(port->id);
    }
    return ids;
}

/// Puts what a setup said a plugin provides back onto a port made here, so
/// the canvas, the Inspector and the setup file keep telling the same story.
void record_plugins(StudioBackend& backend, vss::endpoint_id id,
                    const vss::config::port_entry& entry)
{
    if (entry.plugins.empty())
        return;
    const auto view = backend.port(id);
    backend.set_port_plugins(
        view ? view->name : QString::fromStdString(entry.name), entry.plugins);
}

/// Removes what a failed step left behind.
void roll_back(StudioBackend& backend, const QVector<vss::link_id>& links,
               const QStringList& created)
{
    for (const vss::link_id id : links)
        static_cast<void>(backend.disconnect(id));
    for (const QString& name : created)
    {
        if (const auto port = port_named(backend, name))
            static_cast<void>(backend.remove_port(port->id));
        // A port made here that named a plugin's part no longer has one.
        backend.set_port_plugins(name, {});
    }
    backend.refresh();
}

vss::result<vss::endpoint_id>
make_slot_port(StudioBackend& backend, const bundle_slot& slot,
               const vss::serial_settings& settings)
{
    vss::result<vss::endpoint_id> made = failure();
    switch (slot.kind)
    {
    case slot_kind::new_fixture:
        return backend.create_mock_port(slot.name, settings,
                                        QStringLiteral("scripted"));
    case slot_kind::plugin_fixture:
    {
        // Without the fixture messages a plugin cannot stand at a port, so
        // this is refused: making a plain mock port that then carried a
        // plugin's name would say something that is not true.
        if (!backend.caps().plugin_fixtures)
            return failure();
        // A plugin stands in for the device at a mock port, so the port is
        // made as any fixture is and the plugin's part is named on it: the
        // setup, the canvas and the plugin host then all say which plugin,
        // which type and which port.
        made = backend.create_mock_port(slot.name, settings,
                                        QStringLiteral("scripted"));
        if (!made)
            return made;
        const auto view = backend.port(*made);
        backend.set_port_plugins(view ? view->name : slot.name,
                                 {binding_for(slot)});
        return made;
    }
    case slot_kind::new_loopback:
        made = backend.create_virtual_port(
            slot.name, vss::virtual_port_kind::loopback, true);
        break;
    case slot_kind::new_port:
        made = slot.com_number != 0 && backend.caps().com_numbers
                   ? backend.create_driver_port(slot.name, true,
                                                slot.com_number)
                   : backend.create_auto_port(slot.name, true);
        // A refused driver port is said in words, with the set-up to run.
        if (!made)
            return driver_aware_error(backend, made.error());
        break;
    case slot_kind::existing:
        return failure();
    }
    // A virtual port keeps the values the user chose with the setup; the
    // program that opens it sets the line itself.
    if (made && settings != vss::serial_settings{} &&
        backend.caps().port_settings)
        static_cast<void>(backend.set_port_settings(*made, settings));
    return made;
}

/// The name a copy of `name` gets: `fixture-2` from `fixture-1`, and
/// `rx-sim-copy` (then `rx-sim-copy-1`, ...) when the name has no number.
QString copy_name(const std::vector<port_view>& ports, const QString& name,
                  const QStringList& taken)
{
    static const QRegularExpression numbered(QStringLiteral("^(.*)-(\\d+)$"));
    const auto match = numbered.match(name);
    if (match.hasMatch())
        return next_free_name(ports, match.captured(1), taken);

    const QString copy = name + QStringLiteral("-copy");
    const bool used =
        taken.contains(copy) ||
        std::any_of(ports.begin(), ports.end(), [&copy](const port_view& port)
                    { return port.name == copy; });
    return used ? next_free_name(ports, copy, taken) : copy;
}

} // namespace

QString slot_name_base(const bundle_slot& slot)
{
    switch (slot.kind)
    {
    case slot_kind::new_fixture:
        return QStringLiteral("fixture");
    case slot_kind::new_loopback:
        return QStringLiteral("loopback");
    case slot_kind::plugin_fixture:
        // The type's id, not its name: an id is plain letters and digits, so
        // it is a port name a setup can hold, whatever the plugin wrote.
        return slot.type_id;
    case slot_kind::new_port:
    case slot_kind::existing:
        break;
    }
    return QStringLiteral("port");
}

vss::config::plugin_binding binding_for(const bundle_slot& slot)
{
    vss::config::plugin_binding binding;
    binding.id = slot.plugin_id.toStdString();
    binding.kind = "fixture";
    binding.type = slot.type_id.toStdString();
    binding.name = slot.plugin_name.toStdString();
    // The settings that were chosen, for a setup that asks the plugin for
    // the same instance when it is opened. An empty set is not written.
    if (!slot.params_json.isEmpty() &&
        !QJsonDocument::fromJson(slot.params_json.toUtf8()).object().isEmpty())
        binding.params = slot.params_json.toStdString();
    return binding;
}

QMap<QString, QString> instance_values_from_params(const QString& json)
{
    QMap<QString, QString> out;
    const QJsonDocument parsed = QJsonDocument::fromJson(json.toUtf8());
    if (!parsed.isObject())
        return out;
    const QJsonObject object = parsed.object();
    for (auto each = object.begin(); each != object.end(); ++each)
    {
        const QJsonValue value = each.value();
        if (value.isBool())
            out.insert(each.key(), value.toBool() ? QStringLiteral("true")
                                                  : QStringLiteral("false"));
        else if (value.isDouble())
            out.insert(each.key(), QString::number(value.toDouble(), 'g', 17));
        else if (value.isString())
            out.insert(each.key(), value.toString());
        else if (value.isArray())
            out.insert(each.key(),
                       QString::fromUtf8(
                           QJsonDocument(value.toArray())
                               .toJson(QJsonDocument::Compact)));
    }
    return out;
}

bool is_bundle(canvas_item item)
{
    switch (item)
    {
    case canvas_item::device:
    case canvas_item::network:
    case canvas_item::share:
        return false;
    default:
        return true;
    }
}

bool item_available(const capabilities& caps, canvas_item item)
{
    switch (item)
    {
    case canvas_item::port:
    case canvas_item::loopback:
        return caps.create_ports;
    case canvas_item::fixture:
        return caps.fixtures;
    case canvas_item::bench:
        return caps.fixtures && caps.create_ports && caps.links;
    case canvas_item::device:
        return caps.devices;
    case canvas_item::network:
        return caps.bridge;
    case canvas_item::bus:
        return caps.shared_bus && caps.create_ports;
    case canvas_item::switch_link:
        return caps.links && caps.owner && caps.create_ports;
    case canvas_item::share:
        return caps.share;
    case canvas_item::pair:
    case canvas_item::split:
    case canvas_item::join:
    case canvas_item::redirect:
    case canvas_item::monitor:
        return caps.links && caps.create_ports;
    }
    return false;
}

int default_count(canvas_item item)
{
    switch (item)
    {
    case canvas_item::split:
    case canvas_item::join:
    case canvas_item::switch_link:
    case canvas_item::bench:
        return 2;
    case canvas_item::bus:
        return 3;
    case canvas_item::pair:
    case canvas_item::redirect:
    case canvas_item::monitor:
        return 2;
    default:
        return 1;
    }
}

int minimum_count(canvas_item item)
{
    switch (item)
    {
    case canvas_item::pair:
    case canvas_item::redirect:
    case canvas_item::monitor:
    case canvas_item::split:
    case canvas_item::join:
    case canvas_item::switch_link:
    case canvas_item::bus:
        return 2;
    default:
        return 1;
    }
}

int maximum_count(canvas_item item)
{
    switch (item)
    {
    case canvas_item::pair:
    case canvas_item::redirect:
    case canvas_item::monitor:
        return 2;
    case canvas_item::split:
    case canvas_item::join:
    case canvas_item::switch_link:
    case canvas_item::bus:
        return 8;
    default:
        return 16;
    }
}

int slot_count(canvas_item item, int count)
{
    count = std::clamp(count, minimum_count(item), maximum_count(item));
    switch (item)
    {
    case canvas_item::split:
    case canvas_item::join:
    case canvas_item::switch_link:
        return count + 1;
    case canvas_item::bench:
        return count * 2;
    default:
        return count;
    }
}

slot_kind default_slot_kind(canvas_item item, int index)
{
    switch (item)
    {
    case canvas_item::fixture:
        return slot_kind::new_fixture;
    case canvas_item::loopback:
        return slot_kind::new_loopback;
    case canvas_item::bench:
        return index % 2 == 0 ? slot_kind::new_fixture : slot_kind::new_port;
    default:
        return slot_kind::new_port;
    }
}

QString next_free_name(const std::vector<port_view>& ports, const QString& base,
                       const QStringList& taken)
{
    QSet<QString> used(taken.begin(), taken.end());
    for (const port_view& port : ports)
        used.insert(port.name);
    for (int number = 1;; ++number)
    {
        const QString name = QStringLiteral("%1-%2").arg(base).arg(number);
        if (!used.contains(name))
            return name;
    }
}

bundle_request default_request(canvas_item item,
                               const std::vector<port_view>& ports, int count)
{
    bundle_request request;
    request.item = item;
    const int slots = slot_count(item, count > 0 ? count : default_count(item));
    QStringList taken;
    for (int index = 0; index < slots; ++index)
    {
        bundle_slot slot;
        slot.kind = default_slot_kind(item, index);
        slot.name = next_free_name(ports, slot_name_base(slot), taken);
        taken.append(slot.name);
        request.slots.append(slot);
    }
    return request;
}

bool has_line_format(const port_view& port)
{
    return port.kind == vss::endpoint_kind::virtual_port ||
           port.kind == vss::endpoint_kind::physical ||
           port.kind == vss::endpoint_kind::rfc2217 ||
           port.kind == vss::endpoint_kind::mock;
}

QVector<vss::endpoint_id> connected_set(const StudioBackend& backend,
                                        vss::endpoint_id port)
{
    VSS_PROFILE_ZONE("gui.backend.canvas.connected_set");
    const auto links = backend.links();
    QVector<vss::endpoint_id> seen{port};
    for (qsizetype next = 0; next < seen.size(); ++next)
    {
        for (const link_view& link : links)
        {
            if (link.shape == link_shape::monitor)
                continue;
            const bool here = link.sources.contains(seen[next]) ||
                              link.targets.contains(seen[next]);
            if (!here)
                continue;
            for (const auto& group : {link.sources, link.targets})
            {
                for (const vss::endpoint_id id : group)
                {
                    if (!seen.contains(id))
                        seen.append(id);
                }
            }
        }
    }
    QVector<vss::endpoint_id> out;
    for (const vss::endpoint_id id : seen)
    {
        const auto view = backend.port(id);
        if (id != port && view && has_line_format(*view))
            out.append(id);
    }
    return out;
}

bool sends_to_equipment_on_bus(const StudioBackend& backend,
                               vss::endpoint_id port)
{
    const auto links = backend.links();
    QVector<vss::endpoint_id> seen{port};
    bool on_bus = false;
    bool equipment = false;
    for (qsizetype next = 0; next < seen.size(); ++next)
    {
        const vss::endpoint_id at = seen[next];
        for (const link_view& link : links)
        {
            const bool both = link.shape == link_shape::two_way ||
                              link.shape == link_shape::split ||
                              link.shape == link_shape::bus;
            const bool source = link.sources.contains(at);
            if (link.shape == link_shape::monitor ||
                (!source && !(both && link.targets.contains(at))))
                continue;
            on_bus = on_bus || link.shape == link_shape::bus;
            // A bus has its members as sources and no targets.
            const auto& ends = source && link.shape != link_shape::bus
                                   ? link.targets
                                   : link.sources;
            for (const vss::endpoint_id id : ends)
            {
                if (seen.contains(id))
                    continue;
                seen.append(id);
                const auto view = backend.port(id);
                equipment =
                    equipment ||
                    (view && (view->kind == vss::endpoint_kind::physical ||
                              view->kind == vss::endpoint_kind::tcp ||
                              view->kind == vss::endpoint_kind::udp ||
                              view->kind == vss::endpoint_kind::rfc2217));
            }
        }
    }
    return on_bus && equipment;
}

bool same_line_format(const StudioBackend& backend,
                      const QVector<vss::endpoint_id>& ports)
{
    std::optional<vss::serial_settings> first;
    for (const vss::endpoint_id id : ports)
    {
        const auto view = backend.port(id);
        if (!view || !has_line_format(*view))
            continue;
        if (!first)
            first = view->serial;
        else if (first->baud_rate != view->serial.baud_rate ||
                 first->data_bits != view->serial.data_bits ||
                 first->parity != view->serial.parity ||
                 first->stop_bits != view->serial.stop_bits)
            return false;
    }
    return true;
}

vss::result<bundle_made> build_bundle(StudioBackend& backend,
                                      const bundle_request& request)
{
    VSS_PROFILE_ZONE("gui.backend.canvas.build_bundle");
    if (!is_bundle(request.item) ||
        !item_available(backend.caps(), request.item))
        return vss::make_error_code(vss::errc::unsupported);

    bundle_made made;
    QVector<vss::endpoint_id> ids;
    // A new port or fixture that joins one that is there runs at its speed
    // and framing, unless the request chose its own.  The set is one line.
    vss::serial_settings settings = request.settings;
    if (settings == vss::serial_settings{})
    {
        for (const bundle_slot& slot : request.slots)
        {
            if (slot.kind != slot_kind::existing)
                continue;
            if (const auto port = port_named(backend, slot.name);
                port && has_line_format(*port))
            {
                settings = port->serial;
                break;
            }
        }
    }
    for (const bundle_slot& slot : request.slots)
    {
        if (slot.kind == slot_kind::existing)
        {
            const auto port = port_named(backend, slot.name);
            if (!port)
            {
                roll_back(backend, made.links, made.created);
                return vss::make_error_code(vss::errc::not_found);
            }
            ids.append(port->id);
            continue;
        }
        const auto port = make_slot_port(backend, slot, settings);
        if (!port)
        {
            roll_back(backend, made.links, made.created);
            return port.error();
        }
        // The studio may have made the name unique.
        const auto view = backend.port(*port);
        made.created.append(view ? view->name : slot.name);
        ids.append(*port);
    }

    const auto add = [&made](vss::result<vss::link_id> link) -> bool
    {
        if (!link)
            return false;
        made.links.append(*link);
        return true;
    };

    vss::result<vss::link_id> link = failure();
    bool linked = true;
    const QVector<vss::endpoint_id> rest =
        ids.size() > 1 ? ids.mid(1) : QVector<vss::endpoint_id>{};
    switch (request.item)
    {
    case canvas_item::pair:
        if (ids.size() == 2)
            link = backend.connect_ports(ids[0], ids[1], {});
        linked = add(link);
        break;
    case canvas_item::split:
        link = backend.split(ids.value(0), to_vector(rest), {});
        linked = add(link);
        break;
    case canvas_item::join:
        link = backend.join(to_vector(rest), ids.value(0), {});
        linked = add(link);
        break;
    case canvas_item::bus:
        link = backend.bus(to_vector(ids), {});
        linked = add(link);
        break;
    case canvas_item::switch_link:
    {
        vss::link_options options;
        options.policy = vss::merge_policy::owner;
        // The owner of a link is one of its sources, so the programs send
        // into the device and one of them at a time is let through.
        link = backend.join(to_vector(rest), ids.value(0), options);
        linked = add(link) && !rest.isEmpty() &&
                 backend.set_owner(*link, rest.first()).has_value();
        break;
    }
    case canvas_item::redirect:
        link = backend.redirect(ids.value(0), ids.value(1), {});
        linked = add(link);
        break;
    case canvas_item::monitor:
        link = backend.monitor(ids.value(0), ids.value(1));
        linked = add(link);
        break;
    case canvas_item::bench:
        for (qsizetype index = 0; linked && index + 1 < ids.size(); index += 2)
        {
            link = backend.connect_ports(ids[index], ids[index + 1], {});
            linked = add(link);
        }
        break;
    case canvas_item::port:
    case canvas_item::fixture:
    case canvas_item::loopback:
    case canvas_item::device:
    case canvas_item::network:
    case canvas_item::share:
        break;
    }
    if (!linked)
    {
        roll_back(backend, made.links, made.created);
        return link ? failure() : link.error();
    }
    backend.refresh();
    return made;
}

std::optional<bus_watch> bus_watch_of(const StudioBackend& backend,
                                      vss::link_id bus)
{
    const auto link = backend.link(bus);
    if (!link || link->shape != link_shape::bus || link->sources.isEmpty())
        return std::nullopt;

    // Name the first few members, so a bus of eight does not make a label of
    // eight names.
    constexpr qsizetype kNamedMembers = 3;
    QStringList names;
    for (qsizetype index = 0;
         index < link->sources.size() && index < kNamedMembers; ++index)
    {
        const auto member = backend.port(link->sources[index]);
        if (!member)
            return std::nullopt;
        names.append(member->name);
    }
    QString list = names.join(QStringLiteral(", "));
    if (link->sources.size() > kNamedMembers)
        list += QStringLiteral(", ...");

    bus_watch watch;
    watch.bus = bus;
    watch.port = link->sources.first();
    watch.label =
        QCoreApplication::translate("BusWatch", "Bus of %1").arg(list);
    return watch;
}

std::vector<bus_watch> watchable_buses(const StudioBackend& backend)
{
    std::vector<bus_watch> out;
    for (const link_view& link : backend.links())
    {
        if (link.shape != link_shape::bus)
            continue;
        if (const auto watch = bus_watch_of(backend, link.id))
            out.push_back(*watch);
    }
    return out;
}

vss::result<vss::link_id> make_wire(StudioBackend& backend,
                                    vss::endpoint_id from, vss::endpoint_id to,
                                    wire_kind kind)
{
    vss::result<vss::link_id> made = failure();
    switch (kind)
    {
    case wire_kind::two_way:
        made = backend.connect_ports(from, to, {});
        break;
    case wire_kind::one_way:
        made = backend.redirect(from, to, {});
        break;
    case wire_kind::monitor:
        made = backend.monitor(from, to);
        break;
    }
    if (made)
        backend.refresh();
    return made;
}

link_recipe recipe_of(const std::vector<port_view>& ports,
                      const link_view& link)
{
    link_recipe recipe;
    recipe.shape = link.shape;
    recipe.options = link.options;
    for (const vss::endpoint_id id : link.sources)
        recipe.sources.append(name_of(ports, id));
    for (const vss::endpoint_id id : link.targets)
        recipe.targets.append(name_of(ports, id));
    if (link.owner != 0)
        recipe.owner = name_of(ports, link.owner);
    return recipe;
}

std::optional<link_view> find_link(const StudioBackend& backend,
                                   const link_recipe& recipe)
{
    const auto sources = ids_of(backend, recipe.sources);
    const auto targets = ids_of(backend, recipe.targets);
    if (!sources || !targets)
        return std::nullopt;
    for (const link_view& link : backend.links())
    {
        if (link.shape == recipe.shape &&
            sorted(link.sources) == sorted(*sources) &&
            sorted(link.targets) == sorted(*targets))
            return link;
    }
    return std::nullopt;
}

vss::result<vss::link_id> make_link(StudioBackend& backend,
                                    const link_recipe& recipe)
{
    VSS_PROFILE_ZONE("gui.backend.canvas.make_link");
    const auto sources = ids_of(backend, recipe.sources);
    const auto targets = ids_of(backend, recipe.targets);
    if (!sources || !targets || sources->isEmpty())
        return vss::make_error_code(vss::errc::not_found);
    if (recipe.shape != link_shape::bus && targets->isEmpty())
        return vss::make_error_code(vss::errc::invalid_argument);

    vss::result<vss::link_id> made = failure();
    switch (recipe.shape)
    {
    case link_shape::two_way:
        made = backend.connect_ports(sources->first(), targets->first(),
                                     recipe.options);
        break;
    case link_shape::one_way:
        made = backend.redirect(sources->first(), targets->first(),
                                recipe.options);
        break;
    case link_shape::monitor:
        made = backend.monitor(sources->first(), targets->first());
        break;
    case link_shape::split:
        made = backend.split(sources->first(), to_vector(*targets),
                             recipe.options);
        break;
    case link_shape::join:
        made =
            backend.join(to_vector(*sources), targets->first(), recipe.options);
        break;
    case link_shape::bus:
        made = backend.bus(to_vector(*sources), recipe.options);
        break;
    }
    if (!made)
        return made;
    if (!recipe.owner.isEmpty())
    {
        if (const auto owner = port_named(backend, recipe.owner))
            static_cast<void>(backend.set_owner(*made, owner->id));
    }
    backend.refresh();
    return made;
}

std::optional<vss::config::port_entry>
port_entry_of(const StudioBackend& backend, const QString& name)
{
    const std::string wanted = name.toStdString();
    for (const auto& entry : backend.snapshot().ports)
    {
        if (entry.name == wanted)
            return entry;
    }
    return std::nullopt;
}

namespace
{

/// The port of an entry, without the script it answers with.
vss::result<vss::endpoint_id>
make_port_unscripted(StudioBackend& backend,
                     const vss::config::port_entry& entry, const QString& name)
{
    vss::result<vss::endpoint_id> made = failure();
    if (entry.kind == "mock")
    {
        made = backend.create_mock_port(
            name, entry.serial,
            entry.mock_target.empty()
                ? QStringLiteral("scripted")
                : QString::fromStdString(entry.mock_target));
        if (made)
            record_plugins(backend, *made, entry);
        return made;
    }
    if (entry.kind != "virtual")
    {
        return backend.attach_serial(name, QString::fromStdString(entry.uri),
                                     entry.serial, entry.capture);
    }

    const std::string& kind = entry.virtual_kind;
    if (kind == "loopback")
        made = backend.create_virtual_port(
            name, vss::virtual_port_kind::loopback, entry.capture);
    else if (kind == "pty")
        made = backend.create_virtual_port(name, vss::virtual_port_kind::pty,
                                           entry.capture);
    else if (kind == "named-pipe")
        made = backend.create_virtual_port(
            name, vss::virtual_port_kind::named_pipe, entry.capture);
    else if (kind == "windows-driver" ||
             (entry.com_number != 0 && backend.caps().com_numbers))
        made =
            backend.create_driver_port(name, entry.capture, entry.com_number);
    else
        made = backend.create_auto_port(name, entry.capture);

    if (made && entry.serial != vss::serial_settings{} &&
        backend.caps().port_settings)
        static_cast<void>(backend.set_port_settings(*made, entry.serial));
    // A port a setup said a plugin provides keeps that part when it is made
    // again here, as Undo does.
    if (made)
        record_plugins(backend, *made, entry);
    return made;
}

} // namespace

vss::result<vss::endpoint_id> make_port(StudioBackend& backend,
                                        const vss::config::port_entry& entry,
                                        const QString& name)
{
    VSS_PROFILE_ZONE("gui.backend.canvas.make_port");
    const auto made = make_port_unscripted(backend, entry, name);
    // The script came from a running port, so it is one that can run.
    if (made && !entry.script.empty())
        static_cast<void>(backend.set_port_script(
            *made, QString::fromStdString(entry.script)));
    return made;
}

bool can_duplicate(const port_view& port)
{
    return port.kind == vss::endpoint_kind::virtual_port ||
           port.kind == vss::endpoint_kind::mock;
}

vss::result<bundle_made> duplicate_ports(StudioBackend& backend,
                                         const QVector<vss::endpoint_id>& ids)
{
    VSS_PROFILE_ZONE("gui.backend.canvas.duplicate");
    const std::vector<port_view> ports = backend.ports();
    QHash<QString, QString> copies;
    QStringList order;
    for (const vss::endpoint_id id : ids)
    {
        const auto view = backend.port(id);
        if (!view)
            return vss::make_error_code(vss::errc::not_found);
        if (!can_duplicate(*view))
            return vss::make_error_code(vss::errc::unsupported);
        order.append(view->name);
    }

    bundle_made made;
    QStringList taken;
    for (const QString& name : order)
    {
        auto entry = port_entry_of(backend, name);
        if (!entry)
        {
            roll_back(backend, made.links, made.created);
            return vss::make_error_code(vss::errc::not_found);
        }
        // A copy of a driver port takes the next free COM number.
        entry->com_number = 0;
        // A copy is a plain port: no instance of the plugin is made for it,
        // so the copy names no plugin part.  Plugins is where one is added.
        entry->plugins.clear();
        const QString copy = copy_name(ports, name, taken);
        taken.append(copy);
        const auto port = make_port(backend, *entry, copy);
        if (!port)
        {
            roll_back(backend, made.links, made.created);
            return port.error();
        }
        const auto view = backend.port(*port);
        made.created.append(view ? view->name : copy);
        copies.insert(name, made.created.last());
    }

    // The links between two copied ports are copied too.
    for (const link_view& link : backend.links())
    {
        link_recipe recipe = recipe_of(ports, link);
        QStringList ends = recipe.sources + recipe.targets;
        const bool inside =
            !ends.isEmpty() &&
            std::all_of(ends.begin(), ends.end(), [&copies](const QString& n)
                        { return copies.contains(n); });
        if (!inside)
            continue;
        for (QString& name : recipe.sources)
            name = copies.value(name);
        for (QString& name : recipe.targets)
            name = copies.value(name);
        if (!recipe.owner.isEmpty())
            recipe.owner = copies.value(recipe.owner);
        const auto copied = make_link(backend, recipe);
        if (!copied)
        {
            roll_back(backend, made.links, made.created);
            return copied.error();
        }
        made.links.append(*copied);
    }
    backend.refresh();
    return made;
}

namespace
{

/// The list of a link that ports can leave while the link goes on.
enum class open_end
{
    members, ///< of a bus
    sources, ///< of a one-way link, so of a join
    targets  ///< of a two-way link, so of a share
};

open_end open_end_of(vss::link_mode mode)
{
    if (mode == vss::link_mode::bus)
        return open_end::members;
    return mode == vss::link_mode::one_way ? open_end::sources
                                           : open_end::targets;
}

open_end open_end_of(link_shape shape)
{
    switch (shape)
    {
    case link_shape::bus:
        return open_end::members;
    case link_shape::one_way:
    case link_shape::monitor:
    case link_shape::join:
        return open_end::sources;
    case link_shape::two_way:
    case link_shape::split:
        break;
    }
    return open_end::targets;
}

/// The ports on `link` that are `going`, when the link can go on without them.
/// Empty when none is, or when the link has to go as well.
QVector<vss::endpoint_id> ports_leaving(const link_view& link,
                                        const QSet<vss::endpoint_id>& going)
{
    const open_end end = open_end_of(link.mode);
    const bool from_targets = end == open_end::targets;
    const QVector<vss::endpoint_id>& ends =
        from_targets ? link.targets : link.sources;
    const QVector<vss::endpoint_id>& others =
        from_targets ? link.sources : link.targets;
    if (std::any_of(others.begin(), others.end(), [&going](vss::endpoint_id id)
                    { return going.contains(id); }))
        return {};
    // A bus needs two members, and the other links one port at this end.
    const qsizetype needed = end == open_end::members ? 2 : 1;
    QVector<vss::endpoint_id> leaving;
    for (const vss::endpoint_id id : ends)
    {
        if (going.contains(id))
            leaving.append(id);
    }
    if (ends.size() - leaving.size() < needed)
        return {};
    return leaving;
}

/// The link of a departure once the ports have left it.  The shape changes with
/// the number of ports (a join with one source left is a one-way link or a
/// monitor), so only the kind of the link is compared.
std::optional<link_view> find_departed(const StudioBackend& backend,
                                       const link_departure& departure)
{
    const open_end end = open_end_of(departure.before.shape);
    QStringList source_names = departure.before.sources;
    QStringList target_names = departure.before.targets;
    QStringList& ends = end == open_end::targets ? target_names : source_names;
    for (const QString& name : departure.leaving)
        ends.removeAll(name);
    const auto sources = ids_of(backend, source_names);
    const auto targets = ids_of(backend, target_names);
    if (!sources || !targets)
        return std::nullopt;
    std::optional<link_view> found;
    for (const link_view& link : backend.links())
    {
        if (open_end_of(link.mode) != end ||
            sorted(link.sources) != sorted(*sources) ||
            sorted(link.targets) != sorted(*targets))
            continue;
        // A monitor of the port that is left can have the same ends.
        if (link.id == departure.id)
            return link;
        if (!found)
            found = link;
    }
    return found;
}

vss::result<void> take_off(StudioBackend& backend,
                           const link_departure& departure)
{
    const auto link = find_link(backend, departure.before);
    if (!link)
        return {};
    const open_end end = open_end_of(link->mode);
    for (const QString& name : departure.leaving)
    {
        const auto port = port_named(backend, name);
        if (!port)
            continue;
        const auto done = end == open_end::members
                              ? backend.remove_member(link->id, port->id)
                          : end == open_end::sources
                              ? backend.remove_source(link->id, port->id)
                              : backend.remove_target(link->id, port->id);
        if (!done)
            return done;
    }
    return {};
}

vss::result<void> put_back(StudioBackend& backend,
                           const link_departure& departure)
{
    if (find_link(backend, departure.before))
        return {};
    const auto link = find_departed(backend, departure);
    if (!link)
        return vss::make_error_code(vss::errc::not_found);
    const open_end end = open_end_of(link->mode);
    for (const QString& name : departure.leaving)
    {
        const auto port = port_named(backend, name);
        if (!port)
            return vss::make_error_code(vss::errc::not_found);
        const auto done =
            end == open_end::members   ? backend.add_member(link->id, port->id)
            : end == open_end::sources ? backend.add_source(link->id, port->id)
                                       : backend.add_target(link->id, port->id);
        if (!done)
            return done;
        // The link lost its owner with the port.
        if (name == departure.before.owner)
            static_cast<void>(backend.set_owner(link->id, port->id));
    }
    return {};
}

} // namespace

removal describe_removal(const StudioBackend& backend,
                         const QVector<vss::endpoint_id>& ports,
                         const QVector<vss::link_id>& links)
{
    VSS_PROFILE_ZONE("gui.backend.canvas.describe_removal");
    removal what;
    const std::vector<port_view> views = backend.ports();
    QSet<vss::endpoint_id> going(ports.begin(), ports.end());
    for (const port_view& view : views)
    {
        if (!going.contains(view.id))
            continue;
        if (auto entry = port_entry_of(backend, view.name))
        {
            what.ports.append(std::move(*entry));
            what.paths.append({view.name, view.path});
        }
    }
    for (const link_view& link : backend.links())
    {
        const QVector<vss::endpoint_id> leaving = ports_leaving(link, going);
        if (!leaving.isEmpty() && !links.contains(link.id))
        {
            link_departure departure;
            departure.before = recipe_of(views, link);
            departure.id = link.id;
            for (const vss::endpoint_id id : leaving)
                departure.leaving.append(name_of(views, id));
            what.departures.append(std::move(departure));
            continue;
        }
        const bool touches =
            std::any_of(link.sources.begin(), link.sources.end(),
                        [&going](vss::endpoint_id id)
                        { return going.contains(id); }) ||
            std::any_of(link.targets.begin(), link.targets.end(),
                        [&going](vss::endpoint_id id)
                        { return going.contains(id); });
        if (touches || links.contains(link.id))
            what.links.append(recipe_of(views, link));
    }
    return what;
}

vss::result<void> apply_removal(StudioBackend& backend, const removal& what)
{
    VSS_PROFILE_ZONE("gui.backend.canvas.apply_removal");
    for (const link_recipe& recipe : what.links)
    {
        if (const auto link = find_link(backend, recipe))
        {
            if (auto done = backend.disconnect(link->id); !done)
                return done;
        }
    }
    for (const link_departure& departure : what.departures)
    {
        if (auto done = take_off(backend, departure); !done)
            return done;
    }
    for (const auto& entry : what.ports)
    {
        const auto port =
            port_named(backend, QString::fromStdString(entry.name));
        if (!port)
            continue;
        if (auto done = backend.remove_port(port->id); !done)
            return done;
        // The part goes with the port, and comes back with it under Undo.
        backend.set_port_plugins(QString::fromStdString(entry.name), {});
    }
    backend.refresh();
    return {};
}

vss::result<QVector<QStringList>> restore_removal(StudioBackend& backend,
                                                  const removal& what)
{
    VSS_PROFILE_ZONE("gui.backend.canvas.restore_removal");
    QVector<QStringList> moved;
    for (qsizetype index = 0; index < what.ports.size(); ++index)
    {
        const auto& entry = what.ports[index];
        const QString name = QString::fromStdString(entry.name);
        const auto made = make_port(backend, entry, name);
        if (!made)
            return made.error();
        const auto view = backend.port(*made);
        const QString before = what.paths.value(index).second;
        if (view && !before.isEmpty() && view->path != before)
            moved.append({view->name, before, view->path});
    }
    for (const link_recipe& recipe : what.links)
    {
        if (find_link(backend, recipe))
            continue;
        if (const auto made = make_link(backend, recipe); !made)
            return made.error();
    }
    for (const link_departure& departure : what.departures)
    {
        if (const auto done = put_back(backend, departure); !done)
            return done.error();
    }
    backend.refresh();
    return moved;
}

vss::result<void> change_link_options(StudioBackend& backend, vss::link_id id,
                                      const vss::link_options& options)
{
    VSS_PROFILE_ZONE("gui.backend.canvas.change_link_options");
    if (auto done = backend.set_link_options(id, options); !done)
        return done;
    backend.refresh();
    return {};
}

} // namespace vss::gui
