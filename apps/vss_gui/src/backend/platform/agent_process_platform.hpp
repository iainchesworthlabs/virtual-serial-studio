//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

class QProcess;

namespace vss::gui::detail
{

/// Implemented once for each operating system in `platform/<os>/`.
/// Makes a program that prints start without a console window of its own.
void platform_hide_console(QProcess& process);

} // namespace vss::gui::detail
