//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Files that the user picked in a panel.  A confined plugin cannot open them
// itself, so the host reads and writes them for it, and only those.  Plugin
// API 1.5.  docs/plugin-api-reference.md, "Chosen files", is the reference.
//

#pragma once

#include <vss/core/bytes.hpp>
#include <vss/plugin/api_message.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace vss::plugin
{

/// The engine capability the host names when it offers chosen files.
inline constexpr std::string_view chosen_files_capability = "chosen_files";

inline constexpr std::size_t max_open_files = 32;
inline constexpr std::size_t max_file_path = 1024;
inline constexpr std::size_t max_file_name = 200;
inline constexpr std::size_t max_file_part = std::size_t{512} * 1024;
/// The largest file the host reads or writes for a plugin.
inline constexpr std::uint64_t max_chosen_file = std::uint64_t{256} << 20;

enum class file_access
{
    read,
    write
};

std::string_view to_string(file_access value) noexcept;

/// Opens a file that the user picked.  `path` must be a path that the user gave
/// in a `path` control or question of one of the plugin's panels since the
/// plugin started, with the same access; any other is `refused`.  Needs
/// `fs.read` or `fs.write`.  The answer is `file.opened`.
struct file_open_message
{
    static constexpr std::string_view op() noexcept { return "file.open"; }
    static constexpr api_side from() noexcept { return api_side::plugin; }
    static constexpr api_role role() noexcept { return api_role::request; }

    std::string path;
    /// When the user picked a folder: the name of a file in it, with no
    /// separator.
    std::string name;
    file_access access = file_access::read;

    friend bool operator==(const file_open_message&,
                           const file_open_message&) = default;
};

/// The answer to `file.open`.
struct file_opened_message
{
    static constexpr std::string_view op() noexcept { return "file.opened"; }
    static constexpr api_side from() noexcept { return api_side::host; }
    static constexpr api_role role() noexcept { return api_role::answer; }

    std::uint64_t file = 0;
    /// 0 for a file to write.
    std::uint64_t size = 0;

    friend bool operator==(const file_opened_message&,
                           const file_opened_message&) = default;
};

/// Asks for a part of a file.  The answer is `file.data`.
struct file_read_message
{
    static constexpr std::string_view op() noexcept { return "file.read"; }
    static constexpr api_side from() noexcept { return api_side::plugin; }
    static constexpr api_role role() noexcept { return api_role::request; }

    std::uint64_t file = 0;
    std::uint64_t offset = 0;
    /// 1 to `max_file_part`.
    std::uint32_t size = 0;

    friend bool operator==(const file_read_message&,
                           const file_read_message&) = default;
};

/// The answer to `file.read`: shorter than asked at the end of the file, and
/// empty after it.
struct file_data_message
{
    static constexpr std::string_view op() noexcept { return "file.data"; }
    static constexpr api_side from() noexcept { return api_side::host; }
    static constexpr api_role role() noexcept { return api_role::answer; }

    byte_buffer data;

    friend bool operator==(const file_data_message&,
                           const file_data_message&) = default;
};

/// Adds bytes to the end of a file opened to write.
struct file_write_message
{
    static constexpr std::string_view op() noexcept { return "file.write"; }
    static constexpr api_side from() noexcept { return api_side::plugin; }
    static constexpr api_role role() noexcept { return api_role::request; }

    std::uint64_t file = 0;
    /// 1 to `max_file_part` bytes.
    byte_buffer data;

    friend bool operator==(const file_write_message&,
                           const file_write_message&) = default;
};

/// Closes a file.  What was written takes the place of the file only now, and
/// only with `commit`; without it, or when the plugin stops first, the old file
/// stays as it was.
struct file_close_message
{
    static constexpr std::string_view op() noexcept { return "file.close"; }
    static constexpr api_side from() noexcept { return api_side::plugin; }
    static constexpr api_role role() noexcept { return api_role::request; }

    std::uint64_t file = 0;
    bool commit = true;

    friend bool operator==(const file_close_message&,
                           const file_close_message&) = default;
};

template <>
result<file_open_message> decode_as<file_open_message>(const api_message&,
                                                       std::string*);
template <>
result<api_message> encode_as<file_open_message>(const file_open_message&,
                                                 std::uint64_t);
template <>
result<file_opened_message> decode_as<file_opened_message>(const api_message&,
                                                           std::string*);
template <>
result<api_message> encode_as<file_opened_message>(const file_opened_message&,
                                                   std::uint64_t);
template <>
result<file_read_message> decode_as<file_read_message>(const api_message&,
                                                       std::string*);
template <>
result<api_message> encode_as<file_read_message>(const file_read_message&,
                                                 std::uint64_t);
template <>
result<file_data_message> decode_as<file_data_message>(const api_message&,
                                                       std::string*);
template <>
result<api_message> encode_as<file_data_message>(const file_data_message&,
                                                 std::uint64_t);
template <>
result<file_write_message> decode_as<file_write_message>(const api_message&,
                                                         std::string*);
template <>
result<api_message> encode_as<file_write_message>(const file_write_message&,
                                                  std::uint64_t);
template <>
result<file_close_message> decode_as<file_close_message>(const api_message&,
                                                         std::string*);
template <>
result<api_message> encode_as<file_close_message>(const file_close_message&,
                                                  std::uint64_t);

} // namespace vss::plugin
