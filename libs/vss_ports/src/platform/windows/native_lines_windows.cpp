//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "../native_lines_platform.hpp"

#include <windows.h>
// After windows.h, which they need.
#include <ntddser.h>
#include <winioctl.h>

namespace vss::detail
{
namespace
{

error_code last_error()
{
    return error_code(static_cast<int>(::GetLastError()),
                      boost::system::system_category());
}

/// The portable interface carries an operating-system handle as an integer.
HANDLE as_handle(std::intptr_t handle) noexcept
{
    // The integer is a HANDLE that the caller got from the operating system.
    // NOLINTNEXTLINE(performance-no-int-to-ptr)
    return reinterpret_cast<HANDLE>(handle);
}

/// Asks the serial driver to put reports of the line into the data, each
/// after `escape`.  An escape of zero ends them.
result<void> insert_line_reports(HANDLE port, UCHAR escape)
{
    const HANDLE done = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (done == nullptr)
        return last_error();

    OVERLAPPED overlapped{};
    // The port is open for overlapped use and its reads and writes complete on
    // a completion port.  The low bit of the event keeps the completion of
    // this request away from it.
    // NOLINTNEXTLINE(performance-no-int-to-ptr)
    overlapped.hEvent =
        reinterpret_cast<HANDLE>(reinterpret_cast<ULONG_PTR>(done) | 1U);

    DWORD returned = 0;
    DWORD failure = ERROR_SUCCESS;
    if (!::DeviceIoControl(port, IOCTL_SERIAL_LSRMST_INSERT, &escape,
                           sizeof(escape), nullptr, 0, &returned, &overlapped))
    {
        failure = ::GetLastError();
        if (failure == ERROR_IO_PENDING)
        {
            failure = ::GetOverlappedResult(port, &overlapped, &returned, TRUE)
                          ? ERROR_SUCCESS
                          : ::GetLastError();
        }
    }
    ::CloseHandle(done);

    if (failure != ERROR_SUCCESS)
        return error_code(static_cast<int>(failure),
                          boost::system::system_category());
    return {};
}

} // namespace

result<native::modem_status> platform_read_modem_status(std::intptr_t handle)
{
    native::modem_status out;

    DWORD status = 0;
    if (!::GetCommModemStatus(as_handle(handle), &status))
        return last_error();

    out.cts = (status & MS_CTS_ON) != 0;
    out.dsr = (status & MS_DSR_ON) != 0;
    out.dcd = (status & MS_RLSD_ON) != 0;
    out.ri = (status & MS_RING_ON) != 0;
    return out;
}

result<void> platform_write_line(std::intptr_t handle, control_line line,
                                 bool state)
{
    DWORD function = 0;
    switch (line)
    {
    case control_line::dtr:
        function = state ? SETDTR : CLRDTR;
        break;
    case control_line::rts:
        function = state ? SETRTS : CLRRTS;
        break;
    case control_line::break_signal:
        function = state ? SETBREAK : CLRBREAK;
        break;
    default:
        // CTS/DSR/DCD/RI are driven by the device, never by us.
        return make_error_code(errc::unsupported);
    }
    if (!::EscapeCommFunction(as_handle(handle), function))
        return last_error();
    return {};
}

void platform_announce_rts(std::intptr_t handle, bool dtr)
{
    // usbser.sys, the driver of Windows for a USB serial device, keeps a change
    // of RTS to itself until DTR is set, even to what it was.  Without this a
    // board with USB in the chip is never reset by RTS.  A driver that did pass
    // RTS on has nothing to do here, so how it ends doesn't matter.
    static_cast<void>(
        ::EscapeCommFunction(as_handle(handle), dtr ? SETDTR : CLRDTR));
}

void platform_store_lines(void* settings, bool dtr, bool rts)
{
    DCB& device = *static_cast<DCB*>(settings);
    device.fDtrControl = dtr ? DTR_CONTROL_ENABLE : DTR_CONTROL_DISABLE;
    if (device.fRtsControl != RTS_CONTROL_HANDSHAKE)
        device.fRtsControl = rts ? RTS_CONTROL_ENABLE : RTS_CONTROL_DISABLE;
}

result<break_mark_format> platform_mark_breaks(std::intptr_t handle)
{
    if (const auto done =
            insert_line_reports(as_handle(handle), break_mark_escape);
        !done)
        return done.error();
    return break_mark_format::serial_driver;
}

result<void> platform_unmark_breaks(std::intptr_t handle)
{
    return insert_line_reports(as_handle(handle), 0);
}

void platform_read_promptly(std::intptr_t handle)
{
    // Asio has a read end after a pause of 1 ms.  The driver of Prolific needs
    // about 20 ms of it, so a device that sends 8 bytes every 15 ms is not
    // heard until the driver has 4096 bytes, after 8 seconds.  These values
    // are a case of their own in the documentation of COMMTIMEOUTS: the read
    // ends with what is there, or with the first byte that comes.
    COMMTIMEOUTS timeouts{};
    timeouts.ReadIntervalTimeout = MAXDWORD;
    timeouts.ReadTotalTimeoutMultiplier = MAXDWORD;
    // The longest that is allowed, 49 days.
    timeouts.ReadTotalTimeoutConstant = MAXDWORD - 1;
    static_cast<void>(::SetCommTimeouts(as_handle(handle), &timeouts));
}

result<void> platform_set_break(std::intptr_t handle, bool active)
{
    if (!::EscapeCommFunction(as_handle(handle),
                              active ? SETBREAK : CLRBREAK))
        return last_error();
    return {};
}

} // namespace vss::detail
