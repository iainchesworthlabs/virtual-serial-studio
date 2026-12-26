//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_GUI_PANES_MONITOR_MODEL_HPP
#define VSS_GUI_PANES_MONITOR_MODEL_HPP

#include "backend/view_types.hpp"
#include "panes/monitor_highlight.hpp"

#include <vss/studio/capture.hpp>

#include <QAbstractTableModel>
#include <QByteArray>
#include <QByteArrayView>
#include <QDateTime>
#include <QSet>
#include <QString>
#include <QVector>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <utility>
#include <vector>

namespace vss::gui
{

enum class traffic_direction
{
    rx,
    tx,
    drop
};

struct traffic_row
{
    QDateTime time;
    vss::endpoint_id endpoint = 0;
    QString port;
    traffic_direction direction = traffic_direction::rx;
    std::uint64_t bytes = 0;
    /// Every byte of the chunk, not only the preview.  The capture export
    /// writes these.
    event_payload data;
    /// The engine's event time (a steady clock), unlike #time, which is the
    /// wall clock when the batch reached the GUI.
    vss::time_point when{};
    bool dropped = false;
    /// A dropped row of a bus: a bus has no owner, so its bytes were not
    /// carried (RTS low, or too far ahead of the line rate).
    bool bus = false;
    /// A dropped row of a port's own counter: the port refused or discarded
    /// bytes written to it (its queue was full, or no program has it open).
    /// A link's drops are never this: those bytes were not given to the port.
    bool port_write = false;
    /// A break: a row of its own between the data rows, with no bytes.
    bool is_break = false;
    vss::break_phase phase = vss::break_phase::complete;
    std::chrono::nanoseconds length{0};
    bool measured = false;
    /// A frame a decoder found: a row of the decoded view only.  #bytes is the
    /// frame's length and #decoded its words; it holds no data of its own.
    bool is_frame = false;
    QString decoded;
    /// Where the row came in the order rows were added, over raw rows and
    /// frames alike.  The two rings are merged by it, so the table keeps the
    /// order of time.
    std::uint64_t order = 0;
    /// The user marked this row, to find it again.
    bool bookmarked = false;
    /// Which highlight rule matches, looked up when the row is first shown:
    /// the number of the rule, or -1. It holds for one set of rules only.
    mutable int highlight = -1;
    mutable std::uint64_t highlight_set = 0;

    /// The bytes the table shows: the first 256.  Valid while the row is.
    QByteArrayView preview() const noexcept;
};

/// A decoded frame as the model takes it.
struct decoded_row
{
    vss::endpoint_id endpoint = 0;
    QString port;
    bool received = true;
    std::uint64_t bytes = 0;
    QString text;
};

/// The rows a capture export writes, with the wall clock at their offset zero.
struct capture_export
{
    std::vector<vss::capture_record> records;
    std::chrono::system_clock::time_point started;
};

/// Bounded traffic model.  Events arrive in coalesced batches from the
/// backend; the model never owns a widget per row.
class MonitorModel final : public QAbstractTableModel
{
    Q_OBJECT

public:
    enum role
    {
        endpoint_role = Qt::UserRole + 1,
        direction_role,
        dropped_role,
        bytes_role,
        bookmark_role,
        /// The colour of the highlight rule that matches the row, or nothing.
        /// The delegates paint it, because the style sheet of the table hides
        /// `Qt::BackgroundRole`.
        row_colour_role
    };

    /// The columns, by their number in the model. The table shows Gap beside
    /// Time.
    enum column : int
    {
        time_column = 0,
        port_column,
        direction_column,
        bytes_column,
        preview_column,
        gap_column,
        column_count
    };

    /// How many rows the table keeps until it is told otherwise. The design's
    /// first cap was 10,000; at the traffic of a fixture with breaks that was
    /// full within minutes and the oldest rows left under a reader.
    static constexpr int kDefaultMaxRows = 100'000;
    static constexpr int kPreviewBytes = 256;
    /// Rows also keep their whole payload for the capture export, so the
    /// payloads kept are bounded as well: the oldest rows go first.
    static constexpr qint64 kDefaultMaxRetainedBytes = qint64{32} * 1024 * 1024;

    explicit MonitorModel(QObject* parent = nullptr);

    /// Adds the traffic of a batch to the table: `queue_events` and
    /// `commit_queued` in one step.
    void append_events(const event_batch& events);
    /// Takes the traffic of a batch without telling the views.  The rows get
    /// the time of this call.  Nothing is taken while paused.
    void queue_events(const event_batch& events);
    /// Puts the queued rows in the table, as one insertion.  A view lays out
    /// and paints once for however many batches were queued.
    void commit_queued();
    bool has_queued() const noexcept { return !queued_.empty(); }
    /// `bus` says the link is a shared bus, whose drops are not owner drops.
    void append_drop(const QString& port, std::uint64_t bytes,
                     bool bus = false);
    /// A drop row of the port's own writes: `endpoint` is the port, so the
    /// port filter and the selection find the row.
    void append_port_drop(vss::endpoint_id endpoint, const QString& port,
                          std::uint64_t bytes);
    void clear();
    /// Adds a row for each frame a decoder found.  Nothing is taken while
    /// paused.
    void append_frames(const std::vector<decoded_row>& frames);
    /// The decoded view shows the frames, and hides the raw reads of the
    /// ports a decoder reads; breaks, drops and every other port stay.
    void set_decoded_view(bool decoded);
    bool decoded_view() const noexcept { return decoded_view_; }
    void set_decoded_ports(const QSet<vss::endpoint_id>& ports);
    /// The most rows kept in each of the two rings, the raw rows (with breaks
    /// and drops) and the decoded frames; the oldest go first.  The rings are
    /// separate: raw rows that the decoded view hides never push a frame out,
    /// and frames never push a raw row out.  Lowering it drops rows at once.
    int max_rows() const noexcept { return max_rows_; }
    void set_max_rows(int rows);
    /// The most payload bytes kept for the capture export; the oldest rows go
    /// first, and the newest row stays however big it is.
    qint64 max_retained_bytes() const noexcept { return max_retained_bytes_; }
    void set_max_retained_bytes(qint64 bytes);
    void set_paused(bool paused);
    bool paused() const noexcept { return paused_; }
    void set_hex(bool hex);
    bool hex() const noexcept { return hex_; }
    void set_filters(vss::endpoint_id port, bool rx, bool tx, bool dropped,
                     const QString& search);
    void set_selected_port(vss::endpoint_id id);
    vss::endpoint_id selected_port() const noexcept { return selected_; }

    /// Shows the records of a capture file in place of any rows: every one of
    /// them, whatever the limits were. Without a start in the file, the times
    /// count from midnight.
    void load_capture(const vss::capture_file& capture);
    /// The ports of the capture, in the order they first appear. The name is
    /// empty when the file does not say it.
    const std::vector<std::pair<vss::endpoint_id, QString>>&
    capture_ports() const noexcept
    {
        return capture_ports_;
    }
    /// The words for a port, also for one the capture has no name for.
    static QString port_text(const QString& name);

    /// The rules that colour the rows; the first that matches wins. A rule
    /// that cannot be used is left out.
    void set_highlights(const std::vector<highlight_rule>& rules);

    /// Marks a shown row, or takes the mark away. A mark leaves with its row
    /// when the history is full.
    void toggle_bookmark(int row);
    bool bookmarked(int row) const;
    /// The shown row with a mark after `row`, or before it, going round at the
    /// end; -1 when no shown row has one. `row` can be -1.
    int find_bookmark(int row, bool forward) const;
    /// Takes every mark away, also from rows the filters hide.
    void clear_bookmarks();

    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index,
                  int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;

    vss::endpoint_id port_at(int row) const;
    const traffic_row* row_at(int row) const;
    /// The rows held, hidden or not: both rings.
    int total_rows() const noexcept
    {
        return static_cast<int>(raw_.rows.size() + frames_.rows.size());
    }
    QString export_text() const;
    /// The rows that pass the filters, with every byte and the engine's event
    /// time, as capture records.  Offsets run from the first of those rows.
    capture_export export_capture() const;

    static QString ascii_preview(QByteArrayView data);
    static QString hex_preview(QByteArrayView data);

private:
    /// A bounded run of rows, oldest first.  `first` counts the rows that have
    /// left the front, so a row keeps its number (`first` plus its place) while
    /// the rows before it go, and nothing that holds a number is renumbered.
    struct ring
    {
        std::deque<traffic_row> rows;
        std::uint64_t first = 0;

        std::uint64_t end() const noexcept { return first + rows.size(); }
    };
    /// How many rows each ring lost in a trim.
    struct trimmed
    {
        std::size_t raw = 0;
        std::size_t frames = 0;
    };
    /// A shown row: the number of the row in its ring, and in the lowest bit
    /// which ring that is.
    using entry = std::uint64_t;
    static entry make_entry(bool frame, std::uint64_t number) noexcept
    {
        return (number << 1) | (frame ? 1U : 0U);
    }
    static bool is_frame_entry(entry value) noexcept
    {
        return (value & 1U) != 0;
    }
    static std::uint64_t number_of(entry value) noexcept { return value >> 1; }

    ring& ring_of(bool frames) noexcept { return frames ? frames_ : raw_; }
    const ring& ring_of(bool frames) const noexcept
    {
        return frames ? frames_ : raw_;
    }
    const traffic_row& row_for(entry value) const
    {
        const ring& from = ring_of(is_frame_entry(value));
        return from
            .rows[static_cast<std::size_t>(number_of(value) - from.first)];
    }

    void rebuild_visible();
    bool matches(const traffic_row& row) const
    {
        return matches(row, decoded_view_);
    }
    /// Whether the filters pass `row` in the raw or in the decoded view.
    bool matches(const traffic_row& row, bool decoded) const;
    QString preview_for(const traffic_row& row) const;
    /// The time since the row above that has an engine time. Empty for the
    /// first row, and for a row that has none (a drop or a decoded frame).
    QString gap_text(int row) const;
    /// The rule that colours `row`, or none.
    const highlight_matcher* highlight_of(const traffic_row& row) const;
    /// Drops the oldest rows of each ring beyond its cap (and, in the raw
    /// ring, beyond the payload limit) and returns how many went.
    trimmed trim();
    /// Trims, and tells the views which shown rows left.  They leave as
    /// removals, in as few runs as the order of time allows, so a view keeps
    /// its scroll position.
    void drop_trimmed();
    /// Does `drop_trimmed`, then tells the views about the rows that were
    /// pushed onto a ring since it ended at `first_new`: the new rows that
    /// pass the filters arrive.  No reset, so a view keeps its scroll
    /// position and does not lay out the whole history again for every batch.
    void commit_appended(bool frames, std::uint64_t first_new);
    /// Adds a drop row to the raw rows. Nothing is added while paused.
    void add_drop_row(traffic_row row);

    /// The raw rows, breaks and drops; and the decoded frames.
    ring raw_;
    ring frames_;
    std::uint64_t next_order_ = 0;
    std::vector<traffic_row> queued_;
    int max_rows_ = kDefaultMaxRows;
    qint64 max_retained_bytes_ = kDefaultMaxRetainedBytes;
    qint64 retained_bytes_ = 0;
    /// The rows the table shows, in the order of time.
    QVector<entry> visible_;
    vss::endpoint_id port_filter_ = 0;
    vss::endpoint_id selected_ = 0;
    QString search_;
    bool rx_ = true;
    bool tx_ = true;
    bool dropped_ = true;
    bool paused_ = false;
    bool hex_ = false;
    bool decoded_view_ = false;
    QSet<vss::endpoint_id> decoded_ports_;
    std::vector<std::pair<vss::endpoint_id, QString>> capture_ports_;
    /// The wall clock at `kCaptureOrigin`, when the rows are from a file.
    std::optional<std::chrono::system_clock::time_point> capture_started_;
    std::vector<highlight_matcher> highlights_;
    /// Which set of rules `highlights_` is, for the rows that remember theirs.
    std::uint64_t highlight_set_ = 1;
};

} // namespace vss::gui

#endif // VSS_GUI_PANES_MONITOR_MODEL_HPP
