//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Studio can open the handle for overlapped I/O or not.  Every transfer is made
// with an OVERLAPPED structure and waited for, which suits both, and lets one
// thread write while another reads.
//

#include "../channel.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <string_view>
#include <system_error>

namespace boards::platform
{

namespace
{

constexpr std::size_t largest_transfer = 65536;

class event_handle
{
public:
    event_handle() : value_(::CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
    ~event_handle()
    {
        if (value_ != nullptr)
            static_cast<void>(::CloseHandle(value_));
    }
    event_handle(const event_handle&) = delete;
    event_handle& operator=(const event_handle&) = delete;
    HANDLE get() const noexcept { return value_; }

private:
    HANDLE value_;
};

HANDLE as_handle(std::intptr_t value)
{
    // The number is a HANDLE the operating system gave out.
    // NOLINTNEXTLINE(performance-no-int-to-ptr)
    return reinterpret_cast<HANDLE>(value);
}

} // namespace

std::optional<std::intptr_t> channel()
{
    std::array<char, 64> text{};
    const DWORD size = ::GetEnvironmentVariableA(
        "VSS_PLUGIN_CHANNEL", text.data(), static_cast<DWORD>(text.size()));
    if (size == 0 || size >= text.size())
        return std::nullopt;
    const std::string_view digits(text.data(), size);
    std::intptr_t value = 0;
    const auto end =
        std::from_chars(digits.data(), digits.data() + digits.size(), value);
    if (end.ec != std::errc{} || end.ptr != digits.data() + digits.size())
        return std::nullopt;
    return value;
}

std::size_t read(std::intptr_t channel, std::uint8_t* into, std::size_t size)
{
    const event_handle event;
    OVERLAPPED overlapped{};
    overlapped.hEvent = event.get();
    const auto wanted = static_cast<DWORD>(std::min(size, largest_transfer));
    DWORD done = 0;
    if (!::ReadFile(as_handle(channel), into, wanted, nullptr, &overlapped) &&
        ::GetLastError() != ERROR_IO_PENDING)
        return 0;
    if (!::GetOverlappedResult(as_handle(channel), &overlapped, &done, TRUE))
        return 0;
    return done;
}

bool write(std::intptr_t channel, const std::uint8_t* data, std::size_t size)
{
    const event_handle event;
    for (std::size_t sent = 0; sent < size;)
    {
        OVERLAPPED overlapped{};
        overlapped.hEvent = event.get();
        const auto wanted =
            static_cast<DWORD>(std::min(size - sent, largest_transfer));
        DWORD done = 0;
        if (!::WriteFile(as_handle(channel), data + sent, wanted, nullptr,
                         &overlapped) &&
            ::GetLastError() != ERROR_IO_PENDING)
            return false;
        if (!::GetOverlappedResult(as_handle(channel), &overlapped, &done,
                                   TRUE))
            return false;
        sent += done;
    }
    return true;
}

} // namespace boards::platform
