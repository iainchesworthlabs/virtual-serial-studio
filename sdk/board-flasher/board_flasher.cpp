// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: BSD-2-Clause

#include "chips.hpp"

#include <algorithm>
#include <cstdio>

namespace board_flasher
{

std::string mac_text(const std::array<std::uint8_t, 6>& mac)
{
    std::string out;
    for (const std::uint8_t part : mac)
    {
        char text[4];
        std::snprintf(text, sizeof text, "%02x", static_cast<unsigned>(part));
        if (!out.empty())
            out += ':';
        out += text;
    }
    return out;
}

std::unique_ptr<board> board::connect(port& through,
                                      const connect_options& options)
{
    return options.kind == family::beken ? connect_beken(through, options)
                                         : connect_esp(through, options);
}

std::vector<std::uint8_t> board::read(std::uint32_t at, std::uint32_t size,
                                      const progress& tell)
{
    const std::uint64_t end = std::uint64_t{at} + size;
    if (size == 0 || end > info_.flash_size)
        throw flash_error(problem::bad_range,
                          "The address range is not in the flash memory.");
    // Whole sectors are read, and what was not asked for is cut off.
    const std::uint32_t sector = info_.sector_size;
    const std::uint32_t from = at / sector * sector;
    const auto to = static_cast<std::uint32_t>(std::min<std::uint64_t>(
        (end + sector - 1) / sector * sector, info_.flash_size));
    std::vector<std::uint8_t> out(to - from);
    do_read(from, out.data(), to - from,
            [&](std::uint32_t done, std::uint32_t)
            {
                if (tell)
                    tell(std::min(done, size), size);
            });
    out.erase(out.begin(),
              out.begin() + static_cast<std::ptrdiff_t>(at - from));
    out.resize(size);
    return out;
}

void board::may_write(std::uint32_t at, std::uint64_t size) const
{
    if (info_.secured)
        throw flash_error(problem::secured,
                          "The chip uses flash encryption or secure boot.");
    if (size == 0 || at % info_.sector_size != 0 ||
        at + size > info_.flash_size)
        throw flash_error(problem::bad_range,
                          "The address range is not in the flash memory, or it "
                          "does not start at the start of a sector.");
    if (at < info_.write_from)
        throw flash_error(problem::bad_range,
                          "The start-up program of the chip is in this address "
                          "range.");
}

void board::erase(std::uint32_t at, std::uint32_t size, const progress& tell)
{
    may_write(at, size);
    if (size % info_.sector_size != 0)
        throw flash_error(problem::bad_range,
                          "The address range does not end at the end of a "
                          "sector.");
    do_erase(at, size, tell);
}

void board::erase_all(const progress& tell)
{
    erase(info_.write_from, info_.flash_size - info_.write_from, tell);
}

void board::write(std::uint32_t at, const std::vector<std::uint8_t>& data,
                  const progress& tell)
{
    may_write(at, data.size());
    // To the end of the last sector, which is erased with the rest.
    std::vector<std::uint8_t> whole = data;
    const std::size_t sector = info_.sector_size;
    whole.resize((whole.size() + sector - 1) / sector * sector, 0xFF);
    const auto size = static_cast<std::uint32_t>(data.size());
    do_write(at, whole,
             [&](std::uint32_t done, std::uint32_t)
             {
                 if (tell)
                     tell(std::min(done, size), size);
             });
}

} // namespace board_flasher
