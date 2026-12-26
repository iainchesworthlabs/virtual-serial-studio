//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "panes/monitor_model.hpp"

#include "theme/theme.hpp"

#include <vss/core/profile.hpp>

#include <QHash>
#include <QLocale>
#include <QStringList>
#include <QTime>
#include <QTimeZone>

#include <algorithm>
#include <cstddef>
#include <limits>
#include <utility>
#include <vector>

namespace vss::gui
{
namespace
{

/// The engine time given to offset zero of a capture file. It is not the
/// clock's own zero, which means that a row has no engine time.
constexpr vss::time_point kCaptureOrigin =
    vss::time_point{} + std::chrono::hours(1);

} // namespace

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
    const std::uint64_t before = raw_.end();
    for (traffic_row& row : queued_)
    {
        retained_bytes_ += row.data.size();
        row.order = next_order_++;
        raw_.rows.push_back(std::move(row));
    }
    queued_.clear();
    VSS_PROFILE_PLOT("gui.monitor.rows", total_rows());
    commit_appended(false, before);
}

void MonitorModel::drop_trimmed()
{
    trimmed lost;
    {
        VSS_PROFILE_ZONE("gui.monitor.trim");
        lost = trim();
    }
    if (lost.raw == 0 && lost.frames == 0)
        return;

    // The shown rows that left are those whose number is below the first row
    // of their ring. They are not one run at the front: while one ring is
    // trimmed further than the other, the rows of the other that sit among
    // them stay. Look from the front until both rings that lost rows have
    // shown a row that stayed, because every row after that stays too.
    // Frames that are not in the view cannot be among the shown rows.
    bool look_for_raw = lost.raw > 0;
    bool look_for_frames = lost.frames > 0 && decoded_view_;
    std::vector<std::pair<qsizetype, qsizetype>> runs;
    const qsizetype size = visible_.size();
    for (qsizetype position = 0;
         position < size && (look_for_raw || look_for_frames); ++position)
    {
        const entry value = visible_[position];
        const bool frame = is_frame_entry(value);
        if (number_of(value) >= ring_of(frame).first)
        {
            (frame ? look_for_frames : look_for_raw) = false;
            continue;
        }
        if (!runs.empty() && runs.back().second + 1 == position)
            runs.back().second = position;
        else
            runs.emplace_back(position, position);
    }

    // From the last run to the first, so the places of the runs before it do
    // not move. Each run is a removal the views are told about.
    VSS_PROFILE_ZONE("gui.monitor.remove_rows");
    for (auto run = runs.rbegin(); run != runs.rend(); ++run)
    {
        beginRemoveRows({}, static_cast<int>(run->first),
                        static_cast<int>(run->second));
        visible_.remove(run->first, run->second - run->first + 1);
        endRemoveRows();
    }
}

void MonitorModel::commit_appended(bool frames, std::uint64_t first_new)
{
    drop_trimmed();

    const ring& added = ring_of(frames);
    QVector<entry> arriving;
    for (std::uint64_t number = std::max(first_new, added.first);
         number < added.end(); ++number)
    {
        if (matches(added.rows[static_cast<std::size_t>(number - added.first)]))
            arriving.push_back(make_entry(frames, number));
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
    if (bytes == 0)
        return;
    traffic_row row;
    row.port = port;
    row.bytes = bytes;
    row.bus = bus;
    add_drop_row(std::move(row));
}

void MonitorModel::append_port_drop(vss::endpoint_id endpoint,
                                    const QString& port, std::uint64_t bytes)
{
    if (bytes == 0)
        return;
    traffic_row row;
    row.endpoint = endpoint;
    row.port = port;
    row.bytes = bytes;
    row.port_write = true;
    add_drop_row(std::move(row));
}

void MonitorModel::add_drop_row(traffic_row row)
{
    if (paused_)
        return;
    // Rows still waiting are older than this one.
    commit_queued();
    row.time = QDateTime::currentDateTime();
    row.direction = traffic_direction::drop;
    row.dropped = true;
    const std::uint64_t before = raw_.end();
    row.order = next_order_++;
    raw_.rows.push_back(std::move(row));
    commit_appended(false, before);
}

void MonitorModel::append_frames(const std::vector<decoded_row>& frames_in)
{
    if (paused_ || frames_in.empty())
        return;
    VSS_PROFILE_ZONE("gui.monitor.append_frames");
    // Rows still waiting are older than these.
    commit_queued();
    const QDateTime now = QDateTime::currentDateTime();
    const std::uint64_t before = frames_.end();
    for (const decoded_row& each : frames_in)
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
        row.order = next_order_++;
        frames_.rows.push_back(std::move(row));
    }
    commit_appended(true, before);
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
    raw_.rows.clear();
    frames_.rows.clear();
    retained_bytes_ = 0;
    visible_.clear();
    endResetModel();
}

void MonitorModel::load_capture(const vss::capture_file& capture)
{
    VSS_PROFILE_ZONE("gui.monitor.load_capture");
    beginResetModel();
    queued_.clear();
    raw_ = {};
    frames_ = {};
    retained_bytes_ = 0;
    max_rows_ = std::numeric_limits<int>::max();
    max_retained_bytes_ = std::numeric_limits<qint64>::max();
    capture_ports_.clear();
    capture_started_ =
        capture.started.value_or(std::chrono::system_clock::now());
    const QDateTime start =
        capture.started
            ? QDateTime::fromMSecsSinceEpoch(
                  std::chrono::duration_cast<std::chrono::milliseconds>(
                      capture.started->time_since_epoch())
                      .count())
            : QDateTime(QDate(2000, 1, 1), QTime(0, 0), QTimeZone::UTC);
    QHash<QString, vss::endpoint_id> ids;
    for (const vss::capture_record& record : capture.records)
    {
        const std::int64_t offset = vss::capture_offset_ns(record);
        traffic_row row;
        row.port = QString::fromStdString(record.port);
        vss::endpoint_id& id = ids[row.port];
        if (id == 0)
        {
            id = static_cast<vss::endpoint_id>(ids.size());
            capture_ports_.emplace_back(id, row.port);
        }
        row.endpoint = id;
        row.time = start.addMSecs(offset / 1'000'000);
        row.when = kCaptureOrigin +
                   std::chrono::duration_cast<vss::clock_type::duration>(
                       std::chrono::nanoseconds(offset));
        row.direction = record.direction == vss::data_direction::tx
                            ? traffic_direction::tx
                            : traffic_direction::rx;
        if (record.kind == vss::capture_record_kind::line_break)
        {
            row.is_break = true;
            row.length = std::chrono::nanoseconds(record.duration_ns);
            // A break the capture stopped in was at least this long.
            row.measured = record.measured && !record.open;
        }
        else
        {
            row.data = event_payload(
                QByteArray(reinterpret_cast<const char*>(record.data.data()),
                           static_cast<qsizetype>(record.data.size())));
            row.bytes = record.data.size();
            retained_bytes_ += row.data.size();
        }
        row.order = next_order_++;
        raw_.rows.push_back(std::move(row));
    }
    rebuild_visible();
    endResetModel();
}

QString MonitorModel::port_text(const QString& name)
{
    return name.isEmpty() ? tr("Unnamed port") : name;
}

void MonitorModel::set_max_rows(int rows)
{
    max_rows_ = std::max(rows, 1);
    // Rows beyond a lower cap leave now, as they would with the next batch.
    drop_trimmed();
}

void MonitorModel::set_max_retained_bytes(qint64 bytes)
{
    max_retained_bytes_ = std::max<qint64>(bytes, 0);
    drop_trimmed();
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
        Q_EMIT dataChanged(index(0, 0), index(rowCount() - 1, column_count - 1),
                           {Qt::BackgroundRole});
    }
}

MonitorModel::trimmed MonitorModel::trim()
{
    trimmed lost;
    const auto cap = static_cast<std::size_t>(max_rows_);

    // The frames have a cap of their own, and no payload to count.
    if (frames_.rows.size() > cap)
    {
        lost.frames = frames_.rows.size() - cap;
        frames_.rows.erase(frames_.rows.begin(),
                           frames_.rows.begin() +
                               static_cast<std::ptrdiff_t>(lost.frames));
        frames_.first += lost.frames;
    }

    // The newest raw row always stays, however big it is.
    std::size_t excess = raw_.rows.size() > cap ? raw_.rows.size() - cap : 0;
    qint64 dropped_bytes = 0;
    for (std::size_t index = 0; index < excess; ++index)
        dropped_bytes += raw_.rows[index].data.size();
    while (excess + 1 < raw_.rows.size() &&
           retained_bytes_ - dropped_bytes > max_retained_bytes_)
    {
        dropped_bytes += raw_.rows[excess].data.size();
        ++excess;
    }
    if (excess > 0)
    {
        raw_.rows.erase(raw_.rows.begin(),
                        raw_.rows.begin() +
                            static_cast<std::ptrdiff_t>(excess));
        raw_.first += excess;
        retained_bytes_ -= dropped_bytes;
        lost.raw = excess;
    }
    return lost;
}

void MonitorModel::rebuild_visible()
{
    VSS_PROFILE_ZONE("gui.monitor.rebuild_visible");

    // The two rings are each in the order of time; merge them by `order`.
    // Frames are only ever shown in the decoded view.
    const std::size_t raw_count = raw_.rows.size();
    const std::size_t frame_count = decoded_view_ ? frames_.rows.size() : 0;
    visible_.clear();
    visible_.reserve(static_cast<qsizetype>(raw_count) +
                     static_cast<qsizetype>(frame_count));
    std::size_t raw_at = 0;
    std::size_t frame_at = 0;
    while (raw_at < raw_count || frame_at < frame_count)
    {
        const bool frame =
            frame_at < frame_count &&
            (raw_at >= raw_count ||
             frames_.rows[frame_at].order < raw_.rows[raw_at].order);
        const std::size_t at = frame ? frame_at++ : raw_at++;
        const ring& from = ring_of(frame);
        if (matches(from.rows[at]))
            visible_.push_back(make_entry(frame, from.first + at));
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

void MonitorModel::set_highlights(const std::vector<highlight_rule>& rules)
{
    highlights_.clear();
    for (const highlight_rule& rule : rules)
    {
        if (auto matcher = highlight_matcher::make(rule))
            highlights_.push_back(std::move(*matcher));
    }
    ++highlight_set_;
    if (!visible_.isEmpty())
    {
        Q_EMIT dataChanged(index(0, 0), index(rowCount() - 1, column_count - 1),
                           {row_colour_role, Qt::AccessibleTextRole});
    }
}

const highlight_matcher*
MonitorModel::highlight_of(const traffic_row& row) const
{
    if (highlights_.empty() || row.is_break || row.dropped)
        return nullptr;
    if (row.highlight_set != highlight_set_)
    {
        row.highlight_set = highlight_set_;
        row.highlight = -1;
        const auto found =
            std::find_if(highlights_.begin(), highlights_.end(),
                         [&row](const highlight_matcher& matcher)
                         {
                             return row.is_frame
                                        ? matcher.matches(row.decoded)
                                        : matcher.matches(row.data.view());
                         });
        if (found != highlights_.end())
            row.highlight = static_cast<int>(found - highlights_.begin());
    }
    return row.highlight < 0
               ? nullptr
               : &highlights_[static_cast<std::size_t>(row.highlight)];
}

void MonitorModel::toggle_bookmark(int row)
{
    if (row < 0 || row >= rowCount())
        return;
    const entry value = visible_[row];
    ring& from = ring_of(is_frame_entry(value));
    traffic_row& chosen =
        from.rows[static_cast<std::size_t>(number_of(value) - from.first)];
    chosen.bookmarked = !chosen.bookmarked;
    Q_EMIT dataChanged(index(row, 0), index(row, column_count - 1),
                       {bookmark_role, Qt::AccessibleTextRole});
}

bool MonitorModel::bookmarked(int row) const
{
    const traffic_row* found = row_at(row);
    return found != nullptr && found->bookmarked;
}

int MonitorModel::find_bookmark(int row, bool forward) const
{
    const int count = rowCount();
    if (count == 0)
        return -1;
    int at = row >= 0 && row < count ? row : (forward ? count - 1 : 0);
    // The row itself is looked at last, so a lone mark is found from itself.
    for (int step = 0; step < count; ++step)
    {
        at = forward ? (at + 1) % count : (at + count - 1) % count;
        if (bookmarked(at))
            return at;
    }
    return -1;
}

void MonitorModel::clear_bookmarks()
{
    for (ring* each : {&raw_, &frames_})
    {
        for (traffic_row& row : each->rows)
            row.bookmarked = false;
    }
    if (!visible_.isEmpty())
    {
        Q_EMIT dataChanged(index(0, 0), index(rowCount() - 1, column_count - 1),
                           {bookmark_role, Qt::AccessibleTextRole});
    }
}

QString MonitorModel::gap_text(int row) const
{
    const vss::time_point when = row_for(visible_[row]).when;
    if (when == vss::time_point{})
        return {};
    // Drops and decoded frames have no engine time and are passed over. The
    // look back is bounded, because this runs for every row that is painted.
    constexpr int kLookBack = 256;
    const int last = std::max(0, row - kLookBack);
    for (int before = row - 1; before >= last; --before)
    {
        const vss::time_point earlier = row_for(visible_[before]).when;
        if (earlier == vss::time_point{})
            continue;
        // Rows are in the order they arrived. A write is stamped when it
        // completes, so its time can be a little before the row above.
        const double milliseconds = std::max(
            0.0,
            std::chrono::duration<double, std::milli>(when - earlier).count());
        if (milliseconds < 1000.0)
            return tr("%1 ms").arg(QLocale().toString(milliseconds, 'f', 3));
        return tr("%1 s").arg(
            QLocale().toString(milliseconds / 1000.0, 'f', 3));
    }
    return {};
}

int MonitorModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : static_cast<int>(visible_.size());
}

int MonitorModel::columnCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : column_count;
}

QVariant MonitorModel::data(const QModelIndex& index, int item_role) const
{
    VSS_PROFILE_ZONE("gui.monitor.data");
    if (!index.isValid() || index.row() < 0 || index.row() >= rowCount())
        return {};
    const traffic_row& row = row_for(visible_[index.row()]);
    switch (item_role)
    {
    // The words of the cell. The numbers are those of the columns in the
    // model, which are not the order on the screen.
    case Qt::DisplayRole:
        switch (index.column())
        {
        case 0:
            return row.time.toString(QStringLiteral("HH:mm:ss.zzz"));
        case 1:
            return port_text(row.port);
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
        case gap_column:
            return gap_text(index.row());
        default:
            return {};
        }
    case Qt::FontRole:
        if (index.column() == 0 || index.column() == 3 || index.column() == 4 ||
            index.column() == gap_column)
            return Theme::instance().font(text_style::data);
        return {};
    case Qt::TextAlignmentRole:
        if (index.column() == 3 || index.column() == gap_column)
            return QVariant::fromValue(Qt::AlignRight | Qt::AlignVCenter);
        return QVariant::fromValue(Qt::AlignLeft | Qt::AlignVCenter);
    case Qt::BackgroundRole:
        if (selected_ != 0 && row.endpoint == selected_)
            return Theme::instance().colour(colour_role::accentSoft);
        return {};
    case Qt::ToolTipRole:
        if (row.dropped)
        {
            if (row.port_write)
                return preview_for(row);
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
        const QString when = row.time.toString(QStringLiteral("HH:mm:ss.zzz"));
        QString text =
            row.is_break
                ? tr("%1, %2, %3, %4")
                      .arg(when, port_text(row.port), dir, preview_for(row))
                : tr("%1, %2, %3, %4 bytes, %5")
                      .arg(when, port_text(row.port), dir,
                           QLocale().toString(
                               static_cast<qulonglong>(row.bytes)),
                           preview_for(row));
        // The mark and the colour are said in words as well.
        if (row.bookmarked)
            text = tr("%1, bookmarked").arg(text);
        if (const highlight_matcher* match = highlight_of(row))
            text =
                tr("%1, highlighted for %2").arg(text, match->rule().pattern);
        return text;
    }
    // Facts about the row that are not shown as words.
    case endpoint_role:
        return QVariant::fromValue<qulonglong>(row.endpoint);
    case direction_role:
        return static_cast<int>(row.direction);
    case dropped_role:
        return row.dropped;
    case bytes_role:
        return QVariant::fromValue<qulonglong>(row.bytes);
    case bookmark_role:
        return row.bookmarked;
    case row_colour_role:
        if (const highlight_matcher* match = highlight_of(row))
            return Theme::instance().colour(
                highlight_role(match->rule().colour));
        return {};
    default:
        return {};
    }
}

QVariant MonitorModel::headerData(int section, Qt::Orientation orientation,
                                  int item_role) const
{
    if (orientation == Qt::Horizontal && section == gap_column &&
        item_role == Qt::ToolTipRole)
        return tr("The time since the row above.");
    if (orientation == Qt::Horizontal && item_role == Qt::TextAlignmentRole)
        return QVariant::fromValue((section == 3 || section == gap_column
                                        ? Qt::AlignRight
                                        : Qt::AlignLeft) |
                                   Qt::AlignVCenter);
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
    case gap_column:
        return tr("Gap");
    default:
        return {};
    }
}

vss::endpoint_id MonitorModel::port_at(int row) const
{
    if (row < 0 || row >= rowCount())
        return 0;
    return row_for(visible_[row]).endpoint;
}

const traffic_row* MonitorModel::row_at(int row) const
{
    if (row < 0 || row >= rowCount())
        return nullptr;
    return &row_for(visible_[row]);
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
        if (row.port_write)
            return tr("port did not take the write");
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
    for (const entry value : visible_)
    {
        const traffic_row& row = row_for(value);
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
    // pass the filters, also while the table shows decoded frames. The frames
    // are in a ring of their own and are not exported.
    for (const traffic_row& row : raw_.rows)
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

    // The wall clock at offset zero. Rows of a file count from the file's own
    // start. For live rows it is how long ago the first one happened, counted
    // back from now on both clocks.
    const auto wall = [](vss::clock_type::duration length)
    {
        return std::chrono::duration_cast<std::chrono::system_clock::duration>(
            length);
    };
    out.started = capture_started_
                      ? *capture_started_ + wall(origin - kCaptureOrigin)
                      : std::chrono::system_clock::now() -
                            wall(vss::clock_type::now() - origin);

    for (const traffic_row& row : raw_.rows)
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
