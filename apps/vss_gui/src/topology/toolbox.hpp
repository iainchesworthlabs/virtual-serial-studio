//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include "backend/canvas_edit.hpp"
#include "backend/capabilities.hpp"

#include <QByteArray>
#include <QListWidget>
#include <QSize>
#include <QString>
#include <QStringList>

#include <optional>
#include <vector>

class QMimeData;

namespace vss::gui::topology
{

/// The MIME type a tile carries while it is dragged onto the canvas.
QString toolbox_mime_type();
/// The tile a drag carries, if it is one.
std::optional<canvas_item> item_from_mime(const QMimeData* data);

/// A plugin's fixture tile, as a drag carries it: the plugin's id and the
/// type's id.
struct plugin_tile_ref
{
    QString plugin_id;
    QString type_id;
};

/// The MIME type a plugin's tile carries while it is dragged onto the canvas.
QString plugin_tile_mime_type();
/// The plugin tile a drag carries, if it is one.
std::optional<plugin_tile_ref> plugin_tile_from_mime(const QMimeData* data);
/// The data of a drag of a plugin tile.
QByteArray plugin_tile_payload(const plugin_tile_ref& tile);

/// The tile's one-word label, its "What it builds" sentence and its icon.
QString item_label(canvas_item item);
QString item_description(canvas_item item);
QString item_icon(canvas_item item);

/// One tile of the Plugins group: a fixture type of a plugin that is on. The
/// words are the page's; the toolbox only draws and reports them.
struct plugin_tile
{
    QString plugin_id;
    QString type_id;
    QString label;
    QString accessible_name;
    QString accessible_description;
    QString tooltip;
    bool enabled = false;
};

/// The Advanced canvas toolbox: a rail of port and bundle tiles to drag onto
/// the canvas, or to add with Enter, Space or a double-click.  A plugin's tile
/// is dragged the same way when it is enabled.  A tile the build cannot make is
/// disabled with "Not available in this build".  The tiles go into more columns
/// as the rail gets wider.  See
/// `docs/gui-design/docs/screens/07-canvas-editor.md`.
class Toolbox final : public QListWidget
{
    Q_OBJECT

public:
    explicit Toolbox(QWidget* parent = nullptr);

    void set_capabilities(const capabilities& caps);

    /// The width of the rail that gives this many columns of the narrowest
    /// tiles. The rail starts with one column.
    int width_for_columns(int columns) const;
    /// How many columns the tiles have at the present width.
    int columns() const;
    QSize sizeHint() const override;

    /// The tiles in order, for the tests.
    QStringList tile_labels() const;
    bool tile_enabled(canvas_item item) const;
    /// Selects a tile, as the arrow keys would.
    void focus_item(canvas_item item);

    /// Sets the Plugins group, a third group under Ports and Bundles. It is
    /// absent when there are no tiles.
    void set_plugin_tiles(std::vector<plugin_tile> tiles);
    /// The labels of the plugin tiles in order, for the tests.
    QStringList plugin_tile_labels() const;
    bool plugin_tile_enabled(const QString& plugin_id,
                             const QString& type_id) const;
    /// The label of the group before the plugin tiles, or empty.
    bool has_plugin_group() const;
    void focus_plugin_tile(const QString& plugin_id, const QString& type_id);

Q_SIGNALS:
    /// Enter, Space or a double-click on a tile: add it at a free spot.
    void add_requested(vss::gui::canvas_item item);
    /// Enter, Space or a double-click on an enabled plugin tile.
    void plugin_add_requested(const QString& plugin_id, const QString& type_id);
    /// "Show in Plugins" on a plugin tile, enabled or not.
    void show_in_plugins_requested(const QString& plugin_id);

protected:
    QMimeData* mimeData(const QList<QListWidgetItem*>& items) const override;
    QStringList mimeTypes() const override;
    void keyPressEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void rebuild();
    /// Fits the tiles to the width of the rail and to their names.
    void size_tiles();

    capabilities caps_;
    std::vector<plugin_tile> plugin_tiles_;
};

} // namespace vss::gui::topology
