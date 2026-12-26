//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "shell/canvas_controller.hpp"

#include "advanced/link_settings_dialog.hpp"
#include "advanced/port_settings_dialog.hpp"
#include "backend/com_number_uses.hpp"
#include "backend/driver_error.hpp"
#include "backend/plugin_backend.hpp"
#include "dialogs/network_endpoint.hpp"
#include "support/plugin_parts.hpp"
#include "topology/add_sheet.hpp"
#include "topology/toolbox.hpp"
#include "topology/topology_text.hpp"
#include "topology/topology_view.hpp"
#include "widgets/dialogs.hpp"

#include <vss/core/profile.hpp>

#include <QCoreApplication>
#include <QCursor>
#include <QHash>
#include <QMap>
#include <QWidget>

#include <algorithm>
#include <memory>
#include <utility>

namespace vss::gui
{
namespace
{

QStringList names_in(const removal& what)
{
    QStringList out;
    for (const auto& entry : what.ports)
        out.append(QString::fromStdString(entry.name));
    return out;
}

} // namespace

CanvasController::CanvasController(StudioBackend& backend, UndoService& undo,
                                   topology::TopologyView* view,
                                   topology::Toolbox* toolbox,
                                   QWidget* dialog_parent)
    : QObject(dialog_parent), backend_(backend), undo_(undo), view_(view),
      toolbox_(toolbox), parent_(dialog_parent)
{
    sheet_ = [this](canvas_item item, const attempt_function& attempt)
    {
        topology::AddSheet sheet(item, backend_.ports(), parent_);
        if (item == canvas_item::port && backend_.caps().com_numbers)
            sheet.set_com_numbers(com_number_uses(backend_));
        // What a slot can take from a plugin.  Without the capability the
        // answer is empty, so the sheet has no such entry to lie about.
        sheet.set_plugin_fixture_choices(placeable_fixture_types());
        // A monitor can watch a bus as a whole.
        if (item == canvas_item::monitor)
            sheet.set_bus_choices(watchable_buses(backend_));
        if (placed_choice_)
        {
            sheet.set_plugin_fixture_placed(placed_choice_->plugin_id,
                                            placed_choice_->type_id);
        }
        sheet.set_attempt(attempt);
        sheet.set_setup_offer([this] { return setup_offered_; });
        bool set_up = false;
        connect(&sheet, &topology::AddSheet::driver_setup_requested, this,
                [&set_up] { set_up = true; });
        sheet.move(QCursor::pos() - QPoint(sheet.sizeHint().width() / 2, 24));
        const bool added = sheet.exec() == QDialog::Accepted;
        // Said after the sheet is gone, so the set-up dialog does not stack.
        if (set_up)
            Q_EMIT driver_setup_requested();
        return added;
    };
    confirm_ = [this](const QString& title, const QString& body)
    {
        return ConfirmDialog::ask(title, body, tr("Delete"), tr("Cancel"), true,
                                  parent_);
    };

    if (toolbox_ != nullptr)
    {
        toolbox_->set_capabilities(backend_.caps());
        connect(toolbox_, &topology::Toolbox::add_requested, this,
                [this](canvas_item item) { add_item(item); });
    }
    if (view_ == nullptr)
        return;
    connect(view_, &topology::TopologyView::add_requested, this,
            [this](canvas_item item, const QPointF& point, bool at_point)
            {
                add_item(item, at_point ? std::optional<QPointF>(point)
                                        : std::nullopt);
            });
    // A plugin's tile dropped on the canvas goes where it was dropped, as any
    // tile does.  A type that cannot be placed now says so and adds nothing.
    connect(view_, &topology::TopologyView::plugin_fixture_requested, this,
            [this](const QString& plugin_id, const QString& type_id,
                   const QPointF& point)
            {
                const auto choice = placeable_fixture_type(plugin_id, type_id);
                if (!choice.has_value())
                {
                    Q_EMIT message(
                        tr("%1 is not available now, so nothing was added.")
                            .arg(plugin_id));
                    return;
                }
                add_plugin_fixture(*choice, point);
            });
    connect(view_, &topology::TopologyView::wire_requested, this,
            [this](vss::endpoint_id from, vss::endpoint_id to, wire_kind kind)
            { wire(from, to, kind); });
    connect(view_, &topology::TopologyView::wire_new_requested, this,
            [this](vss::endpoint_id from, slot_kind kind, wire_kind link,
                   const QPointF& point)
            { wire_new(from, kind, link, point); });
    connect(view_, &topology::TopologyView::bus_extend_requested, this,
            [this](vss::endpoint_id port, vss::link_id bus)
            { extend_bus(port, bus); });
    connect(view_, &topology::TopologyView::bus_remove_requested, this,
            [this](vss::endpoint_id port, vss::link_id bus)
            { remove_bus_member(port, bus); });
    connect(view_, &topology::TopologyView::bus_with_requested, this,
            &CanvasController::bus_with_requested);
    connect(view_, &topology::TopologyView::bus_watch_requested, this,
            &CanvasController::bus_watch_requested);
    connect(view_, &topology::TopologyView::network_requested, this,
            &CanvasController::network_requested);
    connect(view_, &topology::TopologyView::settings_requested, this,
            [this](const QVector<vss::endpoint_id>& ports)
            { open_settings(ports); });
    connect(view_, &topology::TopologyView::link_settings_requested, this,
            [this](vss::link_id id) { open_link_settings(id); });
    connect(view_, &topology::TopologyView::reverse_requested, this,
            [this](vss::link_id id) { reverse(id); });
    connect(view_, &topology::TopologyView::duplicate_requested, this,
            [this](const QVector<vss::endpoint_id>& ports)
            { duplicate(ports); });
    connect(view_, &topology::TopologyView::delete_requested, this,
            [this](const QVector<vss::endpoint_id>& ports,
                   const QVector<vss::link_id>& links)
            { remove(ports, links); });
    connect(view_, &topology::TopologyView::link_selected_requested, this,
            [this](const QVector<vss::endpoint_id>& ports, vss::endpoint_id hub,
                   canvas_item shape) { link_selected(ports, hub, shape); });
}

void CanvasController::set_editing(bool on)
{
    if (view_ != nullptr)
        view_->set_editing(on);
    if (toolbox_ != nullptr)
        toolbox_->setVisible(on);
}

QVector<vss::endpoint_id>
CanvasController::ids_of(const QStringList& names) const
{
    QVector<vss::endpoint_id> ids;
    for (const port_view& port : backend_.ports())
    {
        if (names.contains(port.name))
            ids.append(port.id);
    }
    return ids;
}

void CanvasController::select_names(const QStringList& names)
{
    if (view_ != nullptr && !names.isEmpty())
        view_->set_multi_selection(ids_of(names), {});
}

void CanvasController::push_created(const QString& text,
                                    const QStringList& created,
                                    const QVector<vss::link_id>& links)
{
    // Undo takes the new ports away (their links go with them); redo makes
    // them again from what undo saw, by name.  A port a plugin stands at goes
    // further than that: undo takes the instance back as well, the way
    // Plugins does, and redo asks the plugin for one again.
    auto saved = std::make_shared<removal>();
    // The links are kept by the names of their ports, because redo makes them
    // with new ids.
    QVector<link_recipe> recipes;
    const auto ports = backend_.ports();
    for (const vss::link_id id : links)
    {
        if (const auto link = backend_.link(id))
            recipes.append(recipe_of(ports, *link));
    }
    undo_.push(
        {text,
         [this, created, recipes, saved]
         {
             return batch(
                 [&]
                 {
                     QVector<vss::link_id> made;
                     for (const link_recipe& recipe : recipes)
                     {
                         if (const auto link = find_link(backend_, recipe))
                             made.append(link->id);
                     }
                     *saved = describe_removal(backend_, ids_of(created), made);
                     if (saved->ports.size() != created.size())
                         return false;
                     // The instance was asked for with the port's name, so
                     // the port says which instance of the plugin to take
                     // back.  A port that names no part changes nothing.
                     PluginBackend* host = backend_.plugin_backend();
                     if (host != nullptr && backend_.caps().plugin_fixtures)
                     {
                         support::drop_fixture_instances(*host, saved->ports);
                     }
                     return apply_removal(backend_, *saved).has_value();
                 });
         },
         [this, saved]
         {
             return batch(
                 [&]
                 {
                     if (!restore_removal(backend_, *saved).has_value())
                         return false;
                     PluginBackend* host = backend_.plugin_backend();
                     if (host == nullptr || !backend_.caps().plugin_fixtures)
                         return true;
                     const plugin_snapshot_ptr snapshot = host->snapshot();
                     if (!snapshot)
                         return true;
                     support::ask_fixture_instances(*host, *snapshot,
                                                    saved->ports);
                     return true;
                 });
         }});
}

std::vector<plugin_fixture_choice>
CanvasController::placeable_fixture_types() const
{
    VSS_PROFILE_ZONE("gui.shell.canvas.plugin_choices");
    if (!backend_.caps().plugin_fixtures)
        return {};
    PluginBackend* host = backend_.plugin_backend();
    const plugin_snapshot_ptr snapshot =
        host != nullptr ? host->snapshot() : nullptr;
    if (!snapshot)
        return {};
    return support::plugin_fixture_choices(*snapshot);
}

QString
CanvasController::plugin_place_refusal(const bundle_request& request) const
{
    VSS_PROFILE_ZONE("gui.shell.canvas.place_refusal");
    const auto who = [](const bundle_slot& slot)
    { return slot.plugin_name.isEmpty() ? slot.plugin_id : slot.plugin_name; };
    const auto unusable = std::find_if(
        request.slots.begin(), request.slots.end(), [](const bundle_slot& slot)
        { return slot.kind == slot_kind::plugin_fixture; });
    if (unusable == request.slots.end())
        return {};
    // The tile of such a type is disabled with this sentence already, so the
    // same words, from the same place, say why here.
    if (!backend_.caps().plugin_fixtures)
    {
        return QCoreApplication::translate(
                   "PluginToolbox",
                   "%1 cannot be placed yet. This build of Studio "
                   "does not take the messages of a fixture, so a "
                   "plugin cannot stand in for a device at a port.")
            .arg(who(*unusable));
    }
    // The type was on offer when the sheet opened.  It may have gone since:
    // the plugin stopped, was switched off, or has no room for one more
    // instance.  Then nothing is made, and the reason is said.
    const auto choices = placeable_fixture_types();
    for (const bundle_slot& slot : request.slots)
    {
        if (slot.kind != slot_kind::plugin_fixture)
            continue;
        const bool offered =
            std::any_of(choices.begin(), choices.end(),
                        [&slot](const plugin_fixture_choice& each)
                        {
                            return each.plugin_id == slot.plugin_id &&
                                   each.type_id == slot.type_id;
                        });
        if (!offered)
            return tr("%1 is not available now, so nothing was added.")
                .arg(who(slot));
    }
    return {};
}

void CanvasController::place_plugin_instances(const bundle_request& request,
                                              const QStringList& created)
{
    VSS_PROFILE_ZONE("gui.shell.canvas.plugin_instances");
    PluginBackend* host = backend_.plugin_backend();
    if (host == nullptr)
        return;
    const auto choices = placeable_fixture_types();
    // `created` holds the new ports in the order of the slots, skipping the
    // slots that name a port already on the canvas.
    int which = 0;
    for (const bundle_slot& slot : request.slots)
    {
        if (slot.kind == slot_kind::existing)
            continue;
        const QString name =
            which < created.size() ? created[which] : QString();
        ++which;
        if (slot.kind != slot_kind::plugin_fixture || name.isEmpty())
            continue;
        const auto choice =
            std::find_if(choices.begin(), choices.end(),
                         [&slot](const plugin_fixture_choice& each)
                         {
                             return each.plugin_id == slot.plugin_id &&
                                    each.type_id == slot.type_id;
                         });
        if (choice == choices.end())
            continue;
        // The same values the Plugins page gives: the setting that names the
        // port, with the port's name, and what the sheet asked for the rest.
        // What is left is the plugin's own defaults.
        QMap<QString, QString> values =
            instance_values_from_params(slot.params_json);
        values.insert(choice->place_setting, name);
        host->add_instance(choice->plugin_id, choice->type_id, values);
    }
}

bool CanvasController::add_item(canvas_item item, std::optional<QPointF> at)
{
    VSS_PROFILE_ZONE("gui.shell.canvas.add_item");
    if (!item_available(backend_.caps(), item))
    {
        Q_EMIT message(QCoreApplication::translate(
            "Advanced", "Not available in this build"));
        return false;
    }
    if (!is_bundle(item))
    {
        if (open_flow_)
            open_flow_(item);
        return false;
    }
    // One sheet for the whole add.  Add builds the bundle; when that fails the
    // sheet stays open with the reason and what was typed, and nothing was
    // made (`build_bundle` undoes a half-made bundle).  A sheet that closed and
    // opened again on every failure looked like Add did nothing.
    return sheet_(
        item,
        [this, item, at](const bundle_request& request) -> QString
        {
            // A fixture type of a plugin needs its plugin to answer: say why
            // and make nothing, rather than a port that runs as a plain
            // fixture while the canvas says a plugin stands at it.
            QString refusal = plugin_place_refusal(request);
            if (!refusal.isEmpty())
            {
                Q_EMIT message(refusal);
                return refusal;
            }
            const auto made = batch(
                [&]
                {
                    auto result = build_bundle(backend_, request);
                    if (result && at && view_ != nullptr)
                        view_->place_next_at(*at);
                    return result;
                });
            if (!made)
            {
                // A driver problem is a whole sentence with its own next step.
                const auto problem = driver_problem_of(made.error());
                setup_offered_ =
                    problem && driver_problem_offers_setup(*problem);
                const QString error = problem
                                          ? error_text(made.error())
                                          : tr("Nothing was added: %1")
                                                .arg(error_text(made.error()));
                Q_EMIT message(error);
                return error;
            }
            place_plugin_instances(request, made->created);
            push_created(tr("Add %1").arg(topology::item_label(item).toLower()),
                         made->created, made->links);
            select_names(made->created);
            Q_EMIT message(
                tr("Added %1.").arg(made->created.join(QStringLiteral(", "))));
            return {};
        });
}

std::optional<plugin_fixture_choice>
CanvasController::placeable_fixture_type(const QString& plugin_id,
                                         const QString& type_id) const
{
    const auto choices = placeable_fixture_types();
    const auto found = std::find_if(
        choices.begin(), choices.end(), [&](const plugin_fixture_choice& each)
        { return each.plugin_id == plugin_id && each.type_id == type_id; });
    if (found == choices.end())
        return std::nullopt;
    return *found;
}

bool CanvasController::add_plugin_fixture(const plugin_fixture_choice& choice,
                                          std::optional<QPointF> at)
{
    VSS_PROFILE_ZONE("gui.shell.canvas.add_plugin_fixture");
    if (!backend_.caps().plugin_fixtures)
    {
        // The tile of a fixture type is disabled without this, with the
        // reason; the operation says the same when called another way.
        Q_EMIT message(
            QCoreApplication::translate("PluginToolbox",
                                        "%1 cannot be placed yet. This build "
                                        "of Studio does not take the "
                                        "messages of a fixture, so a plugin "
                                        "cannot stand in for a device "
                                        "at a port.")
                .arg(choice.type_name));
        return false;
    }
    // The sheet of the type, then the ordinary add: the port, the part named
    // on it and the instance all follow from one Add.  One undo step takes
    // all three back: the host stops the instance and drops it from the list
    // of instances it wants, which is what the Plugins page does.  Redo
    // makes the port and its part and asks for one instance again.  A Delete
    // of the port leaves the instance, and Plugins is where it is taken back.
    placed_choice_ = choice;
    struct clear
    {
        CanvasController* self;
        ~clear() { self->placed_choice_.reset(); }
    } guard{this};
    return add_item(canvas_item::fixture, at);
}

bool CanvasController::add_request(const bundle_request& request,
                                   std::optional<QPointF> at)
{
    VSS_PROFILE_ZONE("gui.shell.canvas.add_request");
    const QString refusal = plugin_place_refusal(request);
    if (!refusal.isEmpty())
    {
        Q_EMIT message(refusal);
        return false;
    }
    const auto made = batch(
        [&]
        {
            auto result = build_bundle(backend_, request);
            if (result && at && view_ != nullptr)
                view_->place_next_at(*at);
            return result;
        });
    if (!made)
    {
        Q_EMIT message(
            tr("Nothing was added: %1").arg(error_text(made.error())));
        return false;
    }
    place_plugin_instances(request, made->created);
    push_created(tr("Add %1").arg(topology::item_label(request.item).toLower()),
                 made->created, made->links);
    select_names(made->created);
    return true;
}

bool CanvasController::extend_bus(vss::endpoint_id port, vss::link_id bus)
{
    VSS_PROFILE_ZONE("gui.shell.canvas.extend_bus");
    const auto view = backend_.port(port);
    const auto link = backend_.link(bus);
    if (!view || !link || link->sources.isEmpty())
        return false;
    const auto anchor = backend_.port(link->sources.first());
    if (!anchor)
        return false;
    const auto added = batch([&] { return backend_.add_member(bus, port); });
    if (!added)
    {
        Q_EMIT message(tr("Could not add %1 to the bus: %2")
                           .arg(view->name, error_text(added.error())));
        return false;
    }
    const QString name = view->name;
    const QString anchor_name = anchor->name;
    // The bus is found again by a member that stays, so the step works after
    // the bus was made again by another undo.
    const auto bus_of = [this](const QString& member) -> vss::link_id
    {
        for (const link_view& candidate : backend_.links())
        {
            if (candidate.shape != link_shape::bus)
                continue;
            for (const vss::endpoint_id id : candidate.sources)
            {
                const auto source = backend_.port(id);
                if (source && source->name == member)
                    return candidate.id;
            }
        }
        return 0;
    };
    const auto id_of = [this](const QString& member) -> vss::endpoint_id
    {
        for (const port_view& candidate : backend_.ports())
        {
            if (candidate.name == member)
                return candidate.id;
        }
        return 0;
    };
    undo_.push(
        {tr("Add to bus"),
         [this, name, anchor_name, bus_of, id_of]
         {
             return batch(
                 [&]
                 {
                     const vss::link_id found = bus_of(anchor_name);
                     return found != 0 &&
                            backend_.remove_member(found, id_of(name))
                                .has_value();
                 });
         },
         [this, name, anchor_name, bus_of, id_of]
         {
             return batch(
                 [&]
                 {
                     const vss::link_id found = bus_of(anchor_name);
                     return found != 0 &&
                            backend_.add_member(found, id_of(name)).has_value();
                 });
         }});
    if (backend_.echo(port) && sends_to_equipment_on_bus(backend_, port))
        Q_EMIT message(tr("%1 echoes. Everything on the bus is sent to real "
                          "equipment again. Turn its echo off.")
                           .arg(name));
    else if (plugin_sends_to_equipment(port))
        Q_EMIT message(tr("A plugin runs %1. What it sends now goes out to "
                          "real equipment on the bus.")
                           .arg(name));
    else
        Q_EMIT message(tr("Put %1 on the bus with %2.").arg(name, anchor_name));
    return true;
}

bool CanvasController::plugin_sends_to_equipment(vss::endpoint_id port) const
{
    PluginBackend* host = backend_.plugin_backend();
    const plugin_snapshot_ptr plugins =
        host != nullptr ? host->snapshot() : nullptr;
    if (!plugins)
        return false;
    auto parts = support::describe_port_parts(backend_.ports(),
                                              backend_.snapshot(), *plugins);
    support::warn_of_equipment(parts, backend_);
    return !parts.value(port).bus_warning.isEmpty();
}

bool CanvasController::remove_bus_member(vss::endpoint_id port,
                                         vss::link_id bus)
{
    VSS_PROFILE_ZONE("gui.shell.canvas.remove_bus_member");
    const auto view = backend_.port(port);
    const auto link = backend_.link(bus);
    if (!view || !link)
        return false;
    // The step names a member that stays on the bus, so it is found again by
    // name after another undo made the bus with a new id.
    vss::endpoint_id anchor = 0;
    for (const vss::endpoint_id member : link->sources)
    {
        if (member != port)
        {
            anchor = member;
            break;
        }
    }
    const auto kept = backend_.port(anchor);
    if (!kept)
        return false;
    const auto gone = batch([&] { return backend_.remove_member(bus, port); });
    if (!gone)
    {
        // A bus of two members is refused here, by the backend, which is the
        // one place that rule is kept.
        Q_EMIT message(tr("Could not take %1 off the bus: %2")
                           .arg(view->name, error_text(gone.error())));
        return false;
    }
    const QString name = view->name;
    const QString anchor_name = kept->name;
    const auto bus_of = [this](const QString& member) -> vss::link_id
    {
        for (const link_view& candidate : backend_.links())
        {
            if (candidate.shape != link_shape::bus)
                continue;
            for (const vss::endpoint_id id : candidate.sources)
            {
                const auto source = backend_.port(id);
                if (source && source->name == member)
                    return candidate.id;
            }
        }
        return 0;
    };
    const auto id_of = [this](const QString& member) -> vss::endpoint_id
    {
        for (const port_view& candidate : backend_.ports())
        {
            if (candidate.name == member)
                return candidate.id;
        }
        return 0;
    };
    undo_.push(
        {tr("Take off bus"),
         [this, name, anchor_name, bus_of, id_of]
         {
             return batch(
                 [&]
                 {
                     const vss::link_id found = bus_of(anchor_name);
                     return found != 0 &&
                            backend_.add_member(found, id_of(name)).has_value();
                 });
         },
         [this, name, anchor_name, bus_of, id_of]
         {
             return batch(
                 [&]
                 {
                     const vss::link_id found = bus_of(anchor_name);
                     return found != 0 &&
                            backend_.remove_member(found, id_of(name))
                                .has_value();
                 });
         }});
    Q_EMIT message(tr("Took %1 off the bus.").arg(name));
    return true;
}

bool CanvasController::wire(vss::endpoint_id from, vss::endpoint_id to,
                            wire_kind kind)
{
    VSS_PROFILE_ZONE("gui.shell.canvas.wire");
    const auto made =
        batch([&] { return make_wire(backend_, from, to, kind); });
    if (!made)
    {
        Q_EMIT message(
            tr("Could not link the ports: %1").arg(error_text(made.error())));
        return false;
    }
    const auto link = backend_.link(*made);
    if (!link)
        return true;
    const link_recipe recipe = recipe_of(backend_.ports(), *link);
    undo_.push({tr("Connect ports"),
                [this, recipe]
                {
                    return batch(
                        [&]
                        {
                            const auto found = find_link(backend_, recipe);
                            if (!found || !backend_.disconnect(found->id))
                                return false;
                            backend_.refresh();
                            return true;
                        });
                },
                [this, recipe]
                {
                    return batch(
                        [&]
                        { return make_link(backend_, recipe).has_value(); });
                }});
    Q_EMIT message(tr("Linked %1.")
                       .arg(topology_text::link_name(
                           *link,
                           [this]
                           {
                               QHash<vss::endpoint_id, QString> names;
                               for (const port_view& port : backend_.ports())
                                   names.insert(port.id, port.name);
                               return names;
                           }())));
    return true;
}

bool CanvasController::wire_new(vss::endpoint_id from, slot_kind kind,
                                wire_kind wire, std::optional<QPointF> at)
{
    VSS_PROFILE_ZONE("gui.shell.canvas.wire_new");
    const auto source = backend_.port(from);
    if (!source)
        return false;
    bundle_request request;
    request.item = kind == slot_kind::new_fixture    ? canvas_item::fixture
                   : kind == slot_kind::new_loopback ? canvas_item::loopback
                                                     : canvas_item::port;
    request = default_request(request.item, backend_.ports(), 1);

    QStringList created;
    QVector<vss::link_id> links;
    const bool ok = batch(
        [&]
        {
            const auto made = build_bundle(backend_, request);
            if (!made || made->created.isEmpty())
                return false;
            created = made->created;
            links = made->links;
            const auto ids = ids_of(created);
            if (ids.isEmpty())
                return false;
            const auto linked = make_wire(backend_, from, ids.first(), wire);
            if (!linked)
            {
                static_cast<void>(apply_removal(
                    backend_, describe_removal(backend_, ids, {})));
                return false;
            }
            links.append(*linked);
            if (at && view_ != nullptr)
                view_->place_next_at(*at);
            return true;
        });
    if (!ok)
    {
        Q_EMIT message(tr("Could not add and link a new port."));
        return false;
    }
    push_created(tr("Add %1").arg(topology::item_label(request.item).toLower()),
                 created, links);
    select_names(created);
    return true;
}

bool CanvasController::duplicate(const QVector<vss::endpoint_id>& ports)
{
    VSS_PROFILE_ZONE("gui.shell.canvas.duplicate");
    QPointF anchor;
    bool placed = false;
    if (view_ != nullptr && !ports.isEmpty())
    {
        anchor =
            view_->node_rect(ports.first()).topLeft() + QPointF(24.0, 24.0);
        placed = true;
    }
    const auto made = batch(
        [&]
        {
            auto result = duplicate_ports(backend_, ports);
            if (result && placed)
                view_->place_next_at(anchor);
            return result;
        });
    if (!made)
    {
        Q_EMIT message(
            made.error() == vss::make_error_code(vss::errc::unsupported)
                ? tr("This port can only be opened once.")
                : tr("Could not duplicate: %1").arg(error_text(made.error())));
        return false;
    }
    push_created(tr("Duplicate"), made->created, made->links);
    select_names(made->created);
    Q_EMIT message(
        tr("Added %1.").arg(made->created.join(QStringLiteral(", "))));
    return true;
}

QString CanvasController::describe(const QVector<vss::endpoint_id>& ports,
                                   const QVector<vss::link_id>& links) const
{
    QStringList names;
    for (const vss::endpoint_id id : ports)
    {
        if (const auto view = backend_.port(id))
            names.append(view->name);
    }
    QString text;
    if (names.size() == 1)
        text = names.first();
    else if (names.size() > 1)
        text =
            tr("%1 and %2")
                .arg(names.mid(0, names.size() - 1).join(QStringLiteral(", ")),
                     names.last());
    if (!links.isEmpty())
    {
        const QString link_text =
            tr("%n link(s)", nullptr, static_cast<int>(links.size()));
        text =
            text.isEmpty() ? link_text : tr("%1 and %2").arg(text, link_text);
    }
    return text;
}

bool CanvasController::remove(const QVector<vss::endpoint_id>& ports,
                              const QVector<vss::link_id>& links)
{
    VSS_PROFILE_ZONE("gui.shell.canvas.remove");
    if (ports.isEmpty() && links.isEmpty())
        return false;
    const removal what = describe_removal(backend_, ports, links);
    // One port with no links goes at once; anything more is confirmed.
    const bool lone = what.ports.size() == 1 && what.links.isEmpty() &&
                      what.departures.isEmpty();
    if (!lone)
    {
        const QString subject = describe(ports, links);
        const QString body =
            what.links.size() > links.size()
                ? tr("Delete %1 and the links on them? Undo brings them back.")
                      .arg(subject)
                : tr("Delete %1? Undo brings it back.").arg(subject);
        if (!confirm_(tr("Delete %1?").arg(subject), body))
            return false;
    }
    const auto removed = batch([&] { return apply_removal(backend_, what); });
    if (!removed)
    {
        Q_EMIT message(
            tr("Could not delete: %1").arg(error_text(removed.error())));
        return false;
    }
    // The name goes into the Edit menu ("Undo Delete ..."), so a long list of
    // ports is counted rather than spelled out.
    const QStringList removed_names = names_in(what);
    const QString subject = removed_names.isEmpty() ? tr("link")
                            : removed_names.size() > 3
                                ? tr("%1 ports").arg(removed_names.size())
                                : removed_names.join(QStringLiteral(", "));
    // No instance is taken back along with a deleted port.  A person who
    // deletes a port by hand may have made its instance in Plugins, with
    // settings of their own, and Studio does not silently take that away:
    // Plugins is where such an instance is taken back.
    undo_.push(
        {tr("Delete %1").arg(subject),
         [this, what]
         {
             return batch(
                 [&]
                 {
                     const auto restored = restore_removal(backend_, what);
                     if (!restored)
                         return false;
                     for (const QStringList& moved : *restored)
                     {
                         Q_EMIT message(tr("Recreated %1 as %2 (it was %3).")
                                            .arg(moved.value(0), moved.value(2),
                                                 moved.value(1)));
                     }
                     return true;
                 });
         },
         [this, what]
         {
             return batch(
                 [&] { return apply_removal(backend_, what).has_value(); });
         }});
    Q_EMIT message(tr("Deleted %1.").arg(subject));
    return true;
}

bool CanvasController::link_selected(const QVector<vss::endpoint_id>& ports,
                                     vss::endpoint_id hub, canvas_item shape)
{
    VSS_PROFILE_ZONE("gui.shell.canvas.link_selected");
    bundle_request request;
    request.item = shape;
    QVector<vss::endpoint_id> order;
    if (shape != canvas_item::pair && shape != canvas_item::bus)
        order.append(hub);
    for (const vss::endpoint_id id : ports)
    {
        if (!order.contains(id))
            order.append(id);
    }
    for (const vss::endpoint_id id : order)
    {
        const auto view = backend_.port(id);
        if (!view)
            return false;
        bundle_slot slot;
        slot.kind = slot_kind::existing;
        slot.name = view->name;
        request.slots.append(slot);
    }
    const auto made = batch([&] { return build_bundle(backend_, request); });
    if (!made || made->links.isEmpty())
    {
        Q_EMIT message(tr("Could not link the ports: %1")
                           .arg(made ? QString() : error_text(made.error())));
        return false;
    }
    const auto link = backend_.link(made->links.first());
    if (!link)
        return true;
    const link_recipe recipe = recipe_of(backend_.ports(), *link);
    undo_.push(
        {tr("Link selected"),
         [this, recipe]
         {
             return batch(
                 [&]
                 {
                     const auto found = find_link(backend_, recipe);
                     return found && backend_.disconnect(found->id).has_value();
                 });
         },
         [this, recipe]
         {
             return batch([&]
                          { return make_link(backend_, recipe).has_value(); });
         }});
    return true;
}

bool CanvasController::change_link(vss::link_id id,
                                   const vss::link_options& options)
{
    VSS_PROFILE_ZONE("gui.shell.canvas.change_link");
    const auto before = backend_.link(id);
    if (!before)
        return false;
    const link_recipe old_recipe = recipe_of(backend_.ports(), *before);
    const auto changed =
        batch([&] { return change_link_options(backend_, id, options); });
    if (!changed)
    {
        Q_EMIT message(tr("Could not change the link: %1")
                           .arg(error_text(changed.error())));
        return false;
    }
    // The link keeps its id, so the recipe of what it is now is its state
    // after the change: a monitor given modem lines is a one-way link.
    const auto after = backend_.link(id);
    if (!after)
        return true;
    const link_recipe new_recipe = recipe_of(backend_.ports(), *after);

    // A step finds the link by its ports, as the other steps do, because
    // another step may have made it again since.  Going back to a policy of
    // owner gives the link its owner back, which leaving the policy released.
    const auto swap = [this](const link_recipe& from, const link_recipe& to)
    {
        return batch(
            [&]
            {
                const auto found = find_link(backend_, from);
                if (!found ||
                    !change_link_options(backend_, found->id, to.options))
                    return false;
                if (!to.owner.isEmpty() &&
                    to.options.policy == vss::merge_policy::owner)
                {
                    const auto owner = ids_of({to.owner});
                    if (!owner.isEmpty())
                        static_cast<void>(
                            backend_.set_owner(found->id, owner.first()));
                }
                return true;
            });
    };
    undo_.push({tr("Link settings"), [swap, old_recipe, new_recipe]
                { return swap(new_recipe, old_recipe); },
                [swap, old_recipe, new_recipe]
                { return swap(old_recipe, new_recipe); }});
    return true;
}

bool CanvasController::reverse(vss::link_id id)
{
    VSS_PROFILE_ZONE("gui.shell.canvas.reverse");
    const auto link = backend_.link(id);
    if (!link || link->shape != link_shape::one_way)
        return false;
    const link_recipe forward = recipe_of(backend_.ports(), *link);
    link_recipe backward = forward;
    std::swap(backward.sources, backward.targets);
    const auto flip = [this](const link_recipe& from, const link_recipe& to)
    {
        return batch(
            [&]
            {
                const auto found = find_link(backend_, from);
                if (!found || !backend_.disconnect(found->id))
                    return false;
                if (make_link(backend_, to))
                    return true;
                static_cast<void>(make_link(backend_, from));
                return false;
            });
    };
    if (!flip(forward, backward))
    {
        Q_EMIT message(tr("Could not reverse the link."));
        return false;
    }
    undo_.push({tr("Reverse direction"),
                [flip, forward, backward] { return flip(backward, forward); },
                [flip, forward, backward] { return flip(forward, backward); }});
    return true;
}

void CanvasController::record_settings(
    const QVector<QPair<QString, vss::serial_settings>>& before,
    const vss::serial_settings& after)
{
    VSS_PROFILE_ZONE("gui.shell.canvas.record_settings");
    if (before.isEmpty())
        return;
    const auto apply =
        [this](const QVector<QPair<QString, vss::serial_settings>>& values)
    {
        bool ok = true;
        for (const auto& [name, settings] : values)
        {
            const auto ids = ids_of({name});
            ok = ok && !ids.isEmpty() &&
                 backend_.set_port_settings(ids.first(), settings).has_value();
        }
        backend_.refresh();
        return ok;
    };
    QVector<QPair<QString, vss::serial_settings>> next;
    for (const auto& [name, settings] : before)
        next.append({name, after});
    const QString text = before.size() == 1
                             ? tr("Settings for %1").arg(before.first().first)
                             : tr("Settings for %n ports", nullptr,
                                  static_cast<int>(before.size()));
    undo_.push({text, [apply, before] { return apply(before); },
                [apply, next] { return apply(next); }});
}

void CanvasController::open_settings(const QVector<vss::endpoint_id>& ports)
{
    if (ports.isEmpty())
        return;
    // A network port is edited as one: server or client, address and port,
    // and for RFC 2217 the speed and framing that the dialog shows too.
    if (ports.size() == 1 && backend_.caps().network_edit)
    {
        const auto port = backend_.port(ports.first());
        if (port && (port->kind == vss::endpoint_kind::tcp ||
                     port->kind == vss::endpoint_kind::udp ||
                     port->kind == vss::endpoint_kind::rfc2217))
        {
            NetworkEndpointDialog edit(backend_, true, 0, parent_);
            if (edit.edit_port(ports.first()))
            {
                if (edit.exec() == QDialog::Accepted)
                    Q_EMIT message(tr("Network port changed."));
                return;
            }
            // The generic dialog has nothing to say to a network port, so it
            // is not shown in its place.
            Q_EMIT message(tr("The address of %1 is not known, so its "
                              "settings cannot be shown.")
                               .arg(port->name));
            return;
        }
    }
    PortSettingsDialog dialog(backend_, ports, parent_);
    // The copy end of a monitor link runs at the watched port's settings.
    if (ports.size() == 1)
    {
        for (const link_view& link : backend_.links())
        {
            if (link.shape != link_shape::monitor ||
                !link.targets.contains(ports.first()) ||
                link.sources.isEmpty())
                continue;
            if (const auto source = backend_.port(link.sources.front()))
                dialog.follow_port(source->name, source->serial);
            break;
        }
    }
    connect(&dialog, &PortSettingsDialog::error_shown, this,
            [this](const QString& text) { Q_EMIT message(text); });
    if (dialog.exec() != QDialog::Accepted)
        return;
    record_settings(dialog.before(), dialog.settings());
    Q_EMIT message(tr("Settings changed."));
}

void CanvasController::open_link_settings(vss::link_id id)
{
    const auto link = backend_.link(id);
    if (!link)
        return;
    QHash<vss::endpoint_id, QString> names;
    for (const port_view& port : backend_.ports())
        names.insert(port.id, port.name);
    LinkSettingsDialog dialog(*link, topology_text::link_name(*link, names),
                              backend_.caps().half_duplex_bus, parent_);
    if (dialog.exec() != QDialog::Accepted)
        return;
    if (change_link(id, dialog.options()))
        Q_EMIT message(tr("Link settings changed."));
}

} // namespace vss::gui
