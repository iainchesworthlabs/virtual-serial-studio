//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include <vss/core/bytes.hpp>
#include <vss/core/serial_settings.hpp>

#include <cstdint>

namespace vss
{

/// The bit after the eight data bits of every byte of one chunk, where it is
/// known.  A 9-bit bus uses it to tell an address from data, and a UART sends
/// it as mark or space parity (docs/nine-bit-serial.md).  A program changes
/// the parity between two writes, so all bytes of a chunk have the same one.
enum class ninth_bit : std::uint8_t
{
    /// The sender has no such bit, or nobody can tell.
    unknown,
    clear,
    set
};

/// The ninth bit that `parity` puts on the wire.  Odd and even parity have a
/// bit that depends on the byte and says nothing of its own.
constexpr ninth_bit ninth_bit_of(parity_mode parity) noexcept
{
    switch (parity)
    {
    case parity_mode::mark:
        return ninth_bit::set;
    case parity_mode::space:
        return ninth_bit::clear;
    default:
        return ninth_bit::unknown;
    }
}

/// What a collision makes of the bit, as it does of the bytes.
constexpr ninth_bit inverted(ninth_bit value) noexcept
{
    switch (value)
    {
    case ninth_bit::clear:
        return ninth_bit::set;
    case ninth_bit::set:
        return ninth_bit::clear;
    default:
        return ninth_bit::unknown;
    }
}

/// True when both are known and differ: a receiver that expects one and gets
/// the other sees a parity error.
constexpr bool differs(ninth_bit left, ninth_bit right) noexcept
{
    return left != ninth_bit::unknown && right != ninth_bit::unknown &&
           left != right;
}

/// The bytes of a chunk and their ninth bit.
struct data_view
{
    bytes_view bytes;
    ninth_bit ninth = ninth_bit::unknown;
};

/// As #data_view, and owns the bytes.
struct owned_data
{
    byte_buffer bytes;
    ninth_bit ninth = ninth_bit::unknown;
};

} // namespace vss
