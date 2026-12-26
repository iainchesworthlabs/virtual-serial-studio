//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The traffic of one port over the last minute: a line for each direction, the
// rate now and when the last byte went through.
//

#pragma once

#include "backend/view_types.hpp"

#include <QHash>
#include <QWidget>

#include <chrono>
#include <deque>

class QLabel;

namespace vss::gui
{

/// What went through a port in one second.
struct traffic_sample
{
    double received = 0.0;
    double sent = 0.0;

    friend bool operator==(const traffic_sample&,
                           const traffic_sample&) = default;
};

/// The rates of every port, once a second for the last minute. All ports are
/// followed, so that a port has its minute when it is selected.
class TrafficHistory final
{
public:
    /// How many samples a port keeps.
    static constexpr std::size_t kKept = 60;

    /// Takes the counters of all ports, `seconds` after the last time.
    void sample(const std::vector<port_view>& ports, double seconds);
    /// Forgets the samples and the counters, after a time without samples.
    void clear();
    /// Oldest first. Empty for a port that is new.
    std::deque<traffic_sample> of(vss::endpoint_id port) const;

private:
    struct counted
    {
        std::uint64_t received = 0;
        std::uint64_t sent = 0;
        std::deque<traffic_sample> samples;
    };
    QHash<vss::endpoint_id, counted> ports_;
};

/// Draws the samples of one port.
class TrafficGraph final : public QWidget
{
public:
    explicit TrafficGraph(QWidget* parent = nullptr);
    void set_samples(std::deque<traffic_sample> samples);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    std::deque<traffic_sample> samples_;
};

class TrafficStrip final : public QWidget
{
    Q_OBJECT

public:
    explicit TrafficStrip(QWidget* parent = nullptr);

    /// `last` is when the last byte went through the port and `now` the time
    /// on the same clock.
    void show_traffic(const std::deque<traffic_sample>& samples,
                      vss::time_point last, vss::time_point now);

private:
    TrafficGraph* graph_ = nullptr;
    QLabel* received_name_ = nullptr;
    QLabel* received_ = nullptr;
    QLabel* sent_name_ = nullptr;
    QLabel* sent_ = nullptr;
    QLabel* last_ = nullptr;
};

} // namespace vss::gui
