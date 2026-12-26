//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_PORTS_SERIAL_TRANSPORT_HPP
#define VSS_PORTS_SERIAL_TRANSPORT_HPP

#include <vss/core/control_lines.hpp>
#include <vss/core/serial_settings.hpp>
#include <vss/core/transport.hpp>
#include <vss/core/types.hpp>

#include <boost/asio/steady_timer.hpp>
#include <boost/virtual_serial.hpp>

#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

namespace vss {

/// A transport backed by `boost::virtual_serial::any_serial_port`.
///
/// This is the bridge between the studio and the serial library: the same
/// class carries a real UART, an RFC 2217 session, a raw TCP/UDP bridge and
/// the scriptable mock device.  Which one it is comes from the URI:
///
///     serial://COM3?baud=115200
///     rfc2217://lab-host:7001?baud=115200
///     tcp://192.168.1.50:4001
///     udp://192.168.1.50:4002
///     mock://scripted
class serial_transport final : public transport
{
public:
    /// Opens the port named by `uri`.
    serial_transport(const executor_type& executor, std::string uri,
                     error_code& ec);

    /// Opens the port named by `uri`, then applies `settings` on top of the
    /// URI query.
    serial_transport(const executor_type& executor, std::string uri,
                     const serial_settings& settings, error_code& ec);

    /// Creates a scriptable mock device.  The returned transport keeps the
    /// fixture alive; #mock() exposes it for injection.
    static std::shared_ptr<serial_transport> make_mock(
        const executor_type& executor, const serial_settings& settings,
        const std::string& target, error_code& ec);

    ~serial_transport() override;

    std::string describe() const override;
    std::string public_path() const override;
    bool is_open() const override;

    void async_read_some(boost::asio::mutable_buffer buffer,
                         io_handler handler) override;
    void async_write_some(boost::asio::const_buffer buffer,
                          io_handler handler) override;
    void close() override;
    void cancel() override;

    bool is_line_error(boost::system::error_code ec) const noexcept override;
    /// Says so in the log when a real port's driver cannot report breaks.
    void set_notice_sink(notice_sink sink) override;
    /// For a real port that follows a program, the format it was last told to
    /// run at.  For an RFC 2217 session, what the server said.
    std::optional<line_format> peer_format() const override;
    /// True for a real port opened with `serial_settings::follow_program`.
    bool follows_peer_format() const noexcept override;
    /// Sets the device to `format`.  When the driver refuses, the device goes
    /// back to what it ran at and the log says why.
    void apply_peer_format(const line_format& format) override;

    /// A scripted fixture takes a break and says nothing.  A real serial port
    /// raises one with the system call that holds its line low (`begin` sets
    /// it, `end` clears it, and a `complete` item holds it for its length,
    /// which is as accurate as the system's timer, about a millisecond on
    /// Windows).  Any other port has no way to show one.
    bool can_deliver_break() const noexcept override;
    void async_write_break(const line_break& item, io_handler handler) override;
    /// The serial library's `break_detected` fault is a break.  An RFC 2217
    /// server's reports arrive as it; so do the breaks a real port receives,
    /// which this transport finds in the data (#break_mark_decoder).
    bool is_break_error(boost::system::error_code ec) const noexcept override;

    bool supports_control_lines() const noexcept override;
    void set_control_line(control_line line, bool state) override;
    control_lines lines() const override;
    void refresh_lines() override;

    endpoint_kind kind() const noexcept { return kind_; }
    const std::string& uri() const noexcept { return uri_; }

    /// The OS handle behind a physical port, or 0.  Exposed so control line
    /// helpers and diagnostics can reach the device directly.
    std::intptr_t native_handle() const noexcept
    {
        return port_ ? port_->native_handle() : 0;
    }

    /// The mock fixture, or nullptr for every other backend.
    boost::virtual_serial::mock_port* mock() const noexcept { return mock_; }

private:
    /// What a real port needs to read breaks: the decoder and the bytes as the
    /// device gave them.  Shared with a read that is under way, which may
    /// complete after the transport has gone.
    struct marked_input;

    /// Sets a real port to `format`, and stops at the first refusal.
    boost::system::error_code set_device_format(const line_format& format);

    /// Asks a real port to mark the breaks it receives.
    void watch_for_breaks();
    /// Puts the port back as it was, for the next program that opens it.
    void stop_watching_for_breaks();
    void async_read_marked(boost::asio::mutable_buffer buffer,
                           io_handler handler);

    serial_transport(const executor_type& executor,
                     std::unique_ptr<boost::virtual_serial::any_serial_port> port,
                     std::string uri, endpoint_kind kind,
                     boost::virtual_serial::mock_port* mock);

    executor_type executor_;
    std::unique_ptr<boost::virtual_serial::any_serial_port> port_;
    std::string uri_;
    std::string target_;
    serial_settings settings_;
    endpoint_kind kind_ = endpoint_kind::physical;
    boost::virtual_serial::mock_port* mock_ = nullptr;
    control_lines lines_;
    /// Set when the port is a real one whose driver marks breaks.
    std::shared_ptr<marked_input> marked_;
    /// Guards the two below, which the endpoint's strand writes and any thread
    /// may read or set.
    mutable std::mutex follow_mutex_;
    std::optional<line_format> followed_;
    notice_sink notices_;
    /// Holds a physical port's line low for the length of a `complete` break.
    std::optional<boost::asio::steady_timer> break_timer_;
    /// False once the transport has gone, for a timer that fires after it.
    std::shared_ptr<std::atomic<bool>> alive_ =
        std::make_shared<std::atomic<bool>>(true);
};

/// Converts the studio settings into the serial library's configuration.
boost::virtual_serial::serial_config to_serial_config(
    const serial_settings& settings);

/// The settings a URI such as `serial://COM3?baud=9600` opens a port with: the
/// ones it names, and the defaults for the rest.
result<serial_settings> settings_from_uri(std::string_view uri);

/// The backend a URI selects, for labelling and validation.
result<endpoint_kind> classify_uri(std::string_view uri);

} // namespace vss

#endif // VSS_PORTS_SERIAL_TRANSPORT_HPP
