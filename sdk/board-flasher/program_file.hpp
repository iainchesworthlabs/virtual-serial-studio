// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: BSD-2-Clause
//
// Looks at a file before it is written to a board: what it is, which chip it
// is for and where it goes.

#pragma once

#include "board_flasher.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace board_flasher
{

enum class file_kind
{
    /// Nothing in the file says what it is.
    unknown,
    /// A program for the ESP32 family, the ESP8266, or a Beken chip.
    program,
    /// The second part of the start-up program of an ESP32.
    start_up_program,
    /// The start-up program and the program in one file.
    whole_image,
    /// The partition table of an ESP32.
    partition_table,
    /// An RBL package, which a Beken chip unpacks itself after an update over
    /// the network.
    update_package,
    /// Not what flash memory holds: UF2, ELF, Intel HEX or a compressed file.
    not_raw
};

struct file_facts
{
    file_kind kind = file_kind::unknown;
    /// Whose file it is, when the file itself says it.
    std::optional<family> made_for;
    /// "ESP32-S3" or "BK7231N"; empty when nothing says it.
    std::string chip;
    /// The chip stands in the file itself.  Otherwise only the name of the
    /// file says it, which can be wrong.
    bool chip_is_sure = false;
    /// Where such a file usually goes; none when nothing says it.
    std::optional<std::uint32_t> address;
    /// What the file is, as one sentence for the user.
    std::string text;
};

/// How much of the start of a file is needed.
constexpr std::size_t file_start_size = 0x11008;

/// `start` is the file, or at least its first `file_start_size` bytes.
/// `size` is that of the whole file and `name` its name without a folder.
file_facts look_at_file(const std::vector<std::uint8_t>& start,
                        std::uint64_t size, const std::string& name);

/// Why the file must not be written to this board, or empty.  It is empty too
/// when nothing in the file says that it is wrong.
std::string why_not(const file_facts& file, const board_info& board);

} // namespace board_flasher
