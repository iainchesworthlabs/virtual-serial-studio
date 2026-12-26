//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_GUI_PANES_MONITOR_PANEL_HPP
#define VSS_GUI_PANES_MONITOR_PANEL_HPP

#include "backend/studio_backend.hpp"
#include "panes/monitor_cell_delegate.hpp"
#include "panes/monitor_model.hpp"

#include <QElapsedTimer>
#include <QHash>
#include <QSet>
#include <QStringList>
#include <QWidget>

#include <array>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

class QAction;
class QCheckBox;
class QComboBox;
class QLabel;
class QHBoxLayout;
class QLineEdit;
class QMenu;
class QPlainTextEdit;
class QPushButton;
class QStandardItemModel;
class QStackedWidget;
class QTabWidget;
class QTableView;
class QTimer;
class QVBoxLayout;

namespace vss::gui
{

class PaneHeader;
class PluginBackend;
class SegmentedControl;

/// Monitor dock: bounded traffic table, Advanced filters and Log/JSON tabs.
class MonitorPanel final : public QWidget
{
    Q_OBJECT

public:
    explicit MonitorPanel(StudioBackend& backend, QWidget* parent = nullptr);

    void set_advanced(bool advanced);
    /// The shell's WP7 Log/JSON docks can replace the in-panel tabs.
    void set_show_advanced_tabs(bool show);
    void set_selected_port(vss::endpoint_id id);
    /// Shows only the traffic of this port: the port filter is set to it. In
    /// Simple mode there is no filter and nothing changes. Returns whether the
    /// filter now shows the port.
    bool show_only_port(vss::endpoint_id id);
    void refresh_ports();
    /// Makes this the reader of a capture file: it shows the records of the
    /// file, with the Advanced controls that make sense for one, and no longer
    /// follows the backend. A panel stays a reader.
    void show_capture(const vss::capture_file& capture);
    void handle_events(const event_batch& events);

    /// Where decoded frames come from. While a decoder runs, the Monitor
    /// offers a Decoded view that shows what it found in the Preview column.
    void set_plugin_backend(PluginBackend* plugins);
    /// Turns the Decoded view on, now or when the first decoder runs.
    void show_decoded_view();
    /// Reads what the decoders found since the last look. A timer does this;
    /// tests call it.
    void read_decoded();
    /// How often it looks while a decoder runs.
    static constexpr int kDecodeIntervalMs = 200;

    /// The shortest time between two additions of rows to the table, unless
    /// `set_commit_interval` changed it.
    static constexpr int kCommitIntervalMs = 33;
    /// Changes that time. Rows that are waiting wait for the new time.
    void set_commit_interval(int milliseconds);
    /// The most rows the table keeps. See `MonitorModel::set_max_rows`.
    void set_history_rows(int rows);
    /// The most payload bytes kept for Export capture.
    void set_history_bytes(qint64 bytes);

    /// Lets the Advanced controls share the pane's title row. They sit there
    /// while the row is wide enough for all of them, and drop to a row of
    /// their own under it when it is not.
    void attach_header(PaneHeader* header);
    /// True while the Advanced controls are in the title row.
    bool controls_in_header() const noexcept { return in_header_; }

    bool eventFilter(QObject* watched, QEvent* event) override;

    /// The traffic table, for tests.
    QTableView* table() const noexcept { return table_; }
    /// Smallest a table column can be dragged to (a 24 px target and more).
    /// The same as the Ports table's.
    static constexpr int kMinimumColumnWidth = 48;
    /// Writes the widths the user set now rather than after the usual short
    /// delay.
    void save_column_widths() const;

Q_SIGNALS:
    void port_selected(vss::endpoint_id id);
    void status_message(const QString& message);
    void error_message(const QString& message);

protected:
    void changeEvent(QEvent* event) override;

private:
    void build();
    /// Sets everything that depends on the density, the text size and the
    /// language: the fonts and padding of the cells, the height of the rows
    /// and of the header, and the widths of the columns.
    void apply_metrics();
    /// Sets the widths of the columns from their headings and contents, or
    /// from what the user chose.
    void apply_column_widths();
    void restore_column_widths();
    /// The ports the rows can be from, with their names: those of the setup,
    /// or those of the file.
    std::vector<std::pair<vss::endpoint_id, QString>> shown_ports() const;
    /// The width a column's own delegate asks for `sample`.
    int cell_width(int column, const QString& sample);
    /// Widens or narrows a column by `delta` pixels, from the keyboard.
    void resize_column_by_key(int column, int delta);
    /// Gives a column back the width its heading and contents ask for.
    void fit_column_by_key(int column);
    void report_column_width(int column);
    /// The width of a "0" in the cell font, which is the unit a width the user
    /// set is kept in.
    double zero_width() const;
    void update_actions();
    void update_empty();
    void update_filters();
    void update_drop_rows();
    void append_log(const gui_event& event);
    void toggle_pause();
    /// The bookmark actions and Highlight rules..., as they stand now.
    void fill_marks_menu(QMenu& menu);
    void toggle_bookmark();
    void go_to_bookmark(bool forward);
    void edit_highlights();
    void export_visible();
    void export_capture();
    void follow_if_enabled();
    /// The one place the Follow state changes. Both check boxes show it.
    /// Turning it on also scrolls to the newest row at once.
    void set_follow(bool on);
    /// A scroll bar action, key or click of the user left the end (false) or
    /// came back to it (true), and the table is where it is.
    bool view_is_at_end() const;
    /// Remembers where the view is, as rows are about to leave the table.
    void rows_leaving(int first, int last);
    /// Puts the view back on the rows it showed, now that they have left.
    void keep_view_after_rows_left(int first, int last);
    /// Puts the rows the model has queued in the table now.
    void commit_rows();
    /// Puts them there now if the last time is long enough ago, and when it
    /// will be if not.
    void schedule_commit();
    void place_controls();
    /// Follows the decoder instances: which are read, and whether the Decoded
    /// view is offered at all.
    void update_decoders();
    void set_decoded(bool decoded);

    /// One decoder instance and how far its frames are read.
    struct decoder_feed
    {
        QString plugin;
        quint64 instance = 0;
        quint64 next = 0;
    };

    StudioBackend& backend_;
    PluginBackend* plugins_ = nullptr;
    std::vector<decoder_feed> decoders_;
    /// The ports a decoder has found a frame on.
    QSet<vss::endpoint_id> decoded_ports_;
    QTimer* decode_timer_ = nullptr;
    QCheckBox* decoded_box_ = nullptr;
    bool show_decoded_pending_ = false;
    PaneHeader* header_ = nullptr;
    QVBoxLayout* page_layout_ = nullptr;
    QHBoxLayout* advanced_layout_ = nullptr;
    bool in_header_ = false;
    MonitorModel* model_ = nullptr;
    QTabWidget* tabs_ = nullptr;
    QWidget* monitor_page_ = nullptr;
    QStackedWidget* content_ = nullptr;
    QTableView* table_ = nullptr;
    QLabel* empty_ = nullptr;
    QWidget* simple_bar_ = nullptr;
    QWidget* advanced_bar_ = nullptr;
    QComboBox* port_filter_ = nullptr;
    QLineEdit* search_ = nullptr;
    QPushButton* directions_ = nullptr;
    QAction* rx_ = nullptr;
    QAction* tx_ = nullptr;
    QAction* drop_ = nullptr;
    QCheckBox* hex_ = nullptr;
    /// Follow in the Simple bar, and in the Advanced bar.
    QCheckBox* follow_ = nullptr;
    QCheckBox* advanced_follow_ = nullptr;
    SegmentedControl* mode_ = nullptr;
    /// Bookmarks and highlight rules, in the Advanced bar.
    QPushButton* marks_ = nullptr;
    QPushButton* pause_ = nullptr;
    QPushButton* simple_pause_ = nullptr;
    QPushButton* clear_ = nullptr;
    QPushButton* advanced_clear_ = nullptr;
    QPushButton* export_ = nullptr;
    QPlainTextEdit* log_ = nullptr;
    QLabel* json_ = nullptr;
    QLabel* all_ports_ = nullptr;
    QHash<vss::link_id, std::uint64_t> previous_drops_;
    /// What each port's own dropped counter was at the last look.
    QHash<vss::endpoint_id, std::uint64_t> previous_port_drops_;
    bool advanced_ = false;
    /// The rows are those of a capture file. See `show_capture`.
    bool reads_capture_ = false;
    /// Whether the view follows the newest rows. Set only by `set_follow`.
    bool follow_enabled_ = true;
    /// True from the moment rows are about to leave the model until the view
    /// has been put back, so the selection model moving the current row is not
    /// taken for the user selecting.
    bool rows_leaving_ = false;
    /// The scroll bar's value when rows began to leave.
    int value_before_leaving_ = 0;
    /// True when the current row is one of those leaving.
    bool selected_row_leaving_ = false;
    /// Set while a key is passed on to the table by the panel itself.
    bool passing_key_ = false;
    /// True while the table handles a key press or a mouse press, move or
    /// release. Only then is a change of the current row the user's: Qt also
    /// makes a row current by itself when focus comes into the table.
    bool user_input_ = false;
    bool refreshing_ports_ = false;
    bool show_advanced_tabs_ = true;
    QStringList port_signature_;
    QTimer* commit_timer_ = nullptr;
    int commit_interval_ms_ = kCommitIntervalMs;
    QElapsedTimer last_commit_;
    monitor_cell_style cell_style_;
    MonitorCellDelegate* cell_delegate_ = nullptr;
    /// One row of sample texts, for measuring what a column has to show.
    QStandardItemModel* measure_model_ = nullptr;
    QTimer* column_save_timer_ = nullptr;
    /// The width the user gave each column but Preview, as a number of
    /// "0" characters of the data font, so it still fits after the text size
    /// changes; 0 means not set, and the column follows its heading and
    /// contents.
    std::array<double, MonitorModel::column_count> user_widths_ = {};
    bool applying_widths_ = false;
    bool applying_metrics_ = false;
};

} // namespace vss::gui

#endif // VSS_GUI_PANES_MONITOR_PANEL_HPP
