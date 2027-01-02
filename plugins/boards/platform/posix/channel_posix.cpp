//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "../channel.hpp"

#include <signal.h>
#include <unistd.h>

#include <cerrno>
#include <charconv>
#include <cstdlib>
#include <string_view>
#include <system_error>

namespace boards::platform
{

std::optional<std::intptr_t> channel()
{
    const char* const text = std::getenv("VSS_PLUGIN_CHANNEL");
    if (text == nullptr)
        return std::nullopt;
    const std::string_view digits(text);
    int value = 0;
    const auto end =
        std::from_chars(digits.data(), digits.data() + digits.size(), value);
    if (end.ec != std::errc{} || end.ptr != digits.data() + digits.size())
        return std::nullopt;
    // A write to a channel that is gone is an error, not the end of the
    // program.
    static_cast<void>(::signal(SIGPIPE, SIG_IGN));
    return value;
}

std::size_t read(std::intptr_t channel, std::uint8_t* into, std::size_t size)
{
    for (;;)
    {
        const auto got = ::read(static_cast<int>(channel), into, size);
        if (got >= 0)
            return static_cast<std::size_t>(got);
        if (errno != EINTR)
            return 0;
    }
}

bool write(std::intptr_t channel, const std::uint8_t* data, std::size_t size)
{
    for (std::size_t done = 0; done < size;)
    {
        const auto put =
            ::write(static_cast<int>(channel), data + done, size - done);
        if (put >= 0)
            done += static_cast<std::size_t>(put);
        else if (errno != EINTR)
            return false;
    }
    return true;
}

} // namespace boards::platform
