//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "panes/monitor_cell_delegate.hpp"

#include "panes/monitor_model.hpp"
#include "theme/scaled_font.hpp"
#include "theme/theme.hpp"

#include <vss/core/profile.hpp>

#include <QFontMetrics>
#include <QFontMetricsF>
#include <QModelIndex>
#include <QPainter>
#include <QStringView>
#include <QStyleOptionViewItem>

#include <algorithm>
#include <cmath>

namespace vss::gui
{

void monitor_cell_style::update(double scale, int padding_pixels)
{
    const Theme& theme = Theme::instance();
    data = scaled_font(theme.font(text_style::data), scale);
    caption = scaled_font(theme.font(text_style::caption), scale);
    tag = caption;
    tag.setWeight(QFont::DemiBold);
    padding = padding_pixels;
}

QSize monitor_cell_style::tag_size(const QString& text) const
{
    const QFontMetrics metrics(tag);
    return {metrics.horizontalAdvance(text) + 12, metrics.height() + 2};
}

MonitorCellDelegate::MonitorCellDelegate(int long_text_column,
                                         const monitor_cell_style* style,
                                         QObject* parent)
    : QStyledItemDelegate(parent), long_text_column_(long_text_column),
      style_(style)
{
}

void MonitorCellDelegate::paint(QPainter* painter,
                                const QStyleOptionViewItem& option,
                                const QModelIndex& index) const
{
    VSS_PROFILE_ZONE_NAMED(zone, "gui.monitor.paint_cell");
    VSS_PROFILE_ZONE_TEXT(zone, column_label(index.column()));
    const QVariant highlight = index.data(MonitorModel::row_colour_role);
    if (highlight.isValid() && !(option.state & QStyle::State_Selected))
        painter->fillRect(option.rect, highlight.value<QColor>());
    QStyledItemDelegate::paint(painter, option, index);
    // A bookmarked row has a bar at its leading edge, in the padding of the
    // cell, so the mark does not move the text.
    if (index.column() == MonitorModel::time_column &&
        index.data(MonitorModel::bookmark_role).toBool())
    {
        QRect bar = option.rect;
        // The leading edge: the right one in a right-to-left language.
        if (option.direction == Qt::RightToLeft)
            bar.setLeft(bar.right() - kBookmarkBarWidth + 1);
        else
            bar.setWidth(kBookmarkBarWidth);
        painter->fillRect(bar, Theme::instance().colour(colour_role::accent));
    }
}

std::string_view MonitorCellDelegate::column_label(int column) noexcept
{
    switch (column)
    {
    case 0:
        return "time";
    case 1:
        return "port";
    case 2:
        return "direction";
    case 3:
        return "bytes";
    case MonitorModel::gap_column:
        return "gap";
    default:
        return "preview";
    }
}

double MonitorCellDelegate::uniform_advance(const QFont& font)
{
    // Measured, not asked of the font: a font that calls itself fixed-width
    // may lack letters (an emoji font), and Qt then takes them from another
    // font, where they have many widths.
    const QFontMetricsF metrics(font);
    const double advance = metrics.horizontalAdvance(QLatin1Char('0'));
    if (advance <= 0.0)
        return 0.0;
    for (char character = 0x20; character < 0x7f; ++character)
    {
        const double other = metrics.horizontalAdvance(QLatin1Char(character));
        if (std::abs(other - advance) > 0.01)
            return 0.0;
    }
    return advance;
}

qsizetype MonitorCellDelegate::characters_kept(int width,
                                               double advance) noexcept
{
    const double fill = static_cast<double>(std::max(width, 0)) / advance;
    return static_cast<qsizetype>(fill * 1.25) + 16;
}

void MonitorCellDelegate::initStyleOption(QStyleOptionViewItem* option,
                                          const QModelIndex& index) const
{
    QStyledItemDelegate::initStyleOption(option, index);
    // The delegate owns the fonts, whatever the model answers for the font
    // role: the port names in the caption font, the rest in the data font.
    if (style_ != nullptr)
        option->font = index.column() == 1 ? style_->caption : style_->data;
    if (index.column() != long_text_column_)
        return;
    if (!measured_ || option->font != font_)
    {
        font_ = option->font;
        measured_ = true;
        advance_ = uniform_advance(font_);
    }
    if (advance_ <= 0.0)
        return;
    const qsizetype keep = characters_kept(option->rect.width(), advance_);
    if (option->text.size() <= keep)
        return;
    // Payload previews are ASCII. Any other character, in the part that is
    // shown or the part that is not, leaves the text whole: it may come from
    // another font, and a taller font anywhere in the text moves the line
    // that Qt draws, even when the character itself is cut off.
    const QString& whole = option->text;
    if (std::all_of(whole.begin(), whole.end(),
                    [](QChar character) { return character.unicode() < 0x80; }))
        option->text.truncate(keep);
}

} // namespace vss::gui
