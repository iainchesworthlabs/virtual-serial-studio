//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The channel to Studio, which the plugin is started with.  CMake builds the
// implementation for the system.
//

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

namespace boards::platform
{

/// The number in `VSS_PLUGIN_CHANNEL`: a file descriptor, or on Windows the
/// value of a handle.
std::optional<std::intptr_t> channel();

/// Waits for bytes and reads at most `size`.  Zero: the channel is gone.
std::size_t read(std::intptr_t channel, std::uint8_t* into, std::size_t size);

/// Writes everything.  It can run while another thread reads.
bool write(std::intptr_t channel, const std::uint8_t* data, std::size_t size);

} // namespace boards::platform
