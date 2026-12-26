//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "test_framework.hpp"

#include "backend/connection_text.hpp"
#include "backend/fake_studio_backend.hpp"
#include "panes/fixture_behaviour.hpp"
#include "panes/fixture_panel.hpp"
#include "panes/inspector_panel.hpp"
#include "panes/monitor_cell_delegate.hpp"
#include "panes/monitor_model.hpp"
#include "panes/monitor_panel.hpp"
#include "panes/port_delegate.hpp"
#include "panes/port_model.hpp"
#include "panes/ports_panel.hpp"
#include "panes/selection_service.hpp"
#include "panes/send_panel.hpp"
#include "panes/send_payload.hpp"
#include "theme/theme.hpp"
#include "widgets/chips.hpp"
#include "widgets/notes.hpp"
#include "widgets/port_menu.hpp"
#include "widgets/surfaces.hpp"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFontDatabase>
#include <QFontInfo>
#include <QGuiApplication>
#include <QHeaderView>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QTableView>
#include <QTemporaryDir>
#include <QToolButton>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <thread>

namespace
{

vss::gui::gui_event data_event(vss::endpoint_id id, const QString& name,
                               vss::data_direction direction,
                               const QByteArray& data)
{
    vss::gui::gui_event event;
    event.kind = vss::event_kind::data;
    event.endpoint = id;
    event.name = name;
    event.direction = direction;
    event.data = vss::gui::event_payload(data);
    return event;
}

vss::gui::port_view make_port(vss::endpoint_id id, const QString& name,
                              const QString& path, vss::endpoint_kind kind,
                              bool open = true)
{
    vss::gui::port_view port;
    port.id = id;
    port.name = name;
    port.path = path;
    port.kind = kind;
    port.state = open ? vss::endpoint_state::open : vss::endpoint_state::closed;
    port.open = open;
    return port;
}

} // namespace

TEST_CASE("ports: state words, role text and filtering")
{
    vss::gui::PortModel model;
    auto terminal =
        make_port(1, QStringLiteral("terminal"), QStringLiteral("COM7"),
                  vss::endpoint_kind::virtual_port);
    terminal.peer = vss::gui::peer_state::not_open;
    terminal.stats.bytes_rx = 12;
    terminal.stats.bytes_tx = 2048;
    auto device = make_port(2, QStringLiteral("device"), QStringLiteral("COM3"),
                            vss::endpoint_kind::physical);
    device.serial.baud_rate = 115200;
    auto logger = make_port(3, QStringLiteral("logger"),
                            QStringLiteral("loopback:logger"),
                            vss::endpoint_kind::virtual_port);
    logger.studio_only = true;

    vss::gui::link_view link;
    link.id = 1;
    link.sources = {2};
    link.targets = {1};
    model.set_snapshot({terminal, device, logger}, {link});

    REQUIRE_EQ(model.rowCount(), 3);
    REQUIRE_EQ(vss::gui::PortModel::state_text(terminal),
               QStringLiteral("Waiting for program"));
    REQUIRE_EQ(vss::gui::PortModel::state_text(device), QStringLiteral("Open"));
    REQUIRE_EQ(vss::gui::PortModel::state_text(logger),
               QStringLiteral("Studio only"));
    REQUIRE(vss::gui::PortModel::role_text(terminal, {terminal, device, logger},
                                           {link})
                .contains(QStringLiteral("linked to device")));
    REQUIRE(vss::gui::PortModel::role_text(device, {terminal, device, logger},
                                           {link})
                .contains(QStringLiteral("shared with 1 programs")));
    REQUIRE(vss::gui::PortModel::serial_text(device).contains(
        QStringLiteral("115200")));

    const QModelIndex row = model.index(0, 0);
    REQUIRE(row.data(vss::gui::PortModel::port_id_role).toULongLong() == 1);
    REQUIRE(row.data(Qt::AccessibleTextRole)
                .toString()
                .contains(QStringLiteral("COM7")));
    REQUIRE(row.data(vss::gui::PortModel::bytes_tx_role)
                .toString()
                .contains(QStringLiteral("kB")));

    model.set_filter(QStringLiteral("COM3"));
    REQUIRE_EQ(model.rowCount(), 1);
    REQUIRE_EQ(model.port_id(0), vss::endpoint_id{2});
    REQUIRE_EQ(model.row_for_id(2), 0);
    model.set_filter(QStringLiteral("nope"));
    REQUIRE_EQ(model.rowCount(), 0);
}

TEST_CASE("ports: the other side's format, clients and a speed mismatch")
{
    using vss::gui::PortModel;

    // Nothing known: nothing said.
    auto plain = make_port(1, QStringLiteral("plain"), QStringLiteral("COM7"),
                           vss::endpoint_kind::virtual_port);
    REQUIRE_EQ(PortModel::status_text(plain), QString());
    REQUIRE(!PortModel::has_format_warning(plain));

    // A program set its speed on a port Studio made.
    auto program =
        make_port(2, QStringLiteral("program"), QStringLiteral("COM8"),
                  vss::endpoint_kind::virtual_port);
    program.peer_format = vss::line_format{19200, 7, vss::parity_mode::even,
                                           vss::stop_bits_mode::two};
    REQUIRE_EQ(PortModel::status_text(program),
               QStringLiteral("Program set 19200 7E2"));
    REQUIRE(!PortModel::has_format_warning(program));

    // A real device already shows its own settings, so the format is not
    // repeated for it.
    auto device = make_port(3, QStringLiteral("device"), QStringLiteral("COM3"),
                            vss::endpoint_kind::physical);
    device.peer_format = vss::line_format{9600, 8, vss::parity_mode::none,
                                          vss::stop_bits_mode::one};
    REQUIRE_EQ(PortModel::status_text(device), QString());

    // A listener with nobody connected still says so; one with clients counts
    // them.
    auto listener = make_port(4, QStringLiteral("listener"),
                              QStringLiteral("tcp-listen://127.0.0.1:2000"),
                              vss::endpoint_kind::tcp);
    listener.clients = 0;
    REQUIRE_EQ(PortModel::status_text(listener),
               QStringLiteral("No remote connected"));
    listener.clients = 3;
    REQUIRE_EQ(PortModel::status_text(listener),
               QStringLiteral("Clients connected: 3"));

    // A network client says where it connects and how that stands, and its
    // state is the connection's, not the engine's.
    auto client = make_port(5, QStringLiteral("client"), QString(),
                            vss::endpoint_kind::tcp);
    vss::gui::connection_view connection;
    connection.target = QStringLiteral("tcp://10.0.0.9:4001");
    client.connection = connection;
    REQUIRE_EQ(PortModel::state_text(client), QStringLiteral("Connecting"));
    REQUIRE_EQ(PortModel::status_text(client),
               QStringLiteral("Connecting to tcp://10.0.0.9:4001"));
    client.connection->phase = vss::gui::connect_phase::connected;
    REQUIRE_EQ(PortModel::state_text(client), QStringLiteral("Connected"));
    REQUIRE(PortModel::state_kind(client) ==
            vss::gui::port_state_kind::connected);
    client.connection->phase = vss::gui::connect_phase::failed;
    client.connection->reason = QStringLiteral("Connection refused");
    REQUIRE_EQ(PortModel::state_text(client), QStringLiteral("Failed"));
    REQUIRE(PortModel::state_kind(client) ==
            vss::gui::port_state_kind::failed);
    REQUIRE_EQ(PortModel::status_text(client),
               QStringLiteral("Could not connect to tcp://10.0.0.9:4001: "
                              "Connection refused"));
    client.connection->phase = vss::gui::connect_phase::retrying;
    REQUIRE_EQ(PortModel::state_text(client), QStringLiteral("Retrying"));
    REQUIRE_EQ(PortModel::status_text(client),
               QStringLiteral("Could not connect to tcp://10.0.0.9:4001: "
                              "Connection refused. Trying again"));
    client.connection->reason.clear();
    REQUIRE_EQ(PortModel::status_text(client),
               QStringLiteral("Trying to connect to tcp://10.0.0.9:4001"));

    // A mismatch is a warning that names the others, after the rest.
    program.format_conflicts = {QStringLiteral("device"),
                                QStringLiteral("modem")};
    REQUIRE(PortModel::has_format_warning(program));
    REQUIRE_EQ(PortModel::status_text(program),
               QStringLiteral("Program set 19200 7E2. Differs from device, "
                              "modem in baud rate or framing"));

    // The row carries the same text for the list, the tooltip and a screen
    // reader.
    vss::gui::PortModel model;
    model.set_snapshot({program, listener}, {});
    const QModelIndex row = model.index(0, 0);
    REQUIRE_EQ(row.data(vss::gui::PortModel::status_role).toString(),
               PortModel::status_text(program));
    REQUIRE(row.data(vss::gui::PortModel::format_warning_role).toBool());
    REQUIRE(row.data(Qt::ToolTipRole)
                .toString()
                .contains(QStringLiteral("Differs from device")));
    REQUIRE(row.data(Qt::AccessibleTextRole)
                .toString()
                .contains(QStringLiteral("Differs from device")));
    REQUIRE(!model.index(1, 0)
                 .data(vss::gui::PortModel::format_warning_role)
                 .toBool());
}

TEST_CASE("monitor: 10,000 row burst stays bounded and responsive")
{
    vss::gui::MonitorModel model;
    // The burst is the size of the history it tests.
    model.set_max_rows(10'000);
    vss::gui::event_batch events;
    for (int index = 0; index < 10'000; ++index)
    {
        events.push_back(data_event(
            static_cast<vss::endpoint_id>(index % 3 + 1),
            QStringLiteral("terminal"),
            index % 2 == 0 ? vss::data_direction::rx : vss::data_direction::tx,
            QByteArrayLiteral("x")));
    }
    QElapsedTimer timer;
    timer.start();
    model.append_events(events);
    const qint64 elapsed = timer.elapsed();
    REQUIRE_EQ(model.rowCount(), 10'000);
    REQUIRE_EQ(model.total_rows(), 10'000);
    REQUIRE(elapsed < 5000);

    vss::gui::event_batch more;
    for (int index = 0; index < 25; ++index)
    {
        more.push_back(data_event(1, QStringLiteral("terminal"),
                                  vss::data_direction::rx,
                                  QByteArrayLiteral("y")));
    }
    model.append_events(more);
    REQUIRE_EQ(model.total_rows(), 10'000);
    REQUIRE_EQ(model.rowCount(), 10'000);
}

TEST_CASE("monitor: new traffic is added without resetting the model")
{
    // A reset makes the view lay out every row again and forget its scroll
    // position, for each batch of traffic. Rows must arrive as insertions at
    // the end and leave as removals from the front.
    vss::gui::MonitorModel model;
    int resets = 0;
    int inserted = 0;
    int removed = 0;
    QObject::connect(&model, &QAbstractItemModel::modelReset,
                     [&resets] { ++resets; });
    QObject::connect(&model, &QAbstractItemModel::rowsInserted,
                     [&inserted](const QModelIndex&, int first, int last)
                     { inserted += last - first + 1; });
    QObject::connect(&model, &QAbstractItemModel::rowsRemoved,
                     [&removed](const QModelIndex&, int first, int last)
                     { removed += last - first + 1; });

    vss::gui::event_batch first;
    for (int index = 0; index < 5; ++index)
    {
        first.push_back(data_event(1, QStringLiteral("a"),
                                   vss::data_direction::rx,
                                   QByteArrayLiteral("x")));
    }
    model.append_events(first);
    REQUIRE_EQ(model.rowCount(), 5);
    REQUIRE_EQ(inserted, 5);
    REQUIRE_EQ(resets, 0);

    // Only one port is shown: a row of another port is kept but not listed,
    // and nothing is inserted for it.
    model.set_filters(1, true, true, true, {});
    const int resets_after_filter = resets;
    vss::gui::event_batch mixed;
    mixed.push_back(data_event(2, QStringLiteral("b"), vss::data_direction::rx,
                               QByteArrayLiteral("y")));
    mixed.push_back(data_event(1, QStringLiteral("a"), vss::data_direction::tx,
                               QByteArrayLiteral("z")));
    model.append_events(mixed);
    REQUIRE_EQ(model.total_rows(), 7);
    REQUIRE_EQ(model.rowCount(), 6);
    REQUIRE_EQ(inserted, 6);
    REQUIRE_EQ(resets, resets_after_filter);
    REQUIRE_EQ(model.row_at(5)->preview().toByteArray(),
               QByteArrayLiteral("z"));

    // Past the cap the oldest rows leave from the front, and the rows that
    // stay keep their order.
    model.set_filters(0, true, true, true, {});
    vss::gui::event_batch flood;
    for (int index = 0; index < vss::gui::MonitorModel::kDefaultMaxRows; ++index)
    {
        flood.push_back(data_event(1, QStringLiteral("a"),
                                   vss::data_direction::rx,
                                   QByteArray::number(index)));
    }
    const int resets_before_flood = resets;
    model.append_events(flood);
    REQUIRE_EQ(model.total_rows(), vss::gui::MonitorModel::kDefaultMaxRows);
    REQUIRE_EQ(model.rowCount(), vss::gui::MonitorModel::kDefaultMaxRows);
    REQUIRE(removed > 0);
    REQUIRE_EQ(resets, resets_before_flood);
    REQUIRE_EQ(model.row_at(0)->preview().toByteArray(),
               QByteArrayLiteral("0"));
    REQUIRE_EQ(model.row_at(vss::gui::MonitorModel::kDefaultMaxRows - 1)
                   ->preview()
                   .toByteArray(),
               QByteArray::number(vss::gui::MonitorModel::kDefaultMaxRows - 1));
}

TEST_CASE("monitor: the history holds 100,000 rows until told otherwise")
{
    vss::gui::MonitorModel model;
    REQUIRE_EQ(model.max_rows(), 100'000);
    REQUIRE_EQ(vss::gui::MonitorModel::kDefaultMaxRows, 100'000);

    vss::gui::event_batch rows;
    for (int index = 0; index < 500; ++index)
    {
        rows.push_back(data_event(1, QStringLiteral("a"),
                                  vss::data_direction::rx,
                                  QByteArray::number(index)));
    }
    model.append_events(rows);
    REQUIRE_EQ(model.total_rows(), 500);
    // A lower cap drops the oldest rows at once, and the view is told.
    int removed = 0;
    QObject::connect(&model, &QAbstractItemModel::rowsRemoved, &model,
                     [&removed](const QModelIndex&, int first, int last)
                     { removed += last - first + 1; });
    model.set_max_rows(200);
    REQUIRE_EQ(removed, 300);
    REQUIRE_EQ(model.total_rows(), 200);
    REQUIRE_EQ(model.rowCount(), 200);
    REQUIRE_EQ(model.row_at(0)->preview().toByteArray(),
               QByteArray::number(300));
    REQUIRE_EQ(model.row_at(199)->preview().toByteArray(),
               QByteArray::number(499));
    // And it keeps to the new cap as rows arrive.
    model.append_events(rows);
    REQUIRE_EQ(model.total_rows(), 200);
    REQUIRE_EQ(model.row_at(0)->preview().toByteArray(),
               QByteArray::number(300));
}

TEST_CASE("monitor: the payload kept has its own limit")
{
    vss::gui::MonitorModel model;
    REQUIRE_EQ(model.max_retained_bytes(), qint64{32} * 1024 * 1024);
    vss::gui::event_batch rows;
    for (int index = 0; index < 50; ++index)
    {
        rows.push_back(data_event(1, QStringLiteral("a"),
                                  vss::data_direction::rx,
                                  QByteArray(100, static_cast<char>('a'))));
    }
    model.append_events(rows);
    REQUIRE_EQ(model.total_rows(), 50);
    // 1000 bytes is ten rows of a hundred: the oldest forty go at once.
    model.set_max_retained_bytes(1000);
    REQUIRE_EQ(model.total_rows(), 10);
    REQUIRE_EQ(model.rowCount(), 10);
    // The newest row stays however big it is.
    model.set_max_retained_bytes(0);
    REQUIRE_EQ(model.total_rows(), 1);
    // Rows keep arriving within the limit.
    model.set_max_retained_bytes(300);
    model.append_events(rows);
    REQUIRE_EQ(model.total_rows(), 3);
}

namespace
{

/// A frame as the model takes it, from the port numbered `endpoint`.
vss::gui::decoded_row frame_of(vss::endpoint_id endpoint, const QString& text)
{
    return {endpoint, QStringLiteral("bus"), true, 9, text};
}

/// What the table shows in its Preview column, top to bottom.
QStringList previews_of(const vss::gui::MonitorModel& model)
{
    QStringList out;
    for (int row = 0; row < model.rowCount(); ++row)
        out << model.data(model.index(row, 4)).toString();
    return out;
}

/// The model with the decoded view on and port 1 the one a decoder reads, as
/// the owner had it: a bus whose raw reads are hidden.
void decode_port_one(vss::gui::MonitorModel& model)
{
    model.set_decoded_ports({1});
    model.set_decoded_view(true);
}

/// Adds `count` raw reads of port 1, which the decoded view hides.
void flood_raw(vss::gui::MonitorModel& model, int count, int from = 0)
{
    vss::gui::event_batch events;
    for (int index = 0; index < count; ++index)
    {
        events.push_back(data_event(1, QStringLiteral("bus"),
                                    vss::data_direction::rx,
                                    QByteArray::number(from + index)));
    }
    model.append_events(events);
}

} // namespace

TEST_CASE(
    "monitor: raw rows that the decoded view hides do not push frames out")
{
    vss::gui::MonitorModel model;
    model.set_max_rows(1000);
    decode_port_one(model);
    int resets = 0;
    int removed = 0;
    QObject::connect(&model, &QAbstractItemModel::modelReset,
                     [&resets] { ++resets; });
    QObject::connect(&model, &QAbstractItemModel::rowsRemoved,
                     [&removed](const QModelIndex&, int first, int last)
                     { removed += last - first + 1; });

    model.append_frames({frame_of(1, QStringLiteral("frame 0")),
                         frame_of(1, QStringLiteral("frame 1")),
                         frame_of(1, QStringLiteral("frame 2"))});
    REQUIRE_EQ(model.rowCount(), 3);

    // Ten times the cap of raw reads, in batches, with a frame now and then:
    // the hidden rows leave their ring and the table never loses a row.
    for (int batch = 0; batch < 10; ++batch)
        flood_raw(model, 1000, batch * 1000);
    REQUIRE_EQ(removed, 0);
    REQUIRE_EQ(resets, 0);
    REQUIRE_EQ(model.rowCount(), 3);
    REQUIRE_EQ(previews_of(model), QStringList({QStringLiteral("frame 0"),
                                                QStringLiteral("frame 1"),
                                                QStringLiteral("frame 2")}));
    // The raw rows held are the newest thousand, and the frames are held with
    // them: both rings count.
    REQUIRE_EQ(model.total_rows(), 1003);
    model.set_decoded_view(false);
    REQUIRE_EQ(model.rowCount(), 1000);
    REQUIRE_EQ(model.data(model.index(0, 4)).toString(),
               QStringLiteral("9000"));
    REQUIRE_EQ(model.data(model.index(999, 4)).toString(),
               QStringLiteral("9999"));
}

TEST_CASE("monitor: frames do not push raw rows out")
{
    vss::gui::MonitorModel model;
    model.set_max_rows(1000);
    decode_port_one(model);
    // Rows of a port that no decoder reads stay in the decoded view.
    vss::gui::event_batch other;
    for (int index = 0; index < 50; ++index)
    {
        other.push_back(data_event(2, QStringLiteral("other"),
                                   vss::data_direction::rx,
                                   QByteArray::number(index)));
    }
    model.append_events(other);
    model.append_drop(QStringLiteral("bus"), 7, true);

    std::vector<vss::gui::decoded_row> frames;
    frames.reserve(5000);
    for (int index = 0; index < 5000; ++index)
        frames.push_back(frame_of(1, QStringLiteral("f%1").arg(index)));
    model.append_frames(frames);
    // 1000 frames, the newest, and every raw row that was there.
    REQUIRE_EQ(model.total_rows(), 1000 + 51);
    REQUIRE_EQ(model.rowCount(), 1000 + 51);
    model.set_decoded_view(false);
    REQUIRE_EQ(model.rowCount(), 51);
    REQUIRE_EQ(model.data(model.index(0, 4)).toString(), QStringLiteral("0"));
    REQUIRE_EQ(model.data(model.index(50, 2)).toString(),
               QStringLiteral("DROP"));
    decode_port_one(model);
    REQUIRE_EQ(model.data(model.index(51, 4)).toString(),
               QStringLiteral("f4000"));
    REQUIRE_EQ(model.data(model.index(1050, 4)).toString(),
               QStringLiteral("f4999"));
}

TEST_CASE("monitor: the two rings show in the order of time")
{
    vss::gui::MonitorModel model;
    model.set_max_rows(100);
    // Port 1 is read by a decoder; port 2 shows its raw rows. A step is three
    // raw rows of port 2 and a frame, so the frame ring holds the older rows
    // after the raw ring has trimmed.
    decode_port_one(model);
    int inserted = 0;
    QObject::connect(&model, &QAbstractItemModel::rowsInserted,
                     [&inserted](const QModelIndex&, int first, int last)
                     { inserted += last - first + 1; });
    for (int step = 0; step < 150; ++step)
    {
        vss::gui::event_batch events;
        for (int each = 0; each < 3; ++each)
        {
            events.push_back(data_event(
                2, QStringLiteral("other"), vss::data_direction::rx,
                QStringLiteral("s%1r%2").arg(step).arg(each).toLatin1()));
        }
        model.append_events(events);
        model.append_frames({frame_of(1, QStringLiteral("s%1f").arg(step))});
    }
    REQUIRE_EQ(inserted, 150 * 4);
    // 100 raw rows (the last 33 steps and a row) and 100 frames (the last
    // 100 steps).
    REQUIRE_EQ(model.total_rows(), 200);
    REQUIRE_EQ(model.rowCount(), 200);

    // The step of each row never goes back, and within a step the raw rows
    // come first and then its frame.
    int last_step = -1;
    int last_part = -1;
    int frames_seen = 0;
    int raw_seen = 0;
    for (const QString& text : previews_of(model))
    {
        const bool is_frame = text.endsWith(QLatin1Char('f'));
        const QString body = text.mid(1);
        const qsizetype divider =
            body.indexOf(QLatin1Char(is_frame ? 'f' : 'r'));
        const int step = body.left(divider).toInt();
        const int part = is_frame ? 3 : body.mid(divider + 1).toInt();
        REQUIRE(step >= last_step);
        if (step == last_step)
            REQUIRE(part > last_part);
        last_step = step;
        last_part = part;
        (is_frame ? frames_seen : raw_seen)++;
    }
    REQUIRE_EQ(frames_seen, 100);
    REQUIRE_EQ(raw_seen, 100);
    REQUIRE_EQ(previews_of(model).first(), QStringLiteral("s50f"));
    REQUIRE_EQ(previews_of(model).last(), QStringLiteral("s149f"));

    // What the table was told, one batch at a time, is what a rebuild shows.
    const QStringList told = previews_of(model);
    model.set_decoded_view(false);
    model.set_decoded_view(true);
    REQUIRE_EQ(previews_of(model), told);
}

TEST_CASE(
    "monitor: rows leaving two rings leave as removals and match a rebuild")
{
    vss::gui::MonitorModel model;
    model.set_max_rows(40);
    decode_port_one(model);
    int resets = 0;
    int removed = 0;
    int inserted = 0;
    QObject::connect(&model, &QAbstractItemModel::modelReset,
                     [&resets] { ++resets; });
    QObject::connect(&model, &QAbstractItemModel::rowsRemoved,
                     [&removed](const QModelIndex&, int first, int last)
                     { removed += last - first + 1; });
    QObject::connect(&model, &QAbstractItemModel::rowsInserted,
                     [&inserted](const QModelIndex&, int first, int last)
                     { inserted += last - first + 1; });
    // Shown rows of both rings are in the table, and both rings overflow at
    // different times: raw rows of port 2 one for one with frames, then more
    // raw rows than frames, then the other way about.
    int next = 0;
    auto add_raw = [&model, &next](int count)
    {
        vss::gui::event_batch events;
        for (int index = 0; index < count; ++index)
        {
            events.push_back(data_event(2, QStringLiteral("other"),
                                        vss::data_direction::rx,
                                        QByteArray::number(next++)));
        }
        model.append_events(events);
    };
    auto add_frames = [&model, &next](int count)
    {
        std::vector<vss::gui::decoded_row> frames;
        frames.reserve(static_cast<std::size_t>(count));
        for (int index = 0; index < count; ++index)
            frames.push_back(frame_of(1, QStringLiteral("f%1").arg(next++)));
        model.append_frames(frames);
    };
    const int shape[][2] = {{1, 1}, {1, 1},  {1, 1},  {7, 1}, {7, 1},
                            {7, 1}, {1, 9},  {1, 9},  {1, 9}, {30, 30},
                            {1, 1}, {45, 3}, {3, 45}, {1, 1}};
    for (int round = 0; round < 8; ++round)
    {
        for (const auto& step : shape)
        {
            for (int each = 0; each < 6; ++each)
            {
                add_raw(step[0]);
                add_frames(step[1]);
            }
            // After every batch the table is what a rebuild would show.
            const QStringList told = previews_of(model);
            REQUIRE_EQ(model.rowCount(), model.total_rows());
            REQUIRE(model.rowCount() <= 80);
            model.set_decoded_view(false);
            model.set_decoded_view(true);
            REQUIRE_EQ(previews_of(model), told);
        }
    }
    // Rows left through removals, not resets; the resets are the toggles.
    REQUIRE(removed > 0);
    REQUIRE_EQ(resets, 8 * 14 * 2);
    REQUIRE(inserted > 0);
}

TEST_CASE(
    "monitor: a lower cap trims both rings, and payload limits raw rows only")
{
    vss::gui::MonitorModel model;
    decode_port_one(model);
    vss::gui::event_batch other;
    for (int index = 0; index < 100; ++index)
    {
        other.push_back(data_event(2, QStringLiteral("other"),
                                   vss::data_direction::rx,
                                   QByteArray(100, static_cast<char>('a'))));
    }
    model.append_events(other);
    std::vector<vss::gui::decoded_row> frames;
    frames.reserve(100);
    for (int index = 0; index < 100; ++index)
        frames.push_back(frame_of(1, QStringLiteral("f%1").arg(index)));
    model.append_frames(frames);
    REQUIRE_EQ(model.rowCount(), 200);

    int removed = 0;
    QObject::connect(&model, &QAbstractItemModel::rowsRemoved,
                     [&removed](const QModelIndex&, int first, int last)
                     { removed += last - first + 1; });
    model.set_max_rows(30);
    REQUIRE_EQ(removed, 140);
    REQUIRE_EQ(model.rowCount(), 60);
    REQUIRE_EQ(model.total_rows(), 60);
    REQUIRE_EQ(model.data(model.index(30, 4)).toString(),
               QStringLiteral("f70"));

    // The payload limit counts bytes, and frames have none: with the raw rows
    // cut to the newest the frames stay.
    model.set_max_retained_bytes(0);
    REQUIRE_EQ(model.rowCount(), 31);
    REQUIRE_EQ(model.data(model.index(0, 4)).toString().size(), 100);
    REQUIRE_EQ(model.data(model.index(1, 4)).toString(), QStringLiteral("f70"));
}

TEST_CASE("monitor: a capture holds the raw rows, and the frames are not in it")
{
    vss::gui::MonitorModel model;
    model.set_max_rows(100);
    decode_port_one(model);
    vss::gui::event_batch events;
    for (int index = 0; index < 20; ++index)
    {
        auto event =
            data_event(index % 2 == 0 ? 1 : 2, QStringLiteral("p"),
                       vss::data_direction::rx, QByteArray::number(index));
        event.when = vss::clock_type::now();
        events.push_back(event);
    }
    model.append_events(events);
    model.append_frames(
        {frame_of(1, QStringLiteral("a")), frame_of(1, QStringLiteral("b"))});
    // A flood of frames beyond their cap changes nothing in the capture.
    std::vector<vss::gui::decoded_row> flood;
    flood.reserve(500);
    for (int index = 0; index < 500; ++index)
        flood.push_back(frame_of(1, QStringLiteral("x")));
    model.append_frames(flood);
    REQUIRE_EQ(model.export_capture().records.size(), std::size_t{20});
    model.set_decoded_view(false);
    REQUIRE_EQ(model.export_capture().records.size(), std::size_t{20});
    // The cap on raw rows still applies to the capture.
    model.set_max_rows(5);
    REQUIRE_EQ(model.export_capture().records.size(), std::size_t{5});
}

TEST_CASE("monitor: clear empties both rings")
{
    vss::gui::MonitorModel model;
    decode_port_one(model);
    flood_raw(model, 10);
    model.append_frames({frame_of(1, QStringLiteral("a"))});
    model.append_drop(QStringLiteral("bus"), 3);
    REQUIRE_EQ(model.total_rows(), 12);
    model.clear();
    REQUIRE_EQ(model.total_rows(), 0);
    REQUIRE_EQ(model.rowCount(), 0);
    model.append_frames({frame_of(1, QStringLiteral("b"))});
    REQUIRE_EQ(previews_of(model), QStringList({QStringLiteral("b")}));
}

TEST_CASE("monitor: a full history of 100,000 rows in each ring stays fast")
{
    vss::gui::MonitorModel model;
    REQUIRE_EQ(model.max_rows(), 100'000);
    decode_port_one(model);

    // The owner's bus: raw reads of the decoded port, hidden, with a frame for
    // every three reads. Fill both rings, then go on with both full, so every
    // batch trims both.
    auto batch = [&model](int first, int count)
    {
        vss::gui::event_batch events;
        for (int index = 0; index < count; ++index)
        {
            events.push_back(data_event(1, QStringLiteral("bus"),
                                        vss::data_direction::rx,
                                        QByteArray::number(first + index)));
        }
        model.append_events(events);
        std::vector<vss::gui::decoded_row> frames;
        frames.reserve(static_cast<std::size_t>(count / 3));
        for (int index = 0; index < count / 3; ++index)
        {
            frames.push_back(
                frame_of(1, QStringLiteral("f%1").arg(first / 3 + index)));
        }
        model.append_frames(frames);
        // And a row of a port nobody decodes, which is shown.
        model.append_events(
            {data_event(2, QStringLiteral("other"), vss::data_direction::rx,
                        QByteArrayLiteral("o"))});
    };
    QElapsedTimer timer;
    timer.start();
    for (int first = 0; first < 360'000; first += 600)
        batch(first, 600);
    const qint64 all = timer.elapsed();
    // Both rings are full, and each batch trimmed both.
    REQUIRE_EQ(model.total_rows(), 200'000);
    REQUIRE(model.rowCount() > 100'000);
    REQUIRE_EQ(model.data(model.index(model.rowCount() - 1, 4)).toString(),
               QStringLiteral("o"));
    std::fprintf(
        stderr,
        "monitor: 480,000 rows through two 100,000 row rings: %lld ms\n",
        static_cast<long long>(all));

    // A rebuild of both rings, as a filter change makes.
    timer.restart();
    model.set_filters(0, true, false, true, {});
    model.set_filters(0, true, true, true, {});
    const qint64 rebuilds = timer.elapsed();
    std::fprintf(stderr, "monitor: two rebuilds of 200,000 rows: %lld ms\n",
                 static_cast<long long>(rebuilds));
    REQUIRE(all < 60'000);
    REQUIRE(rebuilds < 10'000);
}

TEST_CASE("monitor: ascii, hex, filtering, pause and drop rows")
{
    vss::gui::MonitorModel model;
    vss::gui::event_batch events;
    events.push_back(data_event(1, QStringLiteral("terminal"),
                                vss::data_direction::rx,
                                QByteArrayLiteral("Hi\r\n")));
    events.push_back(data_event(1, QStringLiteral("terminal"),
                                vss::data_direction::tx,
                                QByteArrayLiteral("AB")));
    events.push_back(data_event(2, QStringLiteral("device"),
                                vss::data_direction::rx,
                                QByteArrayLiteral("Z")));
    model.append_events(events);
    REQUIRE_EQ(model.rowCount(), 3);

    REQUIRE_EQ(model.index(0, 4).data().toString(), QStringLiteral("Hi\\r\\n"));
    model.set_hex(true);
    REQUIRE_EQ(model.index(0, 4).data().toString(),
               QStringLiteral("48 69 0D 0A"));
    REQUIRE_EQ(
        vss::gui::MonitorModel::ascii_preview(QByteArrayLiteral("a\x01")),
        QStringLiteral("a."));

    model.set_filters(0, true, false, true, {});
    REQUIRE_EQ(model.rowCount(), 2);
    model.set_filters(0, true, true, true, QStringLiteral("device"));
    REQUIRE_EQ(model.rowCount(), 1);
    REQUIRE_EQ(model.port_at(0), 2);

    model.set_filters(0, true, true, true, {});
    const int before = model.rowCount();
    model.set_paused(true);
    model.append_events(
        {data_event(1, QStringLiteral("terminal"), vss::data_direction::rx,
                    QByteArrayLiteral("paused"))});
    REQUIRE_EQ(model.rowCount(), before);
    model.set_paused(false);

    model.append_drop(QStringLiteral("terminal"), 42);
    model.set_filters(0, true, true, true, {});
    REQUIRE(model.rowCount() == before + 1);
    REQUIRE(model.index(model.rowCount() - 1, 4)
                .data()
                .toString()
                .contains(QStringLiteral("not the owner")));

    // A bus has no owner: its drops say the bus did not carry the bytes.
    model.append_drop(QStringLiteral("rs485"), 7, true);
    const QModelIndex bus_row = model.index(model.rowCount() - 1, 4);
    REQUIRE_EQ(bus_row.data().toString(),
               QStringLiteral("not carried by the bus"));
    REQUIRE_EQ(bus_row.data(Qt::ToolTipRole).toString(),
               QStringLiteral("Not carried by the bus."));
    REQUIRE_EQ(
        model.index(model.rowCount() - 2, 4).data(Qt::ToolTipRole).toString(),
        QStringLiteral("Not the owner, not forwarded."));
}

TEST_CASE("monitor: a search follows the text and hex switch, export too")
{
    const auto data_lines = [](const vss::gui::MonitorModel& model)
    { return model.export_text().split(QLatin1Char('\n')).size() - 1; };

    vss::gui::MonitorModel model;
    model.append_events(
        {data_event(1, QStringLiteral("terminal"), vss::data_direction::rx,
                    QByteArrayLiteral("OK")),
         data_event(1, QStringLiteral("terminal"), vss::data_direction::rx,
                    QByteArrayLiteral("no"))});
    model.set_filters(0, true, true, true, QStringLiteral("OK"));
    REQUIRE_EQ(model.rowCount(), 1);
    REQUIRE_EQ(data_lines(model), 1);

    // In hex the row reads "4F 4B", which does not contain "OK".
    model.set_hex(true);
    REQUIRE_EQ(model.rowCount(), 0);
    REQUIRE_EQ(data_lines(model), 0);
    REQUIRE(model.export_capture().records.empty());

    // New traffic is judged by what the table now shows.
    model.append_events(
        {data_event(1, QStringLiteral("terminal"), vss::data_direction::rx,
                    QByteArrayLiteral("OK"))});
    REQUIRE_EQ(model.rowCount(), 0);
    REQUIRE_EQ(data_lines(model), 0);

    // Searching the hex text finds rows that the text view does not.
    model.set_filters(0, true, true, true, QStringLiteral("4F 4B"));
    REQUIRE_EQ(model.rowCount(), 2);
    REQUIRE_EQ(data_lines(model), 2);
    model.set_hex(false);
    REQUIRE_EQ(model.rowCount(), 0);
    REQUIRE_EQ(data_lines(model), 0);
}

namespace
{

vss::gui::gui_event timed_event(vss::endpoint_id id, const QString& name,
                                vss::data_direction direction,
                                const QByteArray& data, vss::time_point when)
{
    auto event = data_event(id, name, direction, data);
    event.when = when;
    return event;
}

} // namespace

TEST_CASE("monitor: the capture export keeps every byte and the event time")
{
    vss::gui::MonitorModel model;
    const auto base = vss::clock_type::now();
    using namespace std::chrono_literals;

    // Longer than the 256 bytes the table shows.
    const QByteArray big(1000, 'q');
    vss::gui::event_batch events;
    events.push_back(timed_event(1, QStringLiteral("master"),
                                 vss::data_direction::rx, big, base + 100ms));
    events.push_back(timed_event(2, QStringLiteral("tap"),
                                 vss::data_direction::tx,
                                 QByteArrayLiteral("ab"), base + 350ms));
    model.append_events(events);
    model.append_drop(QStringLiteral("master"), 5);

    // The preview is cut for display; the capture is not.
    REQUIRE_EQ(model.row_at(0)->preview().size(), 256);
    const auto everything = model.export_capture();
    REQUIRE_EQ(everything.records.size(), std::size_t{2});
    REQUIRE_EQ(everything.records[0].data.size(), std::size_t{1000});
    REQUIRE_EQ(everything.records[0].port, std::string("master"));
    REQUIRE(everything.records[0].direction == vss::data_direction::rx);
    // Offsets are the engine's own times, 250 ms apart, from the first row.
    REQUIRE_EQ(everything.records[0].offset_ms, 0);
    REQUIRE_EQ(everything.records[1].offset_ms, 250);
    REQUIRE(everything.records[1].direction == vss::data_direction::tx);

    // The filters apply: only the tap.
    model.set_filters(2, true, true, true, {});
    const auto tap_only = model.export_capture();
    REQUIRE_EQ(tap_only.records.size(), std::size_t{1});
    REQUIRE_EQ(tap_only.records[0].port, std::string("tap"));
}

namespace
{

vss::gui::gui_event break_event(vss::endpoint_id id, const QString& name,
                                vss::data_direction direction,
                                vss::break_phase phase,
                                std::chrono::nanoseconds length,
                                bool measured, vss::time_point when)
{
    vss::gui::gui_event event;
    event.kind = vss::event_kind::line_break;
    event.endpoint = id;
    event.name = name;
    event.direction = direction;
    event.phase = phase;
    event.duration = length;
    event.measured = measured;
    event.when = when;
    return event;
}

} // namespace

TEST_CASE("monitor: the capture export has a break once, with its start and length")
{
    vss::gui::MonitorModel model;
    const auto base = vss::clock_type::now();
    using namespace std::chrono_literals;

    vss::gui::event_batch events;
    events.push_back(timed_event(1, QStringLiteral("dmx"),
                                 vss::data_direction::rx,
                                 QByteArrayLiteral("ab"), base + 10ms));
    // A break that began at 20 ms and ended at 20.088 ms: the begin is half
    // of it and is not written, the end is the record.
    events.push_back(break_event(1, QStringLiteral("dmx"),
                                 vss::data_direction::rx,
                                 vss::break_phase::begin, 0ns, true,
                                 base + 20ms));
    events.push_back(break_event(1, QStringLiteral("dmx"),
                                 vss::data_direction::rx,
                                 vss::break_phase::end, 88us, true,
                                 base + 20ms + 88us));
    // A whole break of a real device: one character time, not measured.
    events.push_back(break_event(1, QStringLiteral("dmx"),
                                 vss::data_direction::rx,
                                 vss::break_phase::complete, 8700ns, false,
                                 base + 30ms));
    events.push_back(timed_event(1, QStringLiteral("dmx"),
                                 vss::data_direction::rx,
                                 QByteArrayLiteral("cd"), base + 40ms));
    model.append_events(events);

    const auto out = model.export_capture();
    REQUIRE_EQ(out.records.size(), std::size_t{4});
    REQUIRE(out.records[0].kind == vss::capture_record_kind::data);
    REQUIRE_EQ(out.records[0].offset_ms, 0);

    REQUIRE(out.records[1].kind == vss::capture_record_kind::line_break);
    REQUIRE_EQ(out.records[1].offset_ns, std::int64_t{10'000'000});
    REQUIRE_EQ(out.records[1].duration_ns, std::int64_t{88'000});
    REQUIRE(out.records[1].measured);
    REQUIRE_EQ(out.records[1].port, std::string("dmx"));

    REQUIRE(out.records[2].kind == vss::capture_record_kind::line_break);
    REQUIRE_EQ(out.records[2].offset_ns, std::int64_t{20'000'000});
    REQUIRE_EQ(out.records[2].duration_ns, std::int64_t{8700});
    REQUIRE(!out.records[2].measured);

    REQUIRE(out.records[3].kind == vss::capture_record_kind::data);
    REQUIRE_EQ(out.records[3].offset_ms, 30);
}

TEST_CASE("monitor: payloads kept for the capture export are bounded")
{
    vss::gui::MonitorModel model;
    const QByteArray chunk(1024LL * 1024, 'z');
    const auto when = vss::clock_type::now();
    vss::gui::event_batch events;
    for (int index = 0; index < 40; ++index)
    {
        events.push_back(timed_event(1, QStringLiteral("p"),
                                     vss::data_direction::rx, chunk, when));
    }
    model.append_events(events);

    // 40 MiB came in; 32 MiB is the most that is kept, newest first.
    REQUIRE_EQ(model.total_rows(), 32);
    REQUIRE_EQ(model.export_capture().records.size(), std::size_t{32});
}

TEST_CASE("monitor panel: Export offers text and a capture, and follows the rows")
{
    vss::gui::FakeStudioBackend backend;
    vss::gui::MonitorPanel panel(backend);
    panel.resize(900, 240);
    panel.set_advanced(true);
    panel.show();
    QApplication::processEvents();

    QPushButton* button = nullptr;
    for (QPushButton* candidate : panel.findChildren<QPushButton*>())
    {
        if (candidate->text() == QStringLiteral("Export"))
            button = candidate;
    }
    REQUIRE(button != nullptr);
    REQUIRE(!button->accessibleDescription().isEmpty());
    REQUIRE(button->menu() != nullptr);
    REQUIRE_EQ(button->menu()->actions().size(), qsizetype{2});
    REQUIRE_EQ(button->menu()->actions().at(1)->text(),
               QStringLiteral("Export capture..."));
    // Nothing to export yet.
    REQUIRE(!button->isEnabled());

    panel.handle_events(
        {data_event(1, QStringLiteral("terminal"), vss::data_direction::rx,
                    QByteArrayLiteral("x"))});
    QApplication::processEvents();
    REQUIRE(button->isEnabled());
}

TEST_CASE("monitor panel: heavy traffic is added to the table in steps")
{
    vss::gui::FakeStudioBackend backend;
    vss::gui::MonitorPanel panel(backend);
    panel.resize(900, 240);
    panel.show();
    QApplication::processEvents();
    auto* table = panel.findChild<QTableView*>();
    REQUIRE(table != nullptr);
    int insertions = 0;
    QObject::connect(table->model(), &QAbstractItemModel::rowsInserted,
                     [&insertions] { ++insertions; });

    // The first batch is shown at once.
    panel.set_commit_interval(60'000);
    const vss::gui::event_batch batch{data_event(1, QStringLiteral("terminal"),
                                                 vss::data_direction::rx,
                                                 QByteArrayLiteral("x"))};
    panel.handle_events(batch);
    REQUIRE_EQ(table->model()->rowCount(), 1);
    REQUIRE_EQ(insertions, 1);

    // Batches that follow before the interval is over wait, and arrive
    // together when it is.
    for (int index = 0; index < 20; ++index)
        panel.handle_events(batch);
    QApplication::processEvents();
    REQUIRE_EQ(table->model()->rowCount(), 1);
    panel.set_commit_interval(50);
    QElapsedTimer waited;
    waited.start();
    while (table->model()->rowCount() < 21 && waited.elapsed() < 10'000)
        QApplication::processEvents(QEventLoop::AllEvents, 20);
    REQUIRE_EQ(table->model()->rowCount(), 21);
    REQUIRE_EQ(insertions, 2);

    // Pause shows what had arrived before it, and nothing after.
    panel.set_commit_interval(60'000);
    panel.handle_events(batch);
    REQUIRE_EQ(table->model()->rowCount(), 21);
    QPushButton* pause = nullptr;
    for (QPushButton* candidate : panel.findChildren<QPushButton*>())
    {
        if (candidate->text() == QStringLiteral("Pause") &&
            candidate->isVisible())
            pause = candidate;
    }
    REQUIRE(pause != nullptr);
    pause->click();
    REQUIRE_EQ(table->model()->rowCount(), 22);
    panel.handle_events(batch);
    panel.set_commit_interval(0);
    QApplication::processEvents();
    REQUIRE_EQ(table->model()->rowCount(), 22);
}

TEST_CASE("monitor: a long preview is drawn as Qt draws the whole text")
{
    // The cut is only made in a font whose characters all have one width.
    // Three fonts: the first with one width, the first the system calls
    // fixed-width (where only an emoji font is, its letters come from another
    // font and have many widths), and the application's own.
    QVector<QFont> fonts;
    bool one_width = false;
    bool called_fixed = false;
    for (const QString& family : QFontDatabase::families())
    {
        QFont font(family);
        font.setPixelSize(13);
        if (!one_width &&
            vss::gui::MonitorCellDelegate::uniform_advance(font) > 0.0)
        {
            one_width = true;
            fonts.push_back(font);
        }
        else if (!called_fixed && QFontDatabase::isFixedPitch(family))
        {
            called_fixed = true;
            fonts.push_back(font);
        }
    }
    fonts.push_back(QApplication::font());

    QString text;
    QString hex;
    for (int index = 0; index < 256; ++index)
    {
        text += QLatin1Char(static_cast<char>('A' + index % 26));
        hex += QStringLiteral("%1 ").arg(index, 2, 16, QLatin1Char('0'));
    }
    const QStringList previews{text,
                               hex,
                               QStringLiteral("short"),
                               text.left(90) + QChar(0x05e9) + text,
                               text.left(90) + QChar(0x4e2d) + text,
                               text.left(90) + QChar(0x0e01) + text,
                               text.left(90) + QChar(0x0915) + text,
                               QString(600, QLatin1Char('i'))};
    QStandardItemModel model(static_cast<int>(previews.size()), 2);
    for (int row = 0; row < previews.size(); ++row)
    {
        model.setItem(row, 0, new QStandardItem(QStringLiteral("12:00:00")));
        model.setItem(row, 1, new QStandardItem(previews[row]));
    }

    QTableView table;
    table.setModel(&model);
    table.setWordWrap(false);
    table.horizontalHeader()->setStretchLastSection(true);
    table.setColumnWidth(0, 100);
    table.show();

    // The picture must be the one Qt's own delegate makes from the whole
    // text, whatever the font and the width of the cell.
    vss::gui::MonitorCellDelegate ours(1);
    QStyledItemDelegate plain;
    for (const QFont& font : fonts)
    {
        for (int row = 0; row < previews.size(); ++row)
            model.item(row, 1)->setFont(font);
        for (int width = 180; width <= 2400; width += 37)
        {
            table.resize(width, 200);
            QApplication::processEvents();
            table.setItemDelegate(&ours);
            const QImage cut = table.viewport()->grab().toImage();
            table.setItemDelegate(&plain);
            const QImage whole = table.viewport()->grab().toImage();
            REQUIRE(!cut.isNull());
            if (cut != whole)
            {
                std::printf(
                    "        differs in %s at width %d, advance %f",
                    qPrintable(QFontInfo(font).family()), width,
                    vss::gui::MonitorCellDelegate::uniform_advance(font));
                std::puts("");
            }
            REQUIRE(cut == whole);
        }
    }

    // And it is a cut: far fewer characters than the preview has.
    REQUIRE(vss::gui::MonitorCellDelegate::characters_kept(700, 7.0) < 150);
    REQUIRE(vss::gui::MonitorCellDelegate::characters_kept(700, 7.0) > 100);
}

TEST_CASE("monitor panel: the controls share the title row when it fits")
{
    vss::gui::FakeStudioBackend backend;
    vss::gui::Pane pane(QStringLiteral("Monitor"));
    auto* panel = new vss::gui::MonitorPanel(backend);
    pane.set_body(panel);
    panel->attach_header(pane.header());
    panel->set_advanced(true);
    pane.resize(1400, 260);
    pane.show();
    QApplication::processEvents();

    QPushButton* button = nullptr;
    for (QPushButton* candidate : pane.findChildren<QPushButton*>())
    {
        if (candidate->text() == QStringLiteral("Export"))
            button = candidate;
    }
    REQUIRE(button != nullptr);
    // Wide: the controls are inside the header, on the title's row.
    REQUIRE(panel->controls_in_header());
    REQUIRE(pane.header()->isAncestorOf(button));
    REQUIRE(button->isVisible());

    // Narrow: they drop to a row under it, and stay visible and whole.
    pane.resize(500, 260);
    QApplication::processEvents();
    REQUIRE(!panel->controls_in_header());
    REQUIRE(!pane.header()->isAncestorOf(button));
    REQUIRE(button->isVisible());
    REQUIRE(button->geometry().right() <= panel->width());

    // Back to wide, and Simple mode takes them out of the header again.
    pane.resize(1400, 260);
    QApplication::processEvents();
    REQUIRE(panel->controls_in_header());
    panel->set_advanced(false);
    QApplication::processEvents();
    REQUIRE(!panel->controls_in_header());
    REQUIRE(!button->isVisible());
}

TEST_CASE("monitor: a bus fault is logged with the engine's sentence")
{
    vss::gui::FakeStudioBackend backend;
    vss::gui::MonitorPanel panel(backend);
    panel.resize(900, 240);
    panel.set_advanced(true);
    panel.show();
    QApplication::processEvents();

    vss::gui::gui_event fault;
    fault.kind = vss::event_kind::bus_fault;
    fault.endpoint = 2;
    fault.name = QStringLiteral("p1");
    fault.message = QStringLiteral("sent 8 bytes while p0 was sending");
    panel.handle_events({fault});
    QApplication::processEvents();

    QString logged;
    for (QPlainTextEdit* edit : panel.findChildren<QPlainTextEdit*>())
        logged += edit->toPlainText();
    REQUIRE(logged.contains(QStringLiteral("p1")));
    REQUIRE(logged.contains(QStringLiteral("bus")));
    REQUIRE(
        logged.contains(QStringLiteral("sent 8 bytes while p0 was sending")));
}

TEST_CASE("send: hex validation, CRLF and the fake backend")
{
    vss::gui::FakeStudioBackend backend;
    const auto id = backend.create_virtual_port(
        QStringLiteral("send-test"), vss::virtual_port_kind::pty, true);
    REQUIRE(id.has_value());
    vss::gui::SendPanel panel(backend);
    panel.set_selected_port(*id);

    auto* hex = panel.findChild<QCheckBox*>();
    for (QCheckBox* box : panel.findChildren<QCheckBox*>())
    {
        if (box->text() == QStringLiteral("Hex"))
            hex = box;
    }
    REQUIRE(hex != nullptr);
    hex->setChecked(true);
    panel.set_text(QStringLiteral("48 65"));
    QApplication::processEvents();
    panel.send_now();
    REQUIRE_EQ(backend.sent().size(), 1);
    REQUIRE_EQ(backend.sent().front(), QByteArrayLiteral("He\r\n"));

    panel.set_text(QStringLiteral("4G"));
    QApplication::processEvents();
    QPushButton* send = nullptr;
    for (QPushButton* button : panel.findChildren<QPushButton*>())
    {
        if (button->text() == QStringLiteral("Send"))
            send = button;
    }
    REQUIRE(send != nullptr);
    REQUIRE(!send->isEnabled());
    bool found_error = false;
    for (QLabel* label : panel.findChildren<QLabel*>())
    {
        if (label->text().contains(QStringLiteral("Hex needs pairs")))
            found_error = true;
    }
    REQUIRE(found_error);
}

namespace
{

/// Takes the choices of the Send panel out of the settings.
struct send_settings_guard
{
    send_settings_guard() { clear(); }
    ~send_settings_guard() { clear(); }
    send_settings_guard(const send_settings_guard&) = delete;
    send_settings_guard& operator=(const send_settings_guard&) = delete;

    static void clear()
    {
        QSettings settings;
        settings.remove(QStringLiteral("ui/sendEnding"));
        settings.remove(QStringLiteral("ui/sendChecksum"));
    }
};

QByteArray all_sent(const vss::gui::FakeStudioBackend& backend)
{
    QByteArray all;
    for (const QByteArray& piece : backend.sent())
        all += piece;
    return all;
}

} // namespace

TEST_CASE("send payload: the checksums have their published check values")
{
    using vss::gui::checksum_bytes;
    using vss::gui::checksum_kind;
    const QByteArray digits = QByteArrayLiteral("123456789");
    REQUIRE_EQ(vss::gui::crc16_modbus(digits), 0x4B37);
    // The request in the Modbus examples: read ten registers of unit 1.
    REQUIRE_EQ(checksum_bytes(checksum_kind::crc16_modbus,
                              QByteArray::fromHex("01030000000a")),
               QByteArray::fromHex("c5cd"));
    // 0x1DD is the sum of the digits; the low byte is kept.
    REQUIRE_EQ(checksum_bytes(checksum_kind::sum8, digits),
               QByteArray::fromHex("dd"));
    REQUIRE_EQ(checksum_bytes(checksum_kind::xor8, digits),
               QByteArray::fromHex("31"));
    REQUIRE(checksum_bytes(checksum_kind::none, digits).isEmpty());
}

TEST_CASE("send: the checksum goes before the line ending, and both choices "
          "are kept")
{
    using vss::gui::checksum_kind;
    using vss::gui::line_ending;
    const send_settings_guard guard;
    vss::gui::FakeStudioBackend backend;
    const auto id = backend.create_virtual_port(
        QStringLiteral("send-test"), vss::virtual_port_kind::pty, true);
    REQUIRE(id.has_value());
    vss::gui::SendPanel panel(backend);
    panel.set_advanced(true);
    panel.set_selected_port(*id);
    panel.set_text(QStringLiteral("AB"));
    REQUIRE(panel.preview_text().isEmpty());

    panel.set_line_ending(line_ending::cr);
    panel.set_checksum(checksum_kind::xor8);
    REQUIRE(panel.preview_text().contains(QStringLiteral("41 42 03 0D")));
    panel.send_now();
    REQUIRE_EQ(backend.sent().back(), QByteArrayLiteral("AB\x03\r"));

    panel.set_line_ending(line_ending::lf);
    panel.set_checksum(checksum_kind::none);
    panel.send_now();
    REQUIRE_EQ(backend.sent().back(), QByteArrayLiteral("AB\n"));
    panel.set_line_ending(line_ending::none);
    panel.set_checksum(checksum_kind::sum8);
    panel.send_now();
    REQUIRE_EQ(backend.sent().back(), QByteArray::fromHex("414283"));

    // A new panel has the choices. Simple mode shows no checksum and adds
    // none.
    vss::gui::SendPanel later(backend);
    later.set_selected_port(*id);
    later.set_text(QStringLiteral("AB"));
    later.send_now();
    REQUIRE_EQ(backend.sent().back(), QByteArrayLiteral("AB"));
    later.set_advanced(true);
    later.send_now();
    REQUIRE_EQ(backend.sent().back(), QByteArray::fromHex("414283"));
}

TEST_CASE("send: a file goes out whole and as it is, at the pace of the port")
{
    const send_settings_guard guard;
    QTemporaryDir directory;
    QByteArray content;
    for (int at = 0; at < 300'000; ++at)
        content.append(static_cast<char>(at * 31));
    const QString path = directory.filePath(QStringLiteral("image.bin"));
    {
        QFile file(path);
        REQUIRE(file.open(QIODevice::WriteOnly));
        REQUIRE_EQ(file.write(content), qint64{content.size()});
    }
    vss::gui::FakeStudioBackend backend;
    const auto id = backend.create_virtual_port(
        QStringLiteral("send-test"), vss::virtual_port_kind::pty, true);
    REQUIRE(id.has_value());
    vss::gui::SendPanel panel(backend);
    panel.set_advanced(true);
    panel.set_selected_port(*id);
    panel.set_text(QStringLiteral("x"));
    QStringList errors;
    QObject::connect(&panel, &vss::gui::SendPanel::error_message, &panel,
                     [&errors](const QString& text) { errors << text; });

    REQUIRE(panel.send_file(path));
    REQUIRE(!panel.send_file(path));
    panel.file_tick();
    const std::size_t pieces = backend.sent().size();
    REQUIRE_EQ(pieces, std::size_t{1});
    // The port is behind: nothing more is queued for it.
    backend.set_queued_bytes(1'000'000);
    for (int tick = 0; tick < 20; ++tick)
        panel.file_tick();
    REQUIRE_EQ(backend.sent().size(), pieces);
    // Typed bytes cannot land in the middle of the file.
    panel.send_now();
    REQUIRE_EQ(backend.sent().size(), pieces);

    backend.set_queued_bytes(0);
    for (int tick = 0; tick < 1000 && panel.sending_file(); ++tick)
        panel.file_tick();
    REQUIRE(!panel.sending_file());
    REQUIRE(panel.file_text().isEmpty());
    REQUIRE(all_sent(backend) == content);
    REQUIRE(errors.isEmpty());

    // Stop, a port that goes away, and files that cannot be sent.
    REQUIRE(panel.send_file(path));
    panel.file_tick();
    panel.stop_file();
    const std::size_t stopped = backend.sent().size();
    panel.file_tick();
    REQUIRE_EQ(backend.sent().size(), stopped);
    REQUIRE(!panel.send_file(directory.filePath(QStringLiteral("none"))));
    REQUIRE(!panel.send_file(directory.path()));
    REQUIRE_EQ(errors.size(), qsizetype{2});
    REQUIRE(panel.send_file(path));
    REQUIRE(static_cast<bool>(backend.remove_port(*id)));
    QApplication::processEvents();
    REQUIRE(!panel.sending_file());
    REQUIRE_EQ(errors.size(), qsizetype{3});
}

TEST_CASE("ports panel: selection stays in sync with the service")
{
    vss::gui::FakeStudioBackend backend;
    vss::gui::SelectionService selection;
    const auto first = backend.create_virtual_port(
        QStringLiteral("one"), vss::virtual_port_kind::pty, true);
    const auto second = backend.create_virtual_port(
        QStringLiteral("two"), vss::virtual_port_kind::pty, true);
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());

    vss::gui::PortsPanel panel(backend, selection);
    panel.resize(360, 300);
    panel.show();
    QApplication::processEvents();
    REQUIRE_EQ(selection.port(), *first);
    panel.select_port(*second);
    QApplication::processEvents();
    REQUIRE_EQ(selection.port(), *second);

    auto* list = panel.findChild<QListView*>();
    REQUIRE(list != nullptr);
    REQUIRE_EQ(list->model()->rowCount(), 2);
    panel.set_advanced(true);
    auto* table = panel.findChild<QTableView*>();
    REQUIRE(table != nullptr);
    REQUIRE_EQ(table->model()->rowCount(), 2);
}

TEST_CASE("ports panel: a refresh never changes the selection")
{
    vss::gui::FakeStudioBackend backend;
    vss::gui::SelectionService selection;
    const auto first = backend.create_virtual_port(
        QStringLiteral("one"), vss::virtual_port_kind::pty, true);
    const auto second = backend.create_virtual_port(
        QStringLiteral("two"), vss::virtual_port_kind::pty, true);
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    const auto link = backend.connect_ports(*first, *second, {});
    REQUIRE(link.has_value());

    vss::gui::PortsPanel panel(backend, selection);
    panel.resize(360, 300);
    panel.show();
    QApplication::processEvents();
    // The first port is selected once, when the setup first shows.
    REQUIRE_EQ(selection.port(), *first);

    // A link selected on the canvas: no port is selected, and traffic
    // counters changing leave it that way.
    selection.select_port(0);
    selection.select_link(*link);
    Q_EMIT backend.stats_changed();
    Q_EMIT backend.links_changed();
    Q_EMIT backend.ports_changed();
    QApplication::processEvents();
    REQUIRE_EQ(selection.port(), 0);
    REQUIRE_EQ(selection.link(), *link);

    // Nothing selected at all stays nothing selected.
    selection.clear();
    Q_EMIT backend.stats_changed();
    QApplication::processEvents();
    REQUIRE_EQ(selection.port(), 0);

    // A port the filter hides is still the selected port.
    panel.set_advanced(true);
    selection.select_port(*second);
    auto* filter = panel.findChild<QLineEdit*>();
    REQUIRE(filter != nullptr);
    filter->setText(QStringLiteral("one"));
    Q_EMIT backend.stats_changed();
    QApplication::processEvents();
    REQUIRE_EQ(selection.port(), *second);
}

TEST_CASE("ports panel: a removed selected port clears the selection")
{
    vss::gui::FakeStudioBackend backend;
    vss::gui::SelectionService selection;
    const auto first = backend.create_virtual_port(
        QStringLiteral("one"), vss::virtual_port_kind::pty, true);
    const auto second = backend.create_virtual_port(
        QStringLiteral("two"), vss::virtual_port_kind::pty, true);
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    vss::gui::PortsPanel panel(backend, selection);
    panel.select_port(*second);
    QApplication::processEvents();
    REQUIRE_EQ(selection.port(), *second);
    REQUIRE(backend.remove_port(*second).has_value());
    QApplication::processEvents();
    REQUIRE_EQ(selection.port(), 0);
}

namespace
{
void clear_ports_layout_settings();
}

TEST_CASE("ports panel: table columns resize, fit, stretch and persist")
{
    clear_ports_layout_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::SelectionService selection;
    REQUIRE(backend
                .create_virtual_port(QStringLiteral("one"),
                                     vss::virtual_port_kind::pty, true)
                .has_value());
    {
        vss::gui::PortsPanel panel(backend, selection);
        panel.resize(640, 300);
        panel.set_advanced(true);
        panel.show();
        QApplication::processEvents();
        QTableView* table = panel.table();
        QHeaderView* header = table->horizontalHeader();
        REQUIRE(table != nullptr);

        // Every column is user-resizable; the last takes the spare width.
        for (int column = 0; column < header->count(); ++column)
            REQUIRE_EQ(header->sectionResizeMode(column),
                       QHeaderView::Interactive);
        REQUIRE(header->stretchLastSection());
        REQUIRE(header->sectionsMovable());
        REQUIRE_EQ(header->minimumSectionSize(),
                   vss::gui::PortsPanel::kMinimumColumnWidth);
        int total = 0;
        for (int column = 0; column < header->count(); ++column)
            total += header->sectionSize(column);
        REQUIRE_EQ(total, table->viewport()->width());

        // The State chip's longest text fits at the default width.
        REQUIRE(header->sectionSize(1) >=
                vss::gui::PortDelegate::state_chip_width(
                    vss::gui::PortModel::tr("Waiting for program")));

        // A drag changes one column and leaves the others alone.
        const int rx_before = header->sectionSize(2);
        header->resizeSection(1, 220);
        REQUIRE_EQ(header->sectionSize(1), 220);
        REQUIRE_EQ(header->sectionSize(2), rx_before);

        // Keyboard: Right selects the column, Ctrl+Alt+Right widens it.
        table->setFocus();
        table->setCurrentIndex(table->model()->index(0, 2));
        QKeyEvent widen(QEvent::KeyPress, Qt::Key_Right,
                        Qt::ControlModifier | Qt::AltModifier);
        QApplication::sendEvent(table, &widen);
        REQUIRE_EQ(header->sectionSize(2), rx_before + 16);
        QKeyEvent narrow(QEvent::KeyPress, Qt::Key_Left,
                         Qt::ControlModifier | Qt::AltModifier);
        for (int i = 0; i < 20; ++i)
            QApplication::sendEvent(table, &narrow);
        REQUIRE_EQ(header->sectionSize(2),
                   vss::gui::PortsPanel::kMinimumColumnWidth);
        header->resizeSection(2, 200);
        QKeyEvent fit(QEvent::KeyPress, Qt::Key_0,
                      Qt::ControlModifier | Qt::AltModifier);
        QApplication::sendEvent(table, &fit);
        REQUIRE(header->sectionSize(2) < 200);
        REQUIRE(header->sectionSize(2) >=
                vss::gui::PortsPanel::kMinimumColumnWidth);

        panel.save_column_layout();
    }

    // A new panel starts with the saved widths.
    vss::gui::PortsPanel again(backend, selection);
    again.set_advanced(true);
    REQUIRE_EQ(again.table()->horizontalHeader()->sectionSize(1), 220);
    clear_ports_layout_settings();
}

namespace
{

void clear_ports_layout_settings()
{
    QSettings settings;
    settings.remove(QStringLiteral("ui/portsColumnWidths"));
    settings.remove(QStringLiteral("ui/portsColumnsShown"));
    settings.remove(QStringLiteral("ui/portsColumnOrder"));
    settings.remove(QStringLiteral("ui/portsSortColumn"));
    settings.remove(QStringLiteral("ui/portsSortDescending"));
}

} // namespace

TEST_CASE("ports panel: updates keep the table's scroll, current cell and "
          "selection")
{
    clear_ports_layout_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::SelectionService selection;
    const auto first = backend.create_virtual_port(
        QStringLiteral("one"), vss::virtual_port_kind::pty, true);
    const auto second = backend.create_virtual_port(
        QStringLiteral("two"), vss::virtual_port_kind::pty, true);
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());

    vss::gui::PortsPanel panel(backend, selection);
    panel.resize(420, 300);
    panel.set_advanced(true);
    for (int column = vss::gui::PortModel::kind_column;
         column < vss::gui::PortModel::column_count; ++column)
        panel.set_column_visible(column, true);
    panel.show();
    QApplication::processEvents();

    QTableView* table = panel.table();
    QScrollBar* across = table->horizontalScrollBar();
    REQUIRE(across->maximum() > 0);
    panel.select_port(*second);
    table->setCurrentIndex(table->model()->index(1, 4));
    QApplication::processEvents();
    across->setValue(across->maximum());
    const int scrolled = across->value();
    REQUIRE(scrolled > 0);

    // A state change, a counter change and a filter change all redraw the
    // table; none takes the view back to the first column.
    int resets = 0;
    QObject::connect(table->model(), &QAbstractItemModel::modelReset,
                     [&resets] { ++resets; });
    std::vector<int> changed_rows;
    QObject::connect(table->model(), &QAbstractItemModel::dataChanged,
                     [&changed_rows](const QModelIndex& top,
                                     const QModelIndex& bottom)
                     {
                         for (int row = top.row(); row <= bottom.row(); ++row)
                             changed_rows.push_back(row);
                     });
    backend.set_peer_state(*first, vss::gui::peer_state::open);
    QApplication::processEvents();
    REQUIRE_EQ(across->value(), scrolled);
    REQUIRE_EQ(resets, 0);
    // Only the first row is told it changed.
    REQUIRE(!changed_rows.empty());
    for (const int row : changed_rows)
        REQUIRE_EQ(row, 0);

    REQUIRE(backend.send(*first, QByteArrayLiteral("hello")).has_value());
    Q_EMIT backend.stats_changed();
    Q_EMIT backend.stats_changed();
    QApplication::processEvents();
    REQUIRE_EQ(across->value(), scrolled);
    REQUIRE_EQ(resets, 0);
    REQUIRE_EQ(selection.port(), *second);
    REQUIRE_EQ(table->currentIndex().row(), 1);
    REQUIRE_EQ(table->currentIndex().column(), 4);

    // Even a reset (a filter change) leaves the scroll where it was.
    panel.filter_edit()->setText(QStringLiteral("o"));
    QApplication::processEvents();
    REQUIRE_EQ(across->value(), scrolled);
    REQUIRE_EQ(panel.filter_edit()->text(), QStringLiteral("o"));
    clear_ports_layout_settings();
}

TEST_CASE("ports panel: the filter box is a full height input and Escape "
          "clears it")
{
    clear_ports_layout_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::SelectionService selection;
    const auto add_port = [&backend](int number)
    {
        REQUIRE(backend
                    .create_virtual_port(QStringLiteral("port%1").arg(number),
                                         vss::virtual_port_kind::pty, true)
                    .has_value());
        QApplication::processEvents();
    };
    for (int number = 1; number <= 5; ++number)
        add_port(number);
    vss::gui::PortsPanel panel(backend, selection);
    panel.resize(360, 300);
    panel.set_advanced(true);
    panel.show();
    QApplication::processEvents();

    // A few ports need no filter.
    QLineEdit* filter = panel.filter_edit();
    REQUIRE(filter != nullptr);
    REQUIRE(!filter->isVisible());
    add_port(6);
    REQUIRE(filter->isVisible());
    // As tall as any input (the style sheet's 30 px), never under the 24 px
    // target, and with no margins of its own squeezing the text area.
    REQUIRE(filter->height() >= 30);
    REQUIRE(filter->contentsMargins().isNull());

    // The clear button sits inside the box, vertically centred.
    filter->setText(QStringLiteral("zzz"));
    QApplication::processEvents();
    QToolButton* clear = filter->findChild<QToolButton*>();
    REQUIRE(clear != nullptr);
    REQUIRE(clear->isVisible());
    REQUIRE(clear->height() >= 24);
    REQUIRE(filter->rect().contains(clear->geometry()));
    REQUIRE(std::abs(clear->geometry().center().y() -
                     filter->rect().center().y()) <= 1);

    filter->setFocus();
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(filter, &escape);
    QApplication::processEvents();
    REQUIRE(filter->text().isEmpty());
    REQUIRE_EQ(panel.table()->model()->rowCount(), 6);

    // The dark theme and larger text keep the box as tall as its text needs.
    vss::gui::Theme& theme = vss::gui::Theme::instance();
    theme.set_mode(vss::gui::theme_mode::dark);
    QFont big = filter->font();
    big.setPointSizeF(big.pointSizeF() * 2);
    filter->setFont(big);
    QApplication::processEvents();
    REQUIRE(filter->height() >= 30);
    REQUIRE(filter->height() >= QFontMetrics(big).height());
    theme.set_mode(vss::gui::theme_mode::light);
    QApplication::processEvents();
}

TEST_CASE("ports panel: extra columns show what is known and a dash otherwise")
{
    vss::gui::port_view device;
    device.id = 1;
    device.name = QStringLiteral("device");
    device.path = QStringLiteral("COM3");
    device.kind = vss::endpoint_kind::physical;
    device.serial.baud_rate = 9600;
    device.serial.flow_control = vss::flow_control_mode::hardware;
    device.stats.errors = 3;

    using vss::gui::PortModel;
    REQUIRE_EQ(PortModel::cell_text(device, PortModel::kind_column),
               PortModel::tr("Serial port"));
    REQUIRE_EQ(PortModel::cell_text(device, PortModel::address_column),
               QStringLiteral("COM3"));
    REQUIRE_EQ(PortModel::cell_text(device, PortModel::settings_column),
               QStringLiteral("9600 8N1"));
    REQUIRE_EQ(PortModel::cell_text(device, PortModel::baud_column),
               QStringLiteral("9600"));
    REQUIRE_EQ(PortModel::cell_text(device, PortModel::data_bits_column),
               QStringLiteral("8"));
    REQUIRE_EQ(PortModel::cell_text(device, PortModel::parity_column),
               PortModel::tr("None"));
    REQUIRE_EQ(PortModel::cell_text(device, PortModel::stop_bits_column),
               QStringLiteral("1"));
    REQUIRE_EQ(PortModel::cell_text(device, PortModel::flow_control_column),
               PortModel::tr("RTS/CTS"));
    REQUIRE_EQ(PortModel::cell_text(device, PortModel::errors_column),
               QStringLiteral("3"));
    // No delay is known until data passed.
    REQUIRE_EQ(PortModel::cell_text(device, PortModel::delay_column),
               QStringLiteral("–"));
    device.stats.worst_delay = std::chrono::microseconds(1500);
    REQUIRE_EQ(PortModel::cell_text(device, PortModel::delay_column),
               QStringLiteral("1.5 ms"));

    // A virtual port nobody has opened has no settings the engine knows; a
    // program that set only a baud rate gives only that.
    vss::gui::port_view virtual_port;
    virtual_port.id = 2;
    virtual_port.name = QStringLiteral("virtual");
    const QString dash = QStringLiteral("–");
    for (const int column :
         {static_cast<int>(PortModel::address_column),
          static_cast<int>(PortModel::settings_column),
          static_cast<int>(PortModel::baud_column),
          static_cast<int>(PortModel::data_bits_column),
          static_cast<int>(PortModel::parity_column),
          static_cast<int>(PortModel::stop_bits_column),
          static_cast<int>(PortModel::flow_control_column)})
        REQUIRE_EQ(PortModel::cell_text(virtual_port, column), dash);
    vss::line_format format;
    format.baud_rate = 19200;
    format.framing_known = false;
    virtual_port.peer_format = format;
    REQUIRE_EQ(PortModel::cell_text(virtual_port, PortModel::baud_column),
               QStringLiteral("19200"));
    REQUIRE_EQ(PortModel::cell_text(virtual_port, PortModel::parity_column),
               dash);
    REQUIRE_EQ(
        PortModel::cell_text(virtual_port, PortModel::flow_control_column),
        dash);

    // Network ends: a listener reports its clients, a client does not.
    vss::gui::port_view network;
    network.id = 3;
    network.kind = vss::endpoint_kind::tcp;
    REQUIRE_EQ(PortModel::kind_text(network),
               PortModel::tr("Network client (TCP)"));
    network.clients = 0;
    REQUIRE_EQ(PortModel::kind_text(network),
               PortModel::tr("Network server (TCP)"));
}

TEST_CASE("ports panel: columns can be moved and hidden and are remembered")
{
    clear_ports_layout_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::SelectionService selection;
    REQUIRE(backend
                .create_virtual_port(QStringLiteral("one"),
                                     vss::virtual_port_kind::pty, true)
                .has_value());
    using vss::gui::PortModel;
    {
        vss::gui::PortsPanel panel(backend, selection);
        panel.resize(700, 300);
        panel.set_advanced(true);
        panel.show();
        QApplication::processEvents();
        QTableView* table = panel.table();
        QHeaderView* header = table->horizontalHeader();

        // The five usual columns show and the rest are offered.
        for (int column = 0; column < PortModel::column_count; ++column)
            REQUIRE_EQ(table->isColumnHidden(column),
                       column > PortModel::dropped_column);

        panel.set_column_visible(PortModel::settings_column, true);
        panel.set_column_visible(PortModel::dropped_column, false);
        // The Port column cannot be hidden.
        panel.set_column_visible(PortModel::port_column, false);
        REQUIRE(!table->isColumnHidden(PortModel::port_column));
        header->moveSection(header->visualIndex(PortModel::settings_column),
                            1);
        header->resizeSection(PortModel::settings_column, 150);
        REQUIRE_EQ(header->logicalIndex(1),
                   static_cast<int>(PortModel::settings_column));

        // Ctrl+Alt+Shift+Right moves the column the cursor is in.
        table->setFocus();
        table->setCurrentIndex(
            table->model()->index(0, PortModel::settings_column));
        QKeyEvent move(QEvent::KeyPress, Qt::Key_Right,
                       Qt::ControlModifier | Qt::AltModifier |
                           Qt::ShiftModifier);
        QApplication::sendEvent(table, &move);
        REQUIRE_EQ(header->visualIndex(PortModel::settings_column), 2);

        panel.save_column_layout();
    }

    vss::gui::PortsPanel again(backend, selection);
    again.set_advanced(true);
    QTableView* table = again.table();
    QHeaderView* header = table->horizontalHeader();
    REQUIRE(!table->isColumnHidden(PortModel::settings_column));
    REQUIRE(table->isColumnHidden(PortModel::dropped_column));
    REQUIRE_EQ(header->visualIndex(PortModel::settings_column), 2);
    REQUIRE_EQ(header->sectionSize(PortModel::settings_column), 150);

    // Reset puts everything back.
    again.reset_columns();
    for (int column = 0; column < PortModel::column_count; ++column)
    {
        REQUIRE_EQ(header->visualIndex(column), column);
        REQUIRE_EQ(table->isColumnHidden(column),
                   column > PortModel::dropped_column);
    }
    clear_ports_layout_settings();
}

TEST_CASE("ports panel: state sorts failed, waiting, up, idle, stopped last")
{
    using vss::gui::PortModel;
    const auto make = [](vss::endpoint_id id, const char* name)
    {
        vss::gui::port_view port;
        port.id = id;
        port.name = QString::fromLatin1(name);
        return port;
    };
    vss::gui::port_view closed = make(1, "closed");
    vss::gui::port_view stopped = make(2, "stopped");
    stopped.stopped = true;
    vss::gui::port_view failed = make(3, "failed");
    failed.state = vss::endpoint_state::failed;
    vss::gui::port_view waiting = make(4, "waiting");
    waiting.open = true;
    waiting.peer = vss::gui::peer_state::not_open;
    vss::gui::port_view connected = make(5, "connected");
    connected.open = true;
    connected.peer = vss::gui::peer_state::open;
    vss::gui::port_view open = make(6, "open");
    open.open = true;

    REQUIRE(PortModel::state_rank(failed) < PortModel::state_rank(waiting));
    REQUIRE(PortModel::state_rank(waiting) < PortModel::state_rank(open));
    REQUIRE(PortModel::state_rank(open) < PortModel::state_rank(connected));
    REQUIRE(PortModel::state_rank(connected) < PortModel::state_rank(closed));
    REQUIRE(PortModel::state_rank(closed) < PortModel::state_rank(stopped));
    // A paused port sorts next to a stopped one, before it.
    vss::gui::port_view paused = make(7, "paused");
    paused.paused = true;
    REQUIRE(PortModel::state_rank(closed) < PortModel::state_rank(paused));
    REQUIRE(PortModel::state_rank(paused) < PortModel::state_rank(stopped));
    REQUIRE(PortModel::state_kind(paused) ==
            vss::gui::port_state_kind::paused);
    REQUIRE_EQ(PortModel::state_text(paused), QStringLiteral("Paused"));
    // Stopped is a plain closed chip, as the Inspector shows it.
    REQUIRE(PortModel::state_kind(stopped) ==
            vss::gui::port_state_kind::closed);

    PortModel model;
    model.set_snapshot({closed, stopped, failed, waiting, connected, open}, {});
    const auto names = [&model]
    {
        QStringList list;
        for (int row = 0; row < model.rowCount(); ++row)
            list << model.index(row, PortModel::port_column).data().toString();
        return list;
    };
    // The engine's order until a column is chosen.
    REQUIRE_EQ(names().join(QLatin1Char(' ')),
               QStringLiteral("closed stopped failed waiting connected open"));
    model.set_sort(PortModel::state_column, Qt::AscendingOrder);
    REQUIRE_EQ(names().join(QLatin1Char(' ')),
               QStringLiteral("failed waiting open connected closed stopped"));
    model.set_sort(PortModel::state_column, Qt::DescendingOrder);
    REQUIRE_EQ(names().join(QLatin1Char(' ')),
               QStringLiteral("stopped closed connected open waiting failed"));
    model.set_sort(-1, Qt::AscendingOrder);
    REQUIRE_EQ(names().join(QLatin1Char(' ')),
               QStringLiteral("closed stopped failed waiting connected open"));
}

TEST_CASE("ports panel: a value the engine does not know sorts last either way")
{
    using vss::gui::PortModel;
    vss::gui::port_view slow;
    slow.id = 1;
    slow.name = QStringLiteral("slow");
    slow.kind = vss::endpoint_kind::physical;
    slow.serial.baud_rate = 9600;
    vss::gui::port_view fast = slow;
    fast.id = 2;
    fast.name = QStringLiteral("fast");
    fast.serial.baud_rate = 115200;
    vss::gui::port_view unknown;
    unknown.id = 3;
    unknown.name = QStringLiteral("unknown");

    PortModel model;
    model.set_snapshot({unknown, fast, slow}, {});
    const auto first_and_last = [&model]
    {
        return model.index(0, PortModel::port_column).data().toString() +
               QLatin1Char(' ') +
               model.index(2, PortModel::port_column).data().toString();
    };
    // Numbers sort as numbers, not as text.
    model.set_sort(PortModel::baud_column, Qt::AscendingOrder);
    REQUIRE_EQ(first_and_last(), QStringLiteral("slow unknown"));
    model.set_sort(PortModel::baud_column, Qt::DescendingOrder);
    REQUIRE_EQ(first_and_last(), QStringLiteral("fast unknown"));
}

TEST_CASE("ports panel: sorting keeps the selection and the scroll while "
          "counters change")
{
    clear_ports_layout_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::SelectionService selection;
    const auto first = backend.create_virtual_port(
        QStringLiteral("one"), vss::virtual_port_kind::pty, true);
    const auto second = backend.create_virtual_port(
        QStringLiteral("two"), vss::virtual_port_kind::pty, true);
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    {
        vss::gui::PortsPanel panel(backend, selection);
        panel.resize(420, 300);
        panel.set_advanced(true);
        for (int column = vss::gui::PortModel::kind_column;
             column < vss::gui::PortModel::column_count; ++column)
            panel.set_column_visible(column, true);
        panel.show();
        QApplication::processEvents();
        QTableView* table = panel.table();
        QHeaderView* header = table->horizontalHeader();
        REQUIRE(header->sectionsClickable());
        REQUIRE(header->isSortIndicatorShown());

        // Biggest TX first: "one" has sent nothing, so "two" leads once it
        // sends, and the selected port follows its row.
        panel.select_port(*first);
        panel.sort_by(vss::gui::PortModel::tx_column, Qt::DescendingOrder);
        REQUIRE_EQ(header->sortIndicatorSection(),
                   static_cast<int>(vss::gui::PortModel::tx_column));
        REQUIRE_EQ(header->sortIndicatorOrder(), Qt::DescendingOrder);
        QScrollBar* across = table->horizontalScrollBar();
        across->setValue(across->maximum());
        const int scrolled = across->value();
        REQUIRE(scrolled > 0);
        int resets = 0;
        QObject::connect(table->model(), &QAbstractItemModel::modelReset,
                         [&resets] { ++resets; });

        REQUIRE(backend.send(*second, QByteArrayLiteral("hello")).has_value());
        Q_EMIT backend.stats_changed();
        QApplication::processEvents();
        REQUIRE_EQ(table->model()->index(0, 0).data().toString(),
                   QStringLiteral("two"));
        REQUIRE_EQ(selection.port(), *first);
        REQUIRE_EQ(table->currentIndex().row(), 1);
        REQUIRE_EQ(across->value(), scrolled);
        REQUIRE_EQ(resets, 0);

        // The choice is kept for the next start.
        panel.sort_by(vss::gui::PortModel::rx_column, Qt::AscendingOrder);
    }
    vss::gui::PortsPanel again(backend, selection);
    again.set_advanced(true);
    REQUIRE_EQ(again.table()->horizontalHeader()->sortIndicatorSection(),
               static_cast<int>(vss::gui::PortModel::rx_column));
    again.sort_by(-1, Qt::AscendingOrder);
    REQUIRE_EQ(again.table()->horizontalHeader()->sortIndicatorSection(), -1);

    // The keyboard: Ctrl+Alt+S goes ascending, descending, then unsorted.
    again.show();
    again.table()->setFocus();
    again.table()->setCurrentIndex(
        again.table()->model()->index(0, vss::gui::PortModel::state_column));
    QKeyEvent sort(QEvent::KeyPress, Qt::Key_S,
                   Qt::ControlModifier | Qt::AltModifier);
    QApplication::sendEvent(again.table(), &sort);
    REQUIRE_EQ(again.table()->horizontalHeader()->sortIndicatorSection(),
               static_cast<int>(vss::gui::PortModel::state_column));
    REQUIRE_EQ(again.table()->horizontalHeader()->sortIndicatorOrder(),
               Qt::AscendingOrder);
    QApplication::sendEvent(again.table(), &sort);
    REQUIRE_EQ(again.table()->horizontalHeader()->sortIndicatorOrder(),
               Qt::DescendingOrder);
    QApplication::sendEvent(again.table(), &sort);
    REQUIRE_EQ(again.table()->horizontalHeader()->sortIndicatorSection(), -1);
    clear_ports_layout_settings();
}

TEST_CASE("ports panel: review pictures with the extra columns")
{
    // For a person to look at, never committed: written only when
    // VSS_PORTS_SHOT_DIR names a directory.
    const QString directory = qEnvironmentVariable("VSS_PORTS_SHOT_DIR");
    if (directory.isEmpty())
        return;
    clear_ports_layout_settings();
    vss::gui::FakeStudioBackend backend;
    vss::gui::SelectionService selection;
    const auto one = backend.create_virtual_port(
        QStringLiteral("onetouch"), vss::virtual_port_kind::pty, true);
    REQUIRE(one.has_value());
    REQUIRE(backend
                .create_virtual_port(QStringLiteral("port-2"),
                                     vss::virtual_port_kind::pty, true)
                .has_value());
    REQUIRE(backend
                .attach_serial(QStringLiteral("held"), QStringLiteral("COM41"),
                               vss::serial_settings{}, true)
                .has_value());
    REQUIRE(backend.send(*one, QByteArrayLiteral("hello")).has_value());

    vss::gui::PortsPanel panel(backend, selection);
    panel.resize(1000, 260);
    panel.set_advanced(true);
    for (int column = vss::gui::PortModel::kind_column;
         column < vss::gui::PortModel::column_count; ++column)
        panel.set_column_visible(column, true);
    panel.filter_edit()->setText(QStringLiteral("o"));
    panel.show();
    QApplication::processEvents();
    REQUIRE(QDir().mkpath(directory));
    REQUIRE(panel.grab().save(
        QDir(directory).filePath(QStringLiteral("ports-columns-light.png"))));
    vss::gui::Theme::instance().set_mode(vss::gui::theme_mode::dark);
    QApplication::processEvents();
    REQUIRE(panel.grab().save(
        QDir(directory).filePath(QStringLiteral("ports-columns-dark.png"))));
    vss::gui::Theme::instance().set_mode(vss::gui::theme_mode::light);
    QApplication::processEvents();
    clear_ports_layout_settings();
}

TEST_CASE("ports panel: ports another program made are named, not shown")
{
    vss::gui::FakeStudioBackend backend;
    vss::gui::SelectionService selection;
    vss::gui::PortsPanel panel(backend, selection);
    panel.resize(360, 300);
    panel.show();
    QApplication::processEvents();
    REQUIRE(panel.other_program_note() != nullptr);
    REQUIRE(panel.other_program_note()->isHidden());

    vss::gui::device_view driver;
    driver.path = QStringLiteral("COM41");
    driver.hardware_id = QStringLiteral("VSSCOM\\PORT");
    driver.virtual_device = true;
    backend.set_devices({driver});

    // A change to the set of ports looks again at once.
    const auto created = backend.create_virtual_port(
        QStringLiteral("one"), vss::virtual_port_kind::loopback, true);
    REQUIRE(created.has_value());
    QApplication::processEvents();
    REQUIRE(!panel.other_program_note()->isHidden());
    REQUIRE(panel.other_program_note()->text().contains(
        QStringLiteral("Another program made COM41.")));
    REQUIRE_EQ(panel.other_program_note()->accessibleName(),
               panel.other_program_note()->text());
    auto* list = panel.findChild<QListView*>();
    REQUIRE(list != nullptr);
    REQUIRE_EQ(list->model()->rowCount(), 1);

    // Once this studio holds that port, it is no longer another program's.
    const auto attached =
        backend.attach_serial(QStringLiteral("held"), QStringLiteral("COM41"),
                              vss::serial_settings{}, true);
    REQUIRE(attached.has_value());
    QApplication::processEvents();
    REQUIRE(panel.other_program_note()->isHidden());
}

TEST_CASE("monitor panel: exact empty state and no row widgets")
{
    vss::gui::FakeStudioBackend backend;
    vss::gui::MonitorPanel panel(backend);
    panel.resize(900, 240);
    panel.show();
    QApplication::processEvents();
    bool empty = false;
    for (QLabel* label : panel.findChildren<QLabel*>())
    {
        if (label->text() ==
            QStringLiteral("No traffic yet. Send some bytes, or open the "
                           "port in a program."))
            empty = true;
    }
    REQUIRE(empty);
    auto* table = panel.findChild<QTableView*>();
    REQUIRE(table != nullptr);
    REQUIRE(table->viewport()->findChildren<QWidget*>().isEmpty());
    panel.set_advanced(true);
    QApplication::processEvents();
    REQUIRE(!panel.findChildren<QComboBox*>().isEmpty());
}

namespace
{

QPushButton* find_text_button(QWidget& parent, const QString& text)
{
    for (QPushButton* button : parent.findChildren<QPushButton*>())
    {
        if (button->text() == text)
            return button;
    }
    return nullptr;
}

} // namespace

TEST_CASE("inspector: a network client shows its connection")
{
    vss::gui::FakeStudioBackend backend;
    const auto id = backend.create_virtual_port(
        QStringLiteral("client"), vss::virtual_port_kind::loopback, true);
    REQUIRE(id.has_value());
    vss::gui::connection_view connection;
    connection.target = QStringLiteral("tcp://10.0.0.9:9001");
    connection.phase = vss::gui::connect_phase::failed;
    connection.reason = QStringLiteral("Connection refused");
    connection.attempts = 1;
    backend.set_connection(*id, connection);
    vss::gui::InspectorPanel panel(backend);
    panel.set_selected_port(*id);
    QApplication::processEvents();

    const auto value_of = [&panel](const QString& name)
    {
        for (QLabel* label : panel.findChildren<QLabel*>())
        {
            if (label->accessibleName() == name &&
                label->objectName() ==
                    QStringLiteral("inspectorConnectionValue") &&
                !label->parentWidget()->isHidden())
                return label->text();
        }
        return QStringLiteral("<missing>");
    };
    const QString missing = QStringLiteral("<missing>");
    // The address stands under the name, in words.
    bool address = false;
    for (QLabel* label : panel.findChildren<QLabel*>())
    {
        if (label->text() == QStringLiteral("TCP, 10.0.0.9 port 9001"))
            address = true;
    }
    REQUIRE(address);
    REQUIRE_EQ(value_of(QStringLiteral("Connected")), missing);
    REQUIRE_EQ(value_of(QStringLiteral("Tries since")), QStringLiteral("1"));
    REQUIRE_EQ(value_of(QStringLiteral("Last error")),
               QStringLiteral("Connection refused"));

    connection.phase = vss::gui::connect_phase::connected;
    connection.connected_at = QDateTime::currentDateTime();
    connection.reconnects = 2;
    backend.set_connection(*id, connection);
    QApplication::processEvents();
    REQUIRE(value_of(QStringLiteral("Connected")) != missing);
    REQUIRE_EQ(value_of(QStringLiteral("Tries since")), missing);
    REQUIRE_EQ(value_of(QStringLiteral("Reconnects")), QStringLiteral("2"));
    // The last error stays after the connection is back.
    REQUIRE_EQ(value_of(QStringLiteral("Last error")),
               QStringLiteral("Connection refused"));

    // The section is there in every state, never an empty panel.
    for (const auto phase : {vss::gui::connect_phase::connecting,
                             vss::gui::connect_phase::failed,
                             vss::gui::connect_phase::retrying,
                             vss::gui::connect_phase::connected})
    {
        connection.phase = phase;
        backend.set_connection(*id, connection);
        QApplication::processEvents();
        REQUIRE(value_of(QStringLiteral("Last error")) != missing);
    }

    // A flapping connection: the code, and the last events with their times.
    connection.phase = vss::gui::connect_phase::retrying;
    connection.connected_at = {};
    connection.error_code = QStringLiteral("system:10061");
    connection.next_try_at = QDateTime::currentDateTime().addSecs(4);
    const QDateTime day(QDate(2026, 5, 4), QTime(8, 0));
    connection.history = {
        {day, vss::gui::connection_text::event_connected()},
        {day.addSecs(3725), vss::gui::connection_text::event_lost()}};
    backend.set_connection(*id, connection);
    QApplication::processEvents();
    REQUIRE_EQ(value_of(QStringLiteral("Last error")),
               QStringLiteral("Connection refused (system:10061)"));
    REQUIRE_EQ(value_of(QStringLiteral("Was up for")),
               QStringLiteral("1 h 2 min"));
    REQUIRE_EQ(value_of(QStringLiteral("08:00:00")),
               vss::gui::connection_text::event_connected());
    REQUIRE_EQ(value_of(QStringLiteral("09:02:05")),
               vss::gui::connection_text::event_lost());
    // The note says when it was lost and when Studio tries again.
    bool lost = false;
    for (QLabel* label : panel.findChildren<QLabel*>())
    {
        if (label->text() ==
            QStringLiteral("The connection was lost at 09:02:05"))
            lost = true;
    }
    REQUIRE(lost);
}

TEST_CASE("chips: the Inspector's state chip is the Ports table's chip")
{
    using vss::gui::StatusChip;
    const QStringList texts = {QStringLiteral("Open"),
                               QStringLiteral("Failed"),
                               QStringLiteral("Stopped"),
                               QStringLiteral("Waiting for program")};
    const StatusChip::kind kinds[] = {
        StatusChip::kind::open,   StatusChip::kind::waiting,
        StatusChip::kind::closed, StatusChip::kind::failed,
        StatusChip::kind::fixture};
    for (const auto mode :
         {vss::gui::theme_mode::light, vss::gui::theme_mode::dark})
    {
        vss::gui::Theme::instance().set_mode(mode);
        for (const QString& text : texts)
        {
            for (const auto kind : kinds)
            {
                StatusChip chip(text, kind);
                chip.set_small(true);
                // Same width as the table gives it, and its height.
                REQUIRE_EQ(chip.sizeHint().width(),
                           vss::gui::PortDelegate::state_chip_width(text));
                REQUIRE_EQ(chip.sizeHint().height(),
                           StatusChip::chip_height(true));
                // The widget draws what the shared code draws. Both go onto
                // an opaque image of the widget's own background. Everything
                // but the text must match to the pixel. The text may differ
                // in the colour fringes of sub-pixel antialiasing, whose
                // order the widget path takes from the screen and a plain
                // painter from the font settings, so there it must put ink
                // on the same pixels, close in colour.
                chip.resize(chip.sizeHint());
                const QColor background = chip.palette().window().color();
                QImage widget_image(chip.size(), QImage::Format_RGB32);
                widget_image.fill(background);
                chip.render(&widget_image);
                QImage shared_image(chip.size(), QImage::Format_RGB32);
                shared_image.fill(background);
                {
                    QPainter painter(&shared_image);
                    StatusChip::paint(&painter, QRect(QPoint(0, 0), chip.size()),
                                      text, kind);
                }
                const int text_left =
                    chip.width() - 12 -
                    QFontMetrics(StatusChip::chip_font())
                        .horizontalAdvance(text);
                for (int y = 0; y < widget_image.height(); ++y)
                {
                    for (int x = 0; x < widget_image.width(); ++x)
                    {
                        const QRgb mine = widget_image.pixel(x, y);
                        const QRgb theirs = shared_image.pixel(x, y);
                        if (x < text_left - 1)
                        {
                            REQUIRE_EQ(mine, theirs);
                            continue;
                        }
                        // In the text area: the same brightness to within
                        // the fringe, whatever its colour order.
                        const int bright_mine =
                            qRed(mine) + qGreen(mine) + qBlue(mine);
                        const int bright_theirs =
                            qRed(theirs) + qGreen(theirs) + qBlue(theirs);
                        REQUIRE(std::abs(bright_mine - bright_theirs) <= 96);
                    }
                }
            }
        }
    }
    vss::gui::Theme::instance().set_mode(vss::gui::theme_mode::light);

    // The Inspector's chip is the small one, the table's height.
    vss::gui::FakeStudioBackend backend;
    const auto id = backend.create_virtual_port(
        QStringLiteral("chip-test"), vss::virtual_port_kind::loopback, true);
    REQUIRE(id.has_value());
    vss::gui::InspectorPanel panel(backend);
    panel.set_selected_port(*id);
    QApplication::processEvents();
    const auto* chip = dynamic_cast<StatusChip*>(
        panel.findChild<QWidget*>(QStringLiteral("inspectorStateChip")));
    REQUIRE(chip != nullptr);
    REQUIRE(chip->is_small());
}

TEST_CASE("inspector: Stop and Start for a port made from an address")
{
    vss::gui::FakeStudioBackend backend;
    vss::gui::capabilities caps = backend.caps();
    caps.port_stop = true;
    backend.set_capabilities(caps);
    const auto id = backend.create_virtual_port(
        QStringLiteral("client"), vss::virtual_port_kind::loopback, true);
    REQUIRE(id.has_value());
    vss::gui::InspectorPanel panel(backend);
    panel.set_selected_port(*id);
    QApplication::processEvents();
    const auto button = [&panel]
    { return panel.findChild<QPushButton*>(
          QStringLiteral("inspectorRunButton")); };
    REQUIRE(button() != nullptr);
    // A port with no address has no button.
    REQUIRE(button()->isHidden());

    backend.set_stoppable(*id, true);
    panel.refresh();
    REQUIRE(!button()->isHidden());
    REQUIRE_EQ(button()->text(), QStringLiteral("Stop"));

    vss::endpoint_id asked = 0;
    bool asked_run = true;
    QObject::connect(&panel, &vss::gui::InspectorPanel::run_requested,
                     [&](vss::endpoint_id port, bool run)
                     {
                         asked = port;
                         asked_run = run;
                     });
    button()->click();
    REQUIRE_EQ(asked, *id);
    REQUIRE(!asked_run);

    REQUIRE(backend.set_port_running(*id, false));
    panel.refresh();
    REQUIRE_EQ(button()->text(), QStringLiteral("Start"));
    const auto stopped = backend.port(*id);
    REQUIRE(stopped);
    REQUIRE_EQ(vss::gui::PortModel::state_text(*stopped),
               QStringLiteral("Stopped"));
    REQUIRE(vss::gui::PortModel::state_kind(*stopped) ==
            vss::gui::port_state_kind::closed);
    button()->click();
    REQUIRE(asked_run);

    // Without the capability there is no button, whatever the port is.
    caps.port_stop = false;
    backend.set_capabilities(caps);
    panel.refresh();
    REQUIRE(button()->isHidden());
}

TEST_CASE("inspector: Pause and Resume for a port made from an address")
{
    vss::gui::FakeStudioBackend backend;
    vss::gui::capabilities caps = backend.caps();
    caps.port_stop = true;
    caps.port_pause = true;
    backend.set_capabilities(caps);
    const auto id = backend.create_virtual_port(
        QStringLiteral("client"), vss::virtual_port_kind::loopback, true);
    REQUIRE(id.has_value());
    backend.set_stoppable(*id, true);
    vss::gui::InspectorPanel panel(backend);
    panel.set_selected_port(*id);
    QApplication::processEvents();
    const auto pause = [&panel]
    { return panel.findChild<QPushButton*>(
          QStringLiteral("inspectorPauseButton")); };
    const auto run = [&panel]
    { return panel.findChild<QPushButton*>(
          QStringLiteral("inspectorRunButton")); };
    REQUIRE(pause() != nullptr);
    REQUIRE(!pause()->isHidden());
    REQUIRE_EQ(pause()->text(), QStringLiteral("Pause"));
    REQUIRE_EQ(pause()->accessibleName(), QStringLiteral("Pause client"));

    vss::endpoint_id asked = 0;
    bool asked_pause = false;
    QObject::connect(&panel, &vss::gui::InspectorPanel::pause_requested,
                     [&](vss::endpoint_id port, bool value)
                     {
                         asked = port;
                         asked_pause = value;
                     });
    pause()->click();
    REQUIRE_EQ(asked, *id);
    REQUIRE(asked_pause);

    REQUIRE(backend.set_port_paused(*id, true));
    panel.refresh();
    REQUIRE_EQ(pause()->text(), QStringLiteral("Resume"));
    // A paused port can still be stopped.
    REQUIRE_EQ(run()->text(), QStringLiteral("Stop"));
    const auto held = backend.port(*id);
    REQUIRE(held);
    REQUIRE_EQ(vss::gui::PortModel::state_text(*held),
               QStringLiteral("Paused"));
    REQUIRE(vss::gui::PortModel::state_kind(*held) ==
            vss::gui::port_state_kind::paused);
    const auto* chip = dynamic_cast<vss::gui::StatusChip*>(
        panel.findChild<QWidget*>(QStringLiteral("inspectorStateChip")));
    REQUIRE(chip != nullptr);
    REQUIRE(chip->get_kind() == vss::gui::StatusChip::kind::paused);
    pause()->click();
    REQUIRE(!asked_pause);

    // A stopped port has Start only.
    REQUIRE(backend.set_port_running(*id, false));
    panel.refresh();
    REQUIRE(pause()->isHidden());
    REQUIRE_EQ(run()->text(), QStringLiteral("Start"));

    // Without the capability there is no Pause.
    REQUIRE(backend.set_port_running(*id, true));
    caps.port_pause = false;
    backend.set_capabilities(caps);
    panel.refresh();
    REQUIRE(pause()->isHidden());
}

TEST_CASE("inspector: a fixture says where its TX bytes came from")
{
    vss::gui::FakeStudioBackend backend;
    const auto fixture = backend.create_mock_port(
        QStringLiteral("fixture-1"), {}, QStringLiteral("scripted"));
    const auto other = backend.create_mock_port(
        QStringLiteral("fixture-2"), {}, QStringLiteral("scripted"));
    REQUIRE(fixture.has_value());
    REQUIRE(other.has_value());
    vss::gui::InspectorPanel panel(backend);
    panel.set_selected_port(*fixture);
    QApplication::processEvents();

    const auto says_tx = [&panel]
    {
        for (QLabel* label : panel.findChildren<QLabel*>())
        {
            if (label->isVisibleTo(&panel) &&
                label->text().contains(QStringLiteral("TX count is what")))
                return label->text();
        }
        return QString();
    };
    // Nothing was written to it: nothing to explain.
    REQUIRE(says_tx().isEmpty());

    // Bytes written to a fixture with no link ending at it.
    REQUIRE(backend.send(*fixture, QByteArrayLiteral("abc")).has_value());
    panel.refresh();
    QApplication::processEvents();
    REQUIRE(says_tx().contains(QStringLiteral("did not send it")));
    REQUIRE(says_tx().contains(QStringLiteral("No link ends here")));

    // With a link, it names the port at the other end.
    REQUIRE(backend.connect_ports(*other, *fixture, {}).has_value());
    panel.refresh();
    QApplication::processEvents();
    REQUIRE(says_tx().contains(QStringLiteral("from fixture-2")));
    REQUIRE(!says_tx().contains(QStringLiteral("No link ends here")));
}

TEST_CASE("inspector: waiting sentence and control line chips")
{
    vss::gui::FakeStudioBackend backend;
    const auto id = backend.create_virtual_port(
        QStringLiteral("inspector-test"), vss::virtual_port_kind::pty, true);
    REQUIRE(id.has_value());
    backend.set_peer_state(*id, vss::gui::peer_state::not_open);
    vss::gui::InspectorPanel panel(backend);
    panel.set_selected_port(*id);
    QApplication::processEvents();

    bool waiting = false;
    for (QLabel* label : panel.findChildren<QLabel*>())
    {
        if (label->text().contains(QStringLiteral("No program has opened")))
            waiting = true;
    }
    REQUIRE(waiting);

    // The waiting note names the exact port. The path has one copy button,
    // and the old "Copy name" button is gone.
    bool names_port = false;
    for (QLabel* label : panel.findChildren<QLabel*>())
    {
        if (label->text().contains(QStringLiteral("has to open exactly")))
            names_port = true;
    }
    REQUIRE(names_port);
    REQUIRE(panel.findChild<QPushButton*>(
                QStringLiteral("inspectorCopyName")) == nullptr);
    REQUIRE(find_text_button(panel, QStringLiteral("Copy name")) == nullptr);
    auto* copy_path = panel.findChild<vss::gui::CopyButton*>();
    REQUIRE(copy_path != nullptr);
    REQUIRE(!copy_path->accessibleName().isEmpty());
    REQUIRE_EQ(copy_path->copy_text(),
               vss_test::require_value(backend.port(*id)).path);

    // The traffic says which way the bytes went.
    bool total = false;
    for (QLabel* label : panel.findChildren<QLabel*>())
    {
        if (label->text().startsWith(QStringLiteral("In")))
            total = true;
    }
    REQUIRE(total);

    bool has_dtr = false;
    for (QLabel* label : panel.findChildren<QLabel*>())
    {
        if (label->text().contains(QStringLiteral("DTR")))
            has_dtr = true;
    }
    REQUIRE(has_dtr);
}

namespace
{

QPushButton* find_button(QWidget& parent, const QString& text)
{
    for (QPushButton* button : parent.findChildren<QPushButton*>())
    {
        if (button->text() == text)
            return button;
    }
    return nullptr;
}

vss::endpoint_id make_driver_port(vss::gui::FakeStudioBackend& backend)
{
    vss::gui::capabilities caps;
    caps.com_numbers = true;
    caps.release_port = true;
    caps.peer_open = true;
    backend.set_capabilities(caps);
    const auto id =
        backend.create_driver_port(QStringLiteral("meter"), true, 7);
    REQUIRE(id.has_value());
    return *id;
}

} // namespace

TEST_CASE("send: a running repeat stays on the port it started on")
{
    vss::gui::FakeStudioBackend backend;
    const auto first = backend.create_virtual_port(
        QStringLiteral("one"), vss::virtual_port_kind::pty, true);
    const auto second = backend.create_virtual_port(
        QStringLiteral("two"), vss::virtual_port_kind::pty, true);
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());

    vss::gui::SendPanel panel(backend);
    panel.set_advanced(true);
    panel.set_selected_port(*second);
    panel.set_text(QStringLiteral("ping"));
    panel.set_repeat(true, 50);
    REQUIRE(panel.repeating());
    REQUIRE_EQ(panel.repeat_port(), *second);
    REQUIRE(panel.repeat_text().contains(QStringLiteral("two")));

    // The selection moves to the other port: new sends follow it, the repeat
    // does not.
    panel.set_selected_port(*first);
    REQUIRE_EQ(panel.selected_port(), *first);
    REQUIRE(panel.target_text().contains(QStringLiteral("one")));
    REQUIRE_EQ(panel.repeat_port(), *second);
    REQUIRE(panel.repeat_text().contains(QStringLiteral("two")));

    panel.repeat_tick();
    REQUIRE_EQ(backend.sent_to().size(), 1);
    REQUIRE_EQ(backend.sent_to().back(), *second);
    panel.send_now();
    REQUIRE_EQ(backend.sent_to().back(), *first);
    panel.repeat_tick();
    REQUIRE_EQ(backend.sent_to().back(), *second);

    // Stop is offered next to the status.
    QPushButton* stop = find_button(panel, QStringLiteral("Stop repeat"));
    REQUIRE(stop != nullptr);
    stop->click();
    REQUIRE(!panel.repeating());
    REQUIRE(panel.repeat_text().isEmpty());
    const auto count = backend.sent_to().size();
    panel.repeat_tick();
    REQUIRE_EQ(backend.sent_to().size(), count);
}

TEST_CASE("send: a repeat stops when its port goes away")
{
    vss::gui::FakeStudioBackend backend;
    const auto first = backend.create_virtual_port(
        QStringLiteral("one"), vss::virtual_port_kind::pty, true);
    const auto second = backend.create_virtual_port(
        QStringLiteral("two"), vss::virtual_port_kind::pty, true);
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());

    vss::gui::SendPanel panel(backend);
    panel.set_advanced(true);
    panel.set_selected_port(*second);
    panel.set_text(QStringLiteral("ping"));
    panel.set_repeat(true, 50);
    REQUIRE(panel.repeating());

    QString error;
    QObject::connect(&panel, &vss::gui::SendPanel::error_message,
                     [&error](const QString& message) { error = message; });
    REQUIRE(backend.remove_port(*second).has_value());
    QApplication::processEvents();
    REQUIRE(!panel.repeating());
    REQUIRE(error.contains(QStringLiteral("two")));
    // It did not move to the other port.
    panel.repeat_tick();
    REQUIRE(backend.sent().empty());
}

TEST_CASE(
    "send: a break is advanced, has a length of 1 to 10000000 microseconds")
{
    vss::gui::FakeStudioBackend backend;
    const auto loop = backend.create_virtual_port(
        QStringLiteral("loop"), vss::virtual_port_kind::loopback, true);
    REQUIRE(loop.has_value());
    vss::gui::SendPanel panel(backend);
    panel.show();
    QPushButton* button = find_button(panel, QStringLiteral("Break"));
    REQUIRE(button != nullptr);
    // Simple view has no break row.
    REQUIRE(!button->isVisibleTo(&panel));
    panel.set_advanced(true);
    REQUIRE(button->isVisibleTo(&panel));
    REQUIRE_EQ(button->accessibleName(), QStringLiteral("Send break"));

    // The length starts at a millisecond and is held in range.
    REQUIRE_EQ(panel.break_length(), 1000);
    panel.set_break_length(0);
    REQUIRE_EQ(panel.break_length(), 1);
    panel.set_break_length(20'000'000);
    REQUIRE_EQ(panel.break_length(), 10'000'000);
    panel.set_break_length(88);

    // A loopback port can show a break; the button sends it with the length.
    panel.set_selected_port(*loop);
    REQUIRE(panel.break_enabled());
    REQUIRE(panel.break_reason().isEmpty());
    QString status;
    QObject::connect(&panel, &vss::gui::SendPanel::status_message,
                     [&status](const QString& message) { status = message; });
    button->click();
    REQUIRE_EQ(backend.breaks_sent().size(), std::size_t{1});
    REQUIRE_EQ(backend.breaks_sent().back().first, *loop);
    REQUIRE_EQ(backend.breaks_sent().back().second, 88);
    REQUIRE(status.contains(QStringLiteral("88")));
    // A loopback port is not a wire: no note about the timer.
    REQUIRE(panel.break_note().isEmpty());
}

TEST_CASE("send: the break button is off, with a reason, for a port that "
          "cannot show one")
{
    vss::gui::FakeStudioBackend backend;
    const auto port = backend.attach_serial(QStringLiteral("device"),
                                            QStringLiteral("serial://COM9"),
                                            vss::serial_settings{}, false);
    REQUIRE(port.has_value());
    vss::gui::SendPanel panel(backend);
    panel.set_advanced(true);
    panel.set_selected_port(*port);
    REQUIRE(!panel.break_enabled());
    REQUIRE_EQ(panel.break_reason(),
               QStringLiteral("This port cannot show a break."));
    REQUIRE(panel.break_note().isEmpty());
    panel.send_break_now();
    REQUIRE(backend.breaks_sent().empty());

    // A real serial port that can: on, and it says how exact the length is.
    backend.set_can_send_break(*port, true);
    QApplication::processEvents();
    panel.set_selected_port(*port);
    REQUIRE(panel.break_enabled());
    REQUIRE(panel.break_note().contains(QStringLiteral("about a millisecond")));
    panel.send_break_now();
    REQUIRE_EQ(backend.breaks_sent().size(), std::size_t{1});
}

TEST_CASE("send: a refused break is reported and nothing else happens")
{
    vss::gui::FakeStudioBackend backend;
    const auto loop = backend.create_virtual_port(
        QStringLiteral("loop"), vss::virtual_port_kind::loopback, true);
    REQUIRE(loop.has_value());
    vss::gui::SendPanel panel(backend);
    panel.set_advanced(true);
    panel.set_selected_port(*loop);
    QString error;
    QObject::connect(&panel, &vss::gui::SendPanel::error_message,
                     [&error](const QString& message) { error = message; });
    backend.fail_next(vss::make_error_code(vss::errc::not_open));
    panel.send_break_now();
    REQUIRE(!error.isEmpty());
    REQUIRE(backend.breaks_sent().empty());
}

TEST_CASE("inspector: breaks are counted beside the bytes once there is one")
{
    vss::gui::FakeStudioBackend backend;
    const auto loop = backend.create_virtual_port(
        QStringLiteral("loop"), vss::virtual_port_kind::loopback, true);
    REQUIRE(loop.has_value());
    vss::gui::InspectorPanel panel(backend);
    panel.set_selected_port(*loop);
    QApplication::processEvents();
    const auto traffic = [&panel]
    {
        const auto* label =
            panel.findChild<QLabel*>(QStringLiteral("inspectorTotals"));
        return label != nullptr ? label->text() : QStringLiteral("<missing>");
    };
    REQUIRE(!traffic().contains(QStringLiteral("breaks")));
    REQUIRE(backend.send_break(*loop, 100).has_value());
    QApplication::processEvents();
    REQUIRE(traffic().contains(QStringLiteral("breaks: 0 in, 1 out")));
}

TEST_CASE("inspector: the longest delay shows once data passed, and goes when "
          "there was none for a minute")
{
    using namespace std::chrono_literals;
    vss::gui::FakeStudioBackend backend;
    const auto loop = backend.create_virtual_port(
        QStringLiteral("loop"), vss::virtual_port_kind::loopback, true);
    REQUIRE(loop.has_value());
    vss::gui::InspectorPanel panel(backend);
    panel.set_selected_port(*loop);
    QApplication::processEvents();
    const auto* label =
        panel.findChild<QLabel*>(QStringLiteral("inspectorDelay"));
    REQUIRE(label != nullptr);
    REQUIRE(label->isHidden());

    backend.set_port_delay(*loop, 182'000us);
    QApplication::processEvents();
    REQUIRE(!label->isHidden());
    REQUIRE_EQ(label->text(),
               QStringLiteral("Longest delay in the last minute: 182 ms"));

    backend.set_port_delay(*loop, std::nullopt);
    QApplication::processEvents();
    REQUIRE(label->isHidden());
}

TEST_CASE("ports panel: a layout saved before a column was added is kept")
{
    clear_ports_layout_settings();
    using vss::gui::PortModel;
    constexpr int kSavedColumns = PortModel::delay_column;
    QStringList widths;
    QStringList order;
    for (int column = 0; column < kSavedColumns; ++column)
    {
        widths.push_back(QString::number(100 + column));
        order.push_front(QString::number(column));
    }
    {
        QSettings settings;
        settings.setValue(QStringLiteral("ui/portsColumnWidths"), widths);
        settings.setValue(QStringLiteral("ui/portsColumnOrder"), order);
    }
    vss::gui::FakeStudioBackend backend;
    vss::gui::SelectionService selection;
    vss::gui::PortsPanel panel(backend, selection);
    panel.set_advanced(true);
    const QHeaderView* header = panel.table()->horizontalHeader();
    for (int column = 0; column < kSavedColumns; ++column)
        REQUIRE_EQ(header->visualIndex(column), kSavedColumns - 1 - column);
    REQUIRE_EQ(header->visualIndex(PortModel::delay_column), kSavedColumns);
    REQUIRE_EQ(panel.table()->columnWidth(PortModel::rx_column),
               100 + PortModel::rx_column);
    clear_ports_layout_settings();
}

TEST_CASE("send: the heading follows the selected port")
{
    vss::gui::FakeStudioBackend backend;
    const auto first = backend.create_virtual_port(
        QStringLiteral("one"), vss::virtual_port_kind::pty, true);
    const auto second = backend.create_virtual_port(
        QStringLiteral("two"), vss::virtual_port_kind::pty, true);
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());

    vss::gui::SendPanel panel(backend);
    panel.set_selected_port(*first);
    REQUIRE(panel.target_text().contains(QStringLiteral("one")));
    panel.set_selected_port(*second);
    REQUIRE_EQ(panel.selected_port(), *second);
    REQUIRE(panel.target_text().contains(QStringLiteral("two")));
    REQUIRE(!panel.target_text().contains(QStringLiteral("one")));
}

TEST_CASE("send: a pinned target ignores the selection")
{
    vss::gui::FakeStudioBackend backend;
    const auto first = backend.create_virtual_port(
        QStringLiteral("one"), vss::virtual_port_kind::pty, true);
    const auto second = backend.create_virtual_port(
        QStringLiteral("two"), vss::virtual_port_kind::pty, true);
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());

    vss::gui::SendPanel panel(backend);
    panel.set_selected_port(*first);
    panel.set_pinned(true);
    panel.set_selected_port(*second);
    REQUIRE_EQ(panel.selected_port(), *first);
    REQUIRE(panel.target_text().contains(QStringLiteral("one")));
    // A menu action is explicit and wins over the pin.
    panel.send_from(*second);
    REQUIRE_EQ(panel.selected_port(), *second);
    REQUIRE(panel.target_text().contains(QStringLiteral("two")));
    panel.set_pinned(false);
    panel.set_selected_port(*first);
    REQUIRE_EQ(panel.selected_port(), *first);
}

TEST_CASE("send: the menu starts and stops a repeat on one port")
{
    vss::gui::FakeStudioBackend backend;
    const auto first = backend.create_virtual_port(
        QStringLiteral("one"), vss::virtual_port_kind::pty, true);
    const auto second = backend.create_virtual_port(
        QStringLiteral("two"), vss::virtual_port_kind::pty, true);
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());

    vss::gui::SendPanel panel(backend);
    // A repeat is an Advanced control.
    panel.toggle_repeat(*second);
    REQUIRE(!panel.repeating());

    panel.set_advanced(true);
    QString status;
    QObject::connect(&panel, &vss::gui::SendPanel::status_message,
                     [&status](const QString& message) { status = message; });
    panel.toggle_repeat(*second);
    // Nothing typed yet: it asks for the bytes and does not start.
    REQUIRE(!panel.repeating());
    REQUIRE(status.contains(QStringLiteral("Type the bytes")));
    REQUIRE_EQ(panel.selected_port(), *second);

    panel.set_text(QStringLiteral("ping"));
    panel.toggle_repeat(*second);
    REQUIRE_EQ(panel.repeat_port(), *second);
    panel.toggle_repeat(*first);
    REQUIRE_EQ(panel.repeat_port(), *first);
    panel.toggle_repeat(*first);
    REQUIRE(!panel.repeating());
}

TEST_CASE("fixture behaviours: the generator is bound to its fixture")
{
    vss::gui::FakeStudioBackend backend;
    const auto fixture = backend.create_mock_port(QStringLiteral("modem"),
                                                  vss::serial_settings{},
                                                  QStringLiteral("scripted"));
    const auto other = backend.create_virtual_port(
        QStringLiteral("plain"), vss::virtual_port_kind::pty, true);
    REQUIRE(fixture.has_value());
    REQUIRE(other.has_value());

    vss::gui::FixtureBehaviours behaviours(backend);
    REQUIRE(behaviours.is_fixture(*fixture));
    REQUIRE(!behaviours.is_fixture(*other));

    QString error;
    QObject::connect(&behaviours, &vss::gui::FixtureBehaviours::error_message,
                     [&error](const QString& message) { error = message; });
    // Only a fixture has one.
    REQUIRE(!behaviours.start_generator(*other));
    REQUIRE(!error.isEmpty());

    vss::gui::generator_config config;
    config.kind = vss::gui::generator_kind::text_line;
    config.text = QStringLiteral("hi");
    config.per_second = 10;
    behaviours.set_config(*fixture, config);
    REQUIRE(behaviours.start_generator(*fixture));
    REQUIRE(behaviours.generating(*fixture));
    behaviours.tick(*fixture);
    REQUIRE_EQ(backend.sent().size(), 1);
    REQUIRE_EQ(backend.sent().front(), QByteArrayLiteral("hi\r\n"));
    REQUIRE_EQ(backend.sent_to().front(), *fixture);
    REQUIRE_EQ(behaviours.generated_bytes(*fixture), 4u);

    behaviours.stop_generator(*fixture);
    REQUIRE(!behaviours.generating(*fixture));
    behaviours.tick(*fixture);
    REQUIRE_EQ(backend.sent().size(), 1);
}

TEST_CASE("fixture behaviours: pattern, counter and random bytes")
{
    vss::gui::FakeStudioBackend backend;
    const auto fixture = backend.create_mock_port(QStringLiteral("modem"),
                                                  vss::serial_settings{},
                                                  QStringLiteral("scripted"));
    REQUIRE(fixture.has_value());
    vss::gui::FixtureBehaviours behaviours(backend);

    QString error;
    QObject::connect(&behaviours, &vss::gui::FixtureBehaviours::error_message,
                     [&error](const QString& message) { error = message; });

    vss::gui::generator_config config;
    config.kind = vss::gui::generator_kind::fixed_pattern;
    config.text = QStringLiteral("5G");
    behaviours.set_config(*fixture, config);
    REQUIRE(!behaviours.start_generator(*fixture));
    REQUIRE(error.contains(QStringLiteral("hex")));

    config.text = QStringLiteral("55 AA");
    behaviours.set_config(*fixture, config);
    REQUIRE_EQ(behaviours.next_payload(*fixture), QByteArray::fromHex("55AA"));

    config.kind = vss::gui::generator_kind::counter;
    config.chunk = 3;
    behaviours.set_config(*fixture, config);
    REQUIRE_EQ(behaviours.next_payload(*fixture),
               QByteArray::fromHex("000102"));
    REQUIRE_EQ(behaviours.next_payload(*fixture),
               QByteArray::fromHex("030405"));

    config.kind = vss::gui::generator_kind::random_bytes;
    config.chunk = 16;
    behaviours.set_config(*fixture, config);
    REQUIRE_EQ(behaviours.next_payload(*fixture).size(), 16);
}

TEST_CASE("fixture behaviours: a removed fixture loses its generator")
{
    vss::gui::FakeStudioBackend backend;
    const auto fixture = backend.create_mock_port(QStringLiteral("modem"),
                                                  vss::serial_settings{},
                                                  QStringLiteral("scripted"));
    REQUIRE(fixture.has_value());
    vss::gui::FixtureBehaviours behaviours(backend);
    REQUIRE(behaviours.start_generator(*fixture));
    REQUIRE(backend.remove_port(*fixture).has_value());
    QApplication::processEvents();
    REQUIRE(!behaviours.generating(*fixture));
}

TEST_CASE("fixture behaviours: echo is refused where the build has none")
{
    vss::gui::FakeStudioBackend backend;
    const auto fixture = backend.create_mock_port(QStringLiteral("modem"),
                                                  vss::serial_settings{},
                                                  QStringLiteral("scripted"));
    REQUIRE(fixture.has_value());
    vss::gui::FixtureBehaviours behaviours(backend);

    REQUIRE(!behaviours.echo_available());
    QString error;
    QObject::connect(&behaviours, &vss::gui::FixtureBehaviours::error_message,
                     [&error](const QString& message) { error = message; });
    REQUIRE(!behaviours.set_echo(*fixture, true));
    REQUIRE(!error.isEmpty());
    REQUIRE(!behaviours.echoing(*fixture));

    vss::gui::capabilities caps;
    caps.fixture_echo = true;
    backend.set_capabilities(caps);
    REQUIRE(behaviours.echo_available());
    REQUIRE(behaviours.set_echo(*fixture, true));
    REQUIRE(behaviours.echoing(*fixture));
    behaviours.toggle_echo(*fixture);
    REQUIRE(!behaviours.echoing(*fixture));
}

TEST_CASE("fixture panel: an echo that gets to real equipment on a bus warns")
{
    vss::gui::FakeStudioBackend backend;
    vss::gui::capabilities caps = backend.caps();
    caps.fixture_echo = true;
    caps.shared_bus = true;
    backend.set_capabilities(caps);
    const auto mock = [&](const QString& name)
    {
        return *backend.create_mock_port(name, vss::serial_settings{},
                                         QStringLiteral("scripted"));
    };
    const auto fixture = mock(QStringLiteral("modem"));
    const auto other = mock(QStringLiteral("other"));
    const auto server = backend.attach_serial(
        QStringLiteral("server"), QStringLiteral("rfc2217://192.0.2.1:4001"),
        {}, false);
    REQUIRE(server.has_value());

    vss::gui::FixtureBehaviours behaviours(backend);
    vss::gui::FixturePanel panel(behaviours);
    panel.set_port(fixture);
    panel.show();
    QString said;
    QObject::connect(&behaviours, &vss::gui::FixtureBehaviours::error_message,
                     [&said](const QString& message) { said = message; });

    // An echo alone, to one device, or on a bus of fixtures, is a fair test.
    REQUIRE(behaviours.set_echo(fixture, true));
    REQUIRE(!panel.echo_note()->isVisible());
    const auto pair = backend.connect_ports(fixture, *server, {});
    REQUIRE(pair.has_value());
    REQUIRE(behaviours.echo_warning(fixture).isEmpty());
    REQUIRE(backend.disconnect(*pair).has_value());
    const auto fixtures_only = backend.bus({fixture, other}, {});
    REQUIRE(fixtures_only.has_value());
    REQUIRE(behaviours.echo_warning(fixture).isEmpty());
    REQUIRE(said.isEmpty());

    // The bus gets a network port.
    REQUIRE(backend.add_member(*fixtures_only, *server).has_value());
    panel.set_port(fixture);
    REQUIRE(panel.echo_note()->isVisible());
    REQUIRE(
        panel.echo_note()->text().contains(QStringLiteral("real equipment")));

    // It goes with the echo, and turning the echo on says it at once.
    REQUIRE(behaviours.set_echo(fixture, false));
    REQUIRE(!panel.echo_note()->isVisible());
    REQUIRE(said.isEmpty());
    behaviours.toggle_echo(fixture);
    REQUIRE_EQ(said, panel.echo_note()->text());

    // A monitor's copy and a one-way link into the fixture send nothing back.
    REQUIRE(backend.disconnect(*fixtures_only).has_value());
    const auto real_bus = backend.bus({other, *server}, {});
    REQUIRE(real_bus.has_value());
    REQUIRE(backend.monitor(other, fixture).has_value());
    REQUIRE(behaviours.echo_warning(fixture).isEmpty());
}

TEST_CASE("fixture panel: start, stop and the degraded echo")
{
    vss::gui::FakeStudioBackend backend;
    const auto fixture = backend.create_mock_port(QStringLiteral("modem"),
                                                  vss::serial_settings{},
                                                  QStringLiteral("scripted"));
    REQUIRE(fixture.has_value());
    vss::gui::FixtureBehaviours behaviours(backend);
    vss::gui::FixturePanel panel(behaviours);
    panel.set_port(*fixture);
    panel.show();

    // No echo in this build: shown, disabled, with the reason.
    REQUIRE(!panel.echo_box()->isEnabled());
    REQUIRE_EQ(panel.echo_box()->toolTip(),
               QStringLiteral("Not available in this build"));

    REQUIRE_EQ(panel.generator_button()->text(),
               QStringLiteral("Start generator"));
    panel.generator_button()->click();
    REQUIRE(behaviours.generating(*fixture));
    REQUIRE_EQ(panel.generator_button()->text(),
               QStringLiteral("Stop generator"));
    panel.generator_button()->click();
    REQUIRE(!behaviours.generating(*fixture));

    // The rate is written through to the behaviour.
    panel.rate_box()->setValue(20);
    REQUIRE_EQ(behaviours.config(*fixture).per_second, 20);
}

TEST_CASE("port menu: Decode as... shows with a decoder and says why when it "
          "cannot be used")
{
    vss::gui::port_menu_state state;
    state.advanced = true;
    // No decoder: nothing is shown, as no plugin is advertised.
    REQUIRE(!vss::gui::port_menu_labels(state).contains(
        QStringLiteral("Decode as...")));
    state.decode_shown = true;
    state.decode_enabled = true;
    REQUIRE(vss::gui::port_menu_labels(state).contains(
        QStringLiteral("Decode as...")));
    // Simple mode has no decoding.
    state.advanced = false;
    REQUIRE(!vss::gui::port_menu_labels(state).contains(
        QStringLiteral("Decode as...")));

    state.advanced = true;
    state.decode_enabled = false;
    state.decode_reason = QStringLiteral("Protocol is starting.");
    QWidget owner;
    QMenu menu(&owner);
    vss::gui::add_port_menu_actions(&menu, &owner, state, [](auto) {});
    QAction* decode = nullptr;
    for (QAction* each : menu.actions())
    {
        if (each->text() == QStringLiteral("Decode as..."))
            decode = each;
    }
    REQUIRE(decode != nullptr);
    REQUIRE(!decode->isEnabled());
    REQUIRE_EQ(decode->toolTip(), QStringLiteral("Protocol is starting."));
}

TEST_CASE("monitor: Open in monitor shows only that port, and the Inspector "
          "says what a monitor port is")
{
    vss::gui::FakeStudioBackend backend;
    const auto watched = backend.create_virtual_port(
        QStringLiteral("watched"), vss::virtual_port_kind::pty, true);
    const auto other = backend.create_virtual_port(
        QStringLiteral("other"), vss::virtual_port_kind::pty, true);
    const auto copy = backend.create_virtual_port(
        QStringLiteral("copy"), vss::virtual_port_kind::pty, true);
    REQUIRE(watched.has_value());
    REQUIRE(other.has_value());
    REQUIRE(copy.has_value());
    REQUIRE(backend.monitor(*watched, *copy).has_value());

    vss::gui::MonitorPanel monitor(backend);
    monitor.set_advanced(true);
    monitor.refresh_ports();
    REQUIRE(monitor.show_only_port(*other));
    QComboBox* port_filter = nullptr;
    for (QComboBox* box : monitor.findChildren<QComboBox*>())
    {
        if (box->accessibleName() == QStringLiteral("Filter by port"))
            port_filter = box;
    }
    REQUIRE(port_filter != nullptr);
    REQUIRE_EQ(port_filter->currentText(), QStringLiteral("other"));
    // A port with no traffic says so, by name, instead of showing nothing.
    monitor.show();
    QApplication::processEvents();
    bool says_so = false;
    for (QLabel* label : monitor.findChildren<QLabel*>())
    {
        if (label->text().startsWith(QStringLiteral("No traffic on other yet.")))
            says_so = true;
    }
    REQUIRE(says_so);
    REQUIRE(!monitor.show_only_port(0xFFFFFF));
    // Simple mode has no filter, so nothing is narrowed.
    monitor.set_advanced(false);
    REQUIRE(!monitor.show_only_port(*other));

    vss::gui::InspectorPanel inspector(backend);
    inspector.set_selected_port(*copy);
    QApplication::processEvents();
    REQUIRE(!inspector.monitor_block()->isHidden());
    REQUIRE(inspector.monitor_open_button()->text().contains(
        QStringLiteral("watched")));
    vss::endpoint_id asked = 0;
    QObject::connect(&inspector, &vss::gui::InspectorPanel::monitor_requested,
                     [&asked](vss::endpoint_id id) { asked = id; });
    inspector.monitor_open_button()->click();
    REQUIRE_EQ(asked, *watched);
    // The direction defaults to both and is changed live, on the link.
    auto* direction = inspector.monitor_direction_combo();
    REQUIRE_EQ(direction->currentData().toInt(),
               static_cast<int>(vss::monitor_direction::both));
    REQUIRE_EQ(direction->count(), 3);
    direction->setCurrentIndex(
        direction->findData(static_cast<int>(vss::monitor_direction::transmit)));
    Q_EMIT direction->activated(direction->currentIndex());
    const auto link = backend.links().front();
    REQUIRE(link.options.direction == vss::monitor_direction::transmit);
    inspector.set_selected_port(*other);
    QApplication::processEvents();
    REQUIRE(inspector.monitor_block()->isHidden());
}

TEST_CASE("port menu: Send, Monitor, repeat and the fixture actions")
{
    vss::gui::port_menu_state plain;
    REQUIRE_EQ(vss::gui::port_menu_labels(plain),
               QStringList({QStringLiteral("Send bytes"),
                            QStringLiteral("Open in monitor")}));

    vss::gui::port_menu_state advanced;
    advanced.advanced = true;
    REQUIRE_EQ(vss::gui::port_menu_labels(advanced),
               QStringList({QStringLiteral("Send bytes"),
                            QStringLiteral("Start repeat"),
                            QStringLiteral("Open in monitor"),
                            QStringLiteral("Answer with a script...")}));
    advanced.repeating = true;
    REQUIRE(vss::gui::port_menu_labels(advanced).contains(
        QStringLiteral("Stop repeat")));

    vss::gui::port_menu_state fixture;
    fixture.advanced = true;
    fixture.fixture = true;
    REQUIRE_EQ(vss::gui::port_menu_labels(fixture),
               QStringList({QStringLiteral("Send bytes"),
                            QStringLiteral("Start repeat"),
                            QStringLiteral("Open in monitor"),
                            QStringLiteral("Simulate")}));
    fixture.generating = true;

    // Echo is present but disabled when the build cannot do it.
    QMenu menu;
    vss::gui::add_port_menu_actions(&menu, &menu, fixture,
                                    [](vss::gui::port_menu_action) {});
    QMenu* simulate = nullptr;
    for (QAction* action : menu.actions())
    {
        if (action->text() == QStringLiteral("Simulate"))
            simulate = action->menu();
    }
    REQUIRE(simulate != nullptr);
    QStringList simulated;
    QAction* echo = nullptr;
    for (QAction* action : simulate->actions())
    {
        simulated << action->text();
        if (action->text() == QStringLiteral("Echo received bytes"))
            echo = action;
    }
    REQUIRE_EQ(simulated,
               QStringList({QStringLiteral("Answer with a script..."),
                            QStringLiteral("Stop generator"),
                            QStringLiteral("Echo received bytes")}));
    REQUIRE(echo != nullptr);
    REQUIRE(!echo->isEnabled());
    REQUIRE_EQ(echo->toolTip(), QStringLiteral("Not available in this build"));
}

TEST_CASE("ports: an address in words, and what reads the port on its card")
{
    vss::gui::FakeStudioBackend backend;
    const auto id = backend.create_virtual_port(
        QStringLiteral("pool-bus"), vss::virtual_port_kind::loopback, true);
    REQUIRE(id.has_value());
    vss::gui::connection_view connection;
    connection.target = QStringLiteral("rfc2217://192.168.1.50:4001");
    connection.phase = vss::gui::connect_phase::connected;
    backend.set_connection(*id, connection);
    const auto port = vss_test::require_value(backend.port(*id));
    REQUIRE_EQ(vss::gui::PortModel::place_text(port, false),
               QStringLiteral("192.168.1.50 port 4001"));
    REQUIRE_EQ(vss::gui::PortModel::place_text(port, true),
               QStringLiteral("RFC 2217, 192.168.1.50 port 4001"));

    vss::gui::SelectionService selection;
    vss::gui::PortsPanel panel(backend, selection);
    panel.set_advanced(true);
    panel.resize(300, 300);
    panel.show();
    QApplication::processEvents();
    QAbstractItemModel* model = panel.table()->model();
    const auto decoding = [model]
    {
        return model->index(0, 0)
            .data(vss::gui::PortModel::decoding_role)
            .toString();
    };
    // Nothing is said before Studio knows what its plugins do.
    REQUIRE(decoding().isEmpty());
    panel.set_decoding({{*id, QStringLiteral("Modbus RTU, Bus health")}}, true);
    REQUIRE_EQ(decoding(), QStringLiteral("Modbus RTU, Bus health"));
    panel.set_decoding({}, true);
    REQUIRE_EQ(decoding(), QStringLiteral("Not decoded"));
}

TEST_CASE("ports: a driver port shows both program states and nothing else")
{
    vss::gui::FakeStudioBackend backend;
    const auto id = make_driver_port(backend);

    // The backend says nothing about a program: the port is plainly open.
    auto port = vss_test::require_value(backend.port(id));
    REQUIRE(port.peer == vss::gui::peer_state::unknown);
    REQUIRE_EQ(vss::gui::PortModel::state_text(port), QStringLiteral("Open"));

    backend.set_peer_state(id, vss::gui::peer_state::not_open);
    port = vss_test::require_value(backend.port(id));
    REQUIRE_EQ(vss::gui::PortModel::state_text(port),
               QStringLiteral("Waiting for program"));
    REQUIRE(vss::gui::PortModel::state_kind(port) ==
            vss::gui::port_state_kind::waiting);

    // Without its device the port waits, and is not called failed.
    backend.set_waiting_for_device(id, true);
    port = vss_test::require_value(backend.port(id));
    REQUIRE_EQ(vss::gui::PortModel::state_text(port),
               QStringLiteral("Waiting for device"));
    REQUIRE(vss::gui::PortModel::state_kind(port) ==
            vss::gui::port_state_kind::waiting);
    REQUIRE(vss::gui::PortModel::status_text(port).contains(
        QStringLiteral("opens again when the device is back")));
    backend.set_waiting_for_device(id, false);

    backend.set_peer_state(id, vss::gui::peer_state::open);
    port = vss_test::require_value(backend.port(id));
    REQUIRE_EQ(vss::gui::PortModel::state_text(port),
               QStringLiteral("Program connected"));
    REQUIRE(vss::gui::PortModel::state_kind(port) ==
            vss::gui::port_state_kind::connected);
}

TEST_CASE("inspector: a driver port has a COM number that can be changed")
{
    vss::gui::FakeStudioBackend backend;
    const auto id = make_driver_port(backend);
    vss::gui::InspectorPanel panel(backend);
    vss::endpoint_id asked = 0;
    QObject::connect(&panel, &vss::gui::InspectorPanel::com_number_requested,
                     [&asked](vss::endpoint_id value) { asked = value; });
    panel.set_selected_port(id);
    panel.show();
    QApplication::processEvents();

    REQUIRE(panel.com_change_button()->isVisibleTo(&panel));
    REQUIRE(panel.com_change_button()->isEnabled());
    REQUIRE(!panel.com_change_button()->accessibleName().isEmpty());
    bool shows_number = false;
    for (QLabel* label : panel.findChildren<QLabel*>())
    {
        if (label->text() == QStringLiteral("COM7"))
            shows_number = true;
    }
    REQUIRE(shows_number);
    panel.com_change_button()->click();
    REQUIRE_EQ(asked, id);

    // Without the capability the button is there but off, with the reason.
    backend.set_capabilities({});
    panel.refresh();
    QApplication::processEvents();
    REQUIRE(!panel.com_change_button()->isEnabled());
    REQUIRE_EQ(panel.com_change_button()->toolTip(),
               QStringLiteral("Not available in this build"));

    // A port that is not a driver port has no COM number row.
    const auto other = backend.create_virtual_port(
        QStringLiteral("other"), vss::virtual_port_kind::loopback, true);
    REQUIRE(other.has_value());
    panel.set_selected_port(*other);
    QApplication::processEvents();
    REQUIRE(!panel.com_change_button()->isVisibleTo(&panel));
}

TEST_CASE("inspector: Release port is an Advanced action for a held port")
{
    vss::gui::FakeStudioBackend backend;
    const auto id = make_driver_port(backend);
    vss::gui::InspectorPanel panel(backend);
    vss::endpoint_id asked = 0;
    QObject::connect(&panel, &vss::gui::InspectorPanel::release_port_requested,
                     [&asked](vss::endpoint_id value) { asked = value; });
    panel.set_selected_port(id);
    panel.show();

    // Nobody has the port, or Advanced is off: no button.
    backend.set_peer_state(id, vss::gui::peer_state::open);
    panel.refresh();
    QApplication::processEvents();
    REQUIRE(!panel.release_button()->isVisibleTo(&panel));

    panel.set_advanced(true);
    QApplication::processEvents();
    REQUIRE(panel.release_button()->isVisibleTo(&panel));
    REQUIRE(panel.release_button()->isEnabled());
    REQUIRE(!panel.release_button()->accessibleName().isEmpty());
    panel.release_button()->click();
    REQUIRE_EQ(asked, id);

    backend.set_peer_state(id, vss::gui::peer_state::not_open);
    panel.refresh();
    QApplication::processEvents();
    REQUIRE(!panel.release_button()->isVisibleTo(&panel));

    // A port the studio cannot see into is never offered for release.
    backend.set_peer_state(id, vss::gui::peer_state::open);
    vss::gui::capabilities none;
    backend.set_capabilities(none);
    panel.refresh();
    QApplication::processEvents();
    REQUIRE(!panel.release_button()->isEnabled());
}

namespace
{

/// Sets the layout direction for one test and puts it back.
struct layout_direction_guard
{
    explicit layout_direction_guard(Qt::LayoutDirection direction)
        : before_(QGuiApplication::layoutDirection())
    {
        QGuiApplication::setLayoutDirection(direction);
    }
    ~layout_direction_guard() { QGuiApplication::setLayoutDirection(before_); }
    layout_direction_guard(const layout_direction_guard&) = delete;
    layout_direction_guard& operator=(const layout_direction_guard&) = delete;

private:
    Qt::LayoutDirection before_;
};

} // namespace

TEST_CASE("right to left: the monitor table and log stay left to right")
{
    const layout_direction_guard guard(Qt::RightToLeft);
    vss::gui::FakeStudioBackend backend;
    vss::gui::MonitorPanel panel(backend);
    panel.resize(900, 240);
    panel.set_advanced(true);
    panel.show();
    QApplication::processEvents();

    // The panel mirrors, and the rows of bytes, times and ports do not.
    REQUIRE_EQ(panel.layoutDirection(), Qt::RightToLeft);
    auto* table = panel.findChild<QTableView*>();
    REQUIRE(table != nullptr);
    REQUIRE_EQ(table->layoutDirection(), Qt::LeftToRight);
    bool found_log = false;
    for (QPlainTextEdit* edit : panel.findChildren<QPlainTextEdit*>())
    {
        REQUIRE_EQ(edit->layoutDirection(), Qt::LeftToRight);
        found_log = true;
    }
    REQUIRE(found_log);
}

TEST_CASE("right to left: the send box for bytes stays left to right")
{
    const layout_direction_guard guard(Qt::RightToLeft);
    vss::gui::FakeStudioBackend backend;
    vss::gui::SendPanel panel(backend);
    panel.resize(400, 300);
    panel.show();
    QApplication::processEvents();
    REQUIRE_EQ(panel.layoutDirection(), Qt::RightToLeft);
    auto* input = panel.findChild<QLineEdit*>();
    REQUIRE(input != nullptr);
    REQUIRE_EQ(input->layoutDirection(), Qt::LeftToRight);
}

TEST_CASE("right to left: the copy button follows the end of the path")
{
    QStandardItemModel model;
    auto* item = new QStandardItem;
    item->setData(QStringLiteral("loopback:console"),
                  vss::gui::PortModel::path_role);
    model.appendRow(item);
    const QModelIndex index = model.index(0, 0);
    const QFontMetrics metrics(
        vss::gui::Theme::instance().font(vss::gui::text_style::data));
    const int path_width =
        metrics.horizontalAdvance(QStringLiteral("loopback:console"));

    vss::gui::PortDelegate delegate;
    QStyleOptionViewItem option;
    option.rect = QRect(0, 0, 400, 78);

    option.direction = Qt::LeftToRight;
    const QRect after = delegate.copy_rect_for(option, index);
    REQUIRE(after.left() >= 16 + path_width);
    REQUIRE(after.right() <= option.rect.right());

    option.direction = Qt::RightToLeft;
    const QRect before = delegate.copy_rect_for(option, index);
    // The path is drawn from the right edge, so the button is left of it and
    // does not overlap it.
    REQUIRE(before.right() <= option.rect.right() - 16 - path_width);
    REQUIRE(before.left() >= option.rect.left());
}

TEST_CASE("right to left: the inspector fits its pane in a narrow column")
{
    const layout_direction_guard guard(Qt::RightToLeft);
    vss::gui::FakeStudioBackend backend;
    const auto id = backend.create_virtual_port(
        QStringLiteral("inspector-rtl"), vss::virtual_port_kind::pty, true);
    REQUIRE(id.has_value());
    vss::gui::InspectorPanel panel(backend);
    panel.set_advanced(true);
    panel.set_selected_port(*id);
    panel.resize(300, 600);
    panel.show();
    QApplication::processEvents();

    auto* scroll = panel.findChild<QScrollArea*>();
    REQUIRE(scroll != nullptr);
    // Nothing is wider than the pane, so nothing is cut off at the edge.
    REQUIRE(scroll->widget()->minimumSizeHint().width() <=
            scroll->viewport()->width());
}

TEST_CASE("monitor panel: review screenshots in both themes")
{
    vss::gui::FakeStudioBackend backend;
    const auto terminal = backend.create_virtual_port(
        QStringLiteral("terminal"), vss::virtual_port_kind::pty, true);
    const auto modem = backend.create_virtual_port(
        QStringLiteral("modem"), vss::virtual_port_kind::pty, true);
    REQUIRE(terminal.has_value());
    REQUIRE(modem.has_value());

    vss::gui::Pane pane(QStringLiteral("Monitor"));
    auto* panel = new vss::gui::MonitorPanel(backend);
    pane.set_body(panel);
    panel->attach_header(pane.header());
    panel->set_advanced(true);
    panel->set_show_advanced_tabs(false);
    panel->set_commit_interval(0);
    pane.resize(1280, 420);
    pane.show();
    QApplication::processEvents();

    // A short exchange of commands and replies between two ports.
    struct exchange
    {
        const char* command;
        const char* reply;
    };
    vss::gui::event_batch events;
    int step = 0;
    for (const exchange& item :
         {exchange{"AT\r", "\r\nOK\r\n"},
          exchange{"ATI\r", "\r\nSample modem 1.0\r\n\r\nOK\r\n"},
          exchange{"AT+CSQ\r", "\r\n+CSQ: 21,0\r\n\r\nOK\r\n"},
          exchange{"AT+CREG?\r", "\r\n+CREG: 0,1\r\n\r\nOK\r\n"},
          exchange{"ATD5550100;\r", "\r\nNO CARRIER\r\n"}})
    {
        for (const bool sent : {true, false})
        {
            auto event = data_event(
                sent ? *terminal : *modem,
                sent ? QStringLiteral("terminal") : QStringLiteral("modem"),
                sent ? vss::data_direction::tx : vss::data_direction::rx,
                QByteArray(sent ? item.command : item.reply));
            event.when += std::chrono::milliseconds(137 * ++step);
            events.push_back(event);
        }
    }
    panel->handle_events(events);
    QApplication::processEvents();

    QCheckBox* hex = nullptr;
    for (QCheckBox* candidate : pane.findChildren<QCheckBox*>())
    {
        if (candidate->text() == QStringLiteral("Hex"))
            hex = candidate;
    }
    REQUIRE(hex != nullptr);
    hex->setChecked(true);
    QApplication::processEvents();
    auto* table = pane.findChild<QTableView*>();
    REQUIRE(table != nullptr);
    REQUIRE_EQ(table->model()->rowCount(), 10);

    const QString directory = QDir(QCoreApplication::applicationDirPath())
                                  .filePath(QStringLiteral("../gui-shots"));
    REQUIRE(QDir().mkpath(directory));
    REQUIRE(pane.grab().save(
        QDir(directory).filePath(QStringLiteral("monitor-hex-light.png"))));
    vss::gui::Theme::instance().set_mode(vss::gui::theme_mode::dark);
    QApplication::processEvents();
    REQUIRE(pane.grab().save(
        QDir(directory).filePath(QStringLiteral("monitor-hex-dark.png"))));
    vss::gui::Theme::instance().set_mode(vss::gui::theme_mode::light);
    QApplication::processEvents();
}
