//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "device_log.hpp"

#include <algorithm>
#include <array>

namespace boards
{

namespace
{

char shown(std::uint8_t each)
{
    return each >= 0x20 && each < 0x7F ? static_cast<char>(each) : '.';
}

} // namespace

void device_log::add(const std::uint8_t* data, std::size_t size)
{
    bytes_.insert(bytes_.end(), data, data + size);
    trim();
}

void device_log::trim()
{
    // A little over is allowed, so that not every byte moves the rest.
    if (bytes_.size() > kept + kept / 4)
        bytes_.erase(bytes_.begin(),
                     bytes_.end() - static_cast<std::ptrdiff_t>(kept));
}

void device_log::mark(std::string_view text)
{
    std::string line;
    if (!bytes_.empty() && bytes_.back() != '\n')
        line = "\r\n";
    line += "--- ";
    line += text;
    line += " ---\r\n";
    bytes_.insert(bytes_.end(), line.begin(), line.end());
    trim();
}

std::string device_log::text(std::size_t size) const
{
    // Twice as much: colour codes and returns go.
    std::size_t at = bytes_.size() - std::min(bytes_.size(), 2 * size);
    bool cut = at > 0;
    std::string out;
    while (at < bytes_.size())
    {
        const std::uint8_t each = bytes_[at++];
        if (each == 0x1B && at < bytes_.size() && bytes_[at] == '[')
        {
            // ESC [ numbers, then one letter.
            ++at;
            while (at < bytes_.size() && bytes_[at] >= 0x20 &&
                   bytes_[at] < 0x40)
                ++at;
            if (at < bytes_.size())
                ++at;
        }
        else if (each == '\n' || each == '\t')
            out.push_back(static_cast<char>(each));
        else if (each != '\r')
            out.push_back(shown(each));
    }
    if (out.size() > size)
    {
        out.erase(0, out.size() - size);
        cut = true;
    }
    if (cut)
    {
        const std::size_t line = out.find('\n');
        if (line != std::string::npos && line + 1 < out.size())
            out.erase(0, line + 1);
    }
    return out;
}

std::string device_log::hex(std::size_t size) const
{
    constexpr std::size_t row = 16;
    constexpr std::size_t row_text = row * 3 + 1 + row + 1;
    constexpr std::array digits{'0', '1', '2', '3', '4', '5', '6', '7',
                                '8', '9', 'A', 'B', 'C', 'D', 'E', 'F'};
    const std::size_t rows =
        std::min(size / row_text, (bytes_.size() + row - 1) / row);
    // Rows start at the same bytes whatever is added after them.
    const std::size_t first = (bytes_.size() + row - 1) / row - rows;
    std::string out;
    for (std::size_t at = first * row; at < bytes_.size(); at += row)
    {
        std::string text;
        for (std::size_t index = at; index < at + row; ++index)
        {
            if (index >= bytes_.size())
            {
                out += "   ";
                continue;
            }
            const std::uint8_t each = bytes_[index];
            out.push_back(digits.at(each >> 4U));
            out.push_back(digits.at(each & 15U));
            out.push_back(' ');
            text.push_back(shown(each));
        }
        out.push_back(' ');
        out += text;
        out.push_back('\n');
    }
    return out;
}

} // namespace boards
