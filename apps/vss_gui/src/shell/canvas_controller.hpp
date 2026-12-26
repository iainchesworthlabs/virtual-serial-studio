//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include "backend/canvas_edit.hpp"
#include "backend/studio_backend.hpp"
#include "shell/undo_service.hpp"

#include <QObject>
#include <QPointF>
#include <QString>
#include <QVector>

#include <functional>
#include <optional>
#include <vector>

class QWidget;

namespace vss::gui
{

namespace topology
{
class TopologyView;
class Toolbox;
} // namespace topology

/// Carries out what the Advanced canvas asks for: adding tiles and bundles,
/// wiring, Settings, Duplicate, Delete, Link selected, and the undo step of
/// each.  See `docs/gui-design/docs/screens/07-canvas-editor.md`.
///
/// Every step is recorded by port name, so it can be undone and redone after
/// the ports were made again with new ids.  While a step runs the controller
/// is "in a batch": the window does not clear its history for the change in
/// the set of ports and updates the view once, at the end.
class CanvasController final : public QObject
{
    Q_OBJECT

public:
    CanvasController(StudioBackend& backend, UndoService& undo,
                     topology::TopologyView* view, topology::Toolbox* toolbox,
                     QWidget* dialog_parent);

    /// Advanced mode on or off: the toolbox shows and the view edits.
    void set_editing(bool on);
    bool in_batch() const noexcept { return batch_depth_ > 0; }

    /// What Add does with the sheet's request: builds it and returns an empty
    /// string, or returns the reason it failed.
    using attempt_function =
        std::function<QString(const bundle_request& request)>;
    /// The Add sheet.  The default shows `AddSheet`; the tests replace it.  It
    /// calls `attempt` each time the user chooses Add and stays open while the
    /// answer is a reason, showing it.  It returns true once an attempt
    /// worked, false when the user cancelled.
    using sheet_function =
        std::function<bool(canvas_item item, const attempt_function& attempt)>;
    void set_sheet(sheet_function sheet) { sheet_ = std::move(sheet); }
    /// The Delete confirmation; the default shows `ConfirmDialog`.
    using confirm_function =
        std::function<bool(const QString& title, const QString& body)>;
    void set_confirm(confirm_function confirm)
    {
        confirm_ = std::move(confirm);
    }
    /// Device, Network and Share open the window's own flows.
    void set_flow_opener(std::function<void(canvas_item)> opener)
    {
        open_flow_ = std::move(opener);
    }

    // The operations, also reachable without the view for the tests.
    bool add_item(canvas_item item, std::optional<QPointF> at = {});
    /// Puts one fixture type of a plugin on the canvas: the sheet of that type,
    /// then the same add as any other tile.  The port is a mock port with the
    /// plugin's part named on it, and its instance is asked of the plugin with
    /// the port's name.  Nothing is offered without the fixture capability.
    bool add_plugin_fixture(const plugin_fixture_choice& choice,
                            std::optional<QPointF> at = {});
    /// The fixture type of a plugin that the canvas can place, or nothing when
    /// this build cannot place one, the plugin is not available now, or the
    /// type has settings this sheet cannot ask for.  The tile of such a type
    /// opens Plugins instead, as `screens/10-plugins.md` says.
    std::optional<plugin_fixture_choice>
    placeable_fixture_type(const QString& plugin_id,
                           const QString& type_id) const;
    bool add_request(const bundle_request& request,
                     std::optional<QPointF> at = {});
    bool wire(vss::endpoint_id from, vss::endpoint_id to, wire_kind kind);
    /// Puts `port` on the bus `bus` in place, with an undo step.
    bool extend_bus(vss::endpoint_id port, vss::link_id bus);
    /// Takes `port` off the bus `bus` in place, with an undo step.  The port
    /// stays and the other members keep the bus; the backend refuses a bus of
    /// two members, and the menus do not offer it.
    bool remove_bus_member(vss::endpoint_id port, vss::link_id bus);
    bool wire_new(vss::endpoint_id from, slot_kind kind, wire_kind wire,
                  std::optional<QPointF> at = {});
    bool duplicate(const QVector<vss::endpoint_id>& ports);
    bool remove(const QVector<vss::endpoint_id>& ports,
                const QVector<vss::link_id>& links);
    bool link_selected(const QVector<vss::endpoint_id>& ports,
                       vss::endpoint_id hub, canvas_item shape);
    bool change_link(vss::link_id id, const vss::link_options& options);
    bool reverse(vss::link_id id);
    /// Records the undo step of a Settings change made by the dialog.
    void
    record_settings(const QVector<QPair<QString, vss::serial_settings>>& before,
                    const vss::serial_settings& after);

    void open_settings(const QVector<vss::endpoint_id>& ports);
    void open_link_settings(vss::link_id id);

Q_SIGNALS:
    void message(const QString& text);
    /// A step ended; the window updates once and keeps its history.
    void batch_finished();
    /// The user chose "Set up Virtual Serial Studio" from an Add that failed
    /// because the driver or helper is not ready.
    void driver_setup_requested();
    /// The window opens the network dialog for `port`, as a server or a
    /// client.
    void network_requested(vss::endpoint_id port, bool server);
    /// The window opens the Connect dialog on Shared bus with `port` ticked.
    void bus_with_requested(vss::endpoint_id port);
    /// The window opens Watch traffic with `bus` chosen.
    void bus_watch_requested(vss::link_id bus);

private:
    /// True when a plugin runs `port` and what it sends gets to real equipment
    /// over a shared bus.
    bool plugin_sends_to_equipment(vss::endpoint_id port) const;
    template <typename Function> auto batch(Function&& function)
    {
        ++batch_depth_;
        struct leave
        {
            CanvasController* self;
            ~leave()
            {
                if (--self->batch_depth_ == 0)
                    Q_EMIT self->batch_finished();
            }
        } guard{this};
        return function();
    }

    /// Records the ports and links a step made.  Undo takes the links away
    /// whole, even when ports that were there before could carry them on.
    void push_created(const QString& text, const QStringList& created,
                      const QVector<vss::link_id>& links);
    /// The fixture types of plugins that can be placed now, or empty without
    /// `capabilities::plugin_fixtures`.
    std::vector<plugin_fixture_choice> placeable_fixture_types() const;
    /// Why a request naming a plugin's fixture type cannot be carried out
    /// now, or empty when it can.  Said before anything is made.
    QString plugin_place_refusal(const bundle_request& request) const;
    /// Asks the plugin for one instance of each fixture type the request
    /// placed, with the settings that name the port made for it.
    void place_plugin_instances(const bundle_request& request,
                                const QStringList& created);
    void select_names(const QStringList& names);
    QVector<vss::endpoint_id> ids_of(const QStringList& names) const;
    QString describe(const QVector<vss::endpoint_id>& ports,
                     const QVector<vss::link_id>& links) const;

    StudioBackend& backend_;
    UndoService& undo_;
    topology::TopologyView* view_;
    topology::Toolbox* toolbox_;
    QWidget* parent_;
    sheet_function sheet_;
    confirm_function confirm_;
    std::function<void(canvas_item)> open_flow_;
    /// Set while the sheet of a plugin's fixture type is open, so the sheet
    /// adds that type and is named for it.
    std::optional<plugin_fixture_choice> placed_choice_;
    int batch_depth_ = 0;
    bool setup_offered_ = false;
};

} // namespace vss::gui
