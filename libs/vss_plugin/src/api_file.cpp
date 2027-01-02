//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/plugin/api_file.hpp>

#include "api_codec.hpp"

#include <array>
#include <utility>

namespace vss::plugin
{

namespace
{

using namespace detail;

constexpr std::array access_names{std::pair{"read"sv, file_access::read},
                                  std::pair{"write"sv, file_access::write}};

std::uint64_t file_of(reading& state, const json::object& object,
                      std::string_view where)
{
    return number_of(state, object, where, "file", 1, max_message_id, true)
        .value_or(0);
}

void read_file_open(reading& state, const json::object& object,
                    file_open_message& out)
{
    constexpr auto where = file_open_message::op();
    out.path = text_of(state, object, where, "path", max_file_path, true, true);
    out.name = text_of(state, object, where, "name", max_file_name, false);
    // A name in the folder the user picked, never a way out of it.  A colon
    // is a drive or another stream of a file on Windows.
    if (out.name == "." || out.name == ".." ||
        out.name.find_first_of("/\\:") != std::string::npos)
        state.fail(member(where, "name"), "must be a plain file name");
    out.access = choice_of(state, object, where, "access", access_names,
                           "\"read\" or \"write\"", true)
                     .value_or(file_access::read);
}

bool write_file_open(json::object& header, const file_open_message& body)
{
    header.emplace("path", text_value(body.path));
    put_optional(header, "name", body.name);
    header.emplace("access", text_value(name_of(access_names, body.access)));
    return true;
}

void read_file_opened(reading& state, const json::object& object,
                      file_opened_message& out)
{
    constexpr auto where = file_opened_message::op();
    out.file = file_of(state, object, where);
    out.size = number_of(state, object, where, "size", 0, max_chosen_file, true)
                   .value_or(0);
}

bool write_file_opened(json::object& header, const file_opened_message& body)
{
    header.emplace("file", body.file);
    header.emplace("size", body.size);
    return true;
}

void read_file_read(reading& state, const json::object& object,
                    file_read_message& out)
{
    constexpr auto where = file_read_message::op();
    out.file = file_of(state, object, where);
    out.offset =
        number_of(state, object, where, "offset", 0, max_chosen_file, true)
            .value_or(0);
    out.size = static_cast<std::uint32_t>(
        number_of(state, object, where, "size", 1, max_file_part, true)
            .value_or(0));
}

bool write_file_read(json::object& header, const file_read_message& body)
{
    header.emplace("file", body.file);
    header.emplace("offset", body.offset);
    header.emplace("size", body.size);
    return true;
}

void read_file_data(reading& state, const json::object&, file_data_message& out)
{
    blob_between(state, file_data_message::op(), out.data, 0, max_file_part);
}

bool write_file_data(json::object&, const file_data_message&)
{
    return true;
}

void read_file_write(reading& state, const json::object& object,
                     file_write_message& out)
{
    constexpr auto where = file_write_message::op();
    out.file = file_of(state, object, where);
    blob_between(state, where, out.data, 1, max_file_part);
}

bool write_file_write(json::object& header, const file_write_message& body)
{
    header.emplace("file", body.file);
    return true;
}

void read_file_close(reading& state, const json::object& object,
                     file_close_message& out)
{
    constexpr auto where = file_close_message::op();
    out.file = file_of(state, object, where);
    out.commit = bool_of(state, object, where, "commit", false).value_or(true);
}

bool write_file_close(json::object& header, const file_close_message& body)
{
    header.emplace("file", body.file);
    if (!body.commit)
        header.emplace("commit", false);
    return true;
}

} // namespace

std::string_view to_string(file_access value) noexcept
{
    return name_of(access_names, value);
}

template <>
result<file_open_message>
decode_as<file_open_message>(const api_message& message, std::string* explain)
{
    return decode_with<file_open_message>(message, explain, read_file_open);
}

template <>
result<api_message> encode_as<file_open_message>(const file_open_message& body,
                                                 std::uint64_t number)
{
    return encode_with(body, number, write_file_open);
}

template <>
result<file_opened_message>
decode_as<file_opened_message>(const api_message& message, std::string* explain)
{
    return decode_with<file_opened_message>(message, explain, read_file_opened);
}

template <>
result<api_message>
encode_as<file_opened_message>(const file_opened_message& body,
                               std::uint64_t number)
{
    return encode_with(body, number, write_file_opened);
}

template <>
result<file_read_message>
decode_as<file_read_message>(const api_message& message, std::string* explain)
{
    return decode_with<file_read_message>(message, explain, read_file_read);
}

template <>
result<api_message> encode_as<file_read_message>(const file_read_message& body,
                                                 std::uint64_t number)
{
    return encode_with(body, number, write_file_read);
}

template <>
result<file_data_message>
decode_as<file_data_message>(const api_message& message, std::string* explain)
{
    return decode_with<file_data_message>(message, explain, read_file_data);
}

template <>
result<api_message> encode_as<file_data_message>(const file_data_message& body,
                                                 std::uint64_t number)
{
    return encode_with(body, number, write_file_data);
}

template <>
result<file_write_message>
decode_as<file_write_message>(const api_message& message, std::string* explain)
{
    return decode_with<file_write_message>(message, explain, read_file_write);
}

template <>
result<api_message>
encode_as<file_write_message>(const file_write_message& body,
                              std::uint64_t number)
{
    return encode_with(body, number, write_file_write);
}

template <>
result<file_close_message>
decode_as<file_close_message>(const api_message& message, std::string* explain)
{
    return decode_with<file_close_message>(message, explain, read_file_close);
}

template <>
result<api_message>
encode_as<file_close_message>(const file_close_message& body,
                              std::uint64_t number)
{
    return encode_with(body, number, write_file_close);
}

} // namespace vss::plugin
