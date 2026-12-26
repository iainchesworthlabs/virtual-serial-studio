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
#include <functional>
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
        return give_result(std::apply(function, std::as_const(values)));
    else
        return give_value(std::apply(function, std::as_const(values)));
}

template <class Answer, class... Arguments>
result<value_reply> run_with(Answer (studio_access::*function)(Arguments...),
                             studio_access& app, const call_request& asked)
{
    return invoke<Answer, Arguments...>(
        asked, std::bind_front(function, std::ref(app)));
}

template <class Answer, class... Arguments>
result<value_reply> run_with(Answer (studio_access::*function)(Arguments...)
                                 const,
                             studio_access& app, const call_request& asked)
{
    return invoke<Answer, Arguments...>(
        asked, std::bind_front(function, std::ref(app)));
}

template <class Answer, class... Arguments>
result<value_reply> run_with(Answer (*function)(studio_access&, Arguments...),
                             studio_access& app, const call_request& asked)
{
    return invoke<Answer, Arguments...>(
        asked, std::bind_front(function, std::ref(app)));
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
result<value_reply> call(studio_access& app, const call_request& asked)
{
    return run_with(Function, app, asked);
}

constexpr bool looks = false;
constexpr bool changes = true;

/// Everything a client may call.  A connection that only looks may call none
/// of it (see `server.cpp`).
constexpr std::array table{
    table_row{"status", looks, call<&studio_access::status>},
    table_row{"traffic", looks, call<&traffic_page>},
    table_row{"lost_ports", looks, call<&studio_access::lost_ports>},
    table_row{"fixture_echo", looks, call<&studio_access::fixture_echo>},
    table_row{"port_script", looks, call<&studio_access::port_script>},
    table_row{"port_script_stats", looks,
              call<&studio_access::port_script_stats>},
    table_row{"queued_bytes", looks, call<&studio_access::queued_bytes>},
    table_row{"driver_holder", looks, call<&studio_access::driver_holder>},
    table_row{"create_virtual_port", changes,
              call<&studio_access::create_virtual_port>},
    table_row{"create_mock_port", changes,
              call<&studio_access::create_mock_port>},
    table_row{"attach_serial", changes, call<&studio_access::attach_serial>},
    table_row{"attach_waiting", changes, call<&studio_access::attach_waiting>},
    table_row{"attach_network", changes, call<&studio_access::attach_network>},
    table_row{"remove_port", changes, call<&studio_access::remove_port>},
    table_row{"rename_port", changes, call<&studio_access::rename_port>},
    table_row{"set_com_number", changes, call<&studio_access::set_com_number>},
    table_row{"reconfigure_port", changes,
              call<&studio_access::reconfigure_port>},
    table_row{"set_address", changes, call<&studio_access::set_address>},
    table_row{"check_listen_free", looks,
              call<&studio_access::check_listen_free>},
    table_row{"start_port", changes, call<&studio_access::start_port>},
    table_row{"stop_port", changes, call<&studio_access::stop_port>},
    table_row{"pause_port", changes, call<&studio_access::pause_port>},
    table_row{"resume_port", changes, call<&studio_access::resume_port>},
    table_row{"revoke_port", changes, call<&studio_access::revoke_port>},
    table_row{"recreate_lost_ports", changes,
              call<&studio_access::recreate_lost_ports>},
    table_row{"connect", changes, call<&studio_access::connect>},
    table_row{"split", changes, call<&studio_access::split>},
    table_row{"join", changes, call<&studio_access::join>},
    table_row{"redirect", changes, call<&studio_access::redirect>},
    table_row{"monitor", changes, call<&studio_access::monitor>},
    table_row{"bus", changes, call<&studio_access::bus>},
    table_row{"disconnect", changes, call<&studio_access::disconnect>},
    table_row{"add_target", changes, call<&studio_access::add_target>},
    table_row{"remove_target", changes, call<&studio_access::remove_target>},
    table_row{"add_source", changes, call<&studio_access::add_source>},
    table_row{"remove_source", changes, call<&studio_access::remove_source>},
    table_row{"add_member", changes, call<&studio_access::add_member>},
    table_row{"remove_member", changes, call<&studio_access::remove_member>},
    table_row{"set_link_options", changes,
              call<&studio_access::set_link_options>},
    table_row{"set_link_wiring", changes,
              call<&studio_access::set_link_wiring>},
    table_row{"set_owner", changes, call<&studio_access::set_owner>},
    table_row{"release_owner", changes, call<&studio_access::release_owner>},
    table_row{"send", looks, call<&studio_access::send>},
    table_row{"send_break", looks, call<&studio_access::send_break>},
    table_row{"set_line", looks, call<&studio_access::set_line>},
    table_row{"refresh_lines", looks, call<&studio_access::refresh_lines>},
    table_row{"inject_fault", changes, call<&studio_access::inject_fault>},
    table_row{"set_fixture_echo", looks,
              call<&studio_access::set_fixture_echo>},
    table_row{"set_port_script", looks, call<&studio_access::set_port_script>},
    table_row{"set_device_reconnect", looks,
              call<&studio_access::set_device_reconnect>},
    table_row{"snapshot", looks, call<&studio_access::snapshot>},
    table_row{"window_notes", looks, call<&studio_access::window_notes>},
    table_row{"set_window_notes", looks,
              call<&studio_access::set_window_notes>},
    table_row{"apply", changes, call<&studio_access::apply>},
    table_row{"replace", changes, call<&studio_access::replace>},
    table_row{"share_serial", changes, call<&studio_access::share_serial>},
    table_row{"bridge", changes, call<&studio_access::bridge>},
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
