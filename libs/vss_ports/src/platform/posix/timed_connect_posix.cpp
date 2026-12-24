//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "../timed_connect_platform.hpp"

#include <boost/system/errc.hpp>

#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>

namespace vss::detail
{
namespace
{

error_code last_error()
{
    return error_code(errno, boost::system::system_category());
}

/// Waits for the connection that is under way on `descriptor`.
error_code finish_connect(int descriptor, std::chrono::milliseconds limit)
{
    const auto end = std::chrono::steady_clock::now() + limit;
    for (;;)
    {
        const auto left = std::chrono::ceil<std::chrono::milliseconds>(
            end - std::chrono::steady_clock::now());
        if (left.count() <= 0)
            return boost::system::errc::make_error_code(
                boost::system::errc::timed_out);
        pollfd wanted{};
        wanted.fd = descriptor;
        wanted.events = POLLOUT;
        const int ready = ::poll(&wanted, 1, static_cast<int>(left.count()));
        if (ready < 0 && errno != EINTR)
            return last_error();
        if (ready > 0)
            break;
    }
    int failure = 0;
    socklen_t size = sizeof(failure);
    if (::getsockopt(descriptor, SOL_SOCKET, SO_ERROR, &failure, &size) != 0)
        return last_error();
    return error_code(failure, boost::system::system_category());
}

} // namespace

error_code platform_timed_connect(std::uintptr_t native_handle,
                                  const void* address, std::size_t size,
                                  std::chrono::milliseconds limit)
{
    const int descriptor = static_cast<int>(native_handle);
    const int flags = ::fcntl(descriptor, F_GETFL);
    if (flags < 0 || ::fcntl(descriptor, F_SETFL, flags | O_NONBLOCK) != 0)
        return last_error();

    error_code outcome;
    if (::connect(descriptor, static_cast<const sockaddr*>(address),
                  static_cast<socklen_t>(size)) != 0)
    {
        outcome = errno == EINPROGRESS || errno == EINTR
                      ? finish_connect(descriptor, limit)
                      : last_error();
    }
    if (::fcntl(descriptor, F_SETFL, flags) != 0 && !outcome)
        outcome = last_error();
    return outcome;
}

} // namespace vss::detail
