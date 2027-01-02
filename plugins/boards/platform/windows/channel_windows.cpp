//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Studio opens the handle for synchronous I/O.  Windows then does one thing at
// a time with it, so a read that waits for data would hold up each write of
// the other threads.  A read is therefore only made when there is something to
// read.  Every transfer has an OVERLAPPED structure, so a handle opened for
// overlapped I/O works too.
//

#include "../channel.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <string_view>
#include <system_error>

namespace boards::platform
{

namespace
{

constexpr std::size_t largest_transfer = 65536;
/// CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, which the headers only have for
/// Windows 10 and later.  Where the system has no such timer, making it fails.
constexpr DWORD high_resolution = 0x2;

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

/// Waits for about a millisecond.  Sleep would take up to 16.
class short_wait
{
public:
    short_wait()
        : timer_(::CreateWaitableTimerExW(nullptr, nullptr, high_resolution,
                                          TIMER_ALL_ACCESS))
    {
    }
    ~short_wait()
    {
        if (timer_ != nullptr)
            static_cast<void>(::CloseHandle(timer_));
    }
    short_wait(const short_wait&) = delete;
    short_wait& operator=(const short_wait&) = delete;

    void wait() const
    {
        // In units of 100 ns; below zero is from now on.
        LARGE_INTEGER due{};
        due.QuadPart = -10000;
        if (timer_ == nullptr ||
            !::SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE) ||
            ::WaitForSingleObject(timer_, INFINITE) != WAIT_OBJECT_0)
            ::Sleep(1);
    }

private:
    HANDLE timer_;
};

HANDLE as_handle(std::intptr_t value)
{
    // The number is a HANDLE the operating system gave out.
    // NOLINTNEXTLINE(performance-no-int-to-ptr)
    return reinterpret_cast<HANDLE>(value);
}

/// Waits until there is something to read.  False when Studio is gone.
bool wait_for_data(HANDLE channel)
{
    using clock = std::chrono::steady_clock;
    const short_wait pause;
    const auto began = clock::now();
    for (;;)
    {
        DWORD there = 0;
        if (!::PeekNamedPipe(channel, nullptr, 0, nullptr, &there, nullptr))
            return false;
        if (there != 0)
            return true;
        // While a board is busy the next message comes soon.  After a quiet
        // second nobody notices a few milliseconds.
        if (clock::now() - began < std::chrono::seconds(1))
            pause.wait();
        else
            ::Sleep(10);
    }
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
    if (!wait_for_data(as_handle(channel)))
        return 0;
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
