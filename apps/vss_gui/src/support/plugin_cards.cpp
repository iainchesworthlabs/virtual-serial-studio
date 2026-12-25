//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "support/plugin_cards.hpp"

#include "theme/focus_ring_style.hpp"
#include "theme/theme.hpp"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QStyle>

#include <algorithm>
#include <cstdlib>

namespace vss::gui::support
{
namespace
{

/// The space at the sides, as in the header and the footer of the dialog.
constexpr int kSide = 24;
/// The space above and below the cards of a band.
constexpr int kBand = 14;
constexpr int kGap = 8;
constexpr int kNameWidth = 204;
constexpr int kNameGap = 16;
constexpr int kMostColumns = 3;
constexpr int kCardWidth = 230;

} // namespace

PluginCards::PluginCards(QWidget* parent) : QListWidget(parent)
{
    setFrameShape(QFrame::NoFrame);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    viewport()->setMouseTracking(true);
}

// -- where the cards are ------------------------------------------------------

bool PluginCards::heading(int row) const
{
    const QListWidgetItem* each = item(row);
    return each != nullptr && !each->flags().testFlag(Qt::ItemIsEnabled);
}

int PluginCards::height_of(int row, int width) const
{
    const QWidget* widget = itemWidget(item(row));
    if (widget == nullptr)
        return fontMetrics().height() + kGap;
    const int hint = widget->sizeHint().height();
    return widget->hasHeightForWidth()
               ? std::max(widget->heightForWidth(width),
                          widget->minimumSizeHint().height())
               : hint;
}

void PluginCards::doItemsLayout()
{
    places_.assign(static_cast<std::size_t>(count()), QRect());
    lines_.clear();
    const int room = std::max(1, viewport()->width() - 2 * kSide);
    // The names go beside the cards when at least two cards fit there, and
    // above them in a narrow window.
    const bool names_beside =
        room >= kNameWidth + kNameGap + 2 * kCardWidth + kGap;
    const int cards_left = kSide + (names_beside ? kNameWidth + kNameGap : 0);
    const int cards_room = room - (cards_left - kSide);
    columns_ =
        std::clamp((cards_room + kGap) / (kCardWidth + kGap), 1, kMostColumns);
    const int card = (cards_room - (columns_ - 1) * kGap) / columns_;

    int top = 0;
    int row = 0;
    while (row < count())
    {
        // One band: its heading, when it has one, and its cards.
        int name_bottom = top;
        int cards_top = top + kBand;
        const bool named = heading(row);
        const bool shown = !named || !isRowHidden(row);
        const int name_row = named ? row : -1;
        if (named)
            ++row;
        if (named && shown)
        {
            const int width = names_beside ? kNameWidth : room;
            const int height = height_of(name_row, width);
            places_[static_cast<std::size_t>(name_row)] =
                QRect(kSide, top + kBand, width, height);
            name_bottom = top + kBand + height;
            if (!names_beside)
                cards_top = name_bottom + kGap;
        }
        int column = 0;
        int line_top = cards_top;
        int line_height = 0;
        std::vector<std::size_t> line;
        const auto end_line = [&]
        {
            // The cards of a line are as high as the highest of them.
            for (const std::size_t each : line)
                places_[each].setHeight(line_height);
            line.clear();
        };
        bool any = false;
        for (; row < count() && !heading(row); ++row)
        {
            if (isRowHidden(row))
                continue;
            if (column == columns_)
            {
                end_line();
                line_top += line_height + kGap;
                line_height = 0;
                column = 0;
            }
            const auto at = static_cast<std::size_t>(row);
            places_[at] =
                QRect(cards_left + column * (card + kGap), line_top, card, 0);
            line_height = std::max(line_height, height_of(row, card));
            line.push_back(at);
            ++column;
            any = true;
        }
        end_line();
        if (!any && !(named && shown))
            continue;
        top = std::max(any ? line_top + line_height : cards_top, name_bottom) +
              kBand;
        lines_.push_back(top);
    }
    // There is no line under the last band.
    if (!lines_.empty())
        lines_.pop_back();
    content_height_ = top;
    // The layout of QListView is left out: this one takes its place.
    // NOLINTNEXTLINE(bugprone-parent-virtual-call)
    QAbstractItemView::doItemsLayout();
}

int PluginCards::verticalOffset() const
{
    return verticalScrollBar()->value();
}

QRect PluginCards::visualRect(const QModelIndex& index) const
{
    if (!index.isValid() || index.row() < 0 ||
        static_cast<std::size_t>(index.row()) >= places_.size())
        return {};
    const QRect place = places_[static_cast<std::size_t>(index.row())];
    if (place.isEmpty())
        return {};
    return QStyle::visualRect(layoutDirection(),
                              QRect(0, 0, viewport()->width(), content_height_),
                              place)
        .translated(0, -verticalOffset());
}

QModelIndex PluginCards::indexAt(const QPoint& point) const
{
    for (int row = 0; row < count(); ++row)
    {
        const QModelIndex each = model()->index(row, 0);
        if (visualRect(each).contains(point))
            return each;
    }
    return {};
}

void PluginCards::updateGeometries()
{
    // The layout of QListView is replaced, so its base does the rest.
    // NOLINTNEXTLINE(bugprone-parent-virtual-call)
    QAbstractItemView::updateGeometries();
    QScrollBar* bar = verticalScrollBar();
    bar->setPageStep(viewport()->height());
    bar->setSingleStep(kBand * 2);
    bar->setRange(0, std::max(0, content_height_ - viewport()->height()));
}

void PluginCards::resizeEvent(QResizeEvent* event)
{
    // The layout of QListView is replaced, so its base does the rest.
    // NOLINTNEXTLINE(bugprone-parent-virtual-call)
    QAbstractItemView::resizeEvent(event);
    doItemsLayout();
}

void PluginCards::scrollContentsBy(int dx, int dy)
{
    Q_UNUSED(dx);
    viewport()->scroll(0, dy);
}

void PluginCards::scrollTo(const QModelIndex& index, ScrollHint hint)
{
    const QRect place = visualRect(index);
    if (!place.isValid())
        return;
    // The heading of the first line of a band comes into sight with it.
    const int above = place.top() - kBand;
    const int below = place.bottom() + kBand - viewport()->height();
    QScrollBar* bar = verticalScrollBar();
    if (hint == PositionAtTop || above < 0)
        bar->setValue(bar->value() + above);
    else if (hint == PositionAtBottom || below > 0)
        bar->setValue(bar->value() + below);
    else if (hint == PositionAtCenter)
        bar->setValue(bar->value() + place.center().y() -
                      viewport()->height() / 2);
}

// -- the keyboard and the mouse -----------------------------------------------

int PluginCards::beside(int row, int step) const
{
    for (int at = row + step; at >= 0 && at < count(); at += step)
    {
        if (!heading(at) && !isRowHidden(at))
            return at;
    }
    return row;
}

int PluginCards::beside_line(int row, int step) const
{
    if (row < 0 || static_cast<std::size_t>(row) >= places_.size())
        return beside(row, step);
    const QRect from = places_[static_cast<std::size_t>(row)];
    int best = row;
    int best_top = 0;
    for (int at = row + step; at >= 0 && at < count(); at += step)
    {
        const QRect to = places_[static_cast<std::size_t>(at)];
        if (heading(at) || to.isEmpty() || to.top() == from.top())
            continue;
        // The next line, and in it the card nearest to this one.
        if (best != row && to.top() != best_top)
            break;
        const auto away = [&from](const QRect& each)
        { return std::abs(each.left() - from.left()); };
        if (best == row ||
            away(to) < away(places_[static_cast<std::size_t>(best)]))
            best = at;
        best_top = to.top();
    }
    return best;
}

QModelIndex PluginCards::moveCursor(CursorAction action,
                                    Qt::KeyboardModifiers modifiers)
{
    Q_UNUSED(modifiers);
    if (count() == 0)
        return {};
    const int from = currentRow();
    if (from < 0)
        return model()->index(beside(-1, 1) < 0 ? 0 : beside(-1, 1), 0);
    const bool mirrored = layoutDirection() == Qt::RightToLeft;
    int to = from;
    switch (action)
    {
    case MoveLeft:
        to = beside(from, mirrored ? 1 : -1);
        break;
    case MoveRight:
        to = beside(from, mirrored ? -1 : 1);
        break;
    case MoveNext:
        to = beside(from, 1);
        break;
    case MovePrevious:
        to = beside(from, -1);
        break;
    case MoveUp:
        to = beside_line(from, -1);
        break;
    case MoveDown:
        to = beside_line(from, 1);
        break;
    case MovePageUp:
    case MovePageDown:
    {
        const int step = action == MovePageUp ? -1 : 1;
        const int page = std::max(1, viewport()->height());
        const int start = places_[static_cast<std::size_t>(from)].top();
        while (true)
        {
            const int next = beside_line(to, step);
            if (next == to ||
                std::abs(places_[static_cast<std::size_t>(next)].top() -
                         start) > page)
                break;
            to = next;
        }
        break;
    }
    case MoveHome:
        to = beside(-1, 1);
        break;
    case MoveEnd:
        to = beside(count(), -1);
        break;
    }
    return to >= 0 && to < count() ? model()->index(to, 0) : QModelIndex();
}

void PluginCards::setSelection(const QRect& rect,
                               QItemSelectionModel::SelectionFlags flags)
{
    const QModelIndex found = indexAt(rect.center());
    if (found.isValid() && !heading(found.row()))
        selectionModel()->select(found, flags);
}

QRegion
PluginCards::visualRegionForSelection(const QItemSelection& selection) const
{
    QRegion region;
    for (const QModelIndex& each : selection.indexes())
        region += visualRect(each);
    return region;
}

void PluginCards::keyPressEvent(QKeyEvent* event)
{
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
        currentItem() != nullptr)
    {
        event->accept();
        Q_EMIT card_opened(currentItem());
        return;
    }
    QListWidget::keyPressEvent(event);
}

void PluginCards::mousePressEvent(QMouseEvent* event)
{
    const QModelIndex under = indexAt(event->position().toPoint());
    pressed_ = event->button() == Qt::LeftButton && under.isValid() &&
                       !heading(under.row())
                   ? under.row()
                   : -1;
    QListWidget::mousePressEvent(event);
}

void PluginCards::mouseReleaseEvent(QMouseEvent* event)
{
    QListWidget::mouseReleaseEvent(event);
    const QModelIndex under = indexAt(event->position().toPoint());
    const int pressed = pressed_;
    pressed_ = -1;
    if (event->button() == Qt::LeftButton && under.isValid() &&
        under.row() == pressed)
        Q_EMIT card_opened(item(pressed));
}

void PluginCards::set_hovered(int row)
{
    if (hovered_ == row)
        return;
    hovered_ = row;
    viewport()->setCursor(row >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    viewport()->update();
}

bool PluginCards::viewportEvent(QEvent* event)
{
    switch (event->type())
    {
    case QEvent::MouseMove:
    {
        const QModelIndex under =
            indexAt(static_cast<QMouseEvent*>(event)->position().toPoint());
        set_hovered(under.isValid() && !heading(under.row()) ? under.row()
                                                             : -1);
        break;
    }
    case QEvent::Leave:
        set_hovered(-1);
        break;
    default:
        break;
    }
    return QListWidget::viewportEvent(event);
}

// -- drawing ------------------------------------------------------------------

void PluginCards::paintEvent(QPaintEvent* event)
{
    const Theme& theme = Theme::instance();
    QPainter painter(viewport());
    painter.fillRect(event->rect(), theme.colour(colour_role::sunken));
    painter.setRenderHint(QPainter::Antialiasing);
    const int offset = verticalOffset();
    for (const int line : lines_)
        painter.fillRect(QRect(0, line - offset, viewport()->width(), 1),
                         theme.colour(colour_role::line));
    const int radius = theme.radius(QStringLiteral("group"));
    for (int row = 0; row < count(); ++row)
    {
        if (heading(row))
            continue;
        const QRect place = visualRect(model()->index(row, 0));
        if (place.isEmpty() || !place.intersects(event->rect()))
            continue;
        painter.setPen(QPen(theme.colour(row == hovered_ ? colour_role::control
                                                         : colour_role::line),
                            1));
        painter.setBrush(theme.colour(colour_role::panel));
        painter.drawRoundedRect(QRectF(place).adjusted(0.5, 0.5, -0.5, -0.5),
                                radius, radius);
        if (row == currentRow() && hasFocus() &&
            FocusRingStyle::keyboard_focus())
            FocusRingStyle::paint_ring(painter, QRectF(place), radius);
    }
}

} // namespace vss::gui::support
