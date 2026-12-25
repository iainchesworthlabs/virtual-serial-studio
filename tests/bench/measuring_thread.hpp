//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The platform seam of the relay benchmark: the priority of the threads that
// measure. CMake picks the file that implements it (bench/platform/<os>/).
//

#pragma once

namespace vss_bench
{

/// Puts the calling thread above everything of normal priority, so that a busy
/// computer does not hold up the measurement itself. False when the system
/// refuses, as Linux does without the right to.
bool raise_measuring_thread() noexcept;

} // namespace vss_bench
