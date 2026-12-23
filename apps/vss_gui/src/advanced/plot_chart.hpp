//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_GUI_ADVANCED_PLOT_CHART_HPP
#define VSS_GUI_ADVANCED_PLOT_CHART_HPP

#include "advanced/plot_data.hpp"
#include "theme/theme.hpp"

#include <QPixmap>
#include <QRectF>
#include <QString>
#include <QWidget>

#include <optional>

namespace vss::gui
{

/// The colour of a line in the chart. It belongs to the line's place in the
/// list, so hiding another line does not change it.
colour_role plot_colour(std::size_t series);

/// "temp", or "Value 2" for a number with no name.
QString plot_series_name(const plot_series& series);

/// A value as the chart and its table write it.
QString plot_number(double value);

/// The key of a line: a short stroke in its colour.
QPixmap plot_key(std::size_t series, qreal pixel_ratio);

/// Draws the lines of a `plot_data` against time, with one value axis.
///
/// The right edge is the newest number, not the clock, so a chart with no
/// traffic is not painted again. The pointer, or Left and Right on the
/// keyboard, moves a marker that reads every line at one time.
class PlotChart final : public QWidget
{
    Q_OBJECT

public:
    explicit PlotChart(QWidget* parent = nullptr);

    /// The data belongs to the caller, who calls `refresh` when it changes.
    void set_data(const plot_data* source);
    void set_range(double seconds);
    double range() const noexcept { return range_; }
    void refresh();

    /// What the marker reads, one line of text for each line of the chart;
    /// empty while there is no marker.
    QString readout() const;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;

private:
    struct frame
    {
        QRectF area;
        double from = 0.0;
        double to = 0.0;
        double low = 0.0;
        double high = 1.0;
        plot_ticks ticks;
        int decimals = 0;
    };
    frame layout_frame() const;
    /// The time the marker reads: a time at which a shown line has a point.
    std::optional<double> marker_time(const frame& where) const;
    void move_marker(int step);
    void set_marker(std::optional<double> age);
    void announce_marker();

    void draw_axes(QPainter& painter, const frame& where) const;
    void draw_series(QPainter& painter, const frame& where,
                     std::size_t index) const;
    void draw_marker(QPainter& painter, const frame& where) const;

    const plot_data* data_ = nullptr;
    double range_ = 30.0;
    /// Seconds before the right edge.
    std::optional<double> marker_;
};

} // namespace vss::gui

#endif // VSS_GUI_ADVANCED_PLOT_CHART_HPP
