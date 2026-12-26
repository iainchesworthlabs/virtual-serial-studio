//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_CORE_ENDPOINT_HPP
#define VSS_CORE_ENDPOINT_HPP

#include <vss/core/control_lines.hpp>
#include <vss/core/delay_window.hpp>
#include <vss/core/event.hpp>
#include <vss/core/ninth_bit.hpp>
#include <vss/core/serial_settings.hpp>
#include <vss/core/stats.hpp>
#include <vss/core/transport.hpp>
#include <vss/core/types.hpp>

#include <boost/asio/any_io_executor.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/strand.hpp>

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace vss {

class hub;

/// Something that stands at one place of a port and is shown what passes
/// there, with the time it passed: the place where response rules watch a
/// port (docs/response-timing.md).  Which side of the port a stage watches
/// is its own choice.  A set that stands for the device on the far side of a
/// program's port is shown the reads, which are what that program wrote.  A
/// set that is the device at the end of a link is shown the writes, which are
/// what the link delivers to that device.
class read_stage
{
public:
    virtual ~read_stage() = default;

    /// A chunk `from` read at `when` (#hub::now, taken once for the chunk).
    /// Called on the endpoint's strand, in the order the chunks were read,
    /// before the chunk is routed and before its data event is published.
    /// It delays every byte of the port by as long as it takes, so it must
    /// not block; what takes time is handed to another strand.
    virtual void on_read(endpoint_id from, bytes_view data,
                         time_point when) noexcept = 0;

    /// The hub wrote `data` into the endpoint `to` at `when`, once its
    /// transport has taken all of it: for a device end, the bytes its links
    /// deliver to it.  Called on the endpoint's strand, in the order the
    /// writes were made, before the write's data event is published, and
    /// with the one time that event carries.  A stage that does not stand as
    /// the device ignores it, and pays nothing for the test of the pointer.
    /// It delays the next write by as long as it takes, so it must not
    /// block.  A break written into the endpoint is not shown: a stage is
    /// shown bytes only.
    virtual void on_written(endpoint_id, bytes_view, time_point) noexcept {}
};

/// What one queued break counts against `max_write_queue_bytes`.
inline constexpr std::size_t break_queue_cost = 64;

/// How much a single endpoint buffers and records.
struct endpoint_options
{
    serial_settings serial;

    /// Read buffer handed to the transport per operation.
    std::size_t read_buffer_size = std::size_t{64} * 1024;

    /// Outstanding bytes allowed before new writes are rejected.  A queued
    /// break counts as `break_queue_cost` bytes, so a stream of breaks behind a
    /// write that never finishes is bounded too.
    std::size_t max_write_queue_bytes = std::size_t{8} * 1024 * 1024;

    /// Record traffic in the hub's ring buffer.
    bool capture_traffic = true;
};

/// Snapshot of an endpoint for the GUI and the CLI.
struct endpoint_info
{
    endpoint_id id = 0;
    std::string name;
    std::string path;
    std::string description;
    endpoint_kind kind = endpoint_kind::virtual_port;
    endpoint_state state = endpoint_state::created;
    serial_settings serial;
    control_lines lines;
    endpoint_stats stats;
    bool supports_control_lines = false;
    bool open = false;
    /// The transport can show a break to what is on its far side
    /// (#transport::can_deliver_break).
    bool can_show_break = false;
    /// The baud rate and framing the program on the other side has set, where
    /// the transport can tell (see #transport::peer_format).
    std::optional<line_format> peer_format;
    /// Connected remote clients, for a listening endpoint; empty for any other.
    std::optional<std::size_t> clients;
    /// The last time bytes moved through the endpoint is `stats.last_activity`.
};

using write_handler =
    std::function<void(boost::system::error_code, std::size_t)>;

/// A named node in the topology: one transport plus its queues and counters.
///
/// Endpoints are created by #hub, never directly, and are owned by it.  All
/// public methods are safe to call from any thread; traffic callbacks run on
/// the endpoint's strand.
class endpoint : public std::enable_shared_from_this<endpoint>
{
public:
    ~endpoint();

    endpoint(const endpoint&) = delete;
    endpoint& operator=(const endpoint&) = delete;

    endpoint_id id() const noexcept { return id_; }
    /// The current name.  A rename changes it, so it is returned by value.
    std::string name() const;
    endpoint_kind kind() const noexcept { return kind_; }
    endpoint_state state() const noexcept;
    bool is_open() const noexcept;

    /// The baud rate and framing the program on the other side has set, where
    /// the transport can tell (see #transport::peer_format).
    std::optional<line_format> peer_format() const;

    std::string public_path() const;
    std::string description() const;
    const endpoint_options& options() const noexcept { return options_; }

    boost::asio::any_io_executor get_executor() const;

    /// Begins the read loop.  Idempotent.
    void start();
    /// Stops reading and closes the transport.
    void stop();
    /// Closes the transport without destroying the endpoint.
    void close();

    /// Gives the endpoint a new transport in place of the one it has, and starts
    /// reading again.  It is how an endpoint comes back after its transport
    /// failed or the other side hung up, with its name, its id and every link
    /// it is on kept: the hub never sees it go.  The old transport is cancelled
    /// and closed on the endpoint's strand (so a moment after the call
    /// returns), bytes still queued for it are dropped (their handlers are called
    /// with `operation_aborted`), and a read or write it still owes is ignored
    /// when it completes.  Works from any state, open
    /// included (a deliberate restart).  The caller builds `fresh`, usually
    /// from the record it kept of how the endpoint was made; it must be open.
    /// `errc::invalid_argument` for a null transport and `errc::not_open` for
    /// one that is not open or when the hub is not running.  Safe from any
    /// thread, but not concurrently with another reopen of the same endpoint.
    result<void> reopen(std::shared_ptr<transport> fresh);

    /// Ordered shutdown: closes on the endpoint's strand and then invokes
    /// `done`.  Used by #hub::stop so teardown cannot race a completion.
    void shutdown(std::function<void()> done);

    /// Queues `data` for the transport, preserving call order.  `handler`, when
    /// given, is called once: with the result of the write, or with an error
    /// when the write is discarded (`operation_aborted` after a reopen, a stop
    /// or a failed write ahead of it).
    void write(bytes_view data, write_handler handler = {});
    void write(byte_buffer data, write_handler handler = {});
    /// As #write, for bytes that may have a ninth bit.  A transport that
    /// cannot show the bit (#transport::carries_ninth_bit) gets the bytes
    /// alone.
    void write_data(owned_data data, write_handler handler = {});

    /// Writes and waits, bounded by `timeout`.  For tools and tests.
    result<std::size_t> write_sync(bytes_view data,
                                   std::chrono::milliseconds timeout);

    /// Takes a break the far side of the transport made, as if the transport
    /// had reported it (#transport::set_break_sink): it is counted, routed
    /// over the endpoint's links in order with the bytes read before it, and
    /// published as an `rx` `line_break` event.  Safe from any thread; calls
    /// from one thread, and the read completions of the transport, keep their
    /// order.  For tools, tests and sources that are not a transport.
    void receive_break(const line_break& item);

    /// Queues `item` for the transport in order with the bytes queued by
    /// #write, to be shown to the far side.  A transport that cannot show a
    /// break (#transport::can_deliver_break) drops it: the endpoint says so
    /// once in the log and counts it in `stats().dropped`.  `handler`, when
    /// given, is called once with the result.
    void write_break(const line_break& item, write_handler handler = {});

    control_lines lines() const;
    /// The RTS of whatever is on the other side, when the transport follows
    /// it in step with the bytes (#transport::reports_peer_rts); empty when
    /// it does not.
    std::optional<bool> peer_rts() const;
    void refresh_lines();
    error_code set_line(control_line line, bool state);

    endpoint_stats stats() const;
    endpoint_info info() const;

    /// What waits to be written to the transport.  Read-only; for the debug
    /// API.
    struct write_queue_state
    {
        /// Writes and breaks queued, the one being written included.
        std::size_t pending = 0;
        /// The bytes of the queued writes that have not gone yet.
        std::size_t bytes = 0;
        /// How many of `pending` are breaks.
        std::size_t breaks = 0;
        /// A write is in progress on the transport.
        bool writing = false;
    };
    write_queue_state write_queue() const;
    void reset_stats();

    /// Applies the modem inputs a peer drives (CTS/DSR/DCD/RI).
    void set_peer_inputs(control_lines inputs);

    /// Gives the transport the format of the program on the far side of a
    /// link (#transport::apply_peer_format).
    void set_peer_format(const line_format& format);
    /// #transport::set_echo of the transport there is now and of each one
    /// that takes its place.  Called with the hub's lock held.
    void set_echo(bool on);
    /// #transport::follows_peer_format of the transport there is now.
    bool follows_format() const;
    /// The same as #set_peer_format on the endpoint's strand, so in order with
    /// the writes.
    void follow_format(const line_format& format);
    /// #transport::program_lines of the transport there is now.
    std::optional<control_lines> program_lines() const;
    /// Sets DTR and RTS to those of the one program that uses this device, on
    /// the endpoint's strand.  Without a program both go high again, as a
    /// device is opened.  It does nothing until `program` changes, so a line
    /// that was set by hand stays until then.
    void follow_lines(const std::optional<control_lines>& program);
    /// The lines that go through a link's wiring to the ports on the other
    /// side.  A device that follows its program shows DTR and RTS high: the
    /// ones it has are the program's own, and would come back to it as CTS
    /// and DSR.
    control_lines lines_for_peers() const;
    /// True the first time since the device last followed a program, so the
    /// log says once that it does not (#hub::route_program_lines).
    bool first_unfollowed_lines();

    /// Puts `stage` where it is shown every chunk the endpoint reads and
    /// every chunk the hub writes into it (see #read_stage), in place of the
    /// one there; null removes it.  The change is made on the endpoint's
    /// strand, so between two chunks and between two writes: the old stage
    /// has seen every chunk before it and the new one sees every chunk after.
    /// `done`, when given, runs on the strand once the change is made, and
    /// the old stage is not called again after that.  Safe from any thread.
    void set_read_stage(std::shared_ptr<read_stage> stage,
                        std::function<void()> done = {});

private:
    friend class hub;

    struct pending_write
    {
        std::shared_ptr<byte_buffer> data;
        ninth_bit ninth = ninth_bit::unknown;
        std::size_t offset = 0;
        write_handler handler;
        /// When the bytes were read at the port they come from; empty for
        /// bytes that a link held on purpose or that no port read.
        std::optional<time_point> read_at;
        /// Set for a break: `data` is empty and the item is shown to the
        /// transport in its place in the queue.
        std::optional<line_break> item;
    };

    endpoint(hub& owner, endpoint_id id, std::string name, endpoint_kind kind,
             std::shared_ptr<transport> transport, const endpoint_options& options);

    /// Called by the hub, which holds its lock, when it renames the endpoint.
    void set_name(std::string name);

    std::shared_ptr<transport> active_transport() const;
    void do_read();
    /// \p generation is the generation the read was armed for.
    void on_read(std::uint64_t generation, boost::system::error_code ec,
                 std::size_t count);
    /// Empties the write queue and resets the byte count and `writing_`.  It
    /// returns the handlers the queue held, so each can be called once after
    /// the lock is released.  `write_mutex_` must be held.
    std::vector<write_handler> take_write_queue_locked();
    /// Drops the data writes at the head of the queue, up to the first break,
    /// for a transport that has nothing attached to take them
    /// (#transport::discards_writes): counts the bytes in `stats().dropped`,
    /// says so once in the log and calls the handlers with `not_open`.  Called
    /// on the strand.
    void discard_writes(std::uint64_t generation);
    /// Answers a write or break that the full queue refused: counts
    /// `dropped`, calls `handler` with `queue_full` and, once for each time
    /// the queue fills, says so in the log.  Called without a lock.
    void reject_write(std::size_t dropped, write_handler handler, bool log);
    /// Posts each of `handlers` to the strand with `ec` and no bytes.  Never
    /// called under a lock, and never runs a handler in the caller.
    void post_write_handlers(std::vector<write_handler> handlers,
                             boost::system::error_code ec);
    void request_write();
    /// \p generation is the generation that scheduled this write; a reopen()
    /// that overtakes it makes everything read here stale.
    void start_next_write(std::uint64_t generation);
    void on_write(const std::shared_ptr<pending_write>& write,
                  std::uint64_t generation, boost::system::error_code ec,
                  std::size_t count);
    /// What #write_data does.  With `read_at` the time from then until the
    /// bytes go to the transport counts for `stats().worst_delay`.
    void queue_data(owned_data data, write_handler handler,
                    std::optional<time_point> read_at);
    void on_line_error(const boost::system::error_code& ec);
    /// Passes the format of the transport's program on to the linked endpoints
    /// when it has changed (on the strand only).
    void forward_format();
    /// The same for the DTR and RTS of the transport's program.
    void forward_program_lines();
    /// What #follow_lines does, on the strand.
    void apply_program_lines(const std::optional<control_lines>& program);
    /// Moves DTR and RTS of the device to #followed_lines_, on the strand.
    void move_program_lines();
    control_lines for_peers(control_lines lines) const;
    /// A break read from the transport, or made by #receive_break, on the
    /// strand.  \p generation is that of the transport that reported it.
    void on_break_read(std::uint64_t generation, const line_break& item);
    /// A break that the transport reported as a read error: one item of one
    /// character time, not measured, in order with the bytes read before.
    void on_break_detected(std::uint64_t generation);
    void start_break_write(const std::shared_ptr<pending_write>& write,
                           std::uint64_t generation);
    void on_break_written(const std::shared_ptr<pending_write>& write,
                          std::uint64_t generation,
                          boost::system::error_code ec);
    /// Hands the transport the sink for its breaks.
    void attach_break_sink(const std::shared_ptr<transport>& current);
    /// The breaks the transport of \p generation reported for the read that is
    /// completing, in order, and takes them off what is held.
    std::vector<line_break> take_reported_breaks(std::uint64_t generation);
    void emit_break(data_direction direction, const line_break& item);
    void handle_read_failure(std::uint64_t generation,
                             const boost::system::error_code& ec,
                             std::string_view what);
    void transition(endpoint_state next);
    void emit(error_code ec, std::string message,
              event_kind kind = event_kind::error);
    void emit_data(data_direction direction,
                   std::shared_ptr<const byte_buffer> data, ninth_bit ninth,
                   time_point when);
    /// Bytes with a ninth bit go to a transport that cannot show it (on the
    /// strand only).  Says so once in the log, and only when the bit changes
    /// from one write to the next: a program that keeps mark parity for good
    /// uses it as a setting and loses nothing.
    void note_ninth_bit_lost(ninth_bit ninth);
    void emit_lines();

    hub& owner_;
    const endpoint_id id_;
    mutable std::mutex name_mutex_;
    std::string name_;
    const endpoint_kind kind_;
    /// The transport now in use.  #reopen replaces it, so every read goes
    /// through #active_transport.
    std::shared_ptr<transport> transport_;
    /// What #set_echo asked for last, for a transport that #reopen brings.
    bool echo_ = true;
    mutable std::mutex transport_mutex_;
    /// Counts the transports this endpoint has had, to tell a completion of
    /// the current one from one of a transport since replaced.
    std::atomic<std::uint64_t> generation_{0};
    endpoint_options options_;
    const boost::asio::strand<boost::asio::any_io_executor> strand_;

    byte_buffer read_buffer_;
    /// The generation for which a read is armed, if one is.  Touched on the
    /// strand only.  At most one read is armed per generation, so two never
    /// share `read_buffer_`.
    std::optional<std::uint64_t> read_armed_;
    /// A break the transport reported, waiting for the read completion it
    /// comes with (#transport::set_break_sink).
    struct reported_break
    {
        std::uint64_t generation = 0;
        line_break item;
    };
    std::mutex reported_breaks_mutex_;
    std::vector<reported_break> reported_breaks_;
    /// When a line error was last logged, and how many were left out since
    /// (on the strand only), so a line that errs on every byte logs once a
    /// second and not once a byte.
    bool break_drop_logged_ = false;
    /// The format last passed on to the endpoints this one is linked to (on
    /// the strand only).
    std::optional<line_format> forwarded_format_;
    /// The program's lines last passed on, and as a device the ones last
    /// followed (both on the strand only).
    std::optional<control_lines> forwarded_lines_;
    std::optional<control_lines> followed_lines_;
    /// Runs while DTR and RTS wait for each other (see #apply_program_lines),
    /// on the strand only.
    boost::asio::steady_timer lines_wait_;
    bool lines_waiting_ = false;
    std::atomic<bool> unfollowed_logged_{false};
    time_point line_error_logged_{};
    std::uint64_t line_errors_unlogged_ = 0;
    /// Read and written on the strand only, so a read costs one test of it.
    std::shared_ptr<read_stage> read_stage_;
    mutable std::mutex write_mutex_;
    std::deque<std::shared_ptr<pending_write>> write_queue_;
    std::size_t write_queue_bytes_ = 0;
    std::size_t write_queue_breaks_ = 0;
    /// The log has said that the queue is full, and no write has been taken
    /// since (under `write_mutex_`).
    bool queue_full_logged_ = false;
    /// The log has said that writes are being dropped for want of a program,
    /// and none has gone to the transport since (on the strand only).
    bool discard_logged_ = false;
    /// The last ninth bit that a write lost, and whether the log has said so
    /// (on the strand only).
    ninth_bit ninth_lost_ = ninth_bit::unknown;
    bool ninth_lost_logged_ = false;
    bool writing_ = false;
    std::atomic<bool> running_{false};
    std::atomic<endpoint_state> state_{endpoint_state::created};

    mutable std::mutex stats_mutex_;
    endpoint_stats stats_;
    /// What `worst_delay` is read from (under `stats_mutex_`).
    delay_window delays_;

    /// Held while the lines go to the transport or come from it, so that
    /// `lines_` and the transport's lines change together: a refresh in the
    /// middle of #set_peer_inputs would put the old inputs back in `lines_`,
    /// and the next change to them would be taken for no change.  Taken before
    /// `lines_mutex_`, and never held while the hub routes the lines.
    std::mutex line_update_mutex_;
    mutable std::mutex lines_mutex_;
    control_lines lines_;
};

} // namespace vss

#endif // VSS_CORE_ENDPOINT_HPP
