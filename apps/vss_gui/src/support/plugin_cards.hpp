//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

/// The cards of the Plugins page: a list whose items are laid out in bands,
/// one for each theme, with the name of the theme at the left and its plugins
/// beside it in rows of cards.

#pragma once

#include <QListWidget>

#include <vector>

namespace vss::gui::support
{

/// A `QListWidget` with its own layout. An item without `Qt::ItemIsEnabled`
/// is the heading of a band; the items after it are the cards of that band.
/// The content of both is an item widget. The list draws the lines between
/// the bands and the shape of the cards.
///
/// It stays a list for the keyboard and for a screen reader: Left and Right
/// go to the card before and after, Up and Down to the card above and below.
class PluginCards final : public QListWidget
{
    Q_OBJECT

public:
    explicit PluginCards(QWidget* parent = nullptr);

    QRect visualRect(const QModelIndex& index) const override;
    QModelIndex indexAt(const QPoint& point) const override;
    void scrollTo(const QModelIndex& index,
                  ScrollHint hint = EnsureVisible) override;
    void doItemsLayout() override;

    /// The cards are measured and laid out again, once, soon.
    void schedule_layout() { scheduleDelayedItemsLayout(); }

    /// How many cards stand beside each other.
    int columns() const noexcept { return columns_; }
    /// The height that shows every card without scrolling.
    int content_height() const noexcept { return content_height_; }

Q_SIGNALS:
    /// A card was clicked, or Enter was pressed on it.
    void card_opened(QListWidgetItem* item);

protected:
    void updateGeometries() override;
    void resizeEvent(QResizeEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void scrollContentsBy(int dx, int dy) override;
    QModelIndex moveCursor(CursorAction action,
                           Qt::KeyboardModifiers modifiers) override;
    int horizontalOffset() const override { return 0; }
    int verticalOffset() const override;
    void setSelection(const QRect& rect,
                      QItemSelectionModel::SelectionFlags flags) override;
    QRegion
    visualRegionForSelection(const QItemSelection& selection) const override;
    void keyPressEvent(QKeyEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    bool viewportEvent(QEvent* event) override;

private:
    bool heading(int row) const;
    int height_of(int row, int width) const;
    /// The nearest card above (`step` -1) or below (1) the card `row`.
    int beside_line(int row, int step) const;
    /// The nearest card before (`step` -1) or after (1) `row`.
    int beside(int row, int step) const;
    void set_hovered(int row);

    /// Where each item is in the content, by row. Empty for a hidden one.
    std::vector<QRect> places_;
    /// Where a band begins, but for the first.
    std::vector<int> lines_;
    int columns_ = 1;
    int content_height_ = 0;
    int hovered_ = -1;
    int pressed_ = -1;
};

} // namespace vss::gui::support
