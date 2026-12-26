//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include <vss/core/error.hpp>

#include <cerrno>
#include <cstdint>
#include <initializer_list>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>

namespace vss::detail
{

struct socket_choice
{
    int level;
    int name;
    int value;
};

/// Shared by the Linux and macOS files. Sets every option, and returns the
/// first error.
inline error_code
posix_set_socket_options(std::uintptr_t native_handle,
                         std::initializer_list<socket_choice> choices)
{
    error_code first;
    for (const socket_choice& choice : choices)
    {
        if (::setsockopt(static_cast<int>(native_handle), choice.level,
                         choice.name, &choice.value,
                         sizeof(choice.value)) != 0 &&
            !first)
            first = error_code(errno, boost::system::system_category());
    }
    return first;
}

} // namespace vss::detail
