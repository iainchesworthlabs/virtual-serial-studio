//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_PORTS_NATIVE_LINES_PLATFORM_HPP
#define VSS_PORTS_NATIVE_LINES_PLATFORM_HPP

#include <vss/ports/native_lines.hpp>

#include <cstdint>

namespace vss::detail
{

/// Reads CTS, DSR, DCD and RI from the device. `handle` is not zero. Only
/// the four bits are set; the caller fills in the line set.
result<native::modem_status> platform_read_modem_status(std::intptr_t handle);

/// Drives one line. `handle` is not zero.
result<void> platform_write_line(std::intptr_t handle, control_line line,
                                 bool state);

/// Has the driver tell the device about a change of RTS, where it does not do
/// so by itself.  `dtr` is the state DTR has now.  `handle` is not zero.
void platform_announce_rts(std::intptr_t handle, bool dtr);

/// Writes DTR and RTS into the device settings that Asio is about to apply (a
/// `DCB` on Windows, a `termios` on POSIX).
/// Windows sets both lines with the speed and the framing, so settings that do
/// not carry them move them.  POSIX keeps them apart and does nothing.  RTS
/// stays with the driver when it does the handshake.
void platform_store_lines(void* settings, bool dtr, bool rts);

/// Has a read of the device end as soon as there is something to give, so that
/// data never waits in the driver for more.  Asio sets this up by a pause
/// between bytes, and some drivers of Windows notice only a long one.  POSIX
/// needs nothing.  A driver that refuses keeps what Asio set.  `handle` is not
/// zero.
void platform_read_promptly(std::intptr_t handle);

/// Starts or ends a break condition. `handle` is not zero.
result<void> platform_set_break(std::intptr_t handle, bool active);

/// Has the device mark received breaks in its data. `handle` is not zero.
result<break_mark_format> platform_mark_breaks(std::intptr_t handle);

/// Stops the marks. `handle` is not zero.
result<void> platform_unmark_breaks(std::intptr_t handle);

} // namespace vss::detail

#endif // VSS_PORTS_NATIVE_LINES_PLATFORM_HPP
