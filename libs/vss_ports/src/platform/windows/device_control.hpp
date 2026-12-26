//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A control request to a device, waited for in the calling thread, that another
// thread can end.
//

#pragma once

#include <windows.h>

#include <array>

namespace vss::detail
{

/// A control request on an overlapped handle, waited for here. The low bit of
/// the event handle keeps the completion off the I/O completion port that asio
/// reads, which would not know what to do with it. With `stop`, a request that
/// is still waiting when that event is set is cancelled, also when the event was
/// set before the request was made.
inline bool control(HANDLE handle, DWORD code, void* input, DWORD input_size,
                    void* output, DWORD output_size, DWORD* returned = nullptr,
                    HANDLE stop = nullptr)
{
    const auto event = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (event == nullptr)
        return false;

    OVERLAPPED overlapped{};
    // Setting the low bit of OVERLAPPED::hEvent keeps the completion off the
    // I/O completion port, as the Win32 documentation describes.
    // NOLINTNEXTLINE(performance-no-int-to-ptr)
    overlapped.hEvent = reinterpret_cast<HANDLE>(
        reinterpret_cast<ULONG_PTR>(event) | 1);

    DWORD count = 0;
    BOOL ok = ::DeviceIoControl(handle, code, input, input_size, output,
                                output_size, nullptr, &overlapped);
    if (!ok && ::GetLastError() != ERROR_IO_PENDING)
    {
        ::CloseHandle(event);
        return false;
    }
    if (stop != nullptr)
    {
        const std::array<HANDLE, 2> either{event, stop};
        if (::WaitForMultipleObjects(static_cast<DWORD>(either.size()),
                                     either.data(), FALSE,
                                     INFINITE) != WAIT_OBJECT_0)
            ::CancelIoEx(handle, &overlapped);
    }
    ok = ::GetOverlappedResult(handle, &overlapped, &count, TRUE);
    ::CloseHandle(event);

    if (returned != nullptr)
        *returned = count;
    return ok != FALSE;
}

} // namespace vss::detail
