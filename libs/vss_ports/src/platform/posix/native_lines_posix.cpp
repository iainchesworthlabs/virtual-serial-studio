//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "../native_lines_platform.hpp"

#include <cerrno>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

namespace vss::detail
{
namespace
{

error_code last_error()
{
    return error_code(errno, boost::system::system_category());
}

/// Turns `PARMRK` on or off.  A break is only marked when it is neither
/// ignored nor turned into a signal, and a data byte `FF` is only doubled when
/// the eighth bit is kept.
result<void> set_parity_marks(std::intptr_t handle, bool on)
{
    termios settings{};
    if (::tcgetattr(static_cast<int>(handle), &settings) != 0)
        return last_error();
    if (on)
    {
        settings.c_iflag &= ~static_cast<tcflag_t>(IGNBRK | BRKINT | ISTRIP);
        settings.c_iflag |= static_cast<tcflag_t>(PARMRK);
    }
    else
    {
        settings.c_iflag &= ~static_cast<tcflag_t>(PARMRK);
    }
    if (::tcsetattr(static_cast<int>(handle), TCSANOW, &settings) != 0)
        return last_error();
    return {};
}

} // namespace

result<native::modem_status> platform_read_modem_status(std::intptr_t handle)
{
    native::modem_status out;

    int status = 0;
    if (::ioctl(static_cast<int>(handle), TIOCMGET, &status) != 0)
        return make_error_code(errc::unsupported);

    out.cts = (status & TIOCM_CTS) != 0;
    out.dsr = (status & TIOCM_DSR) != 0;
    out.dcd = (status & TIOCM_CAR) != 0;
    out.ri = (status & TIOCM_RNG) != 0;
    return out;
}

void platform_read_promptly(std::intptr_t /*handle*/) {}

result<void> platform_set_break(std::intptr_t handle, bool active)
{
    if (::ioctl(static_cast<int>(handle), active ? TIOCSBRK : TIOCCBRK) != 0)
        return last_error();
    return {};
}

void platform_announce_rts(std::intptr_t /*handle*/, bool /*dtr*/)
{
    // A change of RTS always reaches the device.
}

void platform_store_lines(void* /*settings*/, bool /*dtr*/, bool /*rts*/)
{
    // `termios` has no DTR and RTS.
}

result<break_mark_format> platform_mark_breaks(std::intptr_t handle)
{
    if (const auto done = set_parity_marks(handle, true); !done)
        return done.error();
    return break_mark_format::termios;
}

result<void> platform_unmark_breaks(std::intptr_t handle)
{
    return set_parity_marks(handle, false);
}

result<void> platform_write_line(std::intptr_t handle, control_line line,
                                 bool state)
{
    int bit = 0;
    switch (line)
    {
    case control_line::dtr:
        bit = TIOCM_DTR;
        break;
    case control_line::rts:
        bit = TIOCM_RTS;
        break;
    case control_line::dcd:
        bit = TIOCM_CAR;
        break;
    case control_line::ri:
        bit = TIOCM_RNG;
        break;
    case control_line::dsr:
        bit = TIOCM_DSR;
        break;
    case control_line::cts:
        bit = TIOCM_CTS;
        break;
    case control_line::break_signal:
        return platform_set_break(handle, state);
    default:
        return make_error_code(errc::unsupported);
    }

    const auto request =
        static_cast<unsigned long>(state ? TIOCMBIS : TIOCMBIC);
    if (::ioctl(static_cast<int>(handle), request, &bit) != 0)
        return last_error();
    return {};
}

} // namespace vss::detail
