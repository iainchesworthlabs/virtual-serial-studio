//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_GUI_ADVANCED_PLOT_PANEL_HPP
#define VSS_GUI_ADVANCED_PLOT_PANEL_HPP

#include "advanced/plot_data.hpp"
#include "backend/studio_backend.hpp"
#include "backend/view_types.hpp"

#include <QString>
#include <QStringList>
#include <QWidget>

#include <array>
#include <map>

class QComboBox;
class QEvent;
class QGridLayout;
class QLabel;
class QPushButton;
class QResizeEvent;
class QShowEvent;
class QSplitter;
class QStackedWidget;
class QTableWidget;
class QTimer;

namespace vss::gui
{

class PaneHeader;
class PlotChart;

/// The Advanced Plot tab: the numbers in the text lines of one port, drawn
/// against time, with a table that is both the legend and the values.
///
/// It is fed by the backend's coalesced batches on the GUI thread and only
/// reads: it changes nothing in the setup. Everything it keeps has a limit
/// (`plot_data`), and so has the traffic it reads from one batch.
class PlotPanel final : public QWidget
{
    Q_OBJECT

public:
    /// The most traffic read from one batch. The rest is left out, so a fast
    /// binary stream cannot hold the window up.
    static constexpr qsizetype kMaxBatchBytes = qsizetype{256} * 1024;

    explicit PlotPanel(StudioBackend& backend, QWidget* parent = nullptr);

    void append(const event_batch& events);
    /// Traffic went by while the pane was closed: a line that was half read
    /// is not joined to what comes after the gap.
    void skip_traffic(const event_batch& events);
    void clear();
    void set_paused(bool paused);
    bool paused() const noexcept { return paused_; }

    /// Draws `port`, or the first port that sends numbers when it is 0.
    bool choose_port(vss::endpoint_id port);
    /// The port that is drawn; 0 while none has sent a number.
    vss::endpoint_id drawn_port() const noexcept { return drawn_; }

    /// Puts the controls on the pane's title row while it is wide enough,
    /// as the Monitor and the Log do.
    void attach_header(PaneHeader* header);

    const plot_data& numbers() const noexcept { return data_; }
    PlotChart* chart() const noexcept { return chart_; }
    QTableWidget* table() const noexcept { return table_; }
    QComboBox* port_combo() const noexcept { return port_; }
    QComboBox* range_combo() const noexcept { return range_; }
    QPushButton* pause_button() const noexcept { return pause_; }
    QPushButton* clear_button() const noexcept { return clear_; }
    QLabel* empty_label() const noexcept { return empty_; }
    QLabel* limit_label() const noexcept { return limit_; }

    bool eventFilter(QObject* watched, QEvent* event) override;

protected:
    void changeEvent(QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    void refresh_ports();
    void restart();
    /// What is on screen: the numbers, or the ones held by Pause.
    const plot_data& visible_data() const { return paused_ ? held_ : data_; }
    void refresh();
    void refresh_table();
    void apply_metrics();
    void size_table();
    void update_pause();
    int single_row_width() const;
    void arrange(bool two_rows);
    void place_controls();

    StudioBackend& backend_;
    plot_data data_;
    plot_data held_;
    bool paused_ = false;
    std::map<std::pair<vss::endpoint_id, vss::data_direction>, plot_line_reader>
        readers_;
    /// Readers made from here on may start in the middle of a line.
    bool mid_line_ = false;
    vss::endpoint_id drawn_ = 0;
    QStringList port_signature_;

    QWidget* bar_ = nullptr;
    QGridLayout* bar_layout_ = nullptr;
    QComboBox* port_ = nullptr;
    QComboBox* range_ = nullptr;
    QPushButton* pause_ = nullptr;
    QPushButton* clear_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    QLabel* empty_ = nullptr;
    QSplitter* split_ = nullptr;
    PlotChart* chart_ = nullptr;
    QTableWidget* table_ = nullptr;
    QLabel* limit_ = nullptr;
    QTimer* timer_ = nullptr;
    PaneHeader* header_ = nullptr;
    bool in_header_ = false;
    bool two_rows_ = false;
    bool split_moved_ = false;
    bool applying_ = false;
};

} // namespace vss::gui

#endif // VSS_GUI_ADVANCED_PLOT_PANEL_HPP
