//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_PORTS_LOOPBACK_TRANSPORT_HPP
#define VSS_PORTS_LOOPBACK_TRANSPORT_HPP

#include <vss/core/bytes.hpp>
#include <vss/core/transport.hpp>

#include <atomic>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <vector>

namespace vss {

/// An in-memory duplex byte pipe.
///
/// Data written by the hub becomes readable on the same transport, and the
/// control lines are fully modelled.  It is the "no hardware at all" device
/// used by the demo scenarios, by the GUI before a real port is selected and
/// by the unit tests, and it behaves like a null-modem cable plugged into
/// itself.
// NOLINTNEXTLINE(misc-multiple-inheritance): shared_from_this is a mixin.
class loopback_transport final : public transport,
                                 public std::enable_shared_from_this<loopback_transport>
{
public:
    explicit loopback_transport(const executor_type& executor,
                                std::string name = "loopback");

    static std::shared_ptr<loopback_transport> create(
        const executor_type& executor, std::string name = "loopback");

    std::string describe() const override;
    std::string public_path() const override { return "loopback:" + name_; }
    bool is_open() const override { return open_.load(); }

    void async_read_some(boost::asio::mutable_buffer buffer,
                         io_handler handler) override;
    void async_write_some(boost::asio::const_buffer buffer,
                          io_handler handler) override;

    void close() override;
    void cancel() override;

    /// The echo is on until the hub turns it off (hub::settle_echoes).
    /// #inject works either way.
    void set_echo(bool on) override;

    /// A cable plugged into itself has nothing on the other end to show a
    /// break to, so one written to it is taken and not returned.
    bool can_deliver_break() const noexcept override { return true; }
    void async_write_break(const line_break& item, io_handler handler) override;

    bool supports_control_lines() const noexcept override { return true; }
    /// The lines of a loopback port are set through its endpoint, so the hub
    /// knows of a change before any byte that follows it.
    bool reports_peer_rts() const noexcept override { return true; }
    void set_control_line(control_line line, bool state) override;
    control_lines lines() const override;

    /// Bytes written come back with the ninth bit they had.
    bool carries_ninth_bit() const noexcept override { return true; }
    void async_write_ninth(boost::asio::const_buffer buffer, ninth_bit ninth,
                           io_handler handler) override;
    ninth_bit read_ninth_bit() const noexcept override { return read_ninth_; }

    /// Injects bytes as if the far end had sent them.
    void inject(bytes_view data, ninth_bit ninth = ninth_bit::unknown);
    /// Injects a break as if the far end had made it.  It is reported to the
    /// break sink after the bytes injected before it have been read, and
    /// before the bytes injected after it.
    void inject_break(const line_break& item);
    void set_break_sink(break_sink sink) override;
    /// Number of bytes currently waiting for a reader.
    std::size_t available() const;

private:
    void finish_pending_read();
    /// Takes the breaks that now have no bytes ahead of them.  The caller
    /// holds `mutex_`.
    std::vector<line_break> take_due_breaks_locked();
    /// Completes `handler` as `complete_on` does, and in the same task
    /// reports `items`, the breaks behind its bytes, to the break sink before
    /// it (#transport::set_break_sink).
    void complete_with(io_handler handler, boost::system::error_code ec,
                       std::size_t count, std::vector<line_break> items);
    /// Notes that the bytes injected from here on have `ninth`.  The caller
    /// holds `mutex_`.
    void note_ninth_locked(ninth_bit ninth);
    /// Sets the ninth bit of the bytes that the next read takes first, and
    /// gives how many of `available` have the same one.  The caller holds
    /// `mutex_`.
    std::size_t same_ninth_locked(std::size_t available);
    /// Removes and returns the parked read. The caller holds `mutex_`.
    io_handler take_pending_read();

    executor_type executor_;
    std::string name_;
    mutable std::mutex mutex_;
    std::deque<byte> buffer_;
    /// A break waits for the bytes that were injected before it: `at` is the
    /// count of bytes ever injected when it was.
    struct pending_break
    {
        std::uint64_t at = 0;
        line_break item;
    };
    std::deque<pending_break> breaks_;
    /// Where the ninth bit of the bytes changes: it is `ninth` from byte `at`,
    /// of all bytes ever injected, until the next change.
    struct ninth_change
    {
        std::uint64_t at = 0;
        ninth_bit ninth = ninth_bit::unknown;
    };
    std::deque<ninth_change> ninth_changes_;
    ninth_bit injected_ninth_ = ninth_bit::unknown;
    std::atomic<ninth_bit> read_ninth_{ninth_bit::unknown};
    std::uint64_t injected_ = 0;
    std::uint64_t consumed_ = 0;
    break_sink break_sink_;
    io_handler pending_read_;
    boost::asio::mutable_buffer read_buffer_{};
    control_lines lines_;
    std::atomic<bool> open_{true};
    /// Whether what is written comes back.  Guarded by `mutex_`.
    bool echo_ = true;
};

} // namespace vss

#endif // VSS_PORTS_LOOPBACK_TRANSPORT_HPP
