//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "topology/toolbox.hpp"

#include "theme/icon_provider.hpp"
#include "theme/theme.hpp"

#include <vss/core/profile.hpp>

#include <QCoreApplication>
#include <QFontMetrics>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTextLayout>
#include <QTextOption>

#include <algorithm>
#include <array>

namespace vss::gui::topology
{
namespace
{

constexpr int kRole = Qt::UserRole + 1;
/// A plugin tile carries the plugin's id and the type's id.
constexpr int kPluginRole = Qt::UserRole + 2;
constexpr int kTypeRole = Qt::UserRole + 3;
/// The name as the tile draws it; the item's text stays the whole name.
constexpr int kDrawnNameRole = Qt::UserRole + 4;
/// The narrowest a tile gets. The rail gains a column when each of its tiles
/// can still be this wide.
constexpr int kTileWidth = 72;
/// The height of a tile whose name takes one line.
constexpr int kTileHeight = 56;
/// The room above a name of one line, which a longer name starts in.
constexpr int kNameRoom = 8;
constexpr int kGroupHeight = 24;
constexpr int kSpacing = 2;
/// The room at the sides of the tiles, without the scroll bar.
constexpr int kSideRoom = 10;
constexpr int kMaxColumns = 4;
/// A name takes this many lines at most; what is left of it is cut at the end.
constexpr int kMaxNameLines = 3;

constexpr std::array kPorts = {canvas_item::port, canvas_item::fixture,
                               canvas_item::loopback, canvas_item::device,
                               canvas_item::network};
constexpr std::array kBundles = {
    canvas_item::pair,    canvas_item::split,       canvas_item::join,
    canvas_item::bus,     canvas_item::switch_link, canvas_item::redirect,
    canvas_item::monitor, canvas_item::share,       canvas_item::bench};

/// Draws a tile as any other, and the plugin mark in the top right corner of a
/// plugin's tile: the `plugin` icon, 12 px, in ink3. The mark is a shape, so it
/// reads without colour.
class TileDelegate final : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override
    {
        QStyledItemDelegate::paint(painter, option, index);
        if (!index.data(kPluginRole).isValid())
            return;
        const QIcon mark =
            IconProvider::instance().icon(QStringLiteral("plugin"),
                                          colour_role::ink3, 12);
        mark.paint(painter,
                   QRect(option.rect.right() - 14, option.rect.top() + 2, 12,
                         12));
    }

protected:
    void initStyleOption(QStyleOptionViewItem* option,
                         const QModelIndex& index) const override
    {
        QStyledItemDelegate::initStyleOption(option, index);
        const QVariant drawn = index.data(kDrawnNameRole);
        if (drawn.isValid())
            option->text = drawn.toString();
    }
};

/// Whether a row is the heading of a group, not a tile.
bool is_group(const QListWidgetItem* row)
{
    return !row->data(kRole).isValid() && !row->data(kPluginRole).isValid();
}

/// A name as a tile draws it.
struct drawn_name
{
    QString text;
    int lines = 1;
};

/// Fits a name to the text width of a tile: it wraps between words, and what
/// does not fit on the last line is cut at the end.
drawn_name fit_name(const QString& name, const QFont& font, int width)
{
    QTextOption option;
    option.setWrapMode(QTextOption::WordWrap);
    QTextLayout layout(name, font);
    layout.setTextOption(option);
    layout.beginLayout();
    drawn_name drawn{name, 0};
    while (true)
    {
        QTextLine line = layout.createLine();
        if (!line.isValid())
            break;
        line.setLineWidth(width);
        if (++drawn.lines < kMaxNameLines)
            continue;
        const int start = line.textStart();
        drawn.text = name.first(start) +
                     QFontMetrics(font).elidedText(name.sliced(start),
                                                   Qt::ElideRight, width);
        break;
    }
    layout.endLayout();
    drawn.lines = std::max(drawn.lines, 1);
    return drawn;
}

/// A tile's tooltip starts with its whole name, because the tile can cut it.
QString tooltip_with_name(const QString& name, const QString& text)
{
    if (text.startsWith(name))
        return text;
    return name + QLatin1Char('\n') + text;
}

} // namespace

QString toolbox_mime_type()
{
    return QStringLiteral("application/x-vss-canvas-item");
}

std::optional<canvas_item> item_from_mime(const QMimeData* data)
{
    if (data == nullptr || !data->hasFormat(toolbox_mime_type()))
        return std::nullopt;
    bool ok = false;
    const int value =
        QString::fromLatin1(data->data(toolbox_mime_type())).toInt(&ok);
    if (!ok || value < 0 || value > static_cast<int>(canvas_item::bench))
        return std::nullopt;
    return static_cast<canvas_item>(value);
}

QString plugin_tile_mime_type()
{
    return QStringLiteral("application/x-vss-plugin-fixture-tile");
}

QByteArray plugin_tile_payload(const plugin_tile_ref& tile)
{
    QJsonObject object;
    object.insert(QStringLiteral("plugin"), tile.plugin_id);
    object.insert(QStringLiteral("type"), tile.type_id);
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

std::optional<plugin_tile_ref> plugin_tile_from_mime(const QMimeData* data)
{
    if (data == nullptr || !data->hasFormat(plugin_tile_mime_type()))
        return std::nullopt;
    QJsonParseError error;
    const QJsonDocument document =
        QJsonDocument::fromJson(data->data(plugin_tile_mime_type()), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        return std::nullopt;
    const QJsonObject object = document.object();
    const QJsonValue plugin = object.value(QStringLiteral("plugin"));
    const QJsonValue type = object.value(QStringLiteral("type"));
    if (!plugin.isString() || !type.isString() ||
        plugin.toString().isEmpty() || type.toString().isEmpty())
        return std::nullopt;
    return plugin_tile_ref{plugin.toString(), type.toString()};
}

QString item_label(canvas_item item)
{
    switch (item)
    {
    case canvas_item::port:
        return Toolbox::tr("Port");
    case canvas_item::fixture:
        return Toolbox::tr("Fixture");
    case canvas_item::loopback:
        return Toolbox::tr("Loopback");
    case canvas_item::device:
        return Toolbox::tr("Device");
    case canvas_item::network:
        return Toolbox::tr("Network");
    case canvas_item::pair:
        return Toolbox::tr("Pair");
    case canvas_item::split:
        return Toolbox::tr("Split");
    case canvas_item::join:
        return Toolbox::tr("Join");
    case canvas_item::bus:
        return Toolbox::tr("Bus");
    case canvas_item::switch_link:
        return Toolbox::tr("Switch");
    case canvas_item::redirect:
        return Toolbox::tr("Redirect");
    case canvas_item::monitor:
        return Toolbox::tr("Monitor");
    case canvas_item::share:
        return Toolbox::tr("Share");
    case canvas_item::bench:
        return Toolbox::tr("Bench");
    }
    return {};
}

QString item_description(canvas_item item)
{
    switch (item)
    {
    case canvas_item::port:
        return Toolbox::tr("A virtual port of the best available kind");
    case canvas_item::fixture:
        return Toolbox::tr("A mock device");
    case canvas_item::loopback:
        return Toolbox::tr("A port that sends back everything it receives");
    case canvas_item::device:
        return Toolbox::tr("A real serial device on this computer");
    case canvas_item::network:
        return Toolbox::tr("A TCP, UDP or RFC 2217 endpoint");
    case canvas_item::pair:
        return Toolbox::tr(
            "Two ports linked both ways, like a null-modem cable");
    case canvas_item::split:
        return Toolbox::tr("One port feeds several; their replies merge back");
    case canvas_item::join:
        return Toolbox::tr("Several ports send into one, one way");
    case canvas_item::bus:
        return Toolbox::tr(
            "Several ports on one shared line; each hears all the others");
    case canvas_item::switch_link:
        return Toolbox::tr(
            "Several programs send to one port, one owner at a time");
    case canvas_item::redirect:
        return Toolbox::tr("Bytes from one port go to another, one way");
    case canvas_item::monitor:
        return Toolbox::tr("A passive copy of one port's traffic");
    case canvas_item::share:
        return Toolbox::tr("A real device given to several programs");
    case canvas_item::bench:
        return Toolbox::tr("Several fixtures, each paired with its own port");
    }
    return {};
}

QString item_icon(canvas_item item)
{
    switch (item)
    {
    case canvas_item::port:
        return QStringLiteral("port");
    case canvas_item::fixture:
        return QStringLiteral("fixture");
    case canvas_item::loopback:
        return QStringLiteral("loopback");
    case canvas_item::device:
        return QStringLiteral("device");
    case canvas_item::network:
        return QStringLiteral("network");
    case canvas_item::pair:
        return QStringLiteral("pair");
    case canvas_item::split:
        return QStringLiteral("split");
    case canvas_item::join:
        return QStringLiteral("join");
    case canvas_item::bus:
        return QStringLiteral("bus");
    case canvas_item::switch_link:
        return QStringLiteral("switch");
    case canvas_item::redirect:
        return QStringLiteral("redirect");
    case canvas_item::monitor:
        return QStringLiteral("watch");
    case canvas_item::share:
        return QStringLiteral("share");
    case canvas_item::bench:
        return QStringLiteral("bench");
    }
    return {};
}

Toolbox::Toolbox(QWidget* parent) : QListWidget(parent)
{
    setObjectName(QStringLiteral("canvasToolbox"));
    setAccessibleName(tr("Toolbox"));
    setAccessibleDescription(
        tr("Drag a tile onto the canvas, or press Enter on it."));
    setViewMode(QListView::IconMode);
    // The tiles fill the width of the rail, row by row.
    setFlow(QListView::LeftToRight);
    setWrapping(true);
    setMovement(QListView::Static);
    setResizeMode(QListView::Adjust);
    setUniformItemSizes(false);
    setSpacing(kSpacing);
    setIconSize(QSize(20, 20));
    setSelectionMode(QAbstractItemView::SingleSelection);
    setDragEnabled(true);
    setDragDropMode(QAbstractItemView::DragOnly);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setFrameShape(QFrame::NoFrame);
    setMinimumWidth(width_for_columns(1));
    setMaximumWidth(width_for_columns(kMaxColumns));
    setProperty("surface", QStringLiteral("sunken"));
    setItemDelegate(new TileDelegate(this));
    // A long name wraps. Only what does not fit then is cut, at the end, and
    // the tooltip has the whole name.
    setWordWrap(true);
    setTextElideMode(Qt::ElideRight);
    setContextMenuPolicy(Qt::CustomContextMenu);
    connect(this, &QWidget::customContextMenuRequested, this,
            [this](const QPoint& where)
            {
                QListWidgetItem* tile = itemAt(where);
                if (tile == nullptr)
                    tile = currentItem();
                if (tile == nullptr || !tile->data(kPluginRole).isValid())
                    return;
                QMenu menu(this);
                QAction* show = menu.addAction(tr("Show in Plugins"));
                const QString plugin = tile->data(kPluginRole).toString();
                if (menu.exec(viewport()->mapToGlobal(where)) == show)
                    Q_EMIT show_in_plugins_requested(plugin);
            });

    connect(this, &QListWidget::itemActivated, this,
            [this](QListWidgetItem* tile)
            {
                if (tile == nullptr || !(tile->flags() & Qt::ItemIsEnabled))
                    return;
                const QVariant value = tile->data(kRole);
                if (value.isValid())
                    Q_EMIT add_requested(
                        static_cast<canvas_item>(value.toInt()));
                else if (tile->data(kPluginRole).isValid())
                    Q_EMIT plugin_add_requested(
                        tile->data(kPluginRole).toString(),
                        tile->data(kTypeRole).toString());
            });
    connect(&Theme::instance(), &Theme::theme_changed, this,
            [this] { rebuild(); });
    rebuild();
}

void Toolbox::set_capabilities(const capabilities& caps)
{
    caps_ = caps;
    rebuild();
}

void Toolbox::rebuild()
{
    VSS_PROFILE_ZONE("gui.topology.toolbox.rebuild");
    clear();
    const QFont label_font = Theme::instance().font(text_style::caption);
    const auto add_group = [this, &label_font](const QString& text)
    {
        auto* group = new QListWidgetItem(text, this);
        group->setFlags(Qt::NoItemFlags);
        group->setFont(label_font);
        group->setData(Qt::AccessibleTextRole, text);
    };
    const auto add_tile = [this, &label_font](canvas_item item)
    {
        const bool enabled = item_available(caps_, item);
        auto* tile = new QListWidgetItem(
            IconProvider::instance().icon(
                item_icon(item),
                enabled ? colour_role::ink : colour_role::disabledText, 20),
            item_label(item), this);
        tile->setData(kRole, static_cast<int>(item));
        tile->setFont(label_font);
        tile->setData(Qt::AccessibleTextRole, item_label(item));
        tile->setData(
            Qt::AccessibleDescriptionRole,
            tr("%1: %2").arg(item_label(item), item_description(item)));
        if (enabled)
        {
            tile->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable |
                           Qt::ItemIsDragEnabled);
            tile->setToolTip(
                tooltip_with_name(item_label(item), item_description(item)));
        }
        else
        {
            tile->setFlags(Qt::ItemIsSelectable);
            tile->setToolTip(tooltip_with_name(
                item_label(item),
                QCoreApplication::translate("Advanced",
                                            "Not available in this build")));
        }
    };

    add_group(tr("Ports"));
    for (const canvas_item item : kPorts)
        add_tile(item);
    add_group(tr("Bundles"));
    for (const canvas_item item : kBundles)
        add_tile(item);

    // The third group is there only while a plugin has a tile.
    if (!plugin_tiles_.empty())
        add_group(tr("Plugins"));
    for (const plugin_tile& each : plugin_tiles_)
    {
        auto* tile = new QListWidgetItem(
            IconProvider::instance().icon(
                QStringLiteral("fixture"),
                each.enabled ? colour_role::ink : colour_role::disabledText,
                20),
            each.label, this);
        tile->setData(kPluginRole, each.plugin_id);
        tile->setData(kTypeRole, each.type_id);
        tile->setFont(label_font);
        tile->setData(Qt::AccessibleTextRole, each.accessible_name);
        tile->setData(Qt::AccessibleDescriptionRole,
                      each.accessible_description);
        tile->setToolTip(tooltip_with_name(each.label, each.tooltip));
        // A disabled tile still takes focus, so its reason can be read, and it
        // cannot be dragged.
        tile->setFlags(each.enabled ? (Qt::ItemIsEnabled |
                                       Qt::ItemIsSelectable |
                                       Qt::ItemIsDragEnabled)
                                    : Qt::ItemIsSelectable);
    }
    size_tiles();
}

int Toolbox::width_for_columns(int columns) const
{
    // The scroll bar has its own room, so it does not cut the names and the
    // tiles stay where they are when it comes and goes.
    return kSideRoom + columns * (kTileWidth + kSpacing) +
           style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, this);
}

int Toolbox::columns() const
{
    const int room = width() - width_for_columns(0);
    return std::clamp(room / (kTileWidth + kSpacing), 1, kMaxColumns);
}

void Toolbox::size_tiles()
{
    const int room =
        std::max(width() - width_for_columns(0), kTileWidth + kSpacing);
    const int tile_width = room / columns() - kSpacing;
    // The style keeps a margin at each side of the text.
    const int margin =
        style()->pixelMetric(QStyle::PM_FocusFrameHMargin, nullptr, this) + 1;
    const int text_width =
        tile_width - 2 * (margin + Theme::instance().space(0));
    const auto resize_to = [](QListWidgetItem* tile, const QSize& size)
    {
        if (tile->sizeHint() != size)
            tile->setSizeHint(size);
    };

    // The tiles of one group are equally high, so its rows are even.
    int row = 0;
    while (row < count())
    {
        resize_to(item(row), QSize(room - kSpacing, kGroupHeight));
        const int first = ++row;
        int lines = 1;
        for (; row < count() && !is_group(item(row)); ++row)
        {
            const drawn_name name =
                fit_name(item(row)->text(), item(row)->font(), text_width);
            item(row)->setData(kDrawnNameRole, name.text);
            lines = std::max(lines, name.lines);
        }
        if (first == row)
            continue;
        // Names of different lengths start at the same height.
        int height = kTileHeight;
        Qt::Alignment align = Qt::AlignCenter;
        if (lines > 1)
        {
            height +=
                (lines - 1) * QFontMetrics(item(first)->font()).lineSpacing() -
                kNameRoom;
            align = Qt::AlignHCenter | Qt::AlignTop;
        }
        for (int each = first; each < row; ++each)
        {
            resize_to(item(each), QSize(tile_width, height));
            item(each)->setTextAlignment(align);
        }
    }
}

void Toolbox::resizeEvent(QResizeEvent* event)
{
    // First, so the list lays the tiles out once, with their new sizes.
    size_tiles();
    QListWidget::resizeEvent(event);
}

QSize Toolbox::sizeHint() const
{
    return {width_for_columns(1), QListWidget::sizeHint().height()};
}

void Toolbox::set_plugin_tiles(std::vector<plugin_tile> tiles)
{
    // The rail is rebuilt only when something it shows changed, so a tile
    // that has the focus keeps it.
    const auto same = [](const plugin_tile& left, const plugin_tile& right)
    {
        return left.plugin_id == right.plugin_id &&
               left.type_id == right.type_id && left.label == right.label &&
               left.enabled == right.enabled && left.tooltip == right.tooltip;
    };
    if (tiles.size() == plugin_tiles_.size() &&
        std::equal(tiles.begin(), tiles.end(), plugin_tiles_.begin(), same))
        return;
    plugin_tiles_ = std::move(tiles);
    rebuild();
}

QStringList Toolbox::plugin_tile_labels() const
{
    QStringList labels;
    for (int row = 0; row < count(); ++row)
    {
        if (item(row)->data(kPluginRole).isValid())
            labels.append(item(row)->text());
    }
    return labels;
}

bool Toolbox::has_plugin_group() const
{
    return !plugin_tiles_.empty();
}

bool Toolbox::plugin_tile_enabled(const QString& plugin_id,
                                  const QString& type_id) const
{
    for (int row = 0; row < count(); ++row)
    {
        const QListWidgetItem* tile = item(row);
        if (tile->data(kPluginRole).toString() == plugin_id &&
            tile->data(kTypeRole).toString() == type_id)
            return (tile->flags() & Qt::ItemIsEnabled) != 0;
    }
    return false;
}

void Toolbox::focus_plugin_tile(const QString& plugin_id,
                                const QString& type_id)
{
    for (int row = 0; row < count(); ++row)
    {
        const QListWidgetItem* tile = item(row);
        if (tile->data(kPluginRole).toString() == plugin_id &&
            tile->data(kTypeRole).toString() == type_id)
        {
            setCurrentRow(row);
            return;
        }
    }
}

QStringList Toolbox::tile_labels() const
{
    QStringList labels;
    for (int row = 0; row < count(); ++row)
    {
        if (item(row)->data(kRole).isValid())
            labels.append(item(row)->text());
    }
    return labels;
}

bool Toolbox::tile_enabled(canvas_item wanted) const
{
    for (int row = 0; row < count(); ++row)
    {
        const QVariant value = item(row)->data(kRole);
        if (value.isValid() && value.toInt() == static_cast<int>(wanted))
            return (item(row)->flags() & Qt::ItemIsEnabled) != 0;
    }
    return false;
}

void Toolbox::focus_item(canvas_item wanted)
{
    for (int row = 0; row < count(); ++row)
    {
        const QVariant value = item(row)->data(kRole);
        if (value.isValid() && value.toInt() == static_cast<int>(wanted))
        {
            setCurrentRow(row);
            return;
        }
    }
}

QMimeData* Toolbox::mimeData(const QList<QListWidgetItem*>& items) const
{
    if (items.isEmpty())
        return nullptr;
    const QListWidgetItem* tile = items.first();
    if (tile->data(kRole).isValid())
    {
        auto* mime = new QMimeData();
        mime->setData(toolbox_mime_type(),
                      QByteArray::number(tile->data(kRole).toInt()));
        mime->setText(tile->text());
        return mime;
    }
    // A plugin tile that is not enabled is not dragged.
    if (tile->data(kPluginRole).isValid() && (tile->flags() & Qt::ItemIsEnabled))
    {
        auto* mime = new QMimeData();
        mime->setData(plugin_tile_mime_type(),
                      plugin_tile_payload({tile->data(kPluginRole).toString(),
                                           tile->data(kTypeRole).toString()}));
        mime->setText(tile->text());
        return mime;
    }
    return nullptr;
}

QStringList Toolbox::mimeTypes() const
{
    return {toolbox_mime_type(), plugin_tile_mime_type()};
}

void Toolbox::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Space && currentItem() != nullptr)
    {
        Q_EMIT itemActivated(currentItem());
        event->accept();
        return;
    }
    QListWidget::keyPressEvent(event);
}

} // namespace vss::gui::topology
