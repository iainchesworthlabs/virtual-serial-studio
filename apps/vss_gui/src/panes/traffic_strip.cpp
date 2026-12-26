//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "panes/traffic_strip.hpp"

#include "language/bidi.hpp"
#include "panes/format.hpp"
#include "theme/theme.hpp"
#include "widgets/common.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QVBoxLayout>

#include <algorithm>

namespace vss::gui
{
namespace
{

double rate_of(std::uint64_t now, std::uint64_t before, double seconds)
{
    // A counter that fell belongs to a port that was made again: no traffic.
    if (now < before || seconds <= 0.0)
        return 0.0;
    return static_cast<double>(now - before) / seconds;
}

/// The label of a rate, in the colour of its line in the graph.
void colour_label(QLabel* label, colour_role role)
{
    QPalette palette = label->palette();
    palette.setColor(QPalette::WindowText, Theme::instance().colour(role));
    label->setPalette(palette);
}

} // namespace

void TrafficHistory::sample(const std::vector<port_view>& ports, double seconds)
{
    QHash<vss::endpoint_id, counted> next;
    for (const port_view& port : ports)
    {
        const auto before = ports_.find(port.id);
        counted now;
        if (before != ports_.end())
        {
            now.samples = std::move(before->samples);
            now.samples.push_back(
                {rate_of(port.stats.bytes_rx, before->received, seconds),
                 rate_of(port.stats.bytes_tx, before->sent, seconds)});
            if (now.samples.size() > kKept)
                now.samples.pop_front();
        }
        now.received = port.stats.bytes_rx;
        now.sent = port.stats.bytes_tx;
        next.insert(port.id, std::move(now));
    }
    ports_ = std::move(next);
}

void TrafficHistory::clear()
{
    ports_.clear();
}

std::deque<traffic_sample> TrafficHistory::of(vss::endpoint_id port) const
{
    const auto found = ports_.constFind(port);
    return found == ports_.constEnd() ? std::deque<traffic_sample>{}
                                      : found->samples;
}

TrafficGraph::TrafficGraph(QWidget* parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("inspectorTrafficGraph"));
    setAccessibleName(tr("Traffic over the last minute"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    // Time runs from left to right in every language.
    keep_left_to_right(this);
    repaint_on_theme_change(this);
}

void TrafficGraph::set_samples(std::deque<traffic_sample> samples)
{
    if (samples == samples_)
        return;
    samples_ = std::move(samples);
    update();
}

QSize TrafficGraph::sizeHint() const
{
    return QSize(240, 40);
}

QSize TrafficGraph::minimumSizeHint() const
{
    return QSize(80, 40);
}

void TrafficGraph::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);
    const Theme& theme = Theme::instance();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const qreal floor = height() - 2.5;
    if (samples_.size() < 2)
        return;

    double top = 1.0;
    for (const traffic_sample& each : samples_)
        top = std::max({top, each.received, each.sent});
    const qreal step = static_cast<qreal>(width()) /
                       static_cast<qreal>(TrafficHistory::kKept - 1);
    // The newest sample is at the right edge, so that a port with a short
    // history fills the graph from there.
    const qreal start =
        width() - step * static_cast<qreal>(samples_.size() - 1);
    const auto draw = [&](double traffic_sample::*rate, colour_role role,
                          Qt::PenStyle style)
    {
        QPolygonF line;
        qreal x = start;
        for (const traffic_sample& each : samples_)
        {
            line << QPointF(x, floor - (floor - 2.0) * (each.*rate / top));
            x += step;
        }
        painter.setPen(QPen(theme.colour(role), 1.5, style, Qt::FlatCap));
        painter.drawPolyline(line);
    };
    // Out is dashed and drawn over In, so a port that sends as much as it
    // receives shows both lines and not only the one on top.
    draw(&traffic_sample::received, colour_role::plot1, Qt::SolidLine);
    draw(&traffic_sample::sent, colour_role::plot2, Qt::DashLine);
}

TrafficStrip::TrafficStrip(QWidget* parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("inspectorTraffic"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);
    graph_ = new TrafficGraph(this);
    layout->addWidget(graph_);

    auto* row = new QHBoxLayout();
    row->setSpacing(12);
    const auto make = [this](const char* name)
    {
        auto* label = new QLabel(this);
        label->setObjectName(QString::fromLatin1(name));
        label->setFont(Theme::instance().font(text_style::caption));
        return label;
    };
    const auto make_name = [&make](const char* name, const QString& text)
    {
        QLabel* label = make(name);
        label->setFont(semibold(label->font()));
        label->setText(text);
        return label;
    };
    received_name_ = make_name("inspectorReceivedName", tr("In"));
    received_ = make("inspectorRateReceived");
    sent_name_ = make_name("inspectorSentName", tr("Out"));
    sent_ = make("inspectorRateSent");
    keep_left_to_right(received_);
    keep_left_to_right(sent_);
    last_ = make("inspectorLastByte");
    last_->setProperty("muted", true);
    row->setSpacing(4);
    row->addWidget(received_name_);
    row->addWidget(received_);
    row->addStretch(1);
    row->addWidget(sent_name_);
    row->addWidget(sent_);
    row->addStretch(1);
    row->addWidget(last_);
    layout->addLayout(row);

    const auto recolour = [this]
    {
        colour_label(received_name_, colour_role::accentText);
        colour_label(sent_name_, colour_role::amber);
    };
    recolour();
    connect(&Theme::instance(), &Theme::theme_changed, this, recolour);
}

void TrafficStrip::show_traffic(const std::deque<traffic_sample>& samples,
                                vss::time_point last, vss::time_point now)
{
    const traffic_sample newest =
        samples.empty() ? traffic_sample{} : samples.back();
    received_->setText(format_rate(newest.received));
    sent_->setText(format_rate(newest.sent));
    graph_->setAccessibleDescription(
        tr("In %1, out %2").arg(received_->text(), sent_->text()));
    graph_->set_samples(samples);

    if (last == vss::time_point{})
    {
        last_->setText(tr("No bytes yet"));
        return;
    }
    const auto ago =
        std::chrono::duration_cast<std::chrono::seconds>(now - last).count();
    if (ago < 2)
        last_->setText(tr("Last byte now"));
    else if (ago < 120)
        last_->setText(
            tr("Last byte %n second(s) ago", nullptr, static_cast<int>(ago)));
    else if (ago < 7200)
        last_->setText(tr("Last byte %n minute(s) ago", nullptr,
                          static_cast<int>(ago / 60)));
    else
        last_->setText(tr("Last byte %n hour(s) ago", nullptr,
                          static_cast<int>(ago / 3600)));
}

} // namespace vss::gui
