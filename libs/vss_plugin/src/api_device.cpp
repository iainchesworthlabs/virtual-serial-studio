//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/plugin/api_device.hpp>

#include "api_codec.hpp"

#include <array>
#include <utility>

namespace vss::plugin
{

namespace
{

using namespace detail;

constexpr std::array closed_names{
    std::pair{"unplugged"sv, device_closed_code::unplugged},
    std::pair{"taken_back"sv, device_closed_code::taken_back},
    std::pair{"failed"sv, device_closed_code::failed},
    std::pair{"host_stopped"sv, device_closed_code::host_stopped}};

std::uint64_t session_of(reading& state, const json::object& object,
                         std::string_view where)
{
    return number_of(state, object, where, "session", 1, max_message_id, true)
        .value_or(0);
}

std::optional<std::uint32_t> small_of(reading& state,
                                      const json::object& object,
                                      std::string_view where,
                                      std::string_view key, std::uint32_t least,
                                      std::uint32_t most, bool required = false)
{
    const auto value =
        number_of(state, object, where, key, least, most, required);
    if (!value)
        return std::nullopt;
    return static_cast<std::uint32_t>(*value);
}

template <class T>
void put(json::object& header, std::string_view key,
         const std::optional<T>& value)
{
    if (value)
        header.emplace(key, *value);
}

void read_device_list(reading&, const json::object&, device_list_message&) {}

bool write_device_list(json::object&, const device_list_message&)
{
    return true;
}

void read_device_list_result(reading& state, const json::object& object,
                             device_list_result_message& out)
{
    constexpr auto where = device_list_result_message::op();
    const json::array* const list =
        list_of(state, object, where, "devices", max_listed_devices, true);
    if (list == nullptr)
        return;
    for (std::size_t i = 0; i < list->size() && !state.failed(); ++i)
    {
        const std::string at = entry(member(where, "devices"), i);
        const json::object* const one = entry_object(state, (*list)[i], at);
        if (one == nullptr)
            return;
        listed_device device;
        device.path =
            text_of(state, *one, at, "path", max_device_path, true, true);
        device.description =
            text_of(state, *one, at, "description", max_device_text, false);
        device.identity =
            text_of(state, *one, at, "identity", max_device_text, false);
        device.vid = small_of(state, *one, at, "vid", 0, 0xffff);
        device.pid = small_of(state, *one, at, "pid", 0, 0xffff);
        device.serial =
            text_of(state, *one, at, "serial", max_device_text, false);
        device.held_by =
            text_of(state, *one, at, "held_by", max_device_text, false);
        device.is_virtual =
            bool_of(state, *one, at, "virtual", false).value_or(false);
        out.devices.push_back(std::move(device));
    }
}

bool write_device_list_result(json::object& header,
                              const device_list_result_message& body)
{
    json::array list;
    for (const listed_device& device : body.devices)
    {
        json::object one;
        one.emplace("path", text_value(device.path));
        put_optional(one, "description", device.description);
        put_optional(one, "identity", device.identity);
        put(one, "vid", device.vid);
        put(one, "pid", device.pid);
        put_optional(one, "serial", device.serial);
        put_optional(one, "held_by", device.held_by);
        if (device.is_virtual)
            one.emplace("virtual", true);
        list.push_back(std::move(one));
    }
    header.emplace("devices", std::move(list));
    return true;
}

void read_device_open(reading& state, const json::object& object,
                      device_open_message& out)
{
    constexpr auto where = device_open_message::op();
    out.path =
        text_of(state, object, where, "path", max_device_path, true, true);
    out.identity =
        text_of(state, object, where, "identity", max_device_text, false);
    out.baud = small_of(state, object, where, "baud", 1, max_device_baud, true)
                   .value_or(0);
    out.dtr = bool_of(state, object, where, "dtr", false);
    out.rts = bool_of(state, object, where, "rts", false);
    out.take_over =
        bool_of(state, object, where, "take_over", false).value_or(false);
}

bool write_device_open(json::object& header, const device_open_message& body)
{
    header.emplace("path", text_value(body.path));
    put_optional(header, "identity", body.identity);
    header.emplace("baud", body.baud);
    put(header, "dtr", body.dtr);
    put(header, "rts", body.rts);
    if (body.take_over)
        header.emplace("take_over", true);
    return true;
}

void read_device_opened(reading& state, const json::object& object,
                        device_opened_message& out)
{
    constexpr auto where = device_opened_message::op();
    out.session = session_of(state, object, where);
    out.path =
        text_of(state, object, where, "path", max_device_path, true, true);
    out.identity =
        text_of(state, object, where, "identity", max_device_text, false);
    out.took_over =
        text_of(state, object, where, "took_over", max_device_text, false);
}

bool write_device_opened(json::object& header,
                         const device_opened_message& body)
{
    header.emplace("session", body.session);
    header.emplace("path", text_value(body.path));
    put_optional(header, "identity", body.identity);
    put_optional(header, "took_over", body.took_over);
    return true;
}

void read_device_write(reading& state, const json::object& object,
                       device_write_message& out)
{
    constexpr auto where = device_write_message::op();
    out.session = session_of(state, object, where);
    blob_between(state, where, out.data, 1, max_device_write);
}

bool write_device_write(json::object& header, const device_write_message& body)
{
    header.emplace("session", body.session);
    return true;
}

void read_device_data(reading& state, const json::object& object,
                      device_data_message& out)
{
    constexpr auto where = device_data_message::op();
    out.session = session_of(state, object, where);
    out.t_ns = number_of(state, object, where, "t_ns", 0, max_message_id, true)
                   .value_or(0);
    out.line_error =
        bool_of(state, object, where, "line_error", false).value_or(false);
    blob_between(state, where, out.data, out.line_error ? 0 : 1,
                 max_device_data);
}

bool write_device_data(json::object& header, const device_data_message& body)
{
    header.emplace("session", body.session);
    header.emplace("t_ns", body.t_ns);
    if (body.line_error)
        header.emplace("line_error", true);
    return true;
}

void read_device_ack(reading& state, const json::object& object,
                     device_ack_message& out)
{
    constexpr auto where = device_ack_message::op();
    out.session = session_of(state, object, where);
    out.bytes = small_of(state, object, where, "bytes", 1,
                         static_cast<std::uint32_t>(device_window), true)
                    .value_or(0);
}

bool write_device_ack(json::object& header, const device_ack_message& body)
{
    header.emplace("session", body.session);
    header.emplace("bytes", body.bytes);
    return true;
}

void read_device_set(reading& state, const json::object& object,
                     device_set_message& out)
{
    constexpr auto where = device_set_message::op();
    out.session = session_of(state, object, where);
    out.baud = small_of(state, object, where, "baud", 1, max_device_baud);
    out.dtr = bool_of(state, object, where, "dtr", false);
    out.rts = bool_of(state, object, where, "rts", false);
    out.discard =
        bool_of(state, object, where, "discard", false).value_or(false);
}

bool write_device_set(json::object& header, const device_set_message& body)
{
    header.emplace("session", body.session);
    put(header, "baud", body.baud);
    put(header, "dtr", body.dtr);
    put(header, "rts", body.rts);
    if (body.discard)
        header.emplace("discard", true);
    return true;
}

void read_device_steps(reading& state, const json::object& object,
                       device_steps_message& out)
{
    constexpr auto where = device_steps_message::op();
    out.session = session_of(state, object, where);
    const json::array* const list =
        list_of(state, object, where, "steps", max_device_steps, true);
    if (list == nullptr)
        return;
    if (list->empty())
    {
        state.fail(member(where, "steps"), "must not be empty");
        return;
    }
    std::uint32_t whole = 0;
    for (std::size_t i = 0; i < list->size() && !state.failed(); ++i)
    {
        const std::string at = entry(member(where, "steps"), i);
        const json::object* const one = entry_object(state, (*list)[i], at);
        if (one == nullptr)
            return;
        device_step step;
        step.dtr = bool_of(state, *one, at, "dtr", false);
        step.rts = bool_of(state, *one, at, "rts", false);
        step.baud = small_of(state, *one, at, "baud", 1, max_device_baud);
        step.wait_ms =
            small_of(state, *one, at, "wait_ms", 0, max_device_steps_ms)
                .value_or(0);
        whole += step.wait_ms;
        out.steps.push_back(step);
    }
    if (whole > max_device_steps_ms)
        state.fail(member(where, "steps"), "take longer than allowed");
}

bool write_device_steps(json::object& header, const device_steps_message& body)
{
    header.emplace("session", body.session);
    json::array list;
    for (const device_step& step : body.steps)
    {
        json::object one;
        put(one, "dtr", step.dtr);
        put(one, "rts", step.rts);
        put(one, "baud", step.baud);
        if (step.wait_ms != 0)
            one.emplace("wait_ms", step.wait_ms);
        list.push_back(std::move(one));
    }
    header.emplace("steps", std::move(list));
    return true;
}

void read_device_reopen(reading& state, const json::object& object,
                        device_reopen_message& out)
{
    constexpr auto where = device_reopen_message::op();
    out.session = session_of(state, object, where);
    out.timeout_ms = small_of(state, object, where, "timeout_ms", 1,
                              max_device_reopen_ms, true)
                         .value_or(0);
}

bool write_device_reopen(json::object& header,
                         const device_reopen_message& body)
{
    header.emplace("session", body.session);
    header.emplace("timeout_ms", body.timeout_ms);
    return true;
}

void read_device_close(reading& state, const json::object& object,
                       device_close_message& out)
{
    out.session = session_of(state, object, device_close_message::op());
}

bool write_device_close(json::object& header, const device_close_message& body)
{
    header.emplace("session", body.session);
    return true;
}

void read_device_closed(reading& state, const json::object& object,
                        device_closed_message& out)
{
    constexpr auto where = device_closed_message::op();
    out.session = session_of(state, object, where);
    out.code = choice_of(state, object, where, "code", closed_names,
                         "a code of device.closed", true)
                   .value_or(device_closed_code::failed);
    out.reason =
        text_of(state, object, where, "reason", max_device_text, false);
}

bool write_device_closed(json::object& header,
                         const device_closed_message& body)
{
    header.emplace("session", body.session);
    header.emplace("code", text_value(name_of(closed_names, body.code)));
    put_optional(header, "reason", body.reason);
    return true;
}

} // namespace

std::string_view to_string(device_closed_code value) noexcept
{
    return name_of(closed_names, value);
}

template <>
result<device_list_message>
decode_as<device_list_message>(const api_message& message, std::string* explain)
{
    return decode_with<device_list_message>(message, explain, read_device_list);
}

template <>
result<api_message>
encode_as<device_list_message>(const device_list_message& body,
                               std::uint64_t number)
{
    return encode_with(body, number, write_device_list);
}

template <>
result<device_list_result_message>
decode_as<device_list_result_message>(const api_message& message,
                                      std::string* explain)
{
    return decode_with<device_list_result_message>(message, explain,
                                                   read_device_list_result);
}

template <>
result<api_message>
encode_as<device_list_result_message>(const device_list_result_message& body,
                                      std::uint64_t number)
{
    return encode_with(body, number, write_device_list_result);
}

template <>
result<device_open_message>
decode_as<device_open_message>(const api_message& message, std::string* explain)
{
    return decode_with<device_open_message>(message, explain, read_device_open);
}

template <>
result<api_message>
encode_as<device_open_message>(const device_open_message& body,
                               std::uint64_t number)
{
    return encode_with(body, number, write_device_open);
}

template <>
result<device_opened_message>
decode_as<device_opened_message>(const api_message& message,
                                 std::string* explain)
{
    return decode_with<device_opened_message>(message, explain,
                                              read_device_opened);
}

template <>
result<api_message>
encode_as<device_opened_message>(const device_opened_message& body,
                                 std::uint64_t number)
{
    return encode_with(body, number, write_device_opened);
}

template <>
result<device_write_message>
decode_as<device_write_message>(const api_message& message,
                                std::string* explain)
{
    return decode_with<device_write_message>(message, explain,
                                             read_device_write);
}

template <>
result<api_message>
encode_as<device_write_message>(const device_write_message& body,
                                std::uint64_t number)
{
    return encode_with(body, number, write_device_write);
}

template <>
result<device_data_message>
decode_as<device_data_message>(const api_message& message, std::string* explain)
{
    return decode_with<device_data_message>(message, explain, read_device_data);
}

template <>
result<api_message>
encode_as<device_data_message>(const device_data_message& body,
                               std::uint64_t number)
{
    return encode_with(body, number, write_device_data);
}

template <>
result<device_ack_message>
decode_as<device_ack_message>(const api_message& message, std::string* explain)
{
    return decode_with<device_ack_message>(message, explain, read_device_ack);
}

template <>
result<api_message>
encode_as<device_ack_message>(const device_ack_message& body,
                              std::uint64_t number)
{
    return encode_with(body, number, write_device_ack);
}

template <>
result<device_set_message>
decode_as<device_set_message>(const api_message& message, std::string* explain)
{
    return decode_with<device_set_message>(message, explain, read_device_set);
}

template <>
result<api_message>
encode_as<device_set_message>(const device_set_message& body,
                              std::uint64_t number)
{
    return encode_with(body, number, write_device_set);
}

template <>
result<device_steps_message>
decode_as<device_steps_message>(const api_message& message,
                                std::string* explain)
{
    return decode_with<device_steps_message>(message, explain,
                                             read_device_steps);
}

template <>
result<api_message>
encode_as<device_steps_message>(const device_steps_message& body,
                                std::uint64_t number)
{
    return encode_with(body, number, write_device_steps);
}

template <>
result<device_reopen_message>
decode_as<device_reopen_message>(const api_message& message,
                                 std::string* explain)
{
    return decode_with<device_reopen_message>(message, explain,
                                              read_device_reopen);
}

template <>
result<api_message>
encode_as<device_reopen_message>(const device_reopen_message& body,
                                 std::uint64_t number)
{
    return encode_with(body, number, write_device_reopen);
}

template <>
result<device_close_message>
decode_as<device_close_message>(const api_message& message,
                                std::string* explain)
{
    return decode_with<device_close_message>(message, explain,
                                             read_device_close);
}

template <>
result<api_message>
encode_as<device_close_message>(const device_close_message& body,
                                std::uint64_t number)
{
    return encode_with(body, number, write_device_close);
}

template <>
result<device_closed_message>
decode_as<device_closed_message>(const api_message& message,
                                 std::string* explain)
{
    return decode_with<device_closed_message>(message, explain,
                                              read_device_closed);
}

template <>
result<api_message>
encode_as<device_closed_message>(const device_closed_message& body,
                                 std::uint64_t number)
{
    return encode_with(body, number, write_device_closed);
}

} // namespace vss::plugin
