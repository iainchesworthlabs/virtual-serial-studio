//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/ports/break_marks.hpp>

#include <algorithm>

namespace vss
{
namespace
{

/// The bit of a 16550 line status that says a break was received.
constexpr std::uint8_t line_status_break = 0x10;

} // namespace

void break_mark_decoder::feed(std::span<const std::uint8_t> raw)
{
    for (const std::uint8_t byte : raw)
    {
        if (format_ == break_mark_format::termios)
            take_termios(byte);
        else
            take_serial_driver(byte);
    }
}

void break_mark_decoder::take_termios(std::uint8_t byte)
{
    switch (state_)
    {
    case state::marked:
        if (byte == 0x00)
        {
            state_ = state::marked_zero;
            return;
        }
        // `FF FF` is one `FF` of data.  Anything else is not a mark, so both
        // bytes are data.
        if (byte != 0xFF)
            bytes_.push_back(0xFF);
        bytes_.push_back(byte);
        state_ = state::data;
        return;

    case state::marked_zero:
        // `FF 00 00` is a break.  `FF 00 xx` is the byte `xx` received with a
        // parity or framing error, which is passed on as it arrived.
        if (byte == 0x00)
            add_break();
        else
            bytes_.push_back(byte);
        state_ = state::data;
        return;

    default:
        if (byte == 0xFF)
            state_ = state::marked;
        else
            bytes_.push_back(byte);
        return;
    }
}

void break_mark_decoder::take_serial_driver(std::uint8_t byte)
{
    switch (state_)
    {
    case state::escaped:
        switch (byte)
        {
        case 0x00:
            bytes_.push_back(break_mark_escape);
            state_ = state::data;
            return;
        case 0x01:
            state_ = state::status_before_data;
            return;
        case 0x02:
            state_ = state::status_alone;
            return;
        case 0x03:
            state_ = state::modem_status;
            return;
        default:
            // Not a report the interface has, so both bytes are data.
            bytes_.push_back(break_mark_escape);
            bytes_.push_back(byte);
            state_ = state::data;
            return;
        }

    case state::status_before_data:
        line_status_ = byte;
        state_ = state::data_after_status;
        return;

    case state::data_after_status:
        // A break arrives with a zero byte that nobody sent.
        if ((line_status_ & line_status_break) != 0)
        {
            add_break();
            if (byte != 0x00)
                bytes_.push_back(byte);
        }
        else
        {
            bytes_.push_back(byte);
        }
        state_ = state::data;
        return;

    case state::status_alone:
        if ((byte & line_status_break) != 0)
            add_break();
        state_ = state::data;
        return;

    case state::modem_status:
        state_ = state::data;
        return;

    default:
        if (byte == break_mark_escape)
            state_ = state::escaped;
        else
            bytes_.push_back(byte);
        return;
    }
}

break_mark_decoder::chunk
break_mark_decoder::read(std::span<std::uint8_t> out) noexcept
{
    chunk result;
    const bool break_left = next_break_ < breaks_.size();
    if (break_left && breaks_[next_break_] == next_byte_)
    {
        ++next_break_;
        result.is_break = true;
    }
    else
    {
        const std::size_t end =
            break_left ? breaks_[next_break_] : bytes_.size();
        result.count = std::min(out.size(), end - next_byte_);
        std::copy_n(bytes_.begin() + static_cast<std::ptrdiff_t>(next_byte_),
                    result.count, out.begin());
        next_byte_ += result.count;
    }

    if (!ready())
    {
        // Everything has been read: start again at the front of the storage.
        bytes_.clear();
        breaks_.clear();
        next_byte_ = 0;
        next_break_ = 0;
    }
    return result;
}

} // namespace vss
