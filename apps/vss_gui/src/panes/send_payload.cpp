//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "panes/send_payload.hpp"

namespace vss::gui
{

QByteArray line_ending_bytes(line_ending ending)
{
    switch (ending)
    {
    case line_ending::none:
        return {};
    case line_ending::crlf:
        return QByteArrayLiteral("\r\n");
    case line_ending::lf:
        return QByteArrayLiteral("\n");
    case line_ending::cr:
        return QByteArrayLiteral("\r");
    }
    return {};
}

std::uint16_t crc16_modbus(QByteArrayView data) noexcept
{
    unsigned crc = 0xFFFFU;
    for (const char value : data)
    {
        crc ^= static_cast<unsigned char>(value);
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc & 1U) != 0 ? (crc >> 1) ^ 0xA001U : crc >> 1;
    }
    return static_cast<std::uint16_t>(crc);
}

QByteArray checksum_bytes(checksum_kind kind, QByteArrayView data)
{
    switch (kind)
    {
    case checksum_kind::none:
        return {};
    case checksum_kind::sum8:
    {
        unsigned sum = 0;
        for (const char value : data)
            sum += static_cast<unsigned char>(value);
        return QByteArray(1, static_cast<char>(sum & 0xFFU));
    }
    case checksum_kind::xor8:
    {
        unsigned combined = 0;
        for (const char value : data)
            combined ^= static_cast<unsigned char>(value);
        return QByteArray(1, static_cast<char>(combined));
    }
    case checksum_kind::crc16_modbus:
    {
        const unsigned crc = crc16_modbus(data);
        QByteArray bytes;
        bytes.append(static_cast<char>(crc & 0xFFU));
        bytes.append(static_cast<char>(crc >> 8));
        return bytes;
    }
    }
    return {};
}

} // namespace vss::gui
