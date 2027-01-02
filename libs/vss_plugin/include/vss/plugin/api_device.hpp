//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A device session: a plugin has a serial device of this computer to itself
// for a while, with its speed and its DTR and RTS lines.  It is what flashing
// a board needs, and what no other extension point gives.  Plugin API 1.5.
// docs/plugin-api-reference.md, "Device session", is the reference.
//

#pragma once

#include <vss/core/bytes.hpp>
#include <vss/plugin/api_message.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vss::plugin
{

/// The engine capability the host names when it offers device sessions.
inline constexpr std::string_view device_session_capability = "device_session";

inline constexpr std::size_t max_device_sessions = 16;
inline constexpr std::size_t max_listed_devices = 128;
inline constexpr std::size_t max_device_path = 1024;
inline constexpr std::size_t max_device_text = 256;
inline constexpr std::size_t max_device_write = 65536;
inline constexpr std::size_t max_device_data = 65536;
inline constexpr std::size_t device_window = std::size_t{256} * 1024;
inline constexpr std::size_t max_device_steps = 32;
inline constexpr std::uint32_t max_device_steps_ms = 10000;
inline constexpr std::uint32_t max_device_reopen_ms = 60000;
inline constexpr std::uint32_t max_device_baud = 20000000;

struct listed_device
{
    std::string path;
    std::string description;
    /// Says which device it is, whatever its path is now.  Empty when the
    /// system has none.
    std::string identity;
    /// Of a USB device.
    std::optional<std::uint32_t> vid;
    std::optional<std::uint32_t> pid;
    std::string serial;
    /// The port of Studio that uses the device, or empty.
    std::string held_by;
    /// Not a real serial port, such as one end of a virtual pair.
    bool is_virtual = false;

    friend bool operator==(const listed_device&,
                           const listed_device&) = default;
};

/// One step: the lines and the speed first, then the wait.
struct device_step
{
    std::optional<bool> dtr;
    std::optional<bool> rts;
    std::optional<std::uint32_t> baud;
    std::uint32_t wait_ms = 0;

    friend bool operator==(const device_step&, const device_step&) = default;
};

enum class device_closed_code
{
    /// The device went away.
    unplugged,
    /// The person took the device back.
    taken_back,
    failed,
    /// Studio is closing, or the plugin stops.
    host_stopped
};

std::string_view to_string(device_closed_code value) noexcept;

/// Asks which serial devices this computer has.  Needs `serial.devices`.
struct device_list_message
{
    static constexpr std::string_view op() noexcept { return "device.list"; }
    static constexpr api_side from() noexcept { return api_side::plugin; }
    static constexpr api_role role() noexcept { return api_role::request; }

    friend bool operator==(const device_list_message&,
                           const device_list_message&) = default;
};

/// The answer to `device.list`.
struct device_list_result_message
{
    static constexpr std::string_view op() noexcept
    {
        return "device.list_result";
    }
    static constexpr api_side from() noexcept { return api_side::host; }
    static constexpr api_role role() noexcept { return api_role::answer; }

    /// At most `max_listed_devices`.
    std::vector<listed_device> devices;

    friend bool operator==(const device_list_result_message&,
                           const device_list_result_message&) = default;
};

/// Takes a serial device for the plugin alone, until `device.close`.  Needs
/// `serial.session`.  The answer is `device.opened`, or an `error`: `refused`
/// when the device is not there, is in use, or is another device than
/// `identity` says.
struct device_open_message
{
    static constexpr std::string_view op() noexcept { return "device.open"; }
    static constexpr api_side from() noexcept { return api_side::plugin; }
    static constexpr api_role role() noexcept { return api_role::request; }

    /// A `path` of `device.list_result`.
    std::string path;
    /// When given, the device must still be this one.
    std::string identity;
    std::uint32_t baud = 115200;
    /// The state of the lines once the device is open.  None leaves them as
    /// the operating system sets them.
    std::optional<bool> dtr;
    std::optional<bool> rts;
    /// When a port of Studio uses the device: stop that port, and start it
    /// again when the session ends.  Without it the answer is `refused`.
    bool take_over = false;

    friend bool operator==(const device_open_message&,
                           const device_open_message&) = default;
};

/// The answer to `device.open` and to `device.reopen`.
struct device_opened_message
{
    static constexpr std::string_view op() noexcept { return "device.opened"; }
    static constexpr api_side from() noexcept { return api_side::host; }
    static constexpr api_role role() noexcept { return api_role::answer; }

    std::uint64_t session = 0;
    /// The path now: after `device.reopen` it can be another one.
    std::string path;
    std::string identity;
    /// The port of Studio that was stopped for the session, or empty.
    std::string took_over;

    friend bool operator==(const device_opened_message&,
                           const device_opened_message&) = default;
};

/// Bytes for the device.  The `ok` comes when the operating system has taken
/// them all, so a plugin that waits for it cannot get ahead of the device.
struct device_write_message
{
    static constexpr std::string_view op() noexcept { return "device.write"; }
    static constexpr api_side from() noexcept { return api_side::plugin; }
    static constexpr api_role role() noexcept { return api_role::request; }

    std::uint64_t session = 0;
    /// 1 to `max_device_write` bytes.
    byte_buffer data;

    friend bool operator==(const device_write_message&,
                           const device_write_message&) = default;
};

/// Bytes from the device, or an error on its line, or both.
struct device_data_message
{
    static constexpr std::string_view op() noexcept { return "device.data"; }
    static constexpr api_side from() noexcept { return api_side::host; }
    static constexpr api_role role() noexcept { return api_role::notification; }

    std::uint64_t session = 0;
    /// When they arrived, in nanoseconds since the session began.
    std::uint64_t t_ns = 0;
    /// The driver reported a framing error, a parity error, an overrun or a
    /// break.
    bool line_error = false;
    /// Up to `max_device_data` bytes; empty only with `line_error`.
    byte_buffer data;

    friend bool operator==(const device_data_message&,
                           const device_data_message&) = default;
};

/// The plugin has dealt with this many bytes of `device.data`.  The host stops
/// reading the device while `device_window` bytes are not acknowledged.
struct device_ack_message
{
    static constexpr std::string_view op() noexcept { return "device.ack"; }
    static constexpr api_side from() noexcept { return api_side::plugin; }
    static constexpr api_role role() noexcept { return api_role::notification; }

    std::uint64_t session = 0;
    std::uint32_t bytes = 0;

    friend bool operator==(const device_ack_message&,
                           const device_ack_message&) = default;
};

/// Changes the speed or the lines, or drops what the device sent so far.  What
/// arrives after the `ok` came from the device after the change.
struct device_set_message
{
    static constexpr std::string_view op() noexcept { return "device.set"; }
    static constexpr api_side from() noexcept { return api_side::plugin; }
    static constexpr api_role role() noexcept { return api_role::request; }

    std::uint64_t session = 0;
    std::optional<std::uint32_t> baud;
    std::optional<bool> dtr;
    std::optional<bool> rts;
    bool discard = false;

    friend bool operator==(const device_set_message&,
                           const device_set_message&) = default;
};

/// Steps that the host carries out and times, such as the reset into a
/// bootloader.  The `ok` comes after the last.  Writes go on meanwhile; a
/// second `device.steps` is refused as `busy`.
struct device_steps_message
{
    static constexpr std::string_view op() noexcept { return "device.steps"; }
    static constexpr api_side from() noexcept { return api_side::plugin; }
    static constexpr api_role role() noexcept { return api_role::request; }

    std::uint64_t session = 0;
    /// 1 to `max_device_steps`, with waits of `max_device_steps_ms` in all.
    std::vector<device_step> steps;

    friend bool operator==(const device_steps_message&,
                           const device_steps_message&) = default;
};

/// Closes the device, waits for the same device to be there and opens it again,
/// for a board whose own USB port goes away when it restarts.  The answer is
/// `device.opened` with the same session.  `timeout` leaves the session closed.
struct device_reopen_message
{
    static constexpr std::string_view op() noexcept { return "device.reopen"; }
    static constexpr api_side from() noexcept { return api_side::plugin; }
    static constexpr api_role role() noexcept { return api_role::request; }

    std::uint64_t session = 0;
    std::uint32_t timeout_ms = 10000;

    friend bool operator==(const device_reopen_message&,
                           const device_reopen_message&) = default;
};

/// Ends the session.  The `ok` comes when the device is closed and the port
/// that was stopped for it was told to start again.
struct device_close_message
{
    static constexpr std::string_view op() noexcept { return "device.close"; }
    static constexpr api_side from() noexcept { return api_side::plugin; }
    static constexpr api_role role() noexcept { return api_role::request; }

    std::uint64_t session = 0;

    friend bool operator==(const device_close_message&,
                           const device_close_message&) = default;
};

/// The session ended, and the plugin did not ask for it.
struct device_closed_message
{
    static constexpr std::string_view op() noexcept { return "device.closed"; }
    static constexpr api_side from() noexcept { return api_side::host; }
    static constexpr api_role role() noexcept { return api_role::notification; }

    std::uint64_t session = 0;
    device_closed_code code = device_closed_code::failed;
    /// One plain line.
    std::string reason;

    friend bool operator==(const device_closed_message&,
                           const device_closed_message&) = default;
};

template <>
result<device_list_message> decode_as<device_list_message>(const api_message&,
                                                           std::string*);
template <>
result<api_message> encode_as<device_list_message>(const device_list_message&,
                                                   std::uint64_t);
template <>
result<device_list_result_message>
decode_as<device_list_result_message>(const api_message&, std::string*);
template <>
result<api_message>
encode_as<device_list_result_message>(const device_list_result_message&,
                                      std::uint64_t);
template <>
result<device_open_message> decode_as<device_open_message>(const api_message&,
                                                           std::string*);
template <>
result<api_message> encode_as<device_open_message>(const device_open_message&,
                                                   std::uint64_t);
template <>
result<device_opened_message>
decode_as<device_opened_message>(const api_message&, std::string*);
template <>
result<api_message>
encode_as<device_opened_message>(const device_opened_message&, std::uint64_t);
template <>
result<device_write_message> decode_as<device_write_message>(const api_message&,
                                                             std::string*);
template <>
result<api_message> encode_as<device_write_message>(const device_write_message&,
                                                    std::uint64_t);
template <>
result<device_data_message> decode_as<device_data_message>(const api_message&,
                                                           std::string*);
template <>
result<api_message> encode_as<device_data_message>(const device_data_message&,
                                                   std::uint64_t);
template <>
result<device_ack_message> decode_as<device_ack_message>(const api_message&,
                                                         std::string*);
template <>
result<api_message> encode_as<device_ack_message>(const device_ack_message&,
                                                  std::uint64_t);
template <>
result<device_set_message> decode_as<device_set_message>(const api_message&,
                                                         std::string*);
template <>
result<api_message> encode_as<device_set_message>(const device_set_message&,
                                                  std::uint64_t);
template <>
result<device_steps_message> decode_as<device_steps_message>(const api_message&,
                                                             std::string*);
template <>
result<api_message> encode_as<device_steps_message>(const device_steps_message&,
                                                    std::uint64_t);
template <>
result<device_reopen_message>
decode_as<device_reopen_message>(const api_message&, std::string*);
template <>
result<api_message>
encode_as<device_reopen_message>(const device_reopen_message&, std::uint64_t);
template <>
result<device_close_message> decode_as<device_close_message>(const api_message&,
                                                             std::string*);
template <>
result<api_message> encode_as<device_close_message>(const device_close_message&,
                                                    std::uint64_t);
template <>
result<device_closed_message>
decode_as<device_closed_message>(const api_message&, std::string*);
template <>
result<api_message>
encode_as<device_closed_message>(const device_closed_message&, std::uint64_t);

} // namespace vss::plugin
