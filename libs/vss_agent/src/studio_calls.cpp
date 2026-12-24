//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "studio_calls.hpp"

#include "studio_codec.hpp"

#include <vss/core/profile.hpp>

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <iterator>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace vss::agent
{
namespace
{

/// What an argument is kept as while the call runs.
template <class T>
using kept =
    std::conditional_t<std::same_as<std::remove_cvref_t<T>, bytes_view>,
                       byte_buffer, std::remove_cvref_t<T>>;

error_code malformed() noexcept
{
    return make_error_code(protocol_errc::malformed_message);
}

result<value_reply> give(codec::writer& out, const codec::json::value& value)
{
    if (out.failed)
        return out.failed;
    value_reply reply;
    reply.value = codec::json::serialize(value);
    reply.data = std::move(out.data);
    return reply;
}

template <class T> result<value_reply> give_value(const T& value)
{
    codec::writer out;
    const codec::json::value json = out(value);
    return give(out, json);
}

template <class T> result<value_reply> give_result(const result<T>& value)
{
    if (!value)
        return value.error();
    if constexpr (std::is_void_v<T>)
        return value_reply{"null", {}};
    else
        return give_value(*value);
}

template <class T> struct is_result : std::false_type
{
};
template <class T> struct is_result<result<T>> : std::true_type
{
};

template <class Answer, class... Arguments, class Function>
result<value_reply> invoke(const call_request& asked, const Function& function)
{
    const auto parsed = codec::parse(asked.arguments);
    if (!parsed || !parsed->is_array() ||
        parsed->get_array().size() != sizeof...(Arguments))
        return malformed();
    const codec::json::array& items = parsed->get_array();
    codec::reader in(asked.data);
    std::tuple<kept<Arguments>...> values;
    const bool read = [&]<std::size_t... At>(std::index_sequence<At...>)
    {
        // In order: the bytes that follow are taken in the order of the
        // arguments.
        return (in(items[At], std::get<At>(values)) && ...);
    }(std::index_sequence_for<Arguments...>{});
    if (!read || !in.finished())
        return in.failed ? in.failed : malformed();
    if constexpr (is_result<Answer>::value)
        return give_result(std::apply(function, values));
    else
        return give_value(std::apply(function, values));
}

template <class Answer, class... Arguments>
result<value_reply> run_with(Answer (studio_access::*function)(Arguments...),
                             studio_access& app, const call_request& asked)
{
    return invoke<Answer, Arguments...>(asked, [&](const auto&... each)
                                        { return (app.*function)(each...); });
}

template <class Answer, class... Arguments>
result<value_reply> run_with(Answer (studio_access::*function)(Arguments...)
                                 const,
                             studio_access& app, const call_request& asked)
{
    return invoke<Answer, Arguments...>(asked, [&](const auto&... each)
                                        { return (app.*function)(each...); });
}

template <class Answer, class... Arguments>
result<value_reply> run_with(Answer (*function)(studio_access&, Arguments...),
                             studio_access& app, const call_request& asked)
{
    return invoke<Answer, Arguments...>(asked, [&](const auto&... each)
                                        { return function(app, each...); });
}

/// The newest chunks that fit in one frame.
result<std::vector<traffic_record>> traffic_page(studio_access& app,
                                                 std::size_t limit)
{
    // What a record costs besides its bytes, with a long port name.
    constexpr std::size_t record_cost = 256;
    constexpr std::size_t budget = max_frame_size / 4 * 3;
    auto records = app.traffic(limit);
    if (!records)
        return records;
    std::size_t used = 0;
    auto first = records->end();
    while (first != records->begin())
    {
        const traffic_record& record = *std::prev(first);
        used += record_cost + record.name.size() +
                (record.data ? record.data->size() : 0);
        if (used > budget)
            break;
        --first;
    }
    records->erase(records->begin(), first);
    return records;
}

struct table_row
{
    std::string_view name;
    bool changes;
    result<value_reply> (*run)(studio_access&, const call_request&);
};

template <auto Function>
constexpr table_row call(std::string_view name, bool changes)
{
    return {name, changes, [](studio_access& app, const call_request& asked)
            { return run_with(Function, app, asked); }};
}

constexpr bool looks = false;
constexpr bool changes = true;

/// Everything a client may call.  A connection that only looks may call none
/// of it (see `server.cpp`).
constexpr std::array table{
    call<&studio_access::status>("status", looks),
    call<&traffic_page>("traffic", looks),
    call<&studio_access::lost_ports>("lost_ports", looks),
    call<&studio_access::fixture_echo>("fixture_echo", looks),
    call<&studio_access::port_script>("port_script", looks),
    call<&studio_access::port_script_stats>("port_script_stats", looks),
    call<&studio_access::queued_bytes>("queued_bytes", looks),
    call<&studio_access::driver_holder>("driver_holder", looks),
    call<&studio_access::create_virtual_port>("create_virtual_port", changes),
    call<&studio_access::create_mock_port>("create_mock_port", changes),
    call<&studio_access::attach_serial>("attach_serial", changes),
    call<&studio_access::attach_waiting>("attach_waiting", changes),
    call<&studio_access::attach_network>("attach_network", changes),
    call<&studio_access::remove_port>("remove_port", changes),
    call<&studio_access::rename_port>("rename_port", changes),
    call<&studio_access::set_com_number>("set_com_number", changes),
    call<&studio_access::reconfigure_port>("reconfigure_port", changes),
    call<&studio_access::set_address>("set_address", changes),
    call<&studio_access::check_listen_free>("check_listen_free", looks),
    call<&studio_access::start_port>("start_port", changes),
    call<&studio_access::stop_port>("stop_port", changes),
    call<&studio_access::pause_port>("pause_port", changes),
    call<&studio_access::resume_port>("resume_port", changes),
    call<&studio_access::revoke_port>("revoke_port", changes),
    call<&studio_access::recreate_lost_ports>("recreate_lost_ports", changes),
    call<&studio_access::connect>("connect", changes),
    call<&studio_access::split>("split", changes),
    call<&studio_access::join>("join", changes),
    call<&studio_access::redirect>("redirect", changes),
    call<&studio_access::monitor>("monitor", changes),
    call<&studio_access::bus>("bus", changes),
    call<&studio_access::disconnect>("disconnect", changes),
    call<&studio_access::add_target>("add_target", changes),
    call<&studio_access::remove_target>("remove_target", changes),
    call<&studio_access::add_source>("add_source", changes),
    call<&studio_access::remove_source>("remove_source", changes),
    call<&studio_access::add_member>("add_member", changes),
    call<&studio_access::remove_member>("remove_member", changes),
    call<&studio_access::set_link_options>("set_link_options", changes),
    call<&studio_access::set_link_wiring>("set_link_wiring", changes),
    call<&studio_access::set_owner>("set_owner", changes),
    call<&studio_access::release_owner>("release_owner", changes),
    call<&studio_access::send>("send", looks),
    call<&studio_access::send_break>("send_break", looks),
    call<&studio_access::set_line>("set_line", looks),
    call<&studio_access::refresh_lines>("refresh_lines", looks),
    call<&studio_access::inject_fault>("inject_fault", changes),
    call<&studio_access::set_fixture_echo>("set_fixture_echo", looks),
    call<&studio_access::set_port_script>("set_port_script", looks),
    call<&studio_access::set_device_reconnect>("set_device_reconnect", looks),
    call<&studio_access::snapshot>("snapshot", looks),
    call<&studio_access::window_notes>("window_notes", looks),
    call<&studio_access::set_window_notes>("set_window_notes", looks),
    call<&studio_access::apply>("apply", changes),
    call<&studio_access::replace>("replace", changes),
    call<&studio_access::share_serial>("share_serial", changes),
    call<&studio_access::bridge>("bridge", changes),
};

} // namespace

call_outcome run_studio_call(studio_access& app, const call_request& asked)
{
    VSS_PROFILE_ZONE("agent.studio_call");

    const table_row* const end = table.data() + table.size();
    const table_row* const row =
        std::find_if(table.data(), end, [&asked](const table_row& each)
                     { return each.name == asked.method; });
    if (row == end)
        return {make_error_code(protocol_errc::unknown_operation), false};
    return {row->run(app, asked), row->changes};
}

} // namespace vss::agent
