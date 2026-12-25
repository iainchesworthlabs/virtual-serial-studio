//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_GUI_PANES_PORTS_PANEL_HPP
#define VSS_GUI_PANES_PORTS_PANEL_HPP

#include "backend/studio_backend.hpp"
#include "panes/selection_service.hpp"
#include "widgets/port_menu.hpp"

#include <QHash>
#include <QStringList>
#include <QWidget>

#include <functional>

class QAbstractItemView;
class QLabel;
class QLineEdit;
class QListView;
class QStackedWidget;
class QTableView;
class QTimer;
class QToolButton;

namespace vss::gui
{

class PortDelegate;
class PortModel;

/// The Ports dock: three-line Simple rows, or the Advanced table.
class PortsPanel final : public QWidget
{
    Q_OBJECT

public:
    PortsPanel(StudioBackend& backend, SelectionService& selection,
               QWidget* parent = nullptr);

    void set_advanced(bool advanced);
    void set_compact(bool compact);
    /// What reads each port, for the rows of the list; see
    /// PortModel::set_decoding.
    void set_decoding(QHash<vss::endpoint_id, QString> decoding, bool known);
    /// The pane is this wide or wider when the table has room for its columns.
    static constexpr int kTableWidth = 480;
    /// From this many ports on, the list has the filter.
    static constexpr int kFilterFrom = 6;
    void refresh();

    vss::endpoint_id selected_port() const { return selection_.port(); }
    /// The note under the list about ports another program made, or null.
    QLabel* other_program_note() const noexcept { return others_; }
    void select_port(vss::endpoint_id id);

    /// The Advanced table, for tests.
    QTableView* table() const noexcept { return table_; }
    /// Smallest a table column can be dragged to (a 24 px target and more).
    static constexpr int kMinimumColumnWidth = 48;
    /// Writes the column order, visibility and widths now rather than after
    /// the usual short delay.
    void save_column_layout() const;
    /// The filter box, for tests.
    QLineEdit* filter_edit() const noexcept { return filter_; }
    /// Shows or hides a column of the table; the Port column cannot be hidden.
    void set_column_visible(int column, bool visible);
    /// Puts the columns back in their default order, widths and visibility.
    void reset_columns();
    /// Orders the table by a column, or leaves the engine's order with -1.
    void sort_by(int column, Qt::SortOrder order);

    /// How a port's menu reads its Send, Monitor and fixture actions; see
    /// `add_port_menu_actions`.
    void set_menu_state_provider(
        std::function<port_menu_state(vss::endpoint_id)> provider)
    {
        menu_state_ = std::move(provider);
    }

    /// Opens the menu of a port, as a right-click on its row does.
    void show_port_menu(vss::endpoint_id id, const QPoint& global);

Q_SIGNALS:
    void count_changed(int count);
    void inspect_requested(vss::endpoint_id id);
    void remove_requested(vss::endpoint_id id);
    void path_copied(const QString& path);
    /// Send bytes, repeat, Open in monitor, and a fixture's generator and
    /// echo, chosen from a row's menu.
    void port_action_requested(vss::endpoint_id id, port_menu_action action);
    void status_message(const QString& message);

public:
    bool eventFilter(QObject* watched, QEvent* event) override;

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void choose_view();
    void build();
    void set_default_column_widths();
    void restore_column_layout();
    void move_column_by_key(int column, int direction);
    void cycle_sort_by_key(int column);
    void restore_sort();
    void open_column_menu(const QPoint& global);
    void schedule_refresh();
    void resize_column_by_key(int column, int delta);
    void fit_column_by_key(int column);
    void refresh_others();
    void on_current_changed(const QModelIndex& current);
    void sync_views(vss::endpoint_id id);
    void copy_selected_path();
    void copy_path(const QString& path);
    void open_menu(QAbstractItemView* view, const QPoint& position);
    int current_row() const;

    StudioBackend& backend_;
    SelectionService& selection_;
    PortModel* model_ = nullptr;
    QListView* simple_ = nullptr;
    QTableView* table_ = nullptr;
    QStackedWidget* stack_ = nullptr;
    QWidget* filter_row_ = nullptr;
    QLineEdit* filter_ = nullptr;
    QToolButton* clear_button_ = nullptr;
    bool centring_clear_button_ = false;
    bool refresh_queued_ = false;
    QLabel* others_ = nullptr;
    QTimer* others_timer_ = nullptr;
    QTimer* column_save_timer_ = nullptr;
    bool applying_widths_ = false;
    QStringList known_paths_;
    PortDelegate* simple_delegate_ = nullptr;
    PortDelegate* table_delegate_ = nullptr;
    std::function<port_menu_state(vss::endpoint_id)> menu_state_;
    bool advanced_ = false;
    bool compact_ = false;
    bool syncing_ = false;
    /// A setup with ports has shown, and had its first selection.
    bool setup_shown_ = false;
};

} // namespace vss::gui

#endif // VSS_GUI_PANES_PORTS_PANEL_HPP
