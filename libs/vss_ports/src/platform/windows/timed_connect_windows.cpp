//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "../timed_connect_platform.hpp"

#include <winsock2.h>

namespace vss::detail
{
namespace
{

error_code last_error()
{
    return error_code(::WSAGetLastError(), boost::system::system_category());
}

/// Waits for the connection that is under way on `handle`.
error_code finish_connect(SOCKET handle, std::chrono::milliseconds limit)
{
    // select() and not WSAPoll(), which does not report a refused connection
    // on Windows before version 2004.
    fd_set done{};
    done.fd_count = 1;
    done.fd_array[0] = handle;
    fd_set failed = done;
    const auto seconds =
        std::chrono::duration_cast<std::chrono::seconds>(limit);
    timeval wait{};
    wait.tv_sec = static_cast<long>(seconds.count());
    wait.tv_usec =
        static_cast<long>(std::chrono::microseconds(limit - seconds).count());
    const int ready = ::select(0, nullptr, &done, &failed, &wait);
    if (ready == SOCKET_ERROR)
        return last_error();
    if (ready == 0)
        return error_code(WSAETIMEDOUT, boost::system::system_category());
    int failure = 0;
    int size = sizeof(failure);
    if (::getsockopt(handle, SOL_SOCKET, SO_ERROR,
                     reinterpret_cast<char*>(&failure), &size) != 0)
        return last_error();
    return error_code(failure, boost::system::system_category());
}

} // namespace

error_code platform_timed_connect(std::uintptr_t native_handle,
                                  const void* address, std::size_t size,
                                  std::chrono::milliseconds limit)
{
    const auto handle = static_cast<SOCKET>(native_handle);
    u_long nonblocking = 1;
    if (::ioctlsocket(handle, static_cast<long>(FIONBIO), &nonblocking) != 0)
        return last_error();

    error_code outcome;
    if (::connect(handle, static_cast<const sockaddr*>(address),
                  static_cast<int>(size)) != 0)
    {
        outcome = last_error();
        if (outcome.value() == WSAEWOULDBLOCK)
            outcome = finish_connect(handle, limit);
    }
    nonblocking = 0;
    if (::ioctlsocket(handle, static_cast<long>(FIONBIO), &nonblocking) != 0 &&
        !outcome)
        outcome = last_error();
    return outcome;
}

} // namespace vss::detail
