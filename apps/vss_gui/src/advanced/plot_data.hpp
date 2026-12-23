//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_GUI_ADVANCED_PLOT_DATA_HPP
#define VSS_GUI_ADVANCED_PLOT_DATA_HPP

#include <vss/core/stats.hpp>
#include <vss/core/types.hpp>

#include <QByteArray>
#include <QByteArrayView>
#include <QString>

#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace vss::gui
{

/// One number read from a line of text. A number with no name is known by its
/// place on the line, from 0.
struct plot_value
{
    QString name;
    int position = 0;
    double value = 0.0;
};

/// The numbers in one line of text, without its line ending; empty when the
/// line has none to draw.
///
/// `temp:21.5, hum=40 %` gives two named numbers. Parts with no name and
/// number, such as `status:ok`, are left out. `1.0,2.5;3` gives three numbers
/// with no name, and only when every part of the line is a number, so that a
/// sentence with a number in it is not drawn. Parts are split at commas,
/// semicolons and tabs, or at spaces when that is what makes them numbers. A
/// number may have a short unit after it. The decimal sign is a full stop.
std::vector<plot_value> parse_plot_line(QByteArrayView line);

/// Cuts a stream of bytes into lines and reads the numbers in each.
class plot_line_reader
{
public:
    /// A line longer than this is not text to draw, and is skipped.
    static constexpr qsizetype kMaxLine = 4096;

    /// With `mid_line`, what comes before the first line ending is skipped:
    /// the reader may have joined in the middle of a number.
    explicit plot_line_reader(bool mid_line = false) : skipping_(mid_line) {}

    /// The numbers of every line that `bytes` ends, in order. Lines with no
    /// numbers are left out.
    std::vector<std::vector<plot_value>> feed(QByteArrayView bytes);

    /// Some traffic was not fed: what is left of the line is skipped.
    void skip();

private:
    QByteArray line_;
    bool skipping_ = false;
};

struct plot_point
{
    /// Seconds since the first number.
    double seconds = 0.0;
    double value = 0.0;
};

/// One value of a port over time: a line in the chart.
struct plot_series
{
    /// Empty for a number with no name, which `position` tells apart.
    QString name;
    int position = 0;
    vss::data_direction direction = vss::data_direction::rx;
    bool shown = true;
    double latest = 0.0;
    /// Since the plot was cleared, also when the points are gone.
    double lowest = 0.0;
    double highest = 0.0;
    std::vector<plot_point> points;
};

/// The numbers of one port, as lines to draw. Bounded in both ways: the
/// number of lines and the points of each.
class plot_data
{
public:
    /// As many lines as there are colours that can be told apart.
    static constexpr std::size_t kMaxSeries = 8;
    /// The newest points kept for each line.
    static constexpr std::size_t kMaxPoints = 20000;

    void add(vss::data_direction direction, vss::time_point when,
             const std::vector<plot_value>& values);
    void set_shown(std::size_t series, bool shown);
    void clear();

    const std::vector<plot_series>& series() const noexcept { return series_; }
    bool empty() const noexcept { return series_.empty(); }
    /// Some values had no line left to go to.
    bool overflowed() const noexcept { return overflowed_; }
    /// The time of the newest point.
    double newest() const noexcept { return newest_; }

    /// The lowest and highest value of the lines shown from `from` to `to`,
    /// or nothing when no point is there.
    std::optional<std::pair<double, double>> span(double from, double to) const;

private:
    std::vector<plot_series> series_;
    std::optional<vss::time_point> start_;
    double newest_ = 0.0;
    bool overflowed_ = false;
};

/// The point of `points`, which are in time order, nearest to `seconds`.
const plot_point* nearest_point(const std::vector<plot_point>& points,
                                double seconds);

/// Round values for an axis from `low` to `high`, about `wanted` of them.
/// Every step is 1, 2 or 5 times a power of ten.
struct plot_ticks
{
    double step = 1.0;
    std::vector<double> values;
};
plot_ticks nice_ticks(double low, double high, int wanted);

} // namespace vss::gui

#endif // VSS_GUI_ADVANCED_PLOT_DATA_HPP
