// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: BSD-2-Clause

#include "program_file.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <map>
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
    // The last byte says whether a sum follows the image.
    if (from[at + 23] > 1)
        return nullptr;
    const unsigned id = from[at + 12] | unsigned{from[at + 13]} << 8;
    for (const image_chip& each : image_chips)
        if (each.id == id)
            return &each;
    return nullptr;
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

// -- UF2 -------------------------------------------------------------------

// The format: https://github.com/microsoft/uf2.  The tags and the way a part
// is named are those of LibreTiny (`uf2tool` in
// https://github.com/libretiny-eu/ltchiptool).
constexpr std::size_t uf2_block = 512;
constexpr std::size_t uf2_data_at = 32;
constexpr std::size_t uf2_data_end = uf2_block - 4;
constexpr std::uint32_t uf2_magic_second = 0x9E5D5157;
constexpr std::uint32_t uf2_magic_last = 0x0AB16F30;
constexpr std::uint32_t uf2_has_family = 0x2000;
constexpr std::uint32_t uf2_has_tags = 0x8000;
constexpr std::uint32_t uf2_tag_version = 0x9FC7BC;
constexpr std::uint32_t uf2_tag_firmware = 0x00DE43;
constexpr std::uint32_t uf2_tag_partitions = 0x8288ED;
constexpr std::uint32_t uf2_tag_part = 0xC0EE0C;
constexpr std::uint32_t partition_magic = 0x45503130;
constexpr std::size_t partition_size = 48;
constexpr std::uint32_t sector = 4096;

/// A piece of the file.
struct slice
{
    std::size_t at = 0;
    std::size_t size = 0;
};

bool is_uf2_block(const bytes& from, std::size_t at)
{
    return at + uf2_block <= from.size() && starts_with(from, "UF2\n", at) &&
           number(from, at + 4) == uf2_magic_second &&
           number(from, at + uf2_data_end) == uf2_magic_last &&
           number(from, at + 16) <= uf2_data_end - uf2_data_at;
}

/// The chip that a block is for, or null.
const char* uf2_chip(const bytes& from, std::size_t at)
{
    if ((number(from, at + 8) & uf2_has_family) == 0)
        return nullptr;
    switch (number(from, at + 28))
    {
    case 0x7B3EF230:
        return "BK7231N";
    case 0x675A40B0:
        return "BK7231T";
    default:
        return nullptr;
    }
}

/// The tag `wanted` of the block at `at`; it has no size when there is none.
slice uf2_tag(const bytes& from, std::size_t at, std::uint32_t wanted)
{
    if ((number(from, at + 8) & uf2_has_tags) == 0)
        return {};
    const std::size_t end = at + uf2_data_end;
    std::size_t tag = at + uf2_data_at + number(from, at + 16);
    while (tag + 4 <= end)
    {
        const std::size_t size = from[tag];
        if (size < 4 || tag + size > end)
            break;
        if (number(from, tag) >> 8 == wanted)
            return {tag + 4, size - 4};
        tag += (size + 3) / 4 * 4;
    }
    return {};
}

/// Where a partition is, by the table in the first block.
std::optional<slice> uf2_partition(const bytes& from, const slice& table,
                                   const std::string& name)
{
    for (std::size_t each = table.at;
         each + partition_size <= table.at + table.size; each += partition_size)
        if (number(from, each) == partition_magic &&
            text_at(from, each + 4, 16) == name)
            return slice{number(from, each + 36), number(from, each + 40)};
    return std::nullopt;
}

file_facts not_raw(const std::string& what)
{
    file_facts out;
    out.kind = file_kind::not_raw;
    out.text = what + " cannot be written to a board. Select the .bin file of "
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
        out.chip.empty() ? "a BK7231. Make sure that it is for the correct "
                           "type, N or T."
                         : "the " + out.chip +
                               ". This comes from the "
                               "name of the file.";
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
                       ? "This file does not show its type of chip. Make "
                         "sure that it is for your board."
                       : "A file for " + whose;
    return out;
}

} // namespace

file_facts look_at_file(const std::vector<std::uint8_t>& start,
                        std::uint64_t size, const std::string& name)
{
    const std::string called = upper(name);
    // A UF2 file names its chip and contains its addresses.
    if (starts_with(start, "UF2\n"))
    {
        const char* const chip =
            is_uf2_block(start, 0) ? uf2_chip(start, 0) : nullptr;
        if (chip == nullptr)
            return not_raw("This UF2 file is not for a BK7231. It");
        file_facts out;
        out.kind = file_kind::uf2;
        out.made_for = family::beken;
        out.chip = chip;
        out.chip_is_sure = true;
        out.text = "A program for the " + out.chip;
        const slice title = uf2_tag(start, 0, uf2_tag_firmware);
        const slice version = uf2_tag(start, 0, uf2_tag_version);
        if (title.size != 0)
        {
            out.text += ": " + text_at(start, title.at, title.size);
            if (version.size != 0)
                out.text += " " + text_at(start, version.at, version.size);
        }
        out.text += ". The file contains its own addresses.";
        return out;
    }
    // Files that are not the bytes of the flash memory.
    if (starts_with(start, "\x7F"
                           "ELF"))
        return not_raw("An ELF file");
    if (starts_with(start, "\x1F\x8B") || starts_with(start, "PK\x03\x04"))
        return not_raw("A compressed file");
    if (starts_with(start, ":") && called.find(".HEX") != std::string::npos)
        return not_raw("An Intel HEX file");

    if (starts_with(start, beken_unpacked))
        return not_raw("This file is for a Beken chip, but it does not "
                       "contain the checksums. It");

    // Files of Espressif's chips, and then those of Beken.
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
                out.text = "A full image for the " + out.chip + ".";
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
        // Only a program has a description. A small file without one is a
        // start-up program.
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
        out.text = "An update package (RBL). A Beken chip gets it through the "
                   "network. For the serial port, select the .bin file of the "
                   "same program.";
    }
    else
        out = beken_or_unknown(start, called);
    // An address in the name of the file wins.
    if (const auto named = address_in(called))
        out.address = named;
    return out;
}

uf2_parts unpack_uf2(const std::vector<std::uint8_t>& file)
{
    const auto wrong = [](const char* why)
    {
        uf2_parts out;
        out.wrong = why;
        return out;
    };
    const std::size_t blocks = file.size() / uf2_block;
    if (blocks == 0 || file.size() % uf2_block != 0)
        return wrong("The UF2 file does not contain all its data.");
    const slice table = uf2_tag(file, 0, uf2_tag_partitions);
    if (table.size == 0)
        return wrong(
            "The UF2 file does not contain its addresses. Make the "
            "file again with a newer version of LibreTiny or ESPHome.");

    // By sector, so that parts that share one are written together.
    std::map<std::uint32_t, bytes> sectors;
    std::optional<slice> into;
    for (std::size_t block = 0; block < blocks; ++block)
    {
        const std::size_t at = block * uf2_block;
        if (!is_uf2_block(file, at) || number(file, at + 20) != block ||
            number(file, at + 24) != blocks)
            return wrong("The UF2 file is damaged.");
        if (number(file, at + 28) != number(file, 28))
            return wrong(
                "The UF2 file contains programs for more than one type of "
                "chip.");
        const slice part = uf2_tag(file, at, uf2_tag_part);
        if (part.size >= 3)
        {
            // Six numbers of four bits, one for each way to install.  The
            // fourth is for a tool on the serial port: which of the names
            // after them is the partition, from 1, or 0 for none.
            unsigned wanted = file[part.at + 1] & 0x0FU;
            into.reset();
            std::size_t name_at = part.at + 3;
            const std::size_t end = part.at + part.size;
            if (wanted != 0)
            {
                for (; wanted > 1 && name_at < end; ++name_at)
                    if (file[name_at] == 0)
                        --wanted;
                const std::string name =
                    name_at < end ? text_at(file, name_at, end - name_at)
                                  : std::string();
                into = uf2_partition(file, table, name);
                if (!into || into->at % sector != 0 || into->size % sector != 0)
                    return wrong("The UF2 file does not contain the address of "
                                 "one of its parts.");
            }
        }
        const std::uint32_t size = number(file, at + 16);
        if (!into || size == 0)
            continue;
        const std::uint64_t from = number(file, at + 12);
        if (from + size > into->size)
            return wrong(
                "A part of the UF2 file is larger than its partition.");
        for (std::uint32_t each = 0; each < size; ++each)
        {
            const auto to = static_cast<std::uint32_t>(into->at + from + each);
            bytes& whole = sectors[to / sector * sector];
            if (whole.empty())
                whole.assign(sector, 0xFF);
            whole[to % sector] = file[at + uf2_data_at + each];
        }
    }
    uf2_parts out;
    for (const auto& [address, data] : sectors)
    {
        if (out.parts.empty() ||
            out.parts.back().address + out.parts.back().data.size() != address)
            out.parts.push_back({address, {}});
        bytes& all = out.parts.back().data;
        all.insert(all.end(), data.begin(), data.end());
    }
    if (out.parts.empty())
        return wrong("The UF2 file contains no data for the serial port.");
    return out;
}

std::string why_not(const file_facts& file, const board_info& board)
{
    if (file.kind == file_kind::not_raw ||
        file.kind == file_kind::update_package)
        return file.text;
    if (file.chip_is_sure && file.chip != board.chip)
        return "This file is for the " + file.chip +
               ", but the board has the " + board.chip + ".";
    if (file.made_for && *file.made_for != board.kind)
        return std::string("This file is for ") +
               (*file.made_for == family::esp ? "an ESP32" : "a Beken chip") +
               ", but the board has the " + board.chip + ".";
    return {};
}

} // namespace board_flasher
