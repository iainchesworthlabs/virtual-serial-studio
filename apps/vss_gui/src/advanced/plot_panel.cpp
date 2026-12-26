//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "advanced/plot_panel.hpp"

#include "advanced/chrome.hpp"
#include "advanced/plot_chart.hpp"
#include "theme/dense_table.hpp"
#include "theme/icon_provider.hpp"
#include "theme/theme.hpp"
#include "widgets/common.hpp"
#include "widgets/filter_controls.hpp"
#include "widgets/surfaces.hpp"

#include <vss/core/profile.hpp>

#include <QComboBox>
#include <QEvent>
#include <QGridLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <initializer_list>

namespace vss::gui
{
namespace
{

/// The chart is painted at most this often, however fast numbers arrive.
constexpr int kRefreshMs = 66;

enum column : int
{
    column_name,
    column_latest,
    column_lowest,
    column_highest,
    column_direction,
    column_count
};

} // namespace

PlotPanel::PlotPanel(StudioBackend& backend, QWidget* parent)
    : QWidget(parent), backend_(backend)
{
    setObjectName(QStringLiteral("plotPanel"));
    const Theme& theme = Theme::instance();
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // The bar: which port, how much time, Pause and Clear.
    bar_ = new QWidget(this);
    bar_layout_ = new QGridLayout(bar_);
    bar_layout_->setContentsMargins(theme.space(2), theme.space(0) / 2,
                                    theme.space(2), theme.space(0) / 2);
    bar_layout_->setHorizontalSpacing(theme.space(1));
    bar_layout_->setVerticalSpacing(theme.space(0) / 2);
    port_ = make_port_filter(tr("Port to plot"), bar_);
    // Wide enough for "Automatic" with the name of the port it draws.
    port_->setMaximumWidth(260);
    port_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    port_->setToolTip(tr("Automatic draws the first port that sends numbers."));
    range_ = new QComboBox(bar_);
    range_->setAccessibleName(tr("Time shown"));
    range_->setToolTip(tr("How much time the chart shows."));
    range_->addItem(tr("10 seconds"), 10);
    range_->addItem(tr("30 seconds"), 30);
    range_->addItem(tr("1 minute"), 60);
    range_->addItem(tr("5 minutes"), 300);
    range_->setCurrentIndex(1);
    pause_ = make_button(tr("Pause"), nullptr, bar_);
    pause_->setProperty("size", QStringLiteral("small"));
    polish(pause_);
    clear_ = make_button(tr("Clear"), nullptr, bar_);
    clear_->setProperty("size", QStringLiteral("small"));
    polish(clear_);
    clear_->setAccessibleName(tr("Clear the plot"));
    bar_layout_->setColumnStretch(2, 1);
    arrange(false);
    bar_->installEventFilter(this);
    layout->addWidget(bar_);

    pages_ = new QStackedWidget(this);
    empty_ = new QLabel(
        tr("No numbers yet. Plot draws the numbers in lines of text, such as "
           "\"21.5,40\" or \"temp:21.5\"."),
        pages_);
    empty_->setTextFormat(Qt::PlainText);
    empty_->setWordWrap(true);
    empty_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    empty_->setFont(theme.font(text_style::caption));
    empty_->setProperty("muted", true);
    empty_->setContentsMargins(theme.space(3), theme.space(1), theme.space(3),
                               theme.space(1));
    pages_->addWidget(empty_);

    // The chart, and beside it the table of the values, which is its key.
    split_ = new QSplitter(Qt::Horizontal, pages_);
    split_->setChildrenCollapsible(false);
    chart_ = new PlotChart(split_);
    auto* side = new QWidget(split_);
    auto* side_layout = new QVBoxLayout(side);
    side_layout->setContentsMargins(0, 0, 0, 0);
    side_layout->setSpacing(0);
    table_ = new QTableWidget(0, column_count, side);
    table_->setObjectName(QStringLiteral("plotTable"));
    table_->setAccessibleName(tr("Plotted values"));
    table_->setAccessibleDescription(
        tr("The key of the chart. Clear a check box to hide a line."));
    table_->setHorizontalHeaderLabels({tr("Value"), tr("Latest"), tr("Lowest"),
                                       tr("Highest"), tr("Direction")});
    table_->verticalHeader()->hide();
    table_->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setShowGrid(false);
    table_->setWordWrap(false);
    table_->setIconSize({14, 12});
    QHeaderView* header = table_->horizontalHeader();
    header->setHighlightSections(false);
    header->setSectionsMovable(false);
    header->setStretchLastSection(true);
    header->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    side_layout->addWidget(table_, 1);
    limit_ = new QLabel(tr("Only the first %1 values are drawn.")
                            .arg(static_cast<int>(plot_data::kMaxSeries)),
                        side);
    limit_->setWordWrap(true);
    limit_->setFont(theme.font(text_style::caption));
    limit_->setProperty("muted", true);
    limit_->setContentsMargins(theme.space(2), theme.space(0), theme.space(2),
                               theme.space(0));
    limit_->hide();
    side_layout->addWidget(limit_);
    split_->addWidget(chart_);
    split_->addWidget(side);
    split_->setStretchFactor(0, 3);
    split_->setStretchFactor(1, 2);
    pages_->addWidget(split_);
    layout->addWidget(pages_, 1);

    connect(split_, &QSplitter::splitterMoved, this,
            [this](int, int) { split_moved_ = true; });

    timer_ = new QTimer(this);
    timer_->setSingleShot(true);
    timer_->setInterval(kRefreshMs);
    connect(timer_, &QTimer::timeout, this, [this] { refresh(); });

    connect(port_, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this](int) { restart(); });
    connect(range_, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this](int)
            { chart_->set_range(range_->currentData().toDouble()); });
    connect(pause_, &QPushButton::clicked, this,
            [this] { set_paused(!paused_); });
    connect(clear_, &QPushButton::clicked, this, &PlotPanel::clear);
    connect(table_, &QTableWidget::itemChanged, this,
            [this](QTableWidgetItem* item)
            {
                if (item->column() != column_name)
                    return;
                const auto series = static_cast<std::size_t>(item->row());
                const bool shown = item->checkState() == Qt::Checked;
                data_.set_shown(series, shown);
                held_.set_shown(series, shown);
                chart_->refresh();
            });
    connect(&backend_, &StudioBackend::ports_changed, this,
            [this] { refresh_ports(); });
    connect(&Theme::instance(), &Theme::theme_changed, this,
            [this]
            {
                // The keys are pictures in the old colours.
                {
                    const QSignalBlocker blocker(table_);
                    table_->setRowCount(0);
                }
                update_pause();
                apply_metrics();
                refresh();
            });
    chart_->set_data(&data_);
    chart_->set_range(range_->currentData().toDouble());
    refresh_ports();
    update_pause();
    apply_metrics();
    refresh();
}

void PlotPanel::refresh_ports()
{
    QStringList signature;
    std::vector<std::pair<QString, QVariant>> choices;
    for (const auto& port : backend_.ports())
    {
        choices.emplace_back(port.name,
                             QVariant::fromValue<qulonglong>(port.id));
        signature << QStringLiteral("%1|%2").arg(QString::number(port.id),
                                                 port.name);
    }
    if (signature == port_signature_ && port_->count() > 0)
        return;
    port_signature_ = signature;
    const auto chosen = port_->currentData().toULongLong();
    fill_filter_choices(port_, tr("Automatic"),
                        QVariant::fromValue<qulonglong>(0), choices);
    // The chosen port is gone, so the choice is Automatic again.
    if (port_->currentData().toULongLong() != chosen)
        restart();
    else if (drawn_ != 0 && !backend_.port(drawn_))
    {
        // What it sent stays on screen until another port sends numbers.
        drawn_ = 0;
        readers_.clear();
    }
}

void PlotPanel::restart()
{
    readers_.clear();
    drawn_ = 0;
    clear();
}

bool PlotPanel::choose_port(vss::endpoint_id port)
{
    refresh_ports();
    const int index = port_->findData(QVariant::fromValue<qulonglong>(port));
    if (index < 0)
        return false;
    port_->setCurrentIndex(index);
    return true;
}

void PlotPanel::append(const event_batch& events)
{
    VSS_PROFILE_ZONE("gui.plot.append");
    const auto chosen =
        static_cast<vss::endpoint_id>(port_->currentData().toULongLong());
    qsizetype budget = kMaxBatchBytes;
    bool added = false;
    for (const gui_event& event : events)
    {
        if (event.kind != vss::event_kind::data || event.data.empty())
            continue;
        const vss::endpoint_id wanted = chosen != 0 ? chosen : drawn_;
        if (wanted != 0 && event.endpoint != wanted)
            continue;
        plot_line_reader& reader =
            readers_.try_emplace({event.endpoint, event.direction}, mid_line_)
                .first->second;
        if (event.data.size() > budget)
        {
            reader.skip();
            continue;
        }
        budget -= event.data.size();
        const auto lines = reader.feed(event.data.view());
        if (lines.empty())
            continue;
        if (drawn_ != event.endpoint)
        {
            // The first port with numbers: what an earlier one left goes.
            data_.clear();
            drawn_ = event.endpoint;
        }
        for (const auto& values : lines)
            data_.add(event.direction, event.when, values);
        added = true;
    }
    if (added && !timer_->isActive())
        timer_->start();
}

void PlotPanel::skip_traffic(const event_batch& events)
{
    if (mid_line_ && readers_.empty())
        return;
    if (std::none_of(events.begin(), events.end(), [](const gui_event& event)
                     { return event.kind == vss::event_kind::data; }))
        return;
    readers_.clear();
    mid_line_ = true;
}

void PlotPanel::clear()
{
    data_.clear();
    held_.clear();
    set_paused(false);
    {
        const QSignalBlocker blocker(table_);
        table_->setRowCount(0);
    }
    refresh();
}

void PlotPanel::set_paused(bool paused)
{
    if (paused == paused_)
        return;
    paused_ = paused;
    held_ = paused ? data_ : plot_data();
    chart_->set_data(&visible_data());
    update_pause();
    refresh();
}

void PlotPanel::update_pause()
{
    pause_->setText(paused_ ? tr("Resume") : tr("Pause"));
    pause_->setIcon(IconProvider::instance().icon(
        paused_ ? QStringLiteral("run") : QStringLiteral("pause"),
        colour_role::ink, 16));
    pause_->setToolTip(
        paused_ ? tr("Show the numbers that arrive again.")
                : tr("Hold the chart still. Numbers are still recorded."));
}

void PlotPanel::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    refresh();
}

void PlotPanel::refresh()
{
    // Behind another tab nothing is drawn; showing the pane brings it up to
    // date.
    if (!isVisible())
        return;
    const plot_data& shown = visible_data();
    pages_->setCurrentWidget(shown.empty() ? static_cast<QWidget*>(empty_)
                                           : split_);
    pause_->setEnabled(!shown.empty());
    clear_->setEnabled(!shown.empty());
    if (const auto port = backend_.port(drawn_); drawn_ != 0 && port)
        port_->setItemText(0, tr("Automatic (%1)").arg(port->name));
    else
        port_->setItemText(0, tr("Automatic"));
    refresh_table();
    limit_->setVisible(shown.overflowed());
    chart_->refresh();
}

void PlotPanel::refresh_table()
{
    const QSignalBlocker blocker(table_);
    const auto& series = visible_data().series();
    const int rows = static_cast<int>(series.size());
    if (table_->rowCount() > rows)
        table_->setRowCount(rows);
    for (int row = 0; row < rows; ++row)
    {
        const plot_series& each = series[static_cast<std::size_t>(row)];
        if (row >= table_->rowCount())
        {
            table_->insertRow(row);
            for (int column = 0; column < column_count; ++column)
            {
                auto* item = new QTableWidgetItem;
                if (column >= column_latest && column <= column_highest)
                    item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
                table_->setItem(row, column, item);
            }
            QTableWidgetItem* name = table_->item(row, column_name);
            if (name == nullptr)
                continue;
            name->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable |
                           Qt::ItemIsUserCheckable);
            name->setText(plot_series_name(each));
            name->setToolTip(name->text().toHtmlEscaped());
            name->setIcon(
                plot_key(static_cast<std::size_t>(row), devicePixelRatioF()));
            name->setCheckState(each.shown ? Qt::Checked : Qt::Unchecked);
            table_->item(row, column_direction)
                ->setText(each.direction == vss::data_direction::rx ? tr("RX")
                                                                    : tr("TX"));
        }
        const std::pair<int, double> values[] = {
            {column_latest, each.latest},
            {column_lowest, each.lowest},
            {column_highest, each.highest}};
        for (const auto& [column, value] : values)
        {
            const QString text = plot_number(value);
            if (table_->item(row, column)->text() != text)
                table_->item(row, column)->setText(text);
        }
    }
}

void PlotPanel::apply_metrics()
{
    if (applying_)
        return;
    applying_ = true;
    const Theme& theme = Theme::instance();
    const bool compact = theme.density() == density_mode::compact;
    if (!table_->property("compact").isValid() ||
        table_->property("compact").toBool() != compact)
    {
        table_->setProperty("compact", compact);
        polish(table_);
    }
    table_->ensurePolished();
    const QFontMetrics metrics(table_->font());
    const int row = dense_row_height(metrics.height());
    table_->verticalHeader()->setMinimumSectionSize(row);
    table_->verticalHeader()->setDefaultSectionSize(row);
    QHeaderView* header = table_->horizontalHeader();
    header->ensurePolished();
    header->setFixedHeight(dense_header_height(header->font()));
    const int padding = 2 * dense_cell_padding() + theme.space(1);
    const int number =
        metrics.horizontalAdvance(QStringLiteral("-0.000000")) + padding;
    const int widths[column_count] = {
        metrics.horizontalAdvance(QStringLiteral("temperature")) + padding + 44,
        number, number, number, 0};
    for (int column = 0; column < column_count; ++column)
    {
        header->resizeSection(
            column, std::max(header->sectionSizeHint(column), widths[column]));
    }
    applying_ = false;
    size_table();
}

void PlotPanel::size_table()
{
    // The table is as wide as its columns, up to half of the pane, until the
    // person moves the edge.
    if (split_moved_ || width() <= 0)
        return;
    const int wanted = table_->horizontalHeader()->length() +
                       2 * table_->frameWidth() + split_->handleWidth() +
                       Theme::instance().space(0);
    const int table = std::min(wanted, width() / 2);
    split_->setSizes({width() - table, table});
}

void PlotPanel::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    size_table();
}

void PlotPanel::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::FontChange && table_ != nullptr)
        apply_metrics();
}

void PlotPanel::attach_header(PaneHeader* header)
{
    if (header_ != nullptr)
        header_->removeEventFilter(this);
    header_ = header;
    if (header_ == nullptr)
        return;
    header_->installEventFilter(this);
    header_->title_label()->setToolTip(
        tr("The numbers in a port's text, drawn against time."));
    place_controls();
}

bool PlotPanel::eventFilter(QObject* watched, QEvent* event)
{
    const QEvent::Type type = event->type();
    if (watched == header_ &&
        (type == QEvent::Resize || type == QEvent::Show ||
         type == QEvent::FontChange || type == QEvent::StyleChange))
    {
        place_controls();
    }
    else if (watched == bar_ && type == QEvent::Resize && !in_header_)
    {
        arrange(bar_->width() < single_row_width());
    }
    else if (watched == bar_ &&
             (type == QEvent::FontChange || type == QEvent::StyleChange ||
              type == QEvent::LayoutRequest))
    {
        // The controls got wider or narrower: the same test decides again.
        QTimer::singleShot(0, this, [this] { place_controls(); });
    }
    return QWidget::eventFilter(watched, event);
}

int PlotPanel::single_row_width() const
{
    const QMargins margins = bar_layout_->contentsMargins();
    return margins.left() + margins.right() + port_->sizeHint().width() +
           range_->sizeHint().width() + pause_->sizeHint().width() +
           clear_->sizeHint().width() + 4 * bar_layout_->horizontalSpacing();
}

void PlotPanel::arrange(bool two_rows)
{
    if (two_rows == two_rows_ && bar_layout_->count() > 0)
        return;
    two_rows_ = two_rows;
    for (QWidget* widget :
         std::initializer_list<QWidget*>{port_, range_, pause_, clear_})
        bar_layout_->removeWidget(widget);
    bar_layout_->addWidget(port_, 0, 0);
    bar_layout_->addWidget(range_, 0, 1);
    const int row = two_rows ? 1 : 0;
    const int first = two_rows ? 0 : 3;
    bar_layout_->addWidget(pause_, row, first);
    bar_layout_->addWidget(clear_, row, first + 1);
}

void PlotPanel::place_controls()
{
    if (header_ == nullptr)
        return;
    bar_->ensurePolished();
    for (QWidget* child : bar_->findChildren<QWidget*>())
        child->ensurePolished();
    const bool want_header =
        header_->isVisible() &&
        header_->width() >= header_->lead_width() + single_row_width();
    if (want_header == in_header_)
        return;
    in_header_ = want_header;
    if (want_header)
    {
        arrange(false);
        layout()->removeWidget(bar_);
        header_->set_fill(bar_);
    }
    else
    {
        header_->set_fill(nullptr);
        static_cast<QVBoxLayout*>(layout())->insertWidget(0, bar_);
        arrange(width() < single_row_width());
    }
    bar_->show();
}

} // namespace vss::gui
