//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include <QByteArray>
#include <QByteArrayView>

#include <cstdint>

namespace vss::gui
{

/// What the Send panel adds after the bytes that were typed. The numbers are
/// kept in the settings.
enum class line_ending
{
    none = 0,
    crlf = 1,
    lf = 2,
    cr = 3
};

enum class checksum_kind
{
    none = 0,
    /// The low 8 bits of the sum of the bytes.
    sum8 = 1,
    /// All bytes combined with exclusive or.
    xor8 = 2,
    /// CRC-16/MODBUS, low byte first, as a Modbus RTU frame has it.
    crc16_modbus = 3
};

QByteArray line_ending_bytes(line_ending ending);

std::uint16_t crc16_modbus(QByteArrayView data) noexcept;

/// The checksum of `data` as it goes on the line. Empty for `none`.
QByteArray checksum_bytes(checksum_kind kind, QByteArrayView data);

} // namespace vss::gui
