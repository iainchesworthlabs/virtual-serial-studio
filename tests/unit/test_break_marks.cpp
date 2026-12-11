//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

// What a real serial port reads when it marks the breaks it receives, taken
// apart again.

#include "support/test_support.hpp"

#include <vss/ports/break_marks.hpp>

#include <array>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

using namespace vss;

namespace
{

/// Everything the decoder has, in order: each byte as two hex digits, a break
/// as `|`.  Reads `room` bytes at a time.
std::string drain(break_mark_decoder& decoder, std::size_t room = 64)
{
    static constexpr char digits[] = "0123456789abcdef";
    std::string out;
    std::vector<std::uint8_t> buffer(room);
    while (decoder.ready())
    {
        const auto next = decoder.read(buffer);
        if (next.is_break)
            out += '|';
        for (std::size_t i = 0; i < next.count; ++i)
        {
            out += digits[buffer[i] >> 4];
            out += digits[buffer[i] & 0x0F];
        }
    }
    return out;
}

std::string decode(break_mark_format format,
                   std::initializer_list<std::uint8_t> raw)
{
    break_mark_decoder decoder(format);
    decoder.feed(std::vector<std::uint8_t>(raw));
    return drain(decoder);
}

constexpr auto termios_marks = break_mark_format::termios;
constexpr auto driver_marks = break_mark_format::serial_driver;
constexpr std::uint8_t esc = break_mark_escape;

} // namespace

TEST_CASE("break marks: data with no mark is passed on as it is")
{
    REQUIRE_EQ(decode(termios_marks, {0x01, 0x00, 0x7f, esc}),
               std::string("01007fec"));
    REQUIRE_EQ(decode(driver_marks, {0x01, 0x00, 0x7f, 0xff}),
               std::string("01007fff"));
}

TEST_CASE("break marks: termios marks a break between the bytes around it")
{
    REQUIRE_EQ(decode(termios_marks, {0x41, 0xff, 0x00, 0x00, 0x42}),
               std::string("41|42"));
}

TEST_CASE("break marks: termios doubles a data byte FF")
{
    REQUIRE_EQ(decode(termios_marks, {0xff, 0xff, 0x00, 0xff, 0xff}),
               std::string("ff00ff"));
}

TEST_CASE("break marks: termios passes on a byte that had a line error")
{
    REQUIRE_EQ(decode(termios_marks, {0xff, 0x00, 0x55, 0x66}),
               std::string("5566"));
}

TEST_CASE("break marks: a Windows break loses the zero byte that came with it")
{
    // A line status with the break bit and the zero the receiver stored, then
    // a DMX512 start code that really is zero.
    REQUIRE_EQ(decode(driver_marks, {0x41, esc, 0x01, 0x11, 0x00, 0x00, 0x42}),
               std::string("41|0042"));
}

TEST_CASE("break marks: a Windows line status alone can report a break")
{
    REQUIRE_EQ(decode(driver_marks, {0x41, esc, 0x02, 0x10, 0x42}),
               std::string("41|42"));
}

TEST_CASE("break marks: Windows reports that are not breaks leave the data")
{
    // A framing error with its byte, a line status without the break bit and a
    // modem status.
    REQUIRE_EQ(decode(driver_marks, {esc, 0x01, 0x09, 0x41, esc, 0x02, 0x60,
                                     0x42, esc, 0x03, 0xb0, 0x43}),
               std::string("414243"));
}

TEST_CASE("break marks: the Windows escape byte can be data")
{
    REQUIRE_EQ(decode(driver_marks, {esc, 0x00, 0x41, esc, 0x00}),
               std::string("ec41ec"));
}

TEST_CASE("break marks: a mark split between reads is still one mark")
{
    for (const auto format : {termios_marks, driver_marks})
    {
        const std::vector<std::uint8_t> raw =
            format == termios_marks
                ? std::vector<std::uint8_t>{0x41, 0xff, 0x00, 0x00, 0x42}
                : std::vector<std::uint8_t>{0x41, esc, 0x01, 0x10, 0x00, 0x42};
        break_mark_decoder decoder(format);
        std::string seen;
        for (const std::uint8_t byte : raw)
        {
            decoder.feed(std::array<std::uint8_t, 1>{byte});
            seen += drain(decoder);
        }
        REQUIRE_EQ(seen, std::string("41|42"));
    }
}

TEST_CASE("break marks: a small buffer gets the data in pieces, breaks in "
          "place")
{
    break_mark_decoder decoder(termios_marks);
    decoder.feed(std::vector<std::uint8_t>{0xff, 0x00, 0x00, 0x01, 0x02, 0x03,
                                           0xff, 0x00, 0x00, 0xff, 0x00, 0x00});
    REQUIRE_EQ(drain(decoder, 2), std::string("|010203||"));
    REQUIRE(!decoder.ready());
}
