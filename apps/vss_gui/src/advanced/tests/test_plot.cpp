//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Plot tab: reading numbers from text, what is kept, and the pane.
//

#include "test_framework.hpp"

#include "advanced/plot_chart.hpp"
#include "advanced/plot_data.hpp"
#include "advanced/plot_panel.hpp"
#include "backend/fake_studio_backend.hpp"
#include "widgets/surfaces.hpp"

#include <QApplication>
#include <QComboBox>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>

#include <chrono>
#include <cmath>

namespace
{

using namespace vss::gui;

/// The numbers of a line as "name=value" or "#place=value", for comparing.
QString read(const char* line)
{
    QStringList parts;
    for (const plot_value& each : parse_plot_line(QByteArrayView(line)))
    {
        parts << (each.name.isEmpty() ? QStringLiteral("#%1").arg(each.position)
                                      : each.name) +
                     QLatin1Char('=') + QString::number(each.value);
    }
    return parts.join(QLatin1Char(' '));
}

gui_event traffic(vss::endpoint_id port, const char* text, int milliseconds = 0,
                  vss::data_direction direction = vss::data_direction::rx)
{
    gui_event event;
    event.kind = vss::event_kind::data;
    event.endpoint = port;
    event.direction = direction;
    event.data = event_payload(QByteArray(text));
    event.when =
        vss::time_point{} + std::chrono::milliseconds(1000 + milliseconds);
    return event;
}

vss::endpoint_id add_port(FakeStudioBackend& backend, const char* name)
{
    const auto made = backend.create_virtual_port(
        QString::fromLatin1(name), vss::virtual_port_kind::loopback, true);
    REQUIRE(made.has_value());
    return *made;
}

/// Waits for the panel's own refresh.
void settle()
{
    const auto until =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(150);
    while (std::chrono::steady_clock::now() < until)
        QApplication::processEvents(QEventLoop::AllEvents, 10);
}

} // namespace

TEST_CASE("plot: numbers are read from the usual lines")
{
    REQUIRE_EQ(read("21.5"), QStringLiteral("#0=21.5"));
    REQUIRE_EQ(read("1,2.5;-3\t+4e2"),
               QStringLiteral("#0=1 #1=2.5 #2=-3 #3=400"));
    REQUIRE_EQ(read("1 2 3"), QStringLiteral("#0=1 #1=2 #2=3"));
    REQUIRE_EQ(read("temp:21.5,hum:40"), QStringLiteral("temp=21.5 hum=40"));
    REQUIRE_EQ(read("temp=21.5 hum=40"), QStringLiteral("temp=21.5 hum=40"));
    REQUIRE_EQ(read("temp: 21.5 C hum: 40 %"),
               QStringLiteral("temp=21.5 hum=40"));
    REQUIRE_EQ(read("Room temp: 21.5 C, Supply = 3.3V"),
               QStringLiteral("Room temp=21.5 Supply=3.3"));
    REQUIRE_EQ(read("temp:21.5,status:ok"), QStringLiteral("temp=21.5"));
    REQUIRE_EQ(read("40 %"), QStringLiteral("#0=40"));
}

TEST_CASE("plot: a line that is not numbers is left alone")
{
    for (const char* line :
         {"", "   ", "Ready.", "Boot v1.2.3", "error 5", "5 errors, 2 warnings",
          "12:30:45", "12:30", "$GPGGA,123519,4807.038,N", "nan", "inf,inf",
          "x:nan", "0xFF", "addr:0x1F", "id:12-34", "1e99", ":5", "=", ",,,"})
        REQUIRE_EQ(read(line), QString());
}

TEST_CASE("plot: a name from a device is shown as plain printable text")
{
    REQUIRE_EQ(read("te\x1b\x07mp:1"), QStringLiteral("temp=1"));
    // A right-to-left override would turn the label around.
    const QByteArray turned = "ab" + QString(QChar(0x202E)).toUtf8() + "cd:1";
    REQUIRE_EQ(read(turned.constData()), QStringLiteral("abcd=1"));
    const QByteArray longest = QByteArray(200, 'n') + ":1";
    const auto values = parse_plot_line(longest);
    REQUIRE_EQ(values.size(), std::size_t{1});
    REQUIRE(values.front().name.size() <= 48);
}

TEST_CASE("plot: lines are put together from any chunks")
{
    plot_line_reader reader;
    REQUIRE(reader.feed("2").empty());
    REQUIRE(reader.feed("1.").empty());
    const auto lines = reader.feed("5\r\n7\n8");
    REQUIRE_EQ(lines.size(), std::size_t{2});
    REQUIRE_EQ(lines[0][0].value, 21.5);
    REQUIRE_EQ(lines[1][0].value, 7.0);

    // After a gap, the rest of a line is not joined to its start.
    reader.skip();
    REQUIRE_EQ(reader.feed("9\n4\n").size(), std::size_t{1});

    plot_line_reader late(true);
    REQUIRE(late.feed(".5\n").empty());
    REQUIRE_EQ(late.feed("6\n").size(), std::size_t{1});
}

TEST_CASE("plot: a line with no end does not grow for ever")
{
    plot_line_reader reader;
    const QByteArray block(3000, '1');
    for (int each = 0; each < 100; ++each)
        REQUIRE(reader.feed(block).empty());
    REQUIRE(reader.feed("\n").empty());
    REQUIRE_EQ(reader.feed("5\n").size(), std::size_t{1});
}

TEST_CASE("plot: what is kept has a limit, and the extremes stay")
{
    plot_data data;
    const vss::time_point start{};
    for (int each = 0; each < 60000; ++each)
    {
        data.add(vss::data_direction::rx,
                 start + std::chrono::milliseconds(each),
                 {{QStringLiteral("a"), 0, each == 5 ? 99.0 : 1.0}});
    }
    const plot_series& series = data.series().front();
    REQUIRE(series.points.size() >= plot_data::kMaxPoints);
    REQUIRE(series.points.size() <=
            plot_data::kMaxPoints + plot_data::kMaxPoints / 4);
    REQUIRE_EQ(series.highest, 99.0);
    REQUIRE_EQ(series.points.back().seconds, 59.999);

    data.clear();
    std::vector<plot_value> many;
    many.reserve(12);
    for (int each = 0; each < 12; ++each)
        many.push_back({{}, each, 1.0});
    data.add(vss::data_direction::rx, start, many);
    REQUIRE_EQ(data.series().size(), plot_data::kMaxSeries);
    REQUIRE(data.overflowed());
}

TEST_CASE("plot: the same name in each direction is two lines")
{
    plot_data data;
    const std::vector<plot_value> value{{QStringLiteral("a"), 0, 1.0}};
    data.add(vss::data_direction::rx, {}, value);
    data.add(vss::data_direction::tx, {}, value);
    REQUIRE_EQ(data.series().size(), std::size_t{2});
}

TEST_CASE("plot: the axis has round steps")
{
    const plot_ticks ticks = nice_ticks(0.3, 9.7, 5);
    REQUIRE_EQ(ticks.step, 2.0);
    REQUIRE_EQ(ticks.values.size(), std::size_t{4});
    REQUIRE_EQ(ticks.values.front(), 2.0);
    REQUIRE(nice_ticks(1.0, 1.0, 5).values.empty());
    for (const double span : {1e-9, 0.037, 12.0, 4096.0, 1e30})
    {
        const auto each = nice_ticks(-span, span, 6);
        REQUIRE(each.values.size() >= 3);
        REQUIRE(each.values.size() <= 14);
    }
}

TEST_CASE("plot pane: draws the first port that sends numbers")
{
    FakeStudioBackend backend;
    const auto talk = add_port(backend, "talk");
    const auto sensor = add_port(backend, "sensor");
    PlotPanel panel(backend);
    panel.resize(900, 260);
    panel.show();
    QApplication::processEvents();
    REQUIRE(panel.empty_label()->isVisible());
    REQUIRE(!panel.pause_button()->isEnabled());

    panel.append({traffic(talk, "hello\n"), traffic(sensor, "temp:20\n", 0),
                  traffic(talk, "5\n"), traffic(sensor, "temp:22\n", 500)});
    settle();
    REQUIRE_EQ(panel.drawn_port(), sensor);
    REQUIRE(!panel.empty_label()->isVisible());
    REQUIRE_EQ(panel.table()->rowCount(), 1);
    REQUIRE_EQ(panel.table()->item(0, 0)->text(), QStringLiteral("temp"));
    REQUIRE_EQ(panel.table()->item(0, 4)->text(), QStringLiteral("RX"));
    REQUIRE_EQ(panel.table()->item(0, 1)->text(), QStringLiteral("22"));
    REQUIRE_EQ(panel.table()->item(0, 2)->text(), QStringLiteral("20"));
    REQUIRE(panel.port_combo()->itemText(0).contains(QStringLiteral("sensor")));

    // Another port is a new chart.
    REQUIRE(panel.choose_port(talk));
    REQUIRE(panel.numbers().empty());
    panel.append({traffic(talk, "6\n"), traffic(sensor, "temp:9\n")});
    settle();
    REQUIRE_EQ(panel.drawn_port(), talk);
    REQUIRE_EQ(panel.table()->item(0, 0)->text(), QStringLiteral("Value 1"));
}

TEST_CASE("plot pane: Pause holds the chart and records on")
{
    FakeStudioBackend backend;
    const auto port = add_port(backend, "sensor");
    PlotPanel panel(backend);
    panel.resize(900, 260);
    panel.show();
    panel.append({traffic(port, "1\n")});
    settle();
    panel.pause_button()->click();
    REQUIRE(panel.paused());
    panel.append({traffic(port, "2\n", 100)});
    settle();
    REQUIRE_EQ(panel.table()->item(0, 1)->text(), QStringLiteral("1"));
    REQUIRE_EQ(panel.numbers().series().front().points.size(), std::size_t{2});
    panel.pause_button()->click();
    REQUIRE_EQ(panel.table()->item(0, 1)->text(), QStringLiteral("2"));
    panel.clear_button()->click();
    REQUIRE(panel.numbers().empty());
    REQUIRE(panel.empty_label()->isVisible());
}

TEST_CASE("plot pane: a hidden line is off the chart and keeps its colour")
{
    FakeStudioBackend backend;
    const auto port = add_port(backend, "sensor");
    PlotPanel panel(backend);
    panel.resize(900, 260);
    panel.show();
    panel.append(
        {traffic(port, "a:1,b:1000\n"), traffic(port, "a:2,b:1001\n", 200)});
    settle();
    REQUIRE_EQ(panel.table()->rowCount(), 2);
    panel.table()->item(0, 0)->setCheckState(Qt::Unchecked);
    REQUIRE(!panel.numbers().series()[0].shown);
    REQUIRE(panel.numbers().series()[1].shown);
    const auto span = panel.numbers().span(0.0, 10.0);
    REQUIRE(span.has_value());
    REQUIRE_EQ(span->first, 1000.0);
}

TEST_CASE("plot pane: the keyboard reads values at a time")
{
    FakeStudioBackend backend;
    const auto port = add_port(backend, "sensor");
    PlotPanel panel(backend);
    panel.resize(900, 260);
    panel.show();
    event_batch batch;
    for (int each = 0; each <= 10; ++each)
    {
        batch.push_back(traffic(
            port, ("v:" + std::to_string(each) + "\n").c_str(), each * 1000));
    }
    panel.append(batch);
    settle();
    const auto press = [&panel](int key)
    {
        QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier);
        QApplication::sendEvent(panel.chart(), &event);
    };
    REQUIRE(panel.chart()->readout().isEmpty());
    press(Qt::Key_Left);
    REQUIRE(panel.chart()->readout().endsWith(QStringLiteral("v: 10")));
    press(Qt::Key_Left);
    press(Qt::Key_Left);
    REQUIRE(panel.chart()->readout().endsWith(QStringLiteral("v: 8")));
    press(Qt::Key_Right);
    REQUIRE(panel.chart()->readout().endsWith(QStringLiteral("v: 9")));
    press(Qt::Key_Escape);
    REQUIRE(panel.chart()->readout().isEmpty());
}

TEST_CASE("plot pane: after a closed spell no number is made of two halves")
{
    FakeStudioBackend backend;
    const auto port = add_port(backend, "sensor");
    PlotPanel panel(backend);
    panel.append({traffic(port, "1\n2")});
    panel.skip_traffic({traffic(port, "0\n30")});
    panel.append({traffic(port, "4\n5\n")});
    const auto& points = panel.numbers().series().front().points;
    REQUIRE_EQ(points.size(), std::size_t{2});
    REQUIRE_EQ(points[1].value, 5.0);
}

TEST_CASE("plot pane: a flood in one batch is cut short")
{
    FakeStudioBackend backend;
    const auto port = add_port(backend, "sensor");
    PlotPanel panel(backend);
    QByteArray flood;
    while (flood.size() < PlotPanel::kMaxBatchBytes)
        flood += "12345\n";
    gui_event event = traffic(port, "");
    event.data = event_payload(flood);
    panel.append({traffic(port, "1\n"), event, traffic(port, "9\n2\n")});
    REQUIRE_EQ(panel.numbers().series().front().points.size(), std::size_t{2});
    REQUIRE_EQ(panel.numbers().series().front().latest, 2.0);
}

TEST_CASE("plot pane: the controls stay whole when the pane is narrow")
{
    FakeStudioBackend backend;
    Pane pane(QStringLiteral("Plot"));
    auto* panel = new PlotPanel(backend, &pane);
    pane.set_body(panel);
    panel->attach_header(pane.header());
    for (const int width : {1000, 420, 300, 1000})
    {
        pane.resize(width, 260);
        pane.show();
        settle();
        for (QWidget* control : std::initializer_list<QWidget*>{
                 panel->port_combo(), panel->range_combo(),
                 panel->pause_button(), panel->clear_button()})
        {
            REQUIRE(control->isVisible());
            const QRect at(control->mapTo(&pane, QPoint(0, 0)),
                           control->size());
            REQUIRE(pane.rect().contains(at));
            REQUIRE(control->height() >= 24);
        }
    }
}

TEST_CASE("plot pane: pictures for review")
{
    const QString folder = qEnvironmentVariable("VSS_PLOT_SHOTS");
    if (folder.isEmpty())
        return;
    for (const bool dark : {false, true})
    {
        Theme::instance().set_mode(dark ? theme_mode::dark : theme_mode::light);
        FakeStudioBackend backend;
        const auto port = add_port(backend, "sensor");
        Pane pane(QStringLiteral("Plot"));
        auto* panel = new PlotPanel(backend, &pane);
        pane.set_body(panel);
        panel->attach_header(pane.header());
        pane.resize(1000, 300);
        pane.show();
        event_batch batch;
        for (int each = 0; each < 400; ++each)
        {
            const double t = each * 0.07;
            const QByteArray line =
                "temp:" + QByteArray::number(21 + 3 * std::sin(t)) +
                ",humidity:" + QByteArray::number(18 + 2 * std::cos(t / 2)) +
                ",target:20\n";
            batch.push_back(traffic(port, line.constData(), each * 70));
        }
        panel->append(batch);
        settle();
        const QString base = folder + (dark ? "/dark" : "/light");
        pane.grab().save(base + QStringLiteral(".png"));
        for (int each = 0; each < 60; ++each)
        {
            QKeyEvent event(QEvent::KeyPress, Qt::Key_Left, Qt::NoModifier);
            QApplication::sendEvent(panel->chart(), &event);
        }
        pane.resize(560, 300);
        settle();
        pane.grab().save(base + QStringLiteral("-marker.png"));
    }
    Theme::instance().set_mode(theme_mode::light);
}
