// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: BSD-2-Clause

#include "program_file.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <string_view>

namespace board_flasher
{

namespace
{

using bytes = std::vector<std::uint8_t>;

constexpr std::uint8_t image_magic = 0xE9;
constexpr std::uint32_t description_magic = 0xABCD5432;
/// The description of a program follows its header and its first segment's.
constexpr std::size_t description_at = 32;
constexpr std::uint32_t table_at = 0x8000;
constexpr std::uint32_t program_at = 0x10000;
constexpr std::uint32_t beken_program_at = 0x11000;

/// The first instructions of every program for a Beken chip, scrambled as they
/// are in its flash memory, and as a compiler makes them.
constexpr std::string_view beken_program("\x2F\x07\xB5\x94\x35\xFF\x2A\x9B", 8);
constexpr std::string_view beken_unpacked("\x0E\x00\x00\xEA\x14\xF0\x9F\xE5",
                                          8);

/// The numbers are those of `esp_chip_id_t` in ESP-IDF.
struct image_chip
{
    unsigned id;
    const char* name;
    /// Where its second start-up program is.
    std::uint32_t start_up_at;
};
constexpr std::array<image_chip, 13> image_chips{{{0, "ESP32", 0x1000},
                                                  {2, "ESP32-S2", 0x1000},
                                                  {5, "ESP32-C3", 0},
                                                  {9, "ESP32-S3", 0},
                                                  {12, "ESP32-C2", 0},
                                                  {13, "ESP32-C6", 0},
                                                  {16, "ESP32-H2", 0},
                                                  {18, "ESP32-P4", 0x2000},
                                                  {20, "ESP32-C61", 0},
                                                  {23, "ESP32-C5", 0x2000},
                                                  {25, "ESP32-H21", 0},
                                                  {28, "ESP32-H4", 0x2000},
                                                  {32, "ESP32-S31", 0x2000}}};

std::uint32_t number(const bytes& from, std::size_t at)
{
    if (at + 4 > from.size())
        return 0;
    return from[at] | std::uint32_t{from[at + 1]} << 8 |
           std::uint32_t{from[at + 2]} << 16 |
           std::uint32_t{from[at + 3]} << 24;
}

bool starts_with(const bytes& from, std::string_view what, std::size_t at = 0)
{
    return from.size() >= at + what.size() &&
           std::equal(what.begin(), what.end(),
                      from.begin() + static_cast<std::ptrdiff_t>(at),
                      [](char one, std::uint8_t two)
                      { return static_cast<std::uint8_t>(one) == two; });
}

/// A text of fixed size that a zero ends early; nothing but ASCII is kept.
std::string text_at(const bytes& from, std::size_t at, std::size_t most)
{
    std::string out;
    for (std::size_t each = at; each < at + most && each < from.size(); ++each)
    {
        if (from[each] == 0)
            break;
        if (from[each] >= 0x20 && from[each] < 0x7F)
            out.push_back(static_cast<char>(from[each]));
    }
    return out;
}

/// The chip of the image that starts at `at`, or none.
const image_chip* chip_of_image(const bytes& from, std::size_t at)
{
    if (at + 24 > from.size() || from[at] != image_magic)
        return nullptr;
    const unsigned id = from[at + 12] | unsigned{from[at + 13]} << 8;
    const auto* const found =
        std::find_if(image_chips.begin(), image_chips.end(),
                     [id](const image_chip& each) { return each.id == id; });
    // The last byte says whether a sum follows the image.
    return found == image_chips.end() || from[at + 23] > 1 ? nullptr : found;
}

/// An image of the ESP8266 has no chip in it.  Its first segment goes to the
/// memory for instructions or for data, and that number is where the newer
/// chips have other things.
bool is_esp8266(const bytes& from)
{
    if (from.size() < 16 || from[0] != image_magic)
        return false;
    const std::uint32_t to = number(from, 8);
    return (to >= 0x40100000 && to < 0x40110000) ||
           (to >= 0x3FFE8000 && to < 0x40000000);
}

bool has_table(const bytes& from, std::size_t at)
{
    return at + 2 <= from.size() && from[at] == 0xAA && from[at + 1] == 0x50;
}

std::string upper(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char each)
                   { return static_cast<char>(std::toupper(each)); });
    return text;
}

/// Many tools put the address in the name, such as "app.0x011000.bin".
std::optional<std::uint32_t> address_in(const std::string& name)
{
    for (std::size_t at = name.find("0X"); at != std::string::npos;
         at = name.find("0X", at + 2))
    {
        const char* const first = name.data() + at + 2;
        const char* const end = name.data() + name.size();
        std::uint32_t value = 0;
        const auto read = std::from_chars(first, end, value, 16);
        const auto digits = read.ptr - first;
        if (read.ec == std::errc{} && digits >= 4 && digits <= 8 &&
            value % 0x1000 == 0 &&
            (read.ptr == end ||
             std::isalnum(static_cast<unsigned char>(*read.ptr)) == 0))
            return value;
    }
    return std::nullopt;
}

file_facts not_raw(const std::string& what)
{
    file_facts out;
    out.kind = file_kind::not_raw;
    out.text = what + " can't be written as it is. Choose the .bin file of "
                      "the same program.";
    return out;
}

/// A file for a Beken chip, or one that nothing is known of.  The BK7231N and
/// the BK7231T differ only in the name.
file_facts beken_or_unknown(const bytes& start, const std::string& name)
{
    file_facts out;
    for (const char* chip : {"BK7231N", "BK7231T"})
        if (name.find(chip) != std::string::npos)
            out.chip = chip;
    // The names that the tools of Beken give.
    if (name.find("_QIO") != std::string::npos)
        out.address = 0;
    else if (name.find("_UA_") != std::string::npos)
        out.address = beken_program_at;
    const std::string whose =
        out.chip.empty() ? "a BK7231. Check that it is for the right one, N "
                           "or T."
                         : "the " + out.chip + ", by its name.";
    if (starts_with(start, beken_program))
    {
        out.kind = file_kind::program;
        out.made_for = family::beken;
        out.address = beken_program_at;
        out.text = "A program for " + whose;
    }
    else if (starts_with(start, beken_program, beken_program_at))
    {
        out.kind = file_kind::whole_image;
        out.made_for = family::beken;
        out.address = 0;
        out.text = "A start-up program and a program for " + whose;
    }
    else
        out.text = out.chip.empty()
                       ? "Nothing in this file says which chip it is for."
                       : "A file for " + whose;
    return out;
}

} // namespace

file_facts look_at_file(const std::vector<std::uint8_t>& start,
                        std::uint64_t size, const std::string& name)
{
    const std::string called = upper(name);
    if (starts_with(start, "UF2\n"))
        return not_raw("A UF2 file");
    if (starts_with(start, "\x7F"
                           "ELF"))
        return not_raw("An ELF file");
    if (starts_with(start, "\x1F\x8B") || starts_with(start, "PK\x03\x04"))
        return not_raw("A compressed file");
    if (starts_with(start, ":") && called.find(".HEX") != std::string::npos)
        return not_raw("An Intel HEX file");

    if (starts_with(start, beken_unpacked))
        return not_raw("This file for a Beken chip lacks its check sums, so "
                       "it");

    file_facts out;
    if (has_table(start, table_at))
    {
        // The start-up program is at one of three places, by the chip.
        for (const std::uint32_t at : {0x0U, 0x1000U, 0x2000U})
            if (const image_chip* const chip = chip_of_image(start, at);
                chip != nullptr && chip->start_up_at == at)
            {
                out.kind = file_kind::whole_image;
                out.made_for = family::esp;
                out.chip = chip->name;
                out.chip_is_sure = true;
                out.address = 0;
                out.text = "A whole image for the " + out.chip + ".";
                return out;
            }
    }
    if (has_table(start, 0) && size <= 0x1000)
    {
        out.kind = file_kind::partition_table;
        out.made_for = family::esp;
        out.address = table_at;
        out.text = "A partition table for an ESP32.";
    }
    else if (is_esp8266(start))
    {
        out.kind = file_kind::program;
        out.made_for = family::esp;
        out.chip = "ESP8266";
        out.chip_is_sure = true;
        out.address = 0;
        out.text = "A program for the ESP8266.";
    }
    else if (const image_chip* const chip = chip_of_image(start, 0))
    {
        out.made_for = family::esp;
        out.chip = chip->name;
        out.chip_is_sure = true;
        const bool described =
            number(start, description_at) == description_magic;
        if (!described && size <= table_at - chip->start_up_at)
        {
            out.kind = file_kind::start_up_program;
            out.address = chip->start_up_at;
            out.text = "A start-up program for the " + out.chip + ".";
        }
        else
        {
            out.kind = file_kind::program;
            out.address = program_at;
            out.text = "A program for the " + out.chip;
            if (described)
            {
                const std::string title =
                    text_at(start, description_at + 48, 32);
                const std::string version =
                    text_at(start, description_at + 16, 32);
                if (!title.empty())
                    out.text += ": " + title;
                if (!title.empty() && !version.empty())
                    out.text += " " + version;
            }
            out.text += ".";
        }
    }
    else if (starts_with(start, std::string_view("RBL\0", 4)))
    {
        out.kind = file_kind::update_package;
        out.made_for = family::beken;
        out.text = "An update package (RBL), which a Beken chip takes over the "
                   "network. Over the serial port it needs the .bin file of "
                   "the same program.";
    }
    else
        out = beken_or_unknown(start, called);
    if (const auto named = address_in(called))
        out.address = named;
    return out;
}

std::string why_not(const file_facts& file, const board_info& board)
{
    if (file.kind == file_kind::not_raw ||
        file.kind == file_kind::update_package)
        return file.text;
    if (file.chip_is_sure && file.chip != board.chip)
        return "This file is for the " + file.chip +
               ", and the board has the " + board.chip + ".";
    if (file.made_for && *file.made_for != board.kind)
        return std::string("This file is for ") +
               (*file.made_for == family::esp ? "an ESP32" : "a Beken chip") +
               ", and the board has the " + board.chip + ".";
    return {};
}

} // namespace board_flasher
