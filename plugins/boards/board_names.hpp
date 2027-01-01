//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The names the user gave to boards, and what is known of each, kept in a file
// between runs.
//

#pragma once

#include <filesystem>
#include <map>
#include <string>

namespace boards
{

struct known_board
{
    std::string name;
    /// "ESP32-S3"; empty before the board was identified.
    std::string chip;
    /// Empty when the chip does not tell one.
    std::string mac;
    std::string flash;

    friend bool operator==(const known_board&, const known_board&) = default;
};

/// A board is known by its MAC address, wherever it is plugged in.  One that
/// has none, or was not identified yet, is known by the identity of its
/// serial device.
class board_names
{
public:
    /// Nothing is kept with an empty folder.  A file that can't be read is
    /// passed over.
    explicit board_names(const std::filesystem::path& folder = {});

    /// What was last seen at the device with this identity.
    known_board at(const std::string& identity) const;
    /// The user names the board at this device.
    void rename(const std::string& identity, const std::string& name);
    /// The board at this device was identified.  Its name follows it.
    void identified(const std::string& identity, known_board board);

private:
    void save() const;

    std::filesystem::path file_;
    /// By identity of the device.
    std::map<std::string, known_board> devices_;
    /// By MAC address.
    std::map<std::string, std::string> names_;
};

} // namespace boards
