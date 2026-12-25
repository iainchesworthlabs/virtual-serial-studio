//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Monitor's rows, header and columns: how tall and wide they are, and
// that the Density setting reaches them. Sizes are worked out from the fonts
// at run time and never compared with a pixel count, except for the 24 px
// target size.
//

#include "test_framework.hpp"

#include "qt_input.hpp"
#include "qt_wait.hpp"

#include "backend/fake_plugin_backend.hpp"
#include "backend/fake_studio_backend.hpp"
#include "language/language_choice.hpp"
#include "panes/capture_window.hpp"
#include "panes/highlight_dialog.hpp"
#include "panes/monitor_highlight.hpp"
#include "panes/monitor_model.hpp"
#include "panes/monitor_panel.hpp"
#include "panes/ports_panel.hpp"
#include "theme/theme.hpp"
#include "widgets/surfaces.hpp"

#include <QAbstractItemDelegate>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFontMetrics>
#include <QHeaderView>
#include <QImage>
#include <QKeyEvent>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QShortcut>
#include <QStyleOptionViewItem>
#include <QTableView>
#include <QTemporaryDir>
#include <QTranslator>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace
{

/// One data event as the engine reports it.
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

/// The frame of the Monitor design's first mock-up: a device on `onetouch`
/// sends one message as many short reads, and each read is sent on to
/// `port-2`.
vss::gui::event_batch sample_traffic(vss::endpoint_id onetouch,
                                     vss::endpoint_id port_2)
{
    const QList<QByteArray> reads = {
        QByteArray::fromHex("03"),   QByteArray::fromHex("00"),
        QByteArray::fromHex("00"),   QByteArray::fromHex("1002"),
        QByteArray::fromHex("60"),   QByteArray::fromHex("41"),
        QByteArray::fromHex("0000"), QByteArray::fromHex("12"),
        QByteArray::fromHex("7F"),   QByteArray::fromHex("01"),
        QByteArray::fromHex("0000"), QByteArray::fromHex("3C"),
        QByteArray::fromHex("0002"), QByteArray::fromHex("1003")};
    vss::gui::event_batch events;
    int step = 0;
    for (const QByteArray& read : reads)
    {
        ++step;
        for (const bool received : {true, false})
        {
            auto event = data_event(received ? onetouch : port_2,
                                    received ? QStringLiteral("onetouch")
                                             : QStringLiteral("port-2"),
                                    received ? vss::data_direction::rx
                                             : vss::data_direction::tx,
                                    read);
            event.when += std::chrono::milliseconds(step);
            events.push_back(event);
        }
    }
    return events;
}

/// A Monitor panel with the sample traffic in it, the way the shell shows it.
struct monitor_fixture
{
    vss::gui::FakeStudioBackend backend;
    vss::gui::MonitorPanel panel{backend};
    vss::endpoint_id onetouch = 0;
    vss::endpoint_id port_2 = 0;

    monitor_fixture()
    {
        const auto first = backend.create_virtual_port(
            QStringLiteral("onetouch"), vss::virtual_port_kind::pty, true);
        const auto second = backend.create_virtual_port(
            QStringLiteral("port-2"), vss::virtual_port_kind::pty, true);
        REQUIRE(first.has_value());
        REQUIRE(second.has_value());
        onetouch = *first;
        port_2 = *second;
        panel.set_commit_interval(0);
        panel.set_advanced(true);
        panel.set_show_advanced_tabs(false);
        panel.resize(1500, 420);
        panel.show();
        QApplication::processEvents();
        panel.handle_events(sample_traffic(onetouch, port_2));
        // A dropped-bytes row, for its tag.
        static_cast<vss::gui::MonitorModel*>(panel.table()->model())
            ->append_drop(QStringLiteral("onetouch"), 5);
        QApplication::processEvents();
    }

    QTableView* table() { return panel.table(); }
};

/// Puts the density and the theme back when a test ends, however it ends.
struct theme_guard
{
    theme_guard()
    {
        QSettings().remove(QStringLiteral("ui/monitorColumnWidths"));
    }

    ~theme_guard()
    {
        vss::gui::Theme& theme = vss::gui::Theme::instance();
        theme.set_density(vss::gui::density_mode::comfortable);
        theme.set_mode(vss::gui::theme_mode::light);
        QSettings().remove(QStringLiteral("ui/monitorColumnWidths"));
        QApplication::processEvents();
    }

    theme_guard(const theme_guard&) = delete;
    theme_guard& operator=(const theme_guard&) = delete;
};

/// The theme's font for `style`, made as many times larger as the table's text
/// is larger than the body text.
QFont cell_font(const QTableView* table, vss::gui::text_style style)
{
    const vss::gui::Theme& theme = vss::gui::Theme::instance();
    QFont font = theme.font(style);
    font.setPointSizeF(font.pointSizeF() * table->font().pointSizeF() /
                       theme.font(vss::gui::text_style::body).pointSizeF());
    return font;
}

/// The words of the direction tags are in the semi-bold caption font.
QFont tag_font(const QTableView* table)
{
    QFont font = cell_font(table, vss::gui::text_style::caption);
    font.setWeight(QFont::DemiBold);
    return font;
}

/// The rule of the design (D2) written out, with the 24 px floor in both
/// densities until the owner answers question 1.
int expected_row_height(const QTableView* table, vss::gui::density_mode mode)
{
    const vss::gui::Theme& theme = vss::gui::Theme::instance();
    const int text = std::max(
        QFontMetrics(cell_font(table, vss::gui::text_style::data)).height(),
        QFontMetrics(cell_font(table, vss::gui::text_style::caption)).height());
    const int pad = mode == vss::gui::density_mode::compact ? theme.space(0) / 2
                                                            : theme.space(0);
    return std::max(theme.metric(QStringLiteral("minTarget")), text + 2 * pad);
}

/// D3: the header's own text and a little above and below, at least 24 px.
int expected_header_height(const QTableView* table)
{
    const vss::gui::Theme& theme = vss::gui::Theme::instance();
    return std::max(theme.metric(QStringLiteral("minTarget")),
                    QFontMetrics(table->horizontalHeader()->font()).height() +
                        2 * theme.space(0));
}

/// What the delegate of a column asks for a cell: its text, in the cell's
/// font, with its padding.
int cell_hint(QTableView* table, int row, int column)
{
    QStyleOptionViewItem option;
    option.initFrom(table);
    option.widget = table;
    QAbstractItemDelegate* delegate = table->itemDelegateForColumn(column);
    if (delegate == nullptr)
        delegate = table->itemDelegate();
    return delegate->sizeHint(option, table->model()->index(row, column))
        .width();
}

/// Nothing clipped: every heading has the width the header asks for, and the
/// cells of every column but Preview have the width their delegate asks for.
/// (Preview is cut on purpose, with an ellipsis.)
void require_nothing_clipped(QTableView* table)
{
    QHeaderView* header = table->horizontalHeader();
    for (int column = 0; column < header->count(); ++column)
        REQUIRE(header->sectionSize(column) >= header->sectionSizeHint(column));
    for (int row = 0; row < table->model()->rowCount(); ++row)
    {
        for (const int column :
             {0, 1, 2, 3, int{vss::gui::MonitorModel::gap_column}})
        {
            REQUIRE(cell_hint(table, row, column) <=
                    header->sectionSize(column));
        }
    }
}

/// The words of the three tags, as the model shows them.
QStringList tag_words()
{
    return {vss::gui::MonitorModel::tr("RX"), vss::gui::MonitorModel::tr("TX"),
            vss::gui::MonitorModel::tr("DROP")};
}

/// Makes the text of the panel `factor` times as large as the body text. The
/// style sheet that a change of density applies again takes back a font that
/// `vss_test::scale_text` set on a widget (a person's text size comes through
/// `Theme` and stays), so the test sets it again after each change.
void keep_text_scaled(vss::gui::MonitorPanel& panel, double factor)
{
    if (factor == 1.0)
        return;
    const double body = vss::gui::Theme::instance()
                            .font(vss::gui::text_style::body)
                            .pointSizeF();
    if (panel.table()->font().pointSizeF() < body * factor * 0.99)
        vss_test::scale_text(&panel, factor);
    QApplication::processEvents();
}

/// A key press with Ctrl and Alt, sent to the table the way a person's would.
void press_ctrl_alt(QTableView* table, int key)
{
    QKeyEvent press(QEvent::KeyPress, key,
                    Qt::ControlModifier | Qt::AltModifier);
    QApplication::sendEvent(table, &press);
    QApplication::processEvents();
}

} // namespace

TEST_CASE("monitor panel: a break is a row between the data rows with no bytes")
{
    using namespace std::chrono_literals;
    vss::gui::MonitorModel model;
    vss::gui::gui_event brk;
    brk.kind = vss::event_kind::line_break;
    brk.endpoint = 1;
    brk.name = QStringLiteral("COM9");
    brk.direction = vss::data_direction::tx;
    brk.duration = 2ms;
    brk.measured = true;
    brk.phase = vss::break_phase::complete;
    model.append_events({data_event(1, QStringLiteral("COM9"),
                                    vss::data_direction::tx, QByteArray("AB")),
                         brk,
                         data_event(1, QStringLiteral("COM9"),
                                    vss::data_direction::tx, QByteArray("CD"))});
    REQUIRE_EQ(model.rowCount(), 3);
    REQUIRE_EQ(model.data(model.index(0, 4)).toString(), QStringLiteral("AB"));
    REQUIRE_EQ(model.data(model.index(1, 2)).toString(), QStringLiteral("TX"));
    REQUIRE(model.data(model.index(1, 3)).toString().isEmpty());
    REQUIRE(model.data(model.index(1, 4)).toString().startsWith(
        QStringLiteral("Break")));
    REQUIRE(model.data(model.index(1, 4)).toString().contains(
        QStringLiteral("2")));
    REQUIRE_EQ(model.data(model.index(2, 4)).toString(), QStringLiteral("CD"));
    REQUIRE(model.data(model.index(1, 0), Qt::AccessibleTextRole)
                .toString()
                .contains(QStringLiteral("Break")));
}

TEST_CASE("monitor model: the decoded view shows frames in place of the raw "
          "reads of a decoded port, and a capture still holds the bytes")
{
    vss::gui::MonitorModel model;
    auto read = data_event(1, QStringLiteral("bus"), vss::data_direction::rx,
                           QByteArray::fromHex("1002500011"));
    read.when = vss::clock_type::now();
    auto other = data_event(2, QStringLiteral("other"), vss::data_direction::rx,
                            QByteArray("AB"));
    other.when = read.when;
    model.append_events({read, other});
    model.append_frames({{1, QStringLiteral("bus"), true, 9,
                          QStringLiteral("probe \u00b7 destination 80")}});
    // The raw view has no frame rows.
    REQUIRE_EQ(model.rowCount(), 2);

    model.set_decoded_ports({1});
    model.set_decoded_view(true);
    REQUIRE_EQ(model.rowCount(), 2);
    REQUIRE_EQ(model.data(model.index(0, 1)).toString(),
               QStringLiteral("other"));
    REQUIRE_EQ(model.data(model.index(1, 3)).toString(), QStringLiteral("9"));
    REQUIRE_EQ(model.data(model.index(1, 4)).toString(),
               QStringLiteral("probe \u00b7 destination 80"));
    REQUIRE_EQ(model.export_capture().records.size(), std::size_t{2});

    model.set_decoded_view(false);
    REQUIRE_EQ(model.rowCount(), 2);
    REQUIRE_EQ(model.data(model.index(0, 1)).toString(), QStringLiteral("bus"));
}

TEST_CASE("monitor panel: Decoded is offered while a decoder runs, and shows "
          "what it finds")
{
    vss::gui::FakeStudioBackend backend;
    const auto bus = backend.create_virtual_port(
        QStringLiteral("bus"), vss::virtual_port_kind::pty, true);
    REQUIRE(bus.has_value());
    vss::gui::FakePluginBackend plugins;
    vss::gui::MonitorPanel panel{backend};
    panel.set_commit_interval(0);
    panel.set_plugin_backend(&plugins);
    auto* model = static_cast<vss::gui::MonitorModel*>(panel.table()->model());

    // Asked for before the decoder runs: it turns on when it does.
    panel.show_decoded_view();
    REQUIRE(!model->decoded_view());

    vss::gui::plugin_view plugin;
    plugin.id = QStringLiteral("com.example.protocol");
    vss::gui::plugin_instance_view instance;
    instance.number = 1;
    instance.decoder = true;
    instance.state = vss::gui::plugin_instance_state::running;
    plugin.instances.push_back(instance);
    plugins.set_plugins({plugin});
    QApplication::processEvents();
    REQUIRE(model->decoded_view());

    panel.handle_events(
        {data_event(*bus, QStringLiteral("bus"), vss::data_direction::rx,
                    QByteArray("raw"))});
    plugins.add_frame(
        plugin.id, 1,
        {QStringLiteral("bus"), true, 9, QStringLiteral("sta\u202etus")});
    panel.read_decoded();
    // The frame, without the direction override, and not the raw read.
    REQUIRE_EQ(model->rowCount(), 1);
    REQUIRE_EQ(model->data(model->index(0, 4)).toString(),
               QStringLiteral("status"));

    // The decoder goes: the raw rows are back and the choice is off.
    plugins.set_plugins({});
    QApplication::processEvents();
    REQUIRE(!model->decoded_view());
    REQUIRE_EQ(model->rowCount(), 1);
    REQUIRE_EQ(model->data(model->index(0, 4)).toString(),
               QStringLiteral("raw"));
}

TEST_CASE("monitor panel: review pictures in both themes and both densities")
{
    // For a person to look at, never committed: written beside the build, in
    // gui-shots/monitor-density. VSS_MONITOR_SHOT_TAG names the set, so a run
    // before a change and a run after it do not overwrite each other.
    const QString tag = qEnvironmentVariableIsSet("VSS_MONITOR_SHOT_TAG")
                            ? qEnvironmentVariable("VSS_MONITOR_SHOT_TAG")
                            : QStringLiteral("after");
    const theme_guard guard;
    vss::gui::FakeStudioBackend backend;
    const auto onetouch = backend.create_virtual_port(
        QStringLiteral("onetouch"), vss::virtual_port_kind::pty, true);
    const auto port_2 = backend.create_virtual_port(
        QStringLiteral("port-2"), vss::virtual_port_kind::pty, true);
    REQUIRE(onetouch.has_value());
    REQUIRE(port_2.has_value());

    vss::gui::Pane pane(QStringLiteral("Monitor"));
    auto* panel = new vss::gui::MonitorPanel(backend);
    pane.set_body(panel);
    panel->attach_header(pane.header());
    panel->set_advanced(true);
    panel->set_show_advanced_tabs(false);
    panel->set_commit_interval(0);
    pane.resize(1100, 360);
    pane.show();
    QApplication::processEvents();
    panel->handle_events(sample_traffic(*onetouch, *port_2));
    QApplication::processEvents();

    // Hex shows the bytes of the frame; ASCII would show dots.
    for (QCheckBox* box : pane.findChildren<QCheckBox*>())
    {
        if (box->text() == QStringLiteral("Hex"))
            box->setChecked(true);
    }
    QApplication::processEvents();
    auto* table = pane.findChild<QTableView*>();
    REQUIRE(table != nullptr);
    REQUIRE_EQ(table->model()->rowCount(), 28);

    const QString directory =
        QDir(QCoreApplication::applicationDirPath())
            .filePath(QStringLiteral("../gui-shots/monitor-density"));
    REQUIRE(QDir().mkpath(directory));

    vss::gui::Theme& theme = vss::gui::Theme::instance();
    for (const auto density :
         {vss::gui::density_mode::comfortable, vss::gui::density_mode::compact})
    {
        for (const auto mode :
             {vss::gui::theme_mode::light, vss::gui::theme_mode::dark})
        {
            theme.set_density(density);
            theme.set_mode(mode);
            QApplication::processEvents();
            const bool compact = density == vss::gui::density_mode::compact;
            const bool dark = mode == vss::gui::theme_mode::dark;
            const QString name =
                QStringLiteral("monitor-%1-%2-%3.png")
                    .arg(tag,
                         compact ? QStringLiteral("compact")
                                 : QStringLiteral("comfortable"),
                         dark ? QStringLiteral("dark")
                              : QStringLiteral("light"));
            REQUIRE(pane.grab().save(QDir(directory).filePath(name)));
            if (!dark)
            {
                const int header = table->horizontalHeader()->height();
                const int row = table->rowHeight(0);
                // The two panes of the design: the screenshot's row area
                // (308 px) and the smaller dock (196 px less its 44 px pane
                // header).
                std::printf("[monitor %s %s] header %d px, row %d px, rows in "
                            "308 px: %d, rows in 152 px: %d\n",
                            qPrintable(tag),
                            compact ? "compact" : "comfortable", header, row,
                            (308 - header) / row, (152 - header) / row);
            }
        }
    }
}

TEST_CASE("monitor panel: rows and header are as tall as their text needs")
{
    // T-D1.
    const theme_guard guard;
    monitor_fixture fixture;
    QTableView* table = fixture.table();
    const vss::gui::Theme& theme = vss::gui::Theme::instance();
    REQUIRE_EQ(theme.metric(QStringLiteral("minTarget")), 24);

    for (const auto mode :
         {vss::gui::density_mode::comfortable, vss::gui::density_mode::compact})
    {
        vss::gui::Theme::instance().set_density(mode);
        QApplication::processEvents();
        const int row = table->rowHeight(0);
        REQUIRE_EQ(row, expected_row_height(table, mode));
        // The 24 px floor applies in both densities (open question 1 of the
        // Monitor design asks whether Compact may go lower).
        REQUIRE(row >= 24);
        REQUIRE_EQ(table->verticalHeader()->defaultSectionSize(), row);
        REQUIRE_EQ(table->horizontalHeader()->height(),
                   expected_header_height(table));
        REQUIRE(table->horizontalHeader()->height() >= 24);
        // Every row has one height.
        REQUIRE_EQ(table->rowHeight(table->model()->rowCount() - 1), row);
        REQUIRE_EQ(table->verticalHeader()->sectionResizeMode(0),
                   QHeaderView::Fixed);
    }

    // The rows that fit in the two panes of the design, against today's 28 px
    // rows under a 28 px header (10 and 4). Printed for a person: how many
    // rows fit depends on the font of the platform, so only what holds with
    // any font is required.
    vss::gui::Theme::instance().set_density(
        vss::gui::density_mode::comfortable);
    QApplication::processEvents();
    const int header = table->horizontalHeader()->height();
    const int comfortable_row = table->rowHeight(0);
    vss::gui::Theme::instance().set_density(vss::gui::density_mode::compact);
    QApplication::processEvents();
    const int compact_row = table->rowHeight(0);
    std::printf("[monitor after] header %d px, row %d px (compact %d px), rows "
                "in 308 px: %d (before: 28, 28, 10), rows in 152 px: %d "
                "(before: 4)\n",
                header, comfortable_row, compact_row,
                (308 - header) / comfortable_row,
                (152 - header) / comfortable_row);
    REQUIRE(compact_row >= 24);
    REQUIRE(compact_row <= comfortable_row);
    // The rows hold their text, and are denser than the 28 px they were.
    REQUIRE(comfortable_row >=
            QFontMetrics(cell_font(table, vss::gui::text_style::data)).height());
    REQUIRE(comfortable_row < 28);
}

TEST_CASE("monitor panel: at 200 percent text nothing is clipped")
{
    // T-D2.
    const theme_guard guard;
    for (const double factor : {1.0, 2.0})
    {
        monitor_fixture fixture;
        fixture.panel.resize(2600, 500);
        if (factor != 1.0)
            vss_test::scale_text(&fixture.panel, factor);
        QApplication::processEvents();
        QTableView* table = fixture.table();
        const QFont data = cell_font(table, vss::gui::text_style::data);
        if (factor != 1.0)
        {
            REQUIRE(data.pointSizeF() >=
                    factor * vss::gui::Theme::instance()
                                 .font(vss::gui::text_style::data)
                                 .pointSizeF());
        }
        REQUIRE_EQ(
            table->rowHeight(0),
            expected_row_height(table, vss::gui::density_mode::comfortable));
        REQUIRE(table->rowHeight(0) >= QFontMetrics(data).height());
        REQUIRE(table->horizontalHeader()->sectionSize(0) >=
                QFontMetrics(data).horizontalAdvance(
                    QStringLiteral("00:00:00.000")));
        const QFontMetrics tag(tag_font(table));
        for (const QString& word : tag_words())
        {
            REQUIRE(table->horizontalHeader()->sectionSize(2) >=
                    tag.horizontalAdvance(word) + 12);
        }
        require_nothing_clipped(table);

        // The controls of the bar stay inside it and keep their minimum size.
        auto* filter = fixture.panel.findChild<QComboBox*>();
        REQUIRE(filter != nullptr);
        QWidget* bar = filter->parentWidget();
        REQUIRE(bar != nullptr);
        for (QWidget* control :
             bar->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly))
        {
            if (!control->isVisibleTo(bar))
                continue;
            REQUIRE(bar->rect().contains(control->geometry()));
            REQUIRE(control->width() >= control->minimumSizeHint().width());
        }
    }
}

namespace
{

/// The catalogues of the eight languages.
QStringList catalogue_codes()
{
    return {QStringLiteral("de"),    QStringLiteral("es"), QStringLiteral("fr"),
            QStringLiteral("he"),    QStringLiteral("yi"), QStringLiteral("ja"),
            QStringLiteral("zh_CN"), QStringLiteral("ar")};
}

/// Compiles the catalogue of `code`, installs it and removes it again when it
/// goes out of scope.
class catalogue_in_use
{
public:
    explicit catalogue_in_use(const QString& code)
    {
        const QString qm = QStringLiteral(VSS_I18N_SCRATCH_DIR "/monitor_") +
                           code + QStringLiteral(".qm");
        QFile::remove(qm);
        QProcess lrelease;
        lrelease.start(QStringLiteral(VSS_LRELEASE_EXE),
                       {QStringLiteral(VSS_TRANSLATIONS_DIR "/vss_gui_") +
                            code + QStringLiteral(".ts"),
                        QStringLiteral("-qm"), qm});
        REQUIRE(lrelease.waitForFinished(120000));
        REQUIRE_EQ(lrelease.exitCode(), 0);
        translator_ = vss::gui::make_catalogue_translator(qm, &owner_);
        REQUIRE(translator_ != nullptr);
        QCoreApplication::installTranslator(translator_);
        QApplication::processEvents();
    }

    ~catalogue_in_use()
    {
        QCoreApplication::removeTranslator(translator_);
        QApplication::processEvents();
    }

    catalogue_in_use(const catalogue_in_use&) = delete;
    catalogue_in_use& operator=(const catalogue_in_use&) = delete;

private:
    QObject owner_;
    QTranslator* translator_ = nullptr;
};

} // namespace

TEST_CASE("monitor panel: no heading or tag is clipped in any language")
{
    // T-D3: the headings and the DROP tag in each of the eight catalogues.
    const theme_guard guard;
    for (const QString& code : catalogue_codes())
    {
        try
        {
            const catalogue_in_use catalogue(code);
            monitor_fixture fixture;
            QTableView* table = fixture.table();
            QHeaderView* header = table->horizontalHeader();
            // The headings are in the language.
            REQUIRE_EQ(table->model()
                           ->headerData(2, Qt::Horizontal, Qt::DisplayRole)
                           .toString(),
                       vss::gui::MonitorModel::tr("Direction"));
            require_nothing_clipped(table);
            const QFontMetrics tag(tag_font(table));
            for (const QString& word : tag_words())
                REQUIRE(header->sectionSize(2) >=
                        tag.horizontalAdvance(word) + 12);
            // The last row is the DROP row.
            REQUIRE_EQ(table->model()
                           ->index(table->model()->rowCount() - 1, 2)
                           .data()
                           .toString(),
                       vss::gui::MonitorModel::tr("DROP"));
        }
        catch (const vss_test::failure& failed)
        {
            throw vss_test::failure(code.toStdString() + ": " + failed.what());
        }
    }
}

TEST_CASE("monitor panel: a change of language refits the columns")
{
    const theme_guard guard;
    monitor_fixture fixture;
    QTableView* table = fixture.table();
    const QString english =
        table->model()->headerData(2, Qt::Horizontal).toString();
    {
        const catalogue_in_use catalogue(QStringLiteral("de"));
        REQUIRE(table->model()->headerData(2, Qt::Horizontal).toString() !=
                english);
        require_nothing_clipped(table);
    }
    REQUIRE_EQ(table->model()->headerData(2, Qt::Horizontal).toString(),
               english);
    require_nothing_clipped(table);
}

TEST_CASE("monitor panel: the Density setting changes the Monitor")
{
    // T-D4: the theme alone does it.
    const theme_guard guard;
    for (const double factor : {1.0, 2.0})
    {
        monitor_fixture fixture;
        if (factor != 1.0)
            vss_test::scale_text(&fixture.panel, factor);
        QApplication::processEvents();
        QTableView* table = fixture.table();
        vss::gui::Theme& theme = vss::gui::Theme::instance();

        theme.set_density(vss::gui::density_mode::comfortable);
        QApplication::processEvents();
        keep_text_scaled(fixture.panel, factor);
        const int comfortable_row = table->rowHeight(0);
        const int comfortable_time = table->columnWidth(0);
        REQUIRE_EQ(
            comfortable_row,
            expected_row_height(table, vss::gui::density_mode::comfortable));

        theme.set_density(vss::gui::density_mode::compact);
        QApplication::processEvents();
        keep_text_scaled(fixture.panel, factor);
        const int compact_row = table->rowHeight(0);
        REQUIRE_EQ(compact_row,
                   expected_row_height(table, vss::gui::density_mode::compact));
        REQUIRE(compact_row >= 24);
        REQUIRE(compact_row <= comfortable_row);
        // Compact has less space at the sides of a cell, so the same text
        // asks for a narrower column.
        REQUIRE(table->columnWidth(0) < comfortable_time);
        if (factor > 1.0)
        {
            // With larger text the rows are taller than the floor, so the
            // density shows in the row height too.
            REQUIRE(compact_row < comfortable_row);
        }
        require_nothing_clipped(table);

        theme.set_density(vss::gui::density_mode::comfortable);
        QApplication::processEvents();
        keep_text_scaled(fixture.panel, factor);
        REQUIRE_EQ(table->rowHeight(0), comfortable_row);
        REQUIRE_EQ(table->columnWidth(0), comfortable_time);
    }
}

TEST_CASE("monitor panel: columns can be resized and the widths are kept")
{
    // T-D5.
    const theme_guard guard;
    int saved_width = 0;
    int default_width = 0;
    {
        monitor_fixture fixture;
        QTableView* table = fixture.table();
        QHeaderView* header = table->horizontalHeader();
        for (int column = 0; column < 4; ++column)
        {
            REQUIRE_EQ(header->sectionResizeMode(column),
                       QHeaderView::Interactive);
        }
        REQUIRE_EQ(header->sectionResizeMode(4), QHeaderView::Stretch);
        REQUIRE_EQ(header->minimumSectionSize(),
                   vss::gui::PortsPanel::kMinimumColumnWidth);
        REQUIRE_EQ(vss::gui::MonitorPanel::kMinimumColumnWidth, 48);
        REQUIRE(!header->sectionsMovable());
        REQUIRE_EQ(header->accessibleName(),
                   vss::gui::MonitorPanel::tr("Traffic table columns"));

        // The keyboard: Right chooses the column, Ctrl+Alt+Right widens it by
        // 16 px, Ctrl+Alt+Left narrows it, Ctrl+Alt+0 fits it.
        QString message;
        QObject::connect(&fixture.panel,
                         &vss::gui::MonitorPanel::status_message,
                         [&message](const QString& text) { message = text; });
        table->setFocus();
        table->setCurrentIndex(table->model()->index(0, 1));
        QApplication::processEvents();
        default_width = header->sectionSize(1);
        press_ctrl_alt(table, Qt::Key_Right);
        REQUIRE_EQ(header->sectionSize(1), default_width + 16);
        REQUIRE(message.contains(QString::number(default_width + 16)));
        press_ctrl_alt(table, Qt::Key_Left);
        press_ctrl_alt(table, Qt::Key_Left);
        REQUIRE_EQ(header->sectionSize(1), default_width - 16);
        for (int step = 0; step < 20; ++step)
            press_ctrl_alt(table, Qt::Key_Left);
        REQUIRE_EQ(header->sectionSize(1),
                   vss::gui::PortsPanel::kMinimumColumnWidth);
        press_ctrl_alt(table, Qt::Key_0);
        REQUIRE_EQ(header->sectionSize(1), default_width);
        // Preview takes the rest and has no width to change.
        table->setCurrentIndex(table->model()->index(0, 4));
        const int preview = header->sectionSize(4);
        press_ctrl_alt(table, Qt::Key_Right);
        REQUIRE_EQ(header->sectionSize(4), preview);

        // A drag of the divider.
        header->resizeSection(0, 150);
        QApplication::processEvents();
        saved_width = header->sectionSize(0);
        REQUIRE_EQ(saved_width, 150);
        fixture.panel.save_column_widths();
    }

    // A new panel keeps the width the user chose and the default of the rest.
    {
        monitor_fixture fixture;
        QTableView* table = fixture.table();
        QHeaderView* header = table->horizontalHeader();
        REQUIRE(std::abs(header->sectionSize(0) - saved_width) <= 1);
        REQUIRE_EQ(header->sectionSize(1), default_width);
        require_nothing_clipped(table);
    }

    // The width is kept as a number of characters, so it still fits when the
    // text is twice as large, and so does the heading.
    {
        monitor_fixture fixture;
        vss_test::scale_text(&fixture.panel, 2.0);
        QApplication::processEvents();
        QTableView* table = fixture.table();
        QHeaderView* header = table->horizontalHeader();
        REQUIRE(header->sectionSize(0) >= saved_width * 2 - 16);
        require_nothing_clipped(table);
    }

    // A width saved as nonsense is ignored.
    QSettings().setValue(QStringLiteral("ui/monitorColumnWidths"),
                         QStringList{QStringLiteral("x"), QStringLiteral("-3"),
                                     QStringLiteral("0"),
                                     QStringLiteral("1e9")});
    {
        monitor_fixture fixture;
        QTableView* table = fixture.table();
        REQUIRE_EQ(table->horizontalHeader()->sectionSize(1), default_width);
        require_nothing_clipped(table);
    }
}

namespace
{

/// A Monitor panel over two ports joined by a link, with no traffic: the
/// counters of the ports and of the link are moved by the tests.
struct drop_fixture
{
    vss::gui::FakeStudioBackend backend;
    vss::gui::MonitorPanel panel{backend};
    vss::endpoint_id device = 0;
    vss::endpoint_id other = 0;
    vss::link_id link = 0;

    drop_fixture()
    {
        const auto first = backend.create_virtual_port(
            QStringLiteral("device"), vss::virtual_port_kind::pty, true);
        const auto second = backend.create_virtual_port(
            QStringLiteral("other"), vss::virtual_port_kind::pty, true);
        REQUIRE(first.has_value());
        REQUIRE(second.has_value());
        device = *first;
        other = *second;
        const auto joined = backend.join({device}, other, {});
        REQUIRE(joined.has_value());
        link = *joined;
        panel.set_commit_interval(0);
        panel.set_advanced(true);
        panel.set_show_advanced_tabs(false);
        panel.resize(900, 300);
        panel.show();
        QApplication::processEvents();
    }

    vss::gui::MonitorModel* model()
    {
        return static_cast<vss::gui::MonitorModel*>(panel.table()->model());
    }

    /// The Preview text of a row.
    QString preview(int row)
    {
        return model()->data(model()->index(row, 4)).toString();
    }
};

} // namespace

TEST_CASE("monitor panel: a port's own dropped writes are a DROP row with the "
          "growth and no payload")
{
    drop_fixture fixture;
    vss::gui::MonitorModel* model = fixture.model();
    REQUIRE_EQ(model->rowCount(), 0);

    // The first look is the baseline, and a counter that does not move adds
    // nothing.
    fixture.backend.add_port_dropped(fixture.device, 0);
    REQUIRE_EQ(model->rowCount(), 0);

    fixture.backend.add_port_dropped(fixture.device, 12);
    REQUIRE_EQ(model->rowCount(), 1);
    const vss::gui::traffic_row* row = model->row_at(0);
    REQUIRE(row != nullptr);
    REQUIRE(row->dropped);
    REQUIRE(row->direction == vss::gui::traffic_direction::drop);
    REQUIRE_EQ(row->bytes, std::uint64_t{12});
    REQUIRE_EQ(row->endpoint, fixture.device);
    REQUIRE_EQ(row->port, QStringLiteral("device"));
    REQUIRE(row->data.empty());
    REQUIRE_EQ(model->data(model->index(0, 2)).toString(),
               vss::gui::MonitorModel::tr("DROP"));
    REQUIRE_EQ(fixture.preview(0),
               vss::gui::MonitorModel::tr("port did not take the write"));
    // The text says the port's own write, not the owner policy.
    REQUIRE(!fixture.preview(0).contains(QStringLiteral("owner")));

    // The row is the growth since the last look.
    fixture.backend.add_port_dropped(fixture.device, 5);
    REQUIRE_EQ(model->rowCount(), 2);
    REQUIRE_EQ(model->row_at(1)->bytes, std::uint64_t{5});

    // Another port is its own row, named for it.
    fixture.backend.add_port_dropped(fixture.other, 1);
    REQUIRE_EQ(model->rowCount(), 3);
    REQUIRE_EQ(model->row_at(2)->port, QStringLiteral("other"));
}

TEST_CASE("monitor panel: a link's drop and a port's own drop are one row each, "
          "never the same bytes twice")
{
    drop_fixture fixture;
    vss::gui::MonitorModel* model = fixture.model();
    fixture.backend.add_link_dropped(fixture.link, 3);
    REQUIRE_EQ(model->rowCount(), 1);
    REQUIRE(!model->row_at(0)->port_write);
    REQUIRE_EQ(model->row_at(0)->bytes, std::uint64_t{3});
    REQUIRE_EQ(fixture.preview(0),
               vss::gui::MonitorModel::tr("not the owner, not forwarded"));

    // A growth of the port's counter adds a row of the port, and none for the
    // link: the link's counter has not moved.
    fixture.backend.add_port_dropped(fixture.other, 4);
    REQUIRE_EQ(model->rowCount(), 2);
    REQUIRE(model->row_at(1)->port_write);
    REQUIRE_EQ(model->row_at(1)->bytes, std::uint64_t{4});

    // Looking again with nothing new adds nothing.
    fixture.backend.add_port_dropped(fixture.other, 0);
    REQUIRE_EQ(model->rowCount(), 2);
}

TEST_CASE("monitor panel: a port's own DROP row follows the filters, Pause and "
          "the history")
{
    drop_fixture fixture;
    vss::gui::MonitorModel* model = fixture.model();

    // Dropped off: the row is not shown. Dropped on again: it is.
    model->set_filters(0, true, true, false, {});
    fixture.backend.add_port_dropped(fixture.device, 2);
    REQUIRE_EQ(model->rowCount(), 0);
    model->set_filters(0, true, true, true, {});
    REQUIRE_EQ(model->rowCount(), 1);

    // The port filter keeps the rows of that port only.
    fixture.backend.add_port_dropped(fixture.other, 2);
    REQUIRE_EQ(model->rowCount(), 2);
    model->set_filters(fixture.other, true, true, true, {});
    REQUIRE_EQ(model->rowCount(), 1);
    REQUIRE_EQ(model->row_at(0)->port, QStringLiteral("other"));
    model->set_filters(0, true, true, true, {});

    // The search looks at the text of the row.
    model->set_filters(0, true, true, true, QStringLiteral("take the write"));
    REQUIRE_EQ(model->rowCount(), 2);
    model->set_filters(0, true, true, true, QStringLiteral("owner"));
    REQUIRE_EQ(model->rowCount(), 0);
    model->set_filters(0, true, true, true, {});

    // Paused: no row is taken, and what happened meanwhile is not added when
    // the Monitor goes on.
    model->set_paused(true);
    fixture.backend.add_port_dropped(fixture.device, 9);
    REQUIRE_EQ(model->rowCount(), 2);
    model->set_paused(false);
    REQUIRE_EQ(model->rowCount(), 2);
    fixture.backend.add_port_dropped(fixture.device, 1);
    REQUIRE_EQ(model->rowCount(), 3);

    // The history keeps its limit.
    model->set_max_rows(2);
    REQUIRE_EQ(model->rowCount(), 2);
    fixture.backend.add_port_dropped(fixture.device, 1);
    REQUIRE_EQ(model->rowCount(), 2);
}

TEST_CASE("monitor panel: a port that appears later starts from the count it "
          "has")
{
    drop_fixture fixture;
    vss::gui::MonitorModel* model = fixture.model();
    fixture.backend.add_port_dropped(fixture.device, 10);
    REQUIRE_EQ(model->rowCount(), 1);

    // A port that appears later starts from the count it has.
    const auto added = fixture.backend.create_virtual_port(
        QStringLiteral("late"), vss::virtual_port_kind::pty, true);
    REQUIRE(added.has_value());
    QApplication::processEvents();
    REQUIRE_EQ(model->rowCount(), 1);
    fixture.backend.add_port_dropped(*added, 6);
    REQUIRE_EQ(model->rowCount(), 2);
    REQUIRE_EQ(model->row_at(1)->port, QStringLiteral("late"));

    // A port that is gone leaves nothing behind: its counter is not looked at
    // again, and a later port has a number of its own.
    REQUIRE(fixture.backend.remove_port(*added).has_value());
    QApplication::processEvents();
    REQUIRE_EQ(model->rowCount(), 2);
    fixture.backend.add_port_dropped(fixture.device, 1);
    REQUIRE_EQ(model->rowCount(), 3);
}

namespace
{

using vss::gui::highlight_colour;
using vss::gui::highlight_rule;
using vss::gui::MonitorModel;

/// Takes the saved highlight rules away before and after a test.
struct highlights_guard
{
    highlights_guard() { clear(); }
    ~highlights_guard() { clear(); }
    highlights_guard(const highlights_guard&) = delete;
    highlights_guard& operator=(const highlights_guard&) = delete;

    static void clear()
    {
        QSettings().remove(QStringLiteral("ui/monitorHighlights"));
    }
};

vss::gui::gui_event timed_event(vss::time_point when, const QByteArray& data)
{
    auto event =
        data_event(1, QStringLiteral("COM9"), vss::data_direction::rx, data);
    event.when = when;
    return event;
}

QString cell(const MonitorModel& model, int row, int column)
{
    return model.data(model.index(row, column)).toString();
}

} // namespace

TEST_CASE("monitor model: Gap is the time since the row above, and passes over "
          "a row with no engine time")
{
    using namespace std::chrono_literals;
    constexpr int kGap = MonitorModel::gap_column;
    const auto start = vss::time_point{} + 10s;
    MonitorModel model;
    model.append_events(
        {timed_event(start, "a"), timed_event(start + 1500us, "b")});
    model.append_drop(QStringLiteral("COM9"), 3);
    model.append_events({timed_event(start + 2001500us, "c"),
                         // A write stamped a little before the row above.
                         timed_event(start + 2001400us, "d")});
    const QLocale locale;
    REQUIRE(cell(model, 0, kGap).isEmpty());
    REQUIRE_EQ(cell(model, 1, kGap), locale.toString(1.5, 'f', 3) + " ms");
    REQUIRE(cell(model, 2, kGap).isEmpty());
    REQUIRE_EQ(cell(model, 3, kGap), locale.toString(2.0, 'f', 3) + " s");
    REQUIRE_EQ(cell(model, 4, kGap), locale.toString(0.0, 'f', 3) + " ms");

    // The gap is to the row above in the table, so a filter changes it.
    model.set_filters(0, true, true, true, QStringLiteral("c"));
    REQUIRE_EQ(cell(model, 0, kGap), QString());
}

TEST_CASE("monitor model: the first highlight rule that matches colours a row, "
          "and a rule that cannot be used does nothing")
{
    const auto now = vss::clock_type::now();
    MonitorModel model;
    model.append_events({timed_event(now, "Error 7"),
                         timed_event(now, QByteArray::fromHex("10025f")),
                         timed_event(now, "fine")});
    const auto background = [&model](int row)
    { return model.data(model.index(row, 0), MonitorModel::row_colour_role); };
    REQUIRE(!background(0).isValid());

    model.set_highlights(
        {{QStringLiteral("abc"), true, highlight_colour::red},
         {QStringLiteral("ERROR"), false, highlight_colour::green},
         {QStringLiteral("error 7"), false, highlight_colour::red},
         {QStringLiteral("10 02"), true, highlight_colour::violet}});
    const vss::gui::Theme& theme = vss::gui::Theme::instance();
    REQUIRE_EQ(background(0).value<QColor>(),
               theme.colour(vss::gui::colour_role::okSoft));
    REQUIRE_EQ(background(1).value<QColor>(),
               theme.colour(vss::gui::colour_role::violetSoft));
    REQUIRE(!background(2).isValid());
    REQUIRE(model.data(model.index(0, 0), Qt::AccessibleTextRole)
                .toString()
                .contains(QStringLiteral("ERROR")));

    // New rules replace what the rows remembered.
    model.set_highlights(
        {{QStringLiteral("fine"), false, highlight_colour::amber}});
    REQUIRE(!background(0).isValid());
    REQUIRE_EQ(background(2).value<QColor>(),
               theme.colour(vss::gui::colour_role::amberSoft));
    model.set_highlights({});
    REQUIRE(!background(2).isValid());
}

TEST_CASE("monitor model: a text rule also reads the words of a decoded frame")
{
    MonitorModel model;
    model.append_frames(
        {{1, QStringLiteral("bus"), true, 9, QStringLiteral("probe 80")}});
    model.set_decoded_view(true);
    model.set_highlights(
        {{QStringLiteral("Probe"), false, highlight_colour::amber}});
    REQUIRE(model.data(model.index(0, 0), MonitorModel::row_colour_role).isValid());
    model.set_highlights(
        {{QStringLiteral("80"), true, highlight_colour::amber}});
    REQUIRE(!model.data(model.index(0, 0), MonitorModel::row_colour_role).isValid());
}

TEST_CASE("monitor model: bookmarks are found in both directions, survive a "
          "filter and leave with their row")
{
    const auto now = vss::clock_type::now();
    MonitorModel model;
    vss::gui::event_batch events;
    for (int row = 0; row < 6; ++row)
        events.push_back(timed_event(now, QByteArray::number(row)));
    model.append_events(events);
    REQUIRE_EQ(model.find_bookmark(-1, true), -1);
    model.toggle_bookmark(1);
    model.toggle_bookmark(4);
    model.toggle_bookmark(99);
    REQUIRE_EQ(model.find_bookmark(-1, true), 1);
    REQUIRE_EQ(model.find_bookmark(1, true), 4);
    REQUIRE_EQ(model.find_bookmark(4, true), 1);
    REQUIRE_EQ(model.find_bookmark(1, false), 4);
    REQUIRE_EQ(model.find_bookmark(-1, false), 4);

    model.set_filters(0, true, true, true, QStringLiteral("4"));
    REQUIRE_EQ(model.rowCount(), 1);
    REQUIRE(model.bookmarked(0));
    // The only mark is found from its own row.
    REQUIRE_EQ(model.find_bookmark(0, true), 0);
    model.set_filters(0, true, true, true, {});

    // The three oldest rows leave, and the mark on one of them with it.
    model.set_max_rows(3);
    REQUIRE_EQ(model.find_bookmark(-1, true), 1);
    REQUIRE_EQ(model.find_bookmark(1, true), 1);
    model.clear_bookmarks();
    REQUIRE_EQ(model.find_bookmark(-1, true), -1);
}

TEST_CASE("monitor highlights: rules are kept, and nonsense in the settings is "
          "left out")
{
    const highlights_guard guard;
    const std::vector<highlight_rule> rules = {
        {QStringLiteral("a, b"), false, highlight_colour::red},
        {QStringLiteral("10 02"), true, highlight_colour::violet}};
    vss::gui::save_highlight_rules(rules);
    REQUIRE(vss::gui::load_highlight_rules() == rules);
    QSettings().setValue(
        QStringLiteral("ui/monitorHighlights"),
        QStringList{QStringLiteral("hex"), QStringLiteral("amber"),
                    QStringLiteral("1 0"), QStringLiteral("text")});
    REQUIRE(vss::gui::load_highlight_rules().empty());
}

TEST_CASE("monitor highlights: the dialog refuses half a byte and leaves out "
          "an empty row")
{
    vss::gui::HighlightDialog dialog({});
    auto* pattern =
        dialog.findChild<QLineEdit*>(QStringLiteral("highlightPattern"));
    auto* kind = dialog.findChild<QComboBox*>(QStringLiteral("highlightKind"));
    REQUIRE(pattern != nullptr);
    REQUIRE(kind != nullptr);
    REQUIRE(dialog.valid());
    REQUIRE(dialog.rules().empty());
    pattern->setText(QStringLiteral("0d0"));
    REQUIRE(dialog.valid());
    kind->setCurrentIndex(1);
    REQUIRE(!dialog.valid());
    pattern->setText(QStringLiteral("0d 0a"));
    REQUIRE(dialog.valid());
    REQUIRE_EQ(dialog.rules().size(), std::size_t{1});
}

TEST_CASE("monitor panel: Gap sits beside Time in Advanced mode only, and the "
          "keys set and find a bookmark")
{
    const theme_guard guard;
    const highlights_guard rules;
    monitor_fixture fixture;
    QTableView* table = fixture.table();
    QHeaderView* header = table->horizontalHeader();
    REQUIRE_EQ(header->visualIndex(MonitorModel::gap_column), 1);
    REQUIRE(!header->isSectionHidden(MonitorModel::gap_column));
    REQUIRE_EQ(header->visualIndex(MonitorModel::preview_column), 5);

    auto* model = static_cast<MonitorModel*>(table->model());
    table->setFocus();
    table->setCurrentIndex(model->index(2, 0));
    // The window system maps keys to shortcuts, and an event sent to a widget
    // passes that by, so the test sets the shortcut off itself.
    const auto press = [table](int key, Qt::KeyboardModifiers modifiers)
    {
        const QKeySequence wanted(modifiers | static_cast<Qt::Key>(key));
        for (auto* shortcut : table->findChildren<QShortcut*>())
        {
            if (shortcut->key() == wanted)
                Q_EMIT shortcut->activated();
        }
        QApplication::processEvents();
    };
    press(Qt::Key_B, Qt::ControlModifier);
    REQUIRE(model->bookmarked(2));
    table->setCurrentIndex(model->index(7, 0));
    press(Qt::Key_F3, Qt::NoModifier);
    REQUIRE_EQ(table->currentIndex().row(), 2);
    press(Qt::Key_B, Qt::ControlModifier);
    REQUIRE(!model->bookmarked(2));

    fixture.panel.set_advanced(false);
    REQUIRE(header->isSectionHidden(MonitorModel::gap_column));
    fixture.panel.set_advanced(true);
    REQUIRE(!header->isSectionHidden(MonitorModel::gap_column));
}

TEST_CASE("monitor panel: a highlight is painted over every cell of its row")
{
    const theme_guard guard;
    const highlights_guard rules;
    vss::gui::save_highlight_rules(
        {{QStringLiteral("60"), true, highlight_colour::violet}});
    monitor_fixture fixture;
    QTableView* table = fixture.table();
    auto* model = static_cast<MonitorModel*>(table->model());
    const auto colour_at = [&](int row, int column)
    {
        // The top left corner of a cell has no text and no tag.
        const QRect cell = table->visualRect(model->index(row, column));
        return table->viewport()->grab().toImage().pixelColor(
            cell.topLeft() + QPoint(5, 2));
    };
    fixture.panel.set_advanced(false);
    fixture.panel.set_advanced(true);
    table->clearSelection();
    table->scrollToTop();
    QApplication::processEvents();
    int marked = 0;
    while (marked < model->rowCount() &&
           !model->index(marked, 0)
                .data(MonitorModel::row_colour_role)
                .isValid())
        ++marked;
    REQUIRE(marked > 0);
    table->scrollTo(model->index(marked, 0));
    QApplication::processEvents();
    const QColor violet = vss::gui::Theme::instance().colour(
        vss::gui::colour_role::violetSoft);
    for (int column = 0; column < MonitorModel::column_count; ++column)
    {
        REQUIRE_EQ(colour_at(marked, column), violet);
        REQUIRE(colour_at(marked - 1, column) != violet);
    }
}

namespace
{

/// Two ports, a break and bytes that are not text, starting at a known time.
std::vector<vss::capture_record> sample_records()
{
    const auto record = [](std::int64_t offset_ns, const char* port,
                           vss::data_direction direction, vss::byte_buffer data)
    {
        vss::capture_record made;
        made.offset_ns = offset_ns;
        made.offset_ms = offset_ns / 1'000'000;
        made.port = port;
        made.direction = direction;
        made.data = std::move(data);
        return made;
    };
    std::vector<vss::capture_record> records = {
        record(0, "meter", vss::data_direction::rx, {0x01, 0x03, 0x00}),
        record(1'500'000, "logger", vss::data_direction::tx, {0x41, 0x42}),
        record(4'000'000, "meter", vss::data_direction::rx, {}),
        record(9'000'000, "meter", vss::data_direction::rx, {0x0d})};
    records[2].kind = vss::capture_record_kind::line_break;
    records[2].duration_ns = 2'000'000;
    return records;
}

constexpr auto kCaptureStart =
    std::chrono::system_clock::time_point{} + std::chrono::hours(500'000);

QString write_sample(const QTemporaryDir& directory, const QString& name,
                     vss::capture_format format)
{
    const QString path = directory.filePath(name);
    vss::capture_header header;
    header.started = kCaptureStart;
    REQUIRE(static_cast<bool>(vss::write_capture_file(
        path.toStdString(), format, header, sample_records())));
    return path;
}

} // namespace

TEST_CASE("monitor model: a capture that is loaded and exported again is the "
          "same capture")
{
    vss::capture_file file;
    file.started = kCaptureStart;
    file.records = sample_records();
    MonitorModel model;
    // The limits are for live traffic. A file is shown whole.
    model.set_max_rows(2);
    model.load_capture(file);
    REQUIRE_EQ(model.rowCount(), 4);
    REQUIRE_EQ(model.capture_ports().size(), std::size_t{2});
    REQUIRE_EQ(cell(model, 1, MonitorModel::gap_column),
               QLocale().toString(1.5, 'f', 3) + " ms");

    const vss::gui::capture_export out = model.export_capture();
    REQUIRE(out.started == kCaptureStart);
    REQUIRE_EQ(out.records.size(), file.records.size());
    for (std::size_t at = 0; at < out.records.size(); ++at)
    {
        REQUIRE_EQ(out.records[at].offset_ns, file.records[at].offset_ns);
        REQUIRE_EQ(out.records[at].port, file.records[at].port);
        REQUIRE(out.records[at].direction == file.records[at].direction);
        REQUIRE(out.records[at].kind == file.records[at].kind);
        REQUIRE_EQ(out.records[at].duration_ns, file.records[at].duration_ns);
        REQUIRE(out.records[at].data == file.records[at].data);
    }

    // Only the later rows: the start moves with the first of them.
    model.set_filters(model.capture_ports()[1].first, true, true, true, {});
    REQUIRE_EQ(model.rowCount(), 1);
    REQUIRE(model.export_capture().started ==
            kCaptureStart + std::chrono::microseconds(1500));
}

TEST_CASE("capture window: it shows the file with filters by its own ports, "
          "and live traffic stays out")
{
    const theme_guard guard;
    QTemporaryDir directory;
    vss::gui::FakeStudioBackend backend;
    vss::gui::CaptureWindow window(
        backend,
        write_sample(directory, QStringLiteral("L\u00e4ngs \u6e2c.jsonl"),
                     vss::capture_format::jsonl));
    window.show();
    REQUIRE(vss_test::wait_until([&window]
                                 { return window.panel() != nullptr; }, 10000));
    REQUIRE(window.summary().contains(QStringLiteral("4")));
    auto* model = static_cast<MonitorModel*>(window.panel()->table()->model());
    REQUIRE_EQ(model->rowCount(), 4);

    Q_EMIT backend.batch_ready({data_event(1, QStringLiteral("COM9"),
                                           vss::data_direction::rx, "live")});
    QApplication::processEvents();
    REQUIRE_EQ(model->rowCount(), 4);

    QStringList ports;
    for (auto* box : window.findChildren<QComboBox*>())
    {
        for (int at = 0; at < box->count(); ++at)
            ports << box->itemText(at);
    }
    REQUIRE(ports.contains(QStringLiteral("meter")));
    REQUIRE(ports.contains(QStringLiteral("logger")));
    // Nothing arrives, so there is nothing to pause, clear or follow.
    for (auto* button : window.findChildren<QPushButton*>())
    {
        if (button->text() == QStringLiteral("Pause") ||
            button->text() == QStringLiteral("Clear"))
            REQUIRE(!button->isVisible());
    }
}

TEST_CASE("capture window: a .cap file has no port names or start, and a file "
          "that cannot be read says so")
{
    QTemporaryDir directory;
    vss::gui::FakeStudioBackend backend;
    vss::gui::CaptureWindow plain(
        backend, write_sample(directory, QStringLiteral("a.cap"),
                              vss::capture_format::cap));
    REQUIRE(vss_test::wait_until([&plain] { return plain.panel() != nullptr; },
                                 10000));
    auto* model = static_cast<MonitorModel*>(plain.panel()->table()->model());
    REQUIRE_EQ(cell(*model, 0, MonitorModel::time_column),
               QStringLiteral("00:00:00.000"));
    REQUIRE_EQ(cell(*model, 0, MonitorModel::port_column),
               QStringLiteral("Unnamed port"));
    REQUIRE(plain.summary().contains(QStringLiteral("does not say when")));
    // The column has room for the words that stand in for a name.
    QTableView* table = plain.panel()->table();
    REQUIRE(table->columnWidth(MonitorModel::port_column) >=
            cell_hint(table, 0, MonitorModel::port_column));

    vss::gui::CaptureWindow csv(backend,
                                write_sample(directory, QStringLiteral("a.csv"),
                                             vss::capture_format::csv));
    REQUIRE(vss_test::wait_until(
        [&csv] { return csv.summary().contains(QStringLiteral(".jsonl")); },
        10000));
    REQUIRE(csv.panel() == nullptr);

    vss::gui::CaptureWindow gone(
        backend, directory.filePath(QStringLiteral("gone.cap")));
    REQUIRE(vss_test::wait_until(
        [&gone]
        { return gone.summary().contains(QStringLiteral("Could not read")); },
        10000));
}
