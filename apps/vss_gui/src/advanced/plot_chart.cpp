//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "advanced/plot_chart.hpp"

#include <vss/core/profile.hpp>

#include "widgets/common.hpp"

#include <QAccessible>
#include <QCoreApplication>
#include <QFontMetricsF>
#include <QKeyEvent>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <iterator>

namespace vss::gui
{
namespace
{

constexpr qreal kLineWidth = 2.0;
constexpr int kKeyWidth = 14;
constexpr int kKeyHeight = 12;

QPointF place(const QRectF& area, double from, double to, double low,
              double high, const plot_point& point)
{
    return {area.left() + (point.seconds - from) / (to - from) * area.width(),
            area.bottom() - (point.value - low) / (high - low) * area.height()};
}

/// An axis label: the decimals the step needs, or a power of ten when the
/// plain number would be long.
QString axis_number(double value, double step, int decimals)
{
    const double size = std::max(std::abs(value), step);
    if (size >= 1e7 || step < 1e-5)
        return QLocale().toString(value, 'g', 4);
    return QLocale().toString(value, 'f', decimals);
}

QString seconds_text(double seconds)
{
    return QCoreApplication::translate("PlotChart", "%1 s")
        .arg(QLocale().toString(seconds == 0.0 ? 0.0 : seconds, 'g', 4));
}

} // namespace

colour_role plot_colour(std::size_t series)
{
    constexpr colour_role kRoles[] = {colour_role::plot1, colour_role::plot2,
                                      colour_role::plot3, colour_role::plot4,
                                      colour_role::plot5, colour_role::plot6,
                                      colour_role::plot7, colour_role::plot8};
    static_assert(std::size(kRoles) == plot_data::kMaxSeries);
    return kRoles[std::min(series, std::size(kRoles) - 1)];
}

QString plot_series_name(const plot_series& series)
{
    if (!series.name.isEmpty())
        return series.name;
    return QCoreApplication::translate("PlotChart", "Value %1")
        .arg(series.position + 1);
}

QString plot_number(double value)
{
    return QLocale().toString(value, 'g', 6);
}

QPixmap plot_key(std::size_t series, qreal pixel_ratio)
{
    QPixmap pixmap((QSizeF(kKeyWidth, kKeyHeight) * pixel_ratio).toSize());
    pixmap.setDevicePixelRatio(pixel_ratio);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(Theme::instance().colour(plot_colour(series)), 3.0,
                        Qt::SolidLine, Qt::RoundCap));
    painter.drawLine(QPointF(2, kKeyHeight / 2.0),
                     QPointF(kKeyWidth - 2, kKeyHeight / 2.0));
    return pixmap;
}

PlotChart::PlotChart(QWidget* parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("plotChart"));
    setAccessibleName(tr("Plot"));
    setAccessibleDescription(
        tr("The numbers of the port against time. Left and Right move the "
           "marker that reads the values, and Escape removes it. The table "
           "has the latest values."));
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    repaint_on_theme_change(this);
}

void PlotChart::set_data(const plot_data* source)
{
    data_ = source;
    update();
}

void PlotChart::set_range(double seconds)
{
    range_ = std::max(seconds, 1.0);
    marker_.reset();
    update();
}

void PlotChart::refresh()
{
    update();
}

QSize PlotChart::sizeHint() const
{
    return {480, 180};
}

QSize PlotChart::minimumSizeHint() const
{
    return {180, 90};
}

PlotChart::frame PlotChart::layout_frame() const
{
    frame result;
    const Theme& theme = Theme::instance();
    const QFontMetricsF metrics(theme.font(text_style::caption));
    if (data_ != nullptr)
    {
        result.to = data_->newest();
        result.from = result.to - range_;
        if (const auto span = data_->span(result.from, result.to))
        {
            double margin = (span->second - span->first) * 0.06;
            // A value that does not change still needs an axis around it.
            const double least = std::max(std::abs(span->first) * 1e-6, 1e-9);
            if (margin < least)
                margin = std::max(std::abs(span->first) * 0.05, 1.0);
            result.low = span->first - margin;
            result.high = span->second + margin;
        }
    }
    const qreal gap = theme.space(1);
    const qreal bottom = metrics.height() + gap;
    const qreal top = metrics.height() / 2.0 + gap;
    const qreal plot_height = std::max(height() - top - bottom, 20.0);
    result.ticks = nice_ticks(
        result.low, result.high,
        std::max(2, static_cast<int>(plot_height / (metrics.height() * 2.2))));
    result.decimals = std::clamp(
        static_cast<int>(-std::floor(std::log10(result.ticks.step) + 1e-9)), 0,
        9);
    qreal widest = 0.0;
    for (const double value : result.ticks.values)
    {
        widest =
            std::max(widest, metrics.horizontalAdvance(axis_number(
                                 value, result.ticks.step, result.decimals)));
    }
    const qreal left = widest + 2.0 * gap;
    result.area = QRectF(left, top, std::max(width() - left - 2.0 * gap, 20.0),
                         plot_height);
    return result;
}

void PlotChart::paintEvent(QPaintEvent*)
{
    VSS_PROFILE_ZONE("gui.plot.paint");
    const Theme& theme = Theme::instance();
    QPainter painter(this);
    painter.fillRect(rect(), theme.colour(colour_role::panel));
    painter.setFont(theme.font(text_style::caption));
    const frame where = layout_frame();
    draw_axes(painter, where);
    if (data_ != nullptr)
    {
        painter.setRenderHint(QPainter::Antialiasing);
        for (std::size_t index = 0; index < data_->series().size(); ++index)
        {
            if (data_->series()[index].shown)
                draw_series(painter, where, index);
        }
        draw_marker(painter, where);
    }
    if (hasFocus())
    {
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(theme.colour(colour_role::focus), 2.0));
        painter.setBrush(Qt::NoBrush);
        const int radius = theme.radius(QStringLiteral("control"));
        painter.drawRoundedRect(QRectF(rect()).adjusted(2, 2, -2, -2), radius,
                                radius);
    }
}

void PlotChart::draw_axes(QPainter& painter, const frame& where) const
{
    const Theme& theme = Theme::instance();
    const QFontMetricsF metrics(painter.font());
    const QPen grid(theme.colour(colour_role::line), 1.0);
    const QPen text(theme.colour(colour_role::ink3));
    const auto y_of = [&where](double value)
    {
        return std::round(where.area.bottom() - (value - where.low) /
                                                    (where.high - where.low) *
                                                    where.area.height()) +
               0.5;
    };
    for (const double value : where.ticks.values)
    {
        const qreal y = y_of(value);
        painter.setPen(grid);
        painter.drawLine(QPointF(where.area.left(), y),
                         QPointF(where.area.right(), y));
        painter.setPen(text);
        painter.drawText(QRectF(0, y - metrics.height() / 2.0,
                                where.area.left() - theme.space(1),
                                metrics.height()),
                         Qt::AlignRight | Qt::AlignVCenter,
                         axis_number(value, where.ticks.step, where.decimals));
    }
    painter.setPen(QPen(theme.colour(colour_role::line2), 1.0));
    painter.drawLine(QPointF(where.area.left(), where.area.bottom() + 0.5),
                     QPointF(where.area.right(), where.area.bottom() + 0.5));

    // Times are counted back from the newest number, at the right edge.
    const plot_ticks times = nice_ticks(
        0.0, range_,
        std::max(1,
                 static_cast<int>(
                     where.area.width() /
                     (metrics.horizontalAdvance(seconds_text(-300)) * 2.5))));
    painter.setPen(text);
    for (const double age : times.values)
    {
        const QString label = seconds_text(-age);
        const qreal width = metrics.horizontalAdvance(label);
        const qreal x =
            where.area.right() - age / range_ * where.area.width() - width / 2;
        painter.drawText(
            QPointF(std::clamp(x, where.area.left(),
                               std::max(where.area.left(),
                                        this->width() - width - 2.0)),
                    where.area.bottom() + theme.space(0) + metrics.ascent()),
            label);
    }
}

void PlotChart::draw_series(QPainter& painter, const frame& where,
                            std::size_t index) const
{
    const std::vector<plot_point>& points = data_->series()[index].points;
    const auto begin = std::lower_bound(
        points.begin(), points.end(), where.from,
        [](const plot_point& p, double at) { return p.seconds < at; });
    // One point before the left edge, so the line runs in from there.
    auto point = begin == points.begin() ? begin : begin - 1;
    const QColor colour = Theme::instance().colour(plot_colour(index));
    const auto at = [&where](const plot_point& each)
    {
        return place(where.area, where.from, where.to, where.low, where.high,
                     each);
    };

    // At most four points for each pixel across: the first, lowest, highest
    // and last there. The picture is the same and the work has a limit.
    QPolygonF line;
    QPointF last;
    while (point != points.end())
    {
        const QPointF first = at(*point);
        const double column = std::floor(first.x());
        QPointF lowest = first;
        QPointF highest = first;
        last = first;
        int count = 0;
        for (; point != points.end(); ++point, ++count)
        {
            const QPointF here = at(*point);
            if (count > 0 && (here.x() < column || here.x() >= column + 1.0))
                break;
            if (here.y() > lowest.y())
                lowest = here;
            if (here.y() < highest.y())
                highest = here;
            last = here;
        }
        line << first;
        if (count > 2)
            line << lowest << highest;
        if (count > 1)
            line << last;
    }
    if (line.isEmpty())
        return;
    painter.save();
    painter.setClipRect(where.area.adjusted(0, -4, 6, 4));
    painter.setBrush(Qt::NoBrush);
    painter.setPen(
        QPen(colour, kLineWidth, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPolyline(line);
    // The newest value, with a ring of the ground around it so that it can be
    // seen on top of another line.
    painter.setPen(QPen(Theme::instance().colour(colour_role::panel), 2.0));
    painter.setBrush(colour);
    painter.drawEllipse(last, 4.0, 4.0);
    painter.restore();
}

std::optional<double> PlotChart::marker_time(const frame& where) const
{
    if (!marker_ || data_ == nullptr)
        return std::nullopt;
    const double wanted = where.to - *marker_;
    std::optional<double> best;
    for (const plot_series& each : data_->series())
    {
        if (!each.shown)
            continue;
        const plot_point* point = nearest_point(each.points, wanted);
        if (point == nullptr || point->seconds < where.from)
            continue;
        if (!best ||
            std::abs(point->seconds - wanted) < std::abs(*best - wanted))
            best = point->seconds;
    }
    return best;
}

QString PlotChart::readout() const
{
    const frame where = layout_frame();
    const auto time = marker_time(where);
    if (!time)
        return {};
    QStringList lines{seconds_text(*time - where.to)};
    for (const plot_series& each : data_->series())
    {
        if (!each.shown)
            continue;
        if (const plot_point* point = nearest_point(each.points, *time))
        {
            lines << tr("%1: %2").arg(plot_series_name(each),
                                      plot_number(point->value));
        }
    }
    return lines.join(QLatin1Char('\n'));
}

void PlotChart::draw_marker(QPainter& painter, const frame& where) const
{
    const auto time = marker_time(where);
    if (!time)
        return;
    const Theme& theme = Theme::instance();
    const qreal x = where.area.left() + (*time - where.from) /
                                            (where.to - where.from) *
                                            where.area.width();
    painter.setPen(QPen(theme.colour(colour_role::control), 1.0));
    painter.drawLine(QPointF(x, where.area.top()),
                     QPointF(x, where.area.bottom()));

    struct row
    {
        std::size_t series = 0;
        QString value;
        QString name;
    };
    std::vector<row> rows;
    QFont strong = painter.font();
    strong.setWeight(QFont::DemiBold);
    const QFontMetricsF metrics(painter.font());
    const QFontMetricsF heavy(strong);
    qreal value_width = 0.0;
    qreal name_width = 0.0;
    for (std::size_t index = 0; index < data_->series().size(); ++index)
    {
        const plot_series& each = data_->series()[index];
        const plot_point* point =
            each.shown ? nearest_point(each.points, *time) : nullptr;
        if (point == nullptr)
            continue;
        const QPointF at = place(where.area, where.from, where.to, where.low,
                                 where.high, *point);
        if (where.area.adjusted(-1, -1, 1, 1).contains(at))
        {
            painter.setPen(QPen(theme.colour(colour_role::panel), 2.0));
            painter.setBrush(theme.colour(plot_colour(index)));
            painter.drawEllipse(at, 4.5, 4.5);
        }
        rows.push_back(
            {index, plot_number(point->value),
             metrics.elidedText(plot_series_name(each), Qt::ElideRight, 160)});
        value_width =
            std::max(value_width, heavy.horizontalAdvance(rows.back().value));
        name_width =
            std::max(name_width, metrics.horizontalAdvance(rows.back().name));
    }

    const qreal pad = theme.space(1);
    const qreal row_height = heavy.height() + 2.0;
    const QString heading = seconds_text(*time - where.to);
    const qreal width =
        std::max(kKeyWidth + value_width + name_width + 2.0 * pad,
                 metrics.horizontalAdvance(heading)) +
        2.0 * pad;
    const qreal height =
        row_height * static_cast<qreal>(rows.size() + 1) + 2.0 * pad;
    // Beside the marker, on the side with room for it.
    qreal left = x + pad;
    if (left + width > this->width() - 2.0)
        left = x - pad - width;
    left = std::clamp(left, 2.0, std::max(2.0, this->width() - width - 2.0));
    const QRectF box(left, 2.0, width, height);
    painter.setPen(QPen(theme.colour(colour_role::line2), 1.0));
    painter.setBrush(theme.colour(colour_role::panel));
    const int radius = theme.radius(QStringLiteral("control"));
    painter.drawRoundedRect(box, radius, radius);
    qreal y = box.top() + pad;
    painter.setPen(theme.colour(colour_role::ink3));
    painter.drawText(QRectF(box.left() + pad, y, width, row_height),
                     Qt::AlignLeft | Qt::AlignVCenter, heading);
    const QFont plain = painter.font();
    for (const row& each : rows)
    {
        y += row_height;
        qreal at = box.left() + pad;
        painter.setPen(QPen(theme.colour(plot_colour(each.series)), 3.0,
                            Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(QPointF(at + 2, y + row_height / 2),
                         QPointF(at + kKeyWidth - 2, y + row_height / 2));
        at += kKeyWidth + pad / 2;
        painter.setFont(strong);
        painter.setPen(theme.colour(colour_role::ink));
        painter.drawText(QRectF(at, y, value_width + 1, row_height),
                         Qt::AlignRight | Qt::AlignVCenter, each.value);
        at += value_width + pad;
        painter.setFont(plain);
        painter.setPen(theme.colour(colour_role::ink2));
        painter.drawText(QRectF(at, y, name_width + 1, row_height),
                         Qt::AlignLeft | Qt::AlignVCenter, each.name);
    }
}

void PlotChart::set_marker(std::optional<double> age)
{
    if (age == marker_)
        return;
    marker_ = age;
    update();
}

void PlotChart::mouseMoveEvent(QMouseEvent* event)
{
    const frame where = layout_frame();
    const qreal x = std::clamp(event->position().x(), where.area.left(),
                               where.area.right());
    set_marker((where.area.right() - x) / where.area.width() * range_);
}

void PlotChart::leaveEvent(QEvent* event)
{
    QWidget::leaveEvent(event);
    set_marker(std::nullopt);
}

void PlotChart::move_marker(int step)
{
    const frame where = layout_frame();
    if (data_ == nullptr || data_->empty())
        return;
    const double now = marker_time(where).value_or(where.to);
    // The next time a shown line has a point, one pixel away or more: with
    // many points to a pixel the marker would seem to stand still.
    const double least = range_ / where.area.width();
    const double wanted = marker_ ? now + step * least : now;
    std::optional<double> best;
    for (const plot_series& each : data_->series())
    {
        if (!each.shown || each.points.empty())
            continue;
        auto after = std::lower_bound(each.points.begin(), each.points.end(),
                                      wanted, [](const plot_point& p, double at)
                                      { return p.seconds < at; });
        if (step < 0 || after == each.points.end())
        {
            if (after == each.points.end() || after->seconds > wanted)
            {
                if (after == each.points.begin())
                    continue;
                --after;
            }
        }
        const double at = after->seconds;
        if (!best || (step < 0 ? at > *best : at < *best))
            best = at;
    }
    if (!best || *best < where.from)
        return;
    set_marker(where.to - *best);
    announce_marker();
}

void PlotChart::announce_marker()
{
    // A screen reader reads the values where the marker stands.
    const QString text = readout();
    if (text.isEmpty())
        return;
    QAccessibleAnnouncementEvent event(this, text);
    QAccessible::updateAccessibility(&event);
}

void PlotChart::keyPressEvent(QKeyEvent* event)
{
    switch (event->key())
    {
    case Qt::Key_Left:
        move_marker(-1);
        return;
    case Qt::Key_Right:
        move_marker(1);
        return;
    case Qt::Key_Escape:
        if (marker_)
        {
            set_marker(std::nullopt);
            return;
        }
        break;
    default:
        break;
    }
    QWidget::keyPressEvent(event);
}

void PlotChart::focusInEvent(QFocusEvent* event)
{
    QWidget::focusInEvent(event);
    update();
}

void PlotChart::focusOutEvent(QFocusEvent* event)
{
    QWidget::focusOutEvent(event);
    marker_.reset();
    update();
}

} // namespace vss::gui
