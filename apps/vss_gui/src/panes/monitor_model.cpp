//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "panes/monitor_model.hpp"

#include "theme/theme.hpp"

#include <vss/core/profile.hpp>

#include <QLocale>
#include <QStringList>
#include <QTime>

#include <algorithm>
#include <cstddef>

namespace vss::gui
{

QByteArrayView traffic_row::preview() const noexcept
{
    return data.first(MonitorModel::kPreviewBytes);
}

MonitorModel::MonitorModel(QObject* parent) : QAbstractTableModel(parent) {}

void MonitorModel::append_events(const event_batch& events)
{
    queue_events(events);
    commit_queued();
}

void MonitorModel::queue_events(const event_batch& events)
{
    VSS_PROFILE_ZONE("gui.monitor.append_events");
    if (paused_)
        return;

    // One reading of the clock for the batch: its rows reached the GUI
    // together, and reading the wall clock for each row was most of the cost
    // of adding one.
    QDateTime now;
    for (const gui_event& event : events)
    {
        const bool is_break = event.kind == vss::event_kind::line_break;
        if (!is_break &&
            (event.kind != vss::event_kind::data || event.data.empty()))
            continue;
        if (!now.isValid())
            now = QDateTime::currentDateTime();
        traffic_row row;
        if (is_break)
        {
            row.is_break = true;
            row.phase = event.phase;
            row.length = event.duration;
            row.measured = event.measured;
        }
        row.time = now;
        row.endpoint = event.endpoint;
        row.port = event.name;
        row.direction = event.direction == vss::data_direction::tx
                            ? traffic_direction::tx
                            : traffic_direction::rx;
        row.bytes = static_cast<std::uint64_t>(event.data.size());
        row.data = event.data;
        row.when = event.when;
        queued_.push_back(std::move(row));
    }
}

void MonitorModel::commit_queued()
{
    if (queued_.empty())
        return;
    VSS_PROFILE_ZONE("gui.monitor.commit");
    const std::size_t before = rows_.size();
    for (traffic_row& row : queued_)
    {
        retained_bytes_ += row.data.size();
        rows_.push_back(std::move(row));
    }
    queued_.clear();
    VSS_PROFILE_PLOT("gui.monitor.rows", rows_.size());
    commit_appended(before);
}

void MonitorModel::commit_appended(std::size_t before)
{
    std::size_t removed = 0;
    {
        VSS_PROFILE_ZONE("gui.monitor.trim");
        removed = trim();
    }

    // Rows trimmed from the front take their visible entries with them; the
    // entries are indexes into `rows_`, in ascending order.
    qsizetype leaving = 0;
    while (leaving < visible_.size() &&
           static_cast<std::size_t>(visible_[leaving]) < removed)
        ++leaving;
    if (leaving > 0)
    {
        VSS_PROFILE_ZONE("gui.monitor.remove_rows");
        beginRemoveRows({}, 0, static_cast<int>(leaving) - 1);
        visible_.remove(0, leaving);
        endRemoveRows();
    }
    if (removed > 0)
    {
        for (int& entry : visible_)
            entry -= static_cast<int>(removed);
    }

    QVector<int> arriving;
    const std::size_t first_new = before >= removed ? before - removed : 0;
    for (std::size_t index = first_new; index < rows_.size(); ++index)
    {
        if (matches(rows_[index]))
            arriving.push_back(static_cast<int>(index));
    }
    if (arriving.isEmpty())
        return;
    VSS_PROFILE_ZONE("gui.monitor.insert_rows");
    const int first = static_cast<int>(visible_.size());
    beginInsertRows({}, first, first + static_cast<int>(arriving.size()) - 1);
    visible_ += arriving;
    endInsertRows();
}

void MonitorModel::append_drop(const QString& port, std::uint64_t bytes,
                               bool bus)
{
    if (paused_ || bytes == 0)
        return;
    // Rows still waiting are older than this one.
    commit_queued();
    traffic_row row;
    row.time = QDateTime::currentDateTime();
    row.port = port;
    row.direction = traffic_direction::drop;
    row.bytes = bytes;
    row.dropped = true;
    row.bus = bus;
    const std::size_t before = rows_.size();
    rows_.push_back(std::move(row));
    commit_appended(before);
}

void MonitorModel::append_frames(const std::vector<decoded_row>& frames)
{
    if (paused_ || frames.empty())
        return;
    VSS_PROFILE_ZONE("gui.monitor.append_frames");
    // Rows still waiting are older than these.
    commit_queued();
    const QDateTime now = QDateTime::currentDateTime();
    const std::size_t before = rows_.size();
    for (const decoded_row& each : frames)
    {
        traffic_row row;
        row.time = now;
        row.endpoint = each.endpoint;
        row.port = each.port;
        row.direction =
            each.received ? traffic_direction::rx : traffic_direction::tx;
        row.bytes = each.bytes;
        row.is_frame = true;
        row.decoded = each.text;
        rows_.push_back(std::move(row));
    }
    commit_appended(before);
}

void MonitorModel::set_decoded_view(bool decoded)
{
    if (decoded_view_ == decoded)
        return;
    beginResetModel();
    decoded_view_ = decoded;
    rebuild_visible();
    endResetModel();
}

void MonitorModel::set_decoded_ports(const QSet<vss::endpoint_id>& ports)
{
    if (decoded_ports_ == ports)
        return;
    // Only the decoded view hides anything by this.
    if (!decoded_view_)
    {
        decoded_ports_ = ports;
        return;
    }
    beginResetModel();
    decoded_ports_ = ports;
    rebuild_visible();
    endResetModel();
}

void MonitorModel::clear()
{
    beginResetModel();
    queued_.clear();
    rows_.clear();
    retained_bytes_ = 0;
    visible_.clear();
    endResetModel();
}

void MonitorModel::set_max_rows(int rows)
{
    max_rows_ = std::max(rows, 1);
    // Rows beyond a lower cap leave now, as they would with the next batch.
    commit_appended(rows_.size());
}

void MonitorModel::set_max_retained_bytes(qint64 bytes)
{
    max_retained_bytes_ = std::max<qint64>(bytes, 0);
    commit_appended(rows_.size());
}

void MonitorModel::set_paused(bool paused)
{
    paused_ = paused;
}

void MonitorModel::set_hex(bool hex)
{
    if (hex_ == hex)
        return;
    hex_ = hex;
    // A search matches the text the table shows, which depends on the view.
    // With one active the rows that match can change, so decide them again.
    if (!search_.isEmpty())
    {
        beginResetModel();
        rebuild_visible();
        endResetModel();
        return;
    }
    if (!visible_.isEmpty())
    {
        Q_EMIT dataChanged(index(0, 4), index(rowCount() - 1, 4),
                           {Qt::DisplayRole, Qt::AccessibleTextRole});
    }
}

void MonitorModel::set_filters(vss::endpoint_id port, bool rx, bool tx,
                               bool dropped, const QString& search)
{
    if (port_filter_ == port && rx_ == rx && tx_ == tx && dropped_ == dropped &&
        search_ == search)
        return;
    port_filter_ = port;
    rx_ = rx;
    tx_ = tx;
    dropped_ = dropped;
    search_ = search;
    beginResetModel();
    rebuild_visible();
    endResetModel();
}

void MonitorModel::set_selected_port(vss::endpoint_id id)
{
    if (selected_ == id)
        return;
    selected_ = id;
    if (!visible_.isEmpty())
    {
        Q_EMIT dataChanged(index(0, 0), index(rowCount() - 1, 4),
                           {Qt::BackgroundRole});
    }
}

std::size_t MonitorModel::trim()
{
    // The newest row always stays, however big it is.
    std::size_t excess = rows_.size() > static_cast<std::size_t>(max_rows_)
                             ? rows_.size() - static_cast<std::size_t>(max_rows_)
                             : 0;
    qint64 dropped_bytes = 0;
    for (std::size_t index = 0; index < excess; ++index)
        dropped_bytes += rows_[index].data.size();
    while (excess + 1 < rows_.size() &&
           retained_bytes_ - dropped_bytes > max_retained_bytes_)
    {
        dropped_bytes += rows_[excess].data.size();
        ++excess;
    }
    if (excess == 0)
        return 0;
    rows_.erase(rows_.begin(),
                rows_.begin() + static_cast<std::ptrdiff_t>(excess));
    retained_bytes_ -= dropped_bytes;
    return excess;
}

void MonitorModel::rebuild_visible()
{
    VSS_PROFILE_ZONE("gui.monitor.rebuild_visible");

    visible_.clear();
    visible_.reserve(static_cast<qsizetype>(rows_.size()));
    for (int index = 0; index < static_cast<int>(rows_.size()); ++index)
    {
        if (matches(rows_[static_cast<std::size_t>(index)]))
            visible_.push_back(index);
    }
}

bool MonitorModel::matches(const traffic_row& row, bool decoded) const
{
    if (row.is_frame)
    {
        if (!decoded)
            return false;
    }
    else if (decoded && !row.is_break && !row.dropped &&
             decoded_ports_.contains(row.endpoint))
    {
        return false;
    }
    if (port_filter_ != 0 && row.endpoint != port_filter_)
        return false;
    switch (row.direction)
    {
    case traffic_direction::rx:
        if (!rx_)
            return false;
        break;
    case traffic_direction::tx:
        if (!tx_)
            return false;
        break;
    case traffic_direction::drop:
        if (!dropped_)
            return false;
        break;
    }
    if (!search_.isEmpty())
    {
        const QString text = preview_for(row);
        if (!row.port.contains(search_, Qt::CaseInsensitive) &&
            !text.contains(search_, Qt::CaseInsensitive))
            return false;
    }
    return true;
}

int MonitorModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : static_cast<int>(visible_.size());
}

int MonitorModel::columnCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : 5;
}

QVariant MonitorModel::data(const QModelIndex& index, int item_role) const
{
    VSS_PROFILE_ZONE("gui.monitor.data");
    if (!index.isValid() || index.row() < 0 || index.row() >= rowCount())
        return {};
    const traffic_row& row =
        rows_[static_cast<std::size_t>(visible_[index.row()])];
    switch (item_role)
    {
    case Qt::DisplayRole:
        switch (index.column())
        {
        case 0:
            return row.time.toString(QStringLiteral("HH:mm:ss.zzz"));
        case 1:
            return row.port;
        case 2:
            switch (row.direction)
            {
            case traffic_direction::rx:
                return tr("RX");
            case traffic_direction::tx:
                return tr("TX");
            case traffic_direction::drop:
                return tr("DROP");
            }
            return {};
        case 3:
            if (row.is_break)
                return {};
            return QLocale().toString(static_cast<qulonglong>(row.bytes));
        case 4:
            return preview_for(row);
        default:
            return {};
        }
    case Qt::FontRole:
        if (index.column() == 0 || index.column() == 3 || index.column() == 4)
            return Theme::instance().font(text_style::data);
        return {};
    case Qt::TextAlignmentRole:
        if (index.column() == 3)
            return QVariant::fromValue(Qt::AlignRight | Qt::AlignVCenter);
        return QVariant::fromValue(Qt::AlignLeft | Qt::AlignVCenter);
    case Qt::BackgroundRole:
        if (selected_ != 0 && row.endpoint == selected_)
            return Theme::instance().colour(colour_role::accentSoft);
        return {};
    case Qt::ToolTipRole:
        if (row.dropped)
        {
            return row.bus ? tr("Not carried by the bus.")
                           : tr("Not the owner, not forwarded.");
        }
        return preview_for(row);
    case Qt::AccessibleTextRole:
    {
        const QString dir =
            row.direction == traffic_direction::rx   ? tr("received")
            : row.direction == traffic_direction::tx ? tr("sent")
                                                     : tr("dropped");
        if (row.is_break)
            return tr("%1, %2, %3, %4")
                .arg(row.time.toString(QStringLiteral("HH:mm:ss.zzz")),
                     row.port, dir, preview_for(row));
        return tr("%1, %2, %3, %4 bytes, %5")
            .arg(row.time.toString(QStringLiteral("HH:mm:ss.zzz")), row.port,
                 dir, QLocale().toString(static_cast<qulonglong>(row.bytes)),
                 preview_for(row));
    }
    case endpoint_role:
        return QVariant::fromValue<qulonglong>(row.endpoint);
    case direction_role:
        return static_cast<int>(row.direction);
    case dropped_role:
        return row.dropped;
    case bytes_role:
        return QVariant::fromValue<qulonglong>(row.bytes);
    default:
        return {};
    }
}

QVariant MonitorModel::headerData(int section, Qt::Orientation orientation,
                                  int item_role) const
{
    if (orientation != Qt::Horizontal || item_role != Qt::DisplayRole)
        return QAbstractTableModel::headerData(section, orientation, item_role);
    switch (section)
    {
    case 0:
        return tr("Time");
    case 1:
        return tr("Port");
    case 2:
        return tr("Direction");
    case 3:
        return tr("Bytes");
    case 4:
        return tr("Preview");
    default:
        return {};
    }
}

vss::endpoint_id MonitorModel::port_at(int row) const
{
    if (row < 0 || row >= rowCount())
        return 0;
    return rows_[static_cast<std::size_t>(visible_[row])].endpoint;
}

const traffic_row* MonitorModel::row_at(int row) const
{
    if (row < 0 || row >= rowCount())
        return nullptr;
    return &rows_[static_cast<std::size_t>(visible_[row])];
}

QString MonitorModel::preview_for(const traffic_row& row) const
{
    if (row.is_frame)
        return row.decoded;
    if (row.is_break)
        return tr("Break, %1")
            .arg(break_detail(row.phase, row.length, row.measured));
    if (row.dropped)
    {
        return row.bus ? tr("not carried by the bus")
                       : tr("not the owner, not forwarded");
    }
    return hex_ ? hex_preview(row.preview()) : ascii_preview(row.preview());
}

QString MonitorModel::ascii_preview(QByteArrayView data)
{
    QString text;
    text.reserve(data.size());
    for (const char raw : data)
    {
        const auto value = static_cast<unsigned char>(raw);
        if (value == '\r')
            text += QStringLiteral("\\r");
        else if (value == '\n')
            text += QStringLiteral("\\n");
        else if (value < 0x20 || value > 0x7e)
            text += QLatin1Char('.');
        else
            text += QLatin1Char(static_cast<char>(value));
    }
    return text;
}

QString MonitorModel::hex_preview(QByteArrayView data)
{
    static const char* digits = "0123456789ABCDEF";
    QString text;
    text.reserve(data.size() * 3);
    for (const char raw : data)
    {
        const auto value = static_cast<unsigned char>(raw);
        if (!text.isEmpty())
            text += QLatin1Char(' ');
        text += QLatin1Char(digits[value >> 4]);
        text += QLatin1Char(digits[value & 0x0f]);
    }
    return text;
}

QString MonitorModel::export_text() const
{
    QStringList lines;
    lines << QStringLiteral("Time\tPort\tDirection\tBytes\tPreview");
    // The rows the table shows, so a file and the table never disagree.
    for (const int index : visible_)
    {
        const traffic_row& row = rows_[static_cast<std::size_t>(index)];
        const QString direction =
            row.direction == traffic_direction::rx   ? QStringLiteral("RX")
            : row.direction == traffic_direction::tx ? QStringLiteral("TX")
                                                     : QStringLiteral("DROP");
        lines << QStringLiteral("%1\t%2\t%3\t%4\t%5")
                     .arg(
                         row.time.toString(QStringLiteral("HH:mm:ss.zzz")),
                         row.port, direction,
                         row.is_break
                             ? QString()
                             : QLocale().toString(
                                   static_cast<qulonglong>(row.bytes)),
                         preview_for(row));
    }
    return lines.join(QLatin1Char('\n'));
}

namespace
{

/// A row the capture export writes: a chunk of bytes, or a break that has
/// ended (a `begin` is only half of one; its `end` is the record).
bool exportable(const traffic_row& row)
{
    if (row.dropped || row.when == vss::time_point{})
        return false;
    if (row.is_break)
        return row.phase != vss::break_phase::begin;
    return !row.data.empty();
}

/// When the row began: a chunk when it moved, a break when it started.
vss::time_point row_start(const traffic_row& row)
{
    if (row.is_break && row.phase == vss::break_phase::end)
        return row.when - std::chrono::duration_cast<vss::clock_type::duration>(
                              row.length);
    return row.when;
}

} // namespace

capture_export MonitorModel::export_capture() const
{
    capture_export out;
    vss::time_point origin{};
    bool have_origin = false;
    // A capture holds the bytes on the wire, so it takes the raw rows that
    // pass the filters, also while the table shows decoded frames.
    for (const traffic_row& row : rows_)
    {
        if (!matches(row, false) || !exportable(row))
            continue;
        const vss::time_point start = row_start(row);
        if (!have_origin || start < origin)
        {
            origin = start;
            have_origin = true;
        }
    }
    if (!have_origin)
    {
        out.started = std::chrono::system_clock::now();
        return out;
    }

    // The wall clock at offset zero: how long ago the first row happened,
    // counted back from now on both clocks.
    out.started =
        std::chrono::system_clock::now() -
        std::chrono::duration_cast<std::chrono::system_clock::duration>(
            vss::clock_type::now() - origin);

    for (const traffic_row& row : rows_)
    {
        if (!matches(row, false) || !exportable(row))
            continue;
        vss::capture_record record;
        record.offset_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                               row_start(row) - origin)
                               .count();
        record.offset_ms = record.offset_ns / 1'000'000;
        record.port = row.port.toStdString();
        record.direction = row.direction == traffic_direction::tx
                               ? vss::data_direction::tx
                               : vss::data_direction::rx;
        if (row.is_break)
        {
            record.kind = vss::capture_record_kind::line_break;
            record.duration_ns = row.length.count();
            record.measured = row.measured;
            out.records.push_back(std::move(record));
            continue;
        }
        record.data.assign(reinterpret_cast<const vss::byte*>(row.data.data()),
                           reinterpret_cast<const vss::byte*>(row.data.data()) +
                               row.data.size());
        out.records.push_back(std::move(record));
    }
    std::stable_sort(
        out.records.begin(), out.records.end(),
        [](const vss::capture_record& a, const vss::capture_record& b)
        { return vss::capture_offset_ns(a) < vss::capture_offset_ns(b); });
    return out;
}

} // namespace vss::gui
