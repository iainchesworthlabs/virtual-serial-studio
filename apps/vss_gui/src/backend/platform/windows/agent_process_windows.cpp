//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "backend/platform/agent_process_platform.hpp"

#include <QProcess>

#include <windows.h>

namespace vss::gui::detail
{

void platform_hide_console(QProcess& process)
{
    // Qt gives a detached program a new console, which would be a window.
    process.setCreateProcessArgumentsModifier(
        [](QProcess::CreateProcessArguments* arguments)
        {
            arguments->flags &= ~static_cast<unsigned long>(CREATE_NEW_CONSOLE);
            arguments->flags |= CREATE_NO_WINDOW;
        });
}

} // namespace vss::gui::detail
