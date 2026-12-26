//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

// How the engine's own types cross the connection in a `call`.
//
// The values are one JSON text.  Bytes of traffic and setups are not in it:
// they follow it in the frame, in the order the values name them, and each
// value has the size of its own part.
//
// A struct is described once, as a list of its members, and both directions
// follow from that list.  An enumeration crosses as its number, which both ends
// agree on because they speak only when their protocol version is the same; a
// number outside the enumeration is refused.

#pragma once

#include <vss/agent/proto/message.hpp>
#include <vss/config/document.hpp>
#include <vss/core/bytes.hpp>
#include <vss/core/error.hpp>
#include <vss/studio/studio_access.hpp>

#include <boost/json.hpp>

#include <chrono>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace vss::agent::codec
{

namespace json = boost::json;

/// How deep the JSON of a call may nest: a port's peer format, in a port, in
/// the list of them, in the status.
inline constexpr std::size_t max_depth = 8;

// -- the types ---------------------------------------------------------------

template <class Owner, class Value> struct member
{
    const char* name;
    Value Owner::* at;
};

template <class Owner, class Value>
constexpr member<Owner, Value> field(const char* name, Value Owner::* at)
{
    return {name, at};
}

/// The members of a struct that cross the connection.
template <class T> struct described;

template <class T>
concept has_description = requires { described<T>::members_; };

template <> struct described<control_lines>
{
    static constexpr auto members_ =
        std::make_tuple(field("bits", &control_lines::bits));
};

template <> struct described<modem_wiring>
{
    static constexpr auto members_ =
        std::make_tuple(field("dtr_dsr", &modem_wiring::dtr_to_dsr),
                        field("dtr_cts", &modem_wiring::dtr_to_cts),
                        field("dtr_dcd", &modem_wiring::dtr_to_dcd),
                        field("dtr_ri", &modem_wiring::dtr_to_ri),
                        field("rts_dsr", &modem_wiring::rts_to_dsr),
                        field("rts_cts", &modem_wiring::rts_to_cts),
                        field("rts_dcd", &modem_wiring::rts_to_dcd),
                        field("rts_ri", &modem_wiring::rts_to_ri));
};

template <> struct described<serial_settings>
{
    static constexpr auto members_ =
        std::make_tuple(field("baud", &serial_settings::baud_rate),
                        field("data_bits", &serial_settings::data_bits),
                        field("parity", &serial_settings::parity),
                        field("stop_bits", &serial_settings::stop_bits),
                        field("flow", &serial_settings::flow_control),
                        field("read_timeout", &serial_settings::read_timeout),
                        field("write_timeout", &serial_settings::write_timeout),
                        field("exclusive", &serial_settings::exclusive),
                        field("follow", &serial_settings::follow_program));
};

template <> struct described<line_format>
{
    static constexpr auto members_ =
        std::make_tuple(field("baud", &line_format::baud_rate),
                        field("data_bits", &line_format::data_bits),
                        field("parity", &line_format::parity),
                        field("stop_bits", &line_format::stop_bits),
                        field("known", &line_format::framing_known));
};

template <> struct described<wire_framing>
{
    static constexpr auto members_ =
        std::make_tuple(field("data_bits", &wire_framing::data_bits),
                        field("parity", &wire_framing::parity),
                        field("stop_bits", &wire_framing::stop_bits));
};

template <> struct described<half_duplex_options>
{
    static constexpr auto members_ = std::make_tuple(
        field("enabled", &half_duplex_options::enabled),
        field("bit_rate", &half_duplex_options::bit_rate),
        field("turnaround", &half_duplex_options::turnaround_ms),
        field("on_collision", &half_duplex_options::on_collision),
        field("rts_gating", &half_duplex_options::rts_gating));
};

template <> struct described<wire_timing_options>
{
    static constexpr auto members_ =
        std::make_tuple(field("enabled", &wire_timing_options::enabled),
                        field("bit_rate", &wire_timing_options::bit_rate),
                        field("framing", &wire_timing_options::framing));
};

template <> struct described<link_options>
{
    static constexpr auto members_ =
        std::make_tuple(field("lines", &link_options::emulate_modem_lines),
                        field("wiring", &link_options::wiring),
                        field("policy", &link_options::policy),
                        field("delay", &link_options::delay_ms),
                        field("jitter", &link_options::jitter_ms),
                        field("half_duplex", &link_options::half_duplex),
                        field("wire_timing", &link_options::wire_timing),
                        field("direction", &link_options::direction));
};

template <> struct described<endpoint_stats>
{
    static constexpr auto members_ =
        std::make_tuple(field("bytes_rx", &endpoint_stats::bytes_rx),
                        field("bytes_tx", &endpoint_stats::bytes_tx),
                        field("read_ops", &endpoint_stats::read_ops),
                        field("write_ops", &endpoint_stats::write_ops),
                        field("errors", &endpoint_stats::errors),
                        field("dropped", &endpoint_stats::dropped),
                        field("breaks_rx", &endpoint_stats::breaks_rx),
                        field("breaks_tx", &endpoint_stats::breaks_tx),
                        field("started", &endpoint_stats::started),
                        field("last", &endpoint_stats::last_activity),
                        field("worst_delay", &endpoint_stats::worst_delay));
};

template <> struct described<link_stats>
{
    static constexpr auto members_ =
        std::make_tuple(field("bytes", &link_stats::bytes),
                        field("messages", &link_stats::messages),
                        field("dropped", &link_stats::dropped),
                        field("collisions", &link_stats::collisions),
                        field("garbled", &link_stats::garbled),
                        field("breaks", &link_stats::breaks),
                        field("paced", &link_stats::paced_releases),
                        field("late", &link_stats::late_releases),
                        field("max_late_us", &link_stats::max_late_us),
                        field("spin_refused", &link_stats::spin_refused));
};

template <> struct described<endpoint_info>
{
    static constexpr auto members_ = std::make_tuple(
        field("id", &endpoint_info::id), field("name", &endpoint_info::name),
        field("path", &endpoint_info::path),
        field("description", &endpoint_info::description),
        field("kind", &endpoint_info::kind),
        field("state", &endpoint_info::state),
        field("serial", &endpoint_info::serial),
        field("lines", &endpoint_info::lines),
        field("stats", &endpoint_info::stats),
        field("has_lines", &endpoint_info::supports_control_lines),
        field("open", &endpoint_info::open),
        field("shows_break", &endpoint_info::can_show_break),
        field("peer_format", &endpoint_info::peer_format),
        field("clients", &endpoint_info::clients));
};

template <> struct described<link_info>
{
    static constexpr auto members_ = std::make_tuple(
        field("id", &link_info::id), field("mode", &link_info::mode),
        field("options", &link_info::options),
        field("sources", &link_info::sources),
        field("targets", &link_info::targets),
        field("owner", &link_info::owner), field("stats", &link_info::stats));
};

template <> struct described<studio::connection_status>
{
    using type = studio::connection_status;
    static constexpr auto members_ = std::make_tuple(
        field("uri", &type::uri), field("retrying", &type::retrying),
        field("attempts", &type::attempts), field("error", &type::last_error),
        field("error_code", &type::last_error_code),
        field("next", &type::next_try_in));
};

template <> struct described<port_status>
{
    static constexpr auto members_ = std::make_tuple(
        field("info", &port_status::info), field("peer", &port_status::peer),
        field("driver", &port_status::driver_name),
        field("stopped", &port_status::stopped),
        field("paused", &port_status::paused),
        field("connection", &port_status::connection),
        field("settings", &port_status::settings));
};

template <> struct described<studio_status>
{
    static constexpr auto members_ =
        std::make_tuple(field("ports", &studio_status::ports),
                        field("links", &studio_status::links));
};

template <> struct described<port_script_counts>
{
    static constexpr auto members_ =
        std::make_tuple(field("matches", &port_script_counts::matches),
                        field("replies", &port_script_counts::replies),
                        field("polls", &port_script_counts::polls));
};

template <> struct described<config::diagram_place>
{
    using type = config::diagram_place;
    static constexpr auto members_ = std::make_tuple(
        field("port", &type::port), field("x", &type::x), field("y", &type::y));
};

template <> struct described<config::job_note>
{
    using type = config::job_note;
    static constexpr auto members_ =
        std::make_tuple(field("port", &type::port), field("name", &type::name),
                        field("type_here", &type::type_here),
                        field("show_data", &type::show_data));
};

template <> struct described<config::window_notes>
{
    using type = config::window_notes;
    static constexpr auto members_ = std::make_tuple(
        field("diagram", &type::diagram), field("jobs", &type::jobs));
};

template <> struct described<driver_peer_info>
{
    static constexpr auto members_ =
        std::make_tuple(field("open", &driver_peer_info::open),
                        field("process", &driver_peer_info::process_id),
                        field("baud", &driver_peer_info::baud_rate),
                        field("data_bits", &driver_peer_info::data_bits),
                        field("parity", &driver_peer_info::parity),
                        field("stop_bits", &driver_peer_info::stop_bits));
};

template <> struct described<studio::share_result>
{
    using type = studio::share_result;
    static constexpr auto members_ = std::make_tuple(
        field("source", &type::source), field("listeners", &type::listeners),
        field("link", &type::link));
};

template <> struct described<studio::network_attachment>
{
    using type = studio::network_attachment;
    static constexpr auto members_ = std::make_tuple(
        field("port", &type::port), field("link", &type::link),
        field("waiting", &type::waiting), field("created", &type::created));
};

template <> struct described<traffic_record>
{
    static constexpr auto members_ =
        std::make_tuple(field("endpoint", &traffic_record::endpoint),
                        field("name", &traffic_record::name),
                        field("direction", &traffic_record::direction),
                        field("data", &traffic_record::data),
                        field("when", &traffic_record::when));
};

/// The last enumerator of an enumeration that starts at 0 and has no gap.
/// Not a number for one that is not listed, so that does not compile.
template <class Enum> inline constexpr auto last_of = nullptr;
template <>
inline constexpr endpoint_kind last_of<endpoint_kind> = endpoint_kind::mock;
template <>
inline constexpr endpoint_state last_of<endpoint_state> =
    endpoint_state::failed;
template <>
inline constexpr data_direction last_of<data_direction> = data_direction::tx;
template <> inline constexpr link_mode last_of<link_mode> = link_mode::bus;
template <>
inline constexpr merge_policy last_of<merge_policy> = merge_policy::owner;
template <>
inline constexpr collision_action last_of<collision_action> =
    collision_action::garble;
template <>
inline constexpr monitor_direction last_of<monitor_direction> =
    monitor_direction::receive;
template <>
inline constexpr parity_mode last_of<parity_mode> = parity_mode::space;
template <>
inline constexpr stop_bits_mode last_of<stop_bits_mode> = stop_bits_mode::two;
template <>
inline constexpr flow_control_mode last_of<flow_control_mode> =
    flow_control_mode::hardware;
template <>
inline constexpr peer_open_state last_of<peer_open_state> =
    peer_open_state::open;
template <>
inline constexpr virtual_port_kind last_of<virtual_port_kind> =
    virtual_port_kind::loopback;
template <>
inline constexpr control_line last_of<control_line> =
    control_line::break_signal;
template <>
inline constexpr fault_kind last_of<fault_kind> = fault_kind::disconnect;

template <class T> struct is_optional : std::false_type
{
};
template <class T> struct is_optional<std::optional<T>> : std::true_type
{
};
template <class T> struct is_vector : std::false_type
{
};
template <class T> struct is_vector<std::vector<T>> : std::true_type
{
};
template <class T> struct is_duration : std::false_type
{
};
template <class Rep, class Period>
struct is_duration<std::chrono::duration<Rep, Period>> : std::true_type
{
};

// -- writing -----------------------------------------------------------------

/// Turns values into JSON, and keeps the bytes they name.
class writer
{
public:
    byte_buffer data;
    /// Why a value could not be written.
    error_code failed;

    template <class T> json::value operator()(const T& value)
    {
        if constexpr (std::same_as<T, bool>)
            return json::value(value);
        else if constexpr (std::is_enum_v<T>)
            return json::value(
                static_cast<std::uint64_t>(std::to_underlying(value)));
        else if constexpr (std::unsigned_integral<T>)
            return json::value(static_cast<std::uint64_t>(value));
        else if constexpr (std::signed_integral<T>)
            return json::value(static_cast<std::int64_t>(value));
        else if constexpr (std::same_as<T, std::string>)
            return json::value(wire_text(value));
        else if constexpr (is_duration<T>::value)
            return json::value(static_cast<std::int64_t>(value.count()));
        else if constexpr (std::same_as<T, time_point>)
            return (*this)(std::chrono::duration_cast<std::chrono::nanoseconds>(
                value.time_since_epoch()));
        else if constexpr (std::same_as<T, bytes_view> ||
                           std::same_as<T, byte_buffer>)
            return add_bytes(value);
        else if constexpr (std::same_as<T, std::shared_ptr<const byte_buffer>>)
            return add_bytes(value ? bytes_view(*value) : bytes_view{});
        else if constexpr (std::same_as<T, config::document>)
            return add_document(value);
        else if constexpr (is_optional<T>::value)
            return value ? (*this)(*value) : json::value(nullptr);
        else if constexpr (is_vector<T>::value)
        {
            json::array out;
            out.reserve(value.size());
            for (const auto& item : value)
                out.push_back((*this)(item));
            return out;
        }
        else
        {
            json::object out;
            std::apply([&](const auto&... each)
                       { ((out[each.name] = (*this)(value.*(each.at))), ...); },
                       described<T>::members_);
            return out;
        }
    }

private:
    json::value add_bytes(bytes_view bytes)
    {
        data.insert(data.end(), bytes.begin(), bytes.end());
        return json::value(static_cast<std::uint64_t>(bytes.size()));
    }

    json::value add_document(const config::document& value)
    {
        const auto text = config::to_json(value, false);
        if (!text)
        {
            failed = text.error();
            return json::value(nullptr);
        }
        return add_bytes(as_bytes(*text));
    }
};

// -- reading -----------------------------------------------------------------

/// Reads values from JSON, and takes the bytes they name in order.  What it
/// reads came from another process, so everything is checked.
class reader
{
public:
    explicit reader(bytes_view data) : data_(data) {}

    /// Why a setup was refused, where that is more than a bad message.
    error_code failed;

    /// Every byte was named by a value.
    bool finished() const noexcept { return data_.empty(); }

    /// Reads one value, and says no to anything that is not exactly a `T`.
    template <class T> bool operator()(const json::value& from, T& out)
    {
        // The plain types come first. An enumeration is its number, which has
        // to be one of the listed values.
        if constexpr (std::same_as<T, bool>)
        {
            if (!from.is_bool())
                return false;
            out = from.get_bool();
            return true;
        }
        else if constexpr (std::is_enum_v<T>)
        {
            std::uint64_t number = 0;
            if (!(*this)(from, number) ||
                number >
                    static_cast<std::uint64_t>(std::to_underlying(last_of<T>)))
                return false;
            out = static_cast<T>(number);
            return true;
        }
        else if constexpr (std::integral<T>)
        {
            boost::system::error_code bad;
            const T number = from.to_number<T>(bad);
            // A number with a fraction converts only when it is exact.
            if (bad || from.is_double())
                return false;
            out = number;
            return true;
        }
        else if constexpr (std::same_as<T, std::string>)
        {
            if (!from.is_string() || from.get_string().size() > max_text_size)
                return false;
            out.assign(from.get_string().data(), from.get_string().size());
            return true;
        }
        else if constexpr (is_duration<T>::value)
        {
            std::int64_t count = 0;
            if (!(*this)(from, count))
                return false;
            out = T(count);
            return true;
        }
        else if constexpr (std::same_as<T, time_point>)
        {
            std::chrono::nanoseconds since{0};
            if (!(*this)(from, since))
                return false;
            out = time_point(
                std::chrono::duration_cast<time_point::duration>(since));
            return true;
        }
        // Bytes and setups are not in the JSON: it holds their size, and they
        // follow the message in the same order.
        else if constexpr (std::same_as<T, byte_buffer>)
        {
            const auto bytes = take(from);
            if (!bytes)
                return false;
            out.assign(bytes->begin(), bytes->end());
            return true;
        }
        else if constexpr (std::same_as<T, std::shared_ptr<const byte_buffer>>)
        {
            byte_buffer bytes;
            if (!(*this)(from, bytes))
                return false;
            out = std::make_shared<const byte_buffer>(std::move(bytes));
            return true;
        }
        else if constexpr (std::same_as<T, config::document>)
        {
            const auto bytes = take(from);
            if (!bytes)
                return false;
            auto document = config::from_json(to_string(*bytes));
            if (!document)
            {
                failed = document.error();
                return false;
            }
            out = std::move(*document);
            return true;
        }
        else if constexpr (is_optional<T>::value)
        {
            if (from.is_null())
            {
                out.reset();
                return true;
            }
            return (*this)(from, out.emplace());
        }
        else if constexpr (is_vector<T>::value)
        {
            if (!from.is_array() || from.get_array().size() > max_list_size)
                return false;
            out.clear();
            out.reserve(from.get_array().size());
            for (const json::value& item : from.get_array())
            {
                if (!(*this)(item, out.emplace_back()))
                    return false;
            }
            return true;
        }
        // What is left is a structure whose members are listed above.
        else
        {
            static_assert(has_description<T>);
            if (!from.is_object())
                return false;
            const json::object& object = from.get_object();
            return std::apply(
                [&](const auto&... each)
                {
                    return (read_member(object, each.name, out.*(each.at)) &&
                            ...);
                },
                described<T>::members_);
        }
    }

private:
    template <class T>
    bool read_member(const json::object& object, const char* name, T& out)
    {
        const json::value* const item = object.if_contains(name);
        return item != nullptr && (*this)(*item, out);
    }

    std::optional<bytes_view> take(const json::value& from)
    {
        std::uint64_t size = 0;
        if (!(*this)(from, size) || size > data_.size())
            return std::nullopt;
        const bytes_view out = data_.first(static_cast<std::size_t>(size));
        data_ = data_.subspan(out.size());
        return out;
    }

    bytes_view data_;
};

/// The JSON in `text`, or nothing when it is not JSON or nests too deep.
inline std::optional<json::value> parse(std::string_view text)
{
    json::parse_options options;
    options.max_depth = max_depth;
    boost::system::error_code failed;
    json::value out = json::parse(text, failed, {}, options);
    if (failed)
        return std::nullopt;
    return std::optional<json::value>(std::in_place, std::move(out));
}

} // namespace vss::agent::codec
