//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace vss
{

/// How a serial device writes a break into the data a program reads from it,
/// once it has been asked to (#native::mark_breaks).
enum class break_mark_format : std::uint8_t
{
    /// termios with `PARMRK` (Linux and macOS): a break is `FF 00 00` and a
    /// data byte `FF` is `FF FF`.
    termios,
    /// The Windows serial driver's `IOCTL_SERIAL_LSRMST_INSERT`: a report of
    /// the line follows an escape byte (#break_mark_escape).  `00` after it is
    /// the escape byte as data, `01` is a line status and a data byte, `02` a
    /// line status alone and `03` a modem status.  A line status with bit 4
    /// set is a break.
    serial_driver
};

/// The escape byte Studio asks a Windows serial driver to use.  Any byte
/// would do; a rare one means the driver rarely has to escape the data.
inline constexpr std::uint8_t break_mark_escape = 0xEC;

/// Takes the marks out of what a serial port reads, and says where in the data
/// each break was.
class break_mark_decoder
{
public:
    explicit break_mark_decoder(break_mark_format format) noexcept
        : format_(format)
    {
    }

    /// Takes bytes as the device gave them.  A mark may be split between two
    /// calls.
    void feed(std::span<const std::uint8_t> raw);

    /// True when #read has something to give.
    bool ready() const noexcept
    {
        return next_byte_ < bytes_.size() || next_break_ < breaks_.size();
    }

    struct chunk
    {
        std::size_t count = 0;
        bool is_break = false;
    };

    /// The next thing in the stream: either data, copied into `out` and ending
    /// at the next break, or a break, with no bytes.
    chunk read(std::span<std::uint8_t> out) noexcept;

private:
    enum class state : std::uint8_t
    {
        data,
        /// termios: after `FF`.
        marked,
        /// termios: after `FF 00`.
        marked_zero,
        /// Windows: after the escape byte.
        escaped,
        /// Windows: the next byte is a line status that has a data byte after.
        status_before_data,
        /// Windows: the next byte is that data byte.
        data_after_status,
        /// Windows: the next byte is a line status with no data.
        status_alone,
        /// Windows: the next byte is a modem status.
        modem_status
    };

    void take_termios(std::uint8_t byte);
    void take_serial_driver(std::uint8_t byte);
    void add_break() { breaks_.push_back(bytes_.size()); }

    break_mark_format format_;
    state state_ = state::data;
    std::uint8_t line_status_ = 0;
    /// Decoded data not yet read.
    std::vector<std::uint8_t> bytes_;
    /// Where the breaks are, as positions in `bytes_`.
    std::vector<std::size_t> breaks_;
    std::size_t next_byte_ = 0;
    std::size_t next_break_ = 0;
};

} // namespace vss
