//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What a board printed, for the panel and for a file.
//

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace boards
{

/// Keeps the last `kept` bytes.  Not for use from two threads at once.
class device_log
{
public:
    static constexpr std::size_t kept = std::size_t{1} << 20;

    void add(const std::uint8_t* data, std::size_t size);
    /// A line of the plugin's own, such as "Wrote app.bin", between what the
    /// board said before it and after it.
    void mark(std::string_view text);
    void clear() noexcept { bytes_.clear(); }
    bool empty() const noexcept { return bytes_.empty(); }
    const std::vector<std::uint8_t>& bytes() const noexcept { return bytes_; }

    /// The end of the log as text of at most `size` bytes, whole lines only
    /// where it can.  Colour codes are left out, and a byte that is not
    /// printable ASCII is shown as a dot.
    std::string text(std::size_t size) const;
    /// The end of the log as rows of 16 bytes: hex, then text.
    std::string hex(std::size_t size) const;

private:
    void trim();
    std::vector<std::uint8_t> bytes_;
};

} // namespace boards
