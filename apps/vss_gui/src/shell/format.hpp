//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_GUI_SHELL_FORMAT_HPP
#define VSS_GUI_SHELL_FORMAT_HPP

#include "panes/format.hpp"

#include <QLocale>
#include <QString>

#include <cstdint>

namespace vss::gui
{

inline QString format_count(std::uint64_t value)
{
    return QLocale().toString(static_cast<qulonglong>(value));
}

} // namespace vss::gui

#endif // VSS_GUI_SHELL_FORMAT_HPP
