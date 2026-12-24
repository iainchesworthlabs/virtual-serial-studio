//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "backend/platform/agent_process_platform.hpp"

namespace vss::gui::detail
{

void platform_hide_console(QProcess& /*process*/)
{
    // A program has no window here unless it makes one.
}

} // namespace vss::gui::detail
