//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "platform/timer_period_platform.hpp"

#include <windows.h>

#include <timeapi.h>

namespace vss::platform
{

namespace
{

/// The finest period the multimedia timer interface takes.
constexpr UINT period_ms = 1;

/// The power throttling request of `SetProcessInformation`, written here as
/// the Windows headers define it for Windows 8 and later: the build targets
/// Windows 7 (`_WIN32_WINNT=0x0601`), whose headers do not declare it.
struct power_throttling_state
{
    ULONG version;
    ULONG control_mask;
    ULONG state_mask;
};
constexpr int process_power_throttling = 4;    // ProcessPowerThrottling
constexpr ULONG power_throttling_version = 1;  // ..._CURRENT_VERSION
constexpr ULONG ignore_timer_resolution = 0x4; // ..._IGNORE_TIMER_RESOLUTION

using set_process_information_function = BOOL(WINAPI*)(HANDLE, int, LPVOID,
                                                       DWORD);

/// Since Windows 11 the system can stop honouring the timer period of a
/// process whose window is minimised or hidden, or that has no visible
/// window, as a console test run in a VM guest often has. The timers of a
/// port then fall back to the 15.6 ms tick while Studio sits in the tray.
/// This asks the system to keep honouring the period. A Windows that does not
/// know the request refuses it and stays as it was.
void keep_timer_period_when_hidden() noexcept
{
    const HMODULE kernel = ::GetModuleHandleW(L"kernel32.dll");
    if (kernel == nullptr)
        return;
    const auto set_process_information =
        reinterpret_cast<set_process_information_function>(
            ::GetProcAddress(kernel, "SetProcessInformation"));
    if (set_process_information == nullptr)
        return;
    power_throttling_state state{};
    state.version = power_throttling_version;
    state.control_mask = ignore_timer_resolution;
    state.state_mask = 0; // the flag cleared: always honour the period
    static_cast<void>(set_process_information(::GetCurrentProcess(),
                                              process_power_throttling, &state,
                                              sizeof(state)));
}

} // namespace

bool begin_timer_period() noexcept
{
    keep_timer_period_when_hidden();
    return ::timeBeginPeriod(period_ms) == TIMERR_NOERROR;
}

void end_timer_period() noexcept
{
    // A request is given back with the period it asked for.
    ::timeEndPeriod(period_ms);
}

} // namespace vss::platform
