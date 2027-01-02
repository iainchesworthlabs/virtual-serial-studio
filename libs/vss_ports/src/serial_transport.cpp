//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "platform/dead_peer_platform.hpp"
#include "platform/native_lines_platform.hpp"
#include "platform/prompt_ack_platform.hpp"

#include <vss/core/profile.hpp>
#include <vss/ports/listen_transport.hpp>
#include <vss/ports/native_lines.hpp>
#include <vss/ports/serial_transport.hpp>
#include <vss/trace/recorder.hpp>

#include <boost/asio/bind_executor.hpp>
#include <boost/asio/error.hpp>
#include <boost/asio/post.hpp>
#include <boost/virtual_serial.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <type_traits>
#include <utility>

namespace vss {
namespace vs = boost::virtual_serial;
namespace {

/// A serial option of Asio that also says what DTR and RTS are, so that
/// applying it does not move them (#detail::platform_store_lines).
template <class Option> struct with_lines
{
    Option option;
    bool dtr = true;
    bool rts = true;

    template <class Storage>
    void store(Storage& storage, boost::system::error_code& ec) const
    {
        option.store(storage, ec);
        if (!ec)
            detail::platform_store_lines(&storage, dtr, rts);
    }
};

/// Opens a real port with DTR first and RTS after it.  Asio raises both with
/// one call, and a driver may then raise RTS first.  RTS without DTR is the
/// reset of an ESP32 board.
vs::any_serial_port open_device(const boost::asio::any_io_executor& executor,
                                const vs::serial_config& configuration,
                                boost::system::error_code& ec)
{
    using boost::asio::serial_port_base;

    auto device = std::make_shared<vs::physical_port>(executor);
    device->native_port().open(configuration.target, ec);
    if (!ec)
    {
        // Asio opened the port with both lines low.  This raises DTR alone,
        // and the settings that follow keep it.  A device that refuses says so
        // again when it gets its settings.
        boost::system::error_code ignored;
        device->native_port().set_option(
            with_lines<serial_port_base::baud_rate>{
                serial_port_base::baud_rate(configuration.baud_rate), true,
                false},
            ignored);
        device->apply_options(configuration, ec);
    }
    if (ec)
    {
        boost::system::error_code ignored;
        device->close(ignored);
        return vs::any_serial_port(executor);
    }
    detail::platform_read_promptly(device->native_handle());
    return vs::any_serial_port(executor, std::move(device));
}

/// Opens a device through the serial library and records the call.  The
/// library makes several operating system calls inside `make_serial_port`
/// (CreateFile, then the line settings), and the error it returns is the raw
/// code of whichever failed; the recorder keeps that code with the target and
/// the baud rate asked for.
template <class Executor, class Configuration>
auto traced_open(const Executor& executor, const Configuration& configuration,
                 boost::system::error_code& ec)
{
    std::string args = configuration.target;
    args += " baud=" + std::to_string(configuration.baud_rate);
    trace::call_scope scope("serial.open", 0, args);
    auto port = configuration.backend == vs::backend_kind::physical
                    ? open_device(executor, configuration, ec)
                    : vs::make_serial_port(executor, configuration, ec);
    scope.finish(ec);
    return port;
}

endpoint_kind map_kind(vs::backend_kind kind) noexcept
{
    switch (kind)
    {
    case vs::backend_kind::physical: return endpoint_kind::physical;
    case vs::backend_kind::mock: return endpoint_kind::mock;
    case vs::backend_kind::rfc2217: return endpoint_kind::rfc2217;
    case vs::backend_kind::tcp: return endpoint_kind::tcp;
    case vs::backend_kind::udp: return endpoint_kind::udp;
    }
    return endpoint_kind::physical;
}

/// A network client does not set the serial settings of the server's port: the
/// port belongs to the server, which has the device, and the client asks what
/// they are (RFC 2217 SET-BAUDRATE and the others, with the value zero).  A
/// URI that says `settings=own` keeps the old behaviour of setting them.
bool takes_device_settings(const vs::serial_config& configuration,
                           const std::string& uri) noexcept
{
    return configuration.backend == vs::backend_kind::rfc2217 &&
           uri.find("settings=own") == std::string::npos;
}

parity_mode from_vs(vs::parity_mode value) noexcept
{
    switch (value)
    {
    case vs::parity_mode::none: return parity_mode::none;
    case vs::parity_mode::odd: return parity_mode::odd;
    case vs::parity_mode::even: return parity_mode::even;
    case vs::parity_mode::mark: return parity_mode::mark;
    case vs::parity_mode::space: return parity_mode::space;
    }
    return parity_mode::none;
}

stop_bits_mode from_vs(vs::stop_bits_mode value) noexcept
{
    switch (value)
    {
    case vs::stop_bits_mode::one: return stop_bits_mode::one;
    case vs::stop_bits_mode::one_point_five:
        return stop_bits_mode::one_point_five;
    case vs::stop_bits_mode::two: return stop_bits_mode::two;
    }
    return stop_bits_mode::one;
}

flow_control_mode from_vs(vs::flow_control_mode value) noexcept
{
    switch (value)
    {
    case vs::flow_control_mode::none:
        return flow_control_mode::none;
    case vs::flow_control_mode::software:
        return flow_control_mode::software;
    case vs::flow_control_mode::hardware:
        return flow_control_mode::hardware;
    }
    return flow_control_mode::none;
}

vs::parity_mode to_vs(parity_mode value) noexcept
{
    switch (value)
    {
    case parity_mode::none: return vs::parity_mode::none;
    case parity_mode::odd: return vs::parity_mode::odd;
    case parity_mode::even: return vs::parity_mode::even;
    case parity_mode::mark: return vs::parity_mode::mark;
    case parity_mode::space: return vs::parity_mode::space;
    }
    return vs::parity_mode::none;
}

vs::stop_bits_mode to_vs(stop_bits_mode value) noexcept
{
    switch (value)
    {
    case stop_bits_mode::one: return vs::stop_bits_mode::one;
    case stop_bits_mode::one_point_five: return vs::stop_bits_mode::one_point_five;
    case stop_bits_mode::two: return vs::stop_bits_mode::two;
    }
    return vs::stop_bits_mode::one;
}

vs::flow_control_mode to_vs(flow_control_mode value) noexcept
{
    switch (value)
    {
    case flow_control_mode::none: return vs::flow_control_mode::none;
    case flow_control_mode::software: return vs::flow_control_mode::software;
    case flow_control_mode::hardware: return vs::flow_control_mode::hardware;
    }
    return vs::flow_control_mode::none;
}

/// Gives a read the next thing the decoder has: data, or a break as the error
/// the serial library uses for one.
void complete_from(break_mark_decoder& decoder,
                   boost::asio::mutable_buffer buffer,
                   const transport::io_handler& handler)
{
    const auto next = decoder.read(
        {static_cast<std::uint8_t*>(buffer.data()), buffer.size()});
    handler(next.is_break ? boost::system::error_code(
                                vs::make_error_code(vs::error::break_detected))
                          : boost::system::error_code{},
            next.count);
}

} // namespace

struct serial_transport::marked_input
{
    explicit marked_input(break_mark_format format) : decoder(format) {}

    break_mark_decoder decoder;
    std::array<std::uint8_t, 4096> raw{};
};

vs::serial_config to_serial_config(const serial_settings& settings)
{
    vs::serial_config config;
    config.baud_rate = settings.baud_rate;
    config.data_bits = settings.data_bits;
    config.parity = to_vs(settings.parity);
    config.stop_bits = to_vs(settings.stop_bits);
    config.flow_control = to_vs(settings.flow_control);
    config.read_timeout = settings.read_timeout;
    config.write_timeout = settings.write_timeout;
    config.exclusive = settings.exclusive;
    return config;
}

result<serial_settings> settings_from_uri(std::string_view uri)
{
    boost::system::error_code ec;
    const auto configuration = vs::parse_uri(std::string(uri), ec);
    if (ec)
        return ec;
    serial_settings settings;
    settings.baud_rate = configuration.baud_rate;
    settings.data_bits = configuration.data_bits;
    settings.parity = from_vs(configuration.parity);
    settings.stop_bits = from_vs(configuration.stop_bits);
    settings.flow_control = from_vs(configuration.flow_control);
    settings.read_timeout = configuration.read_timeout;
    settings.write_timeout = configuration.write_timeout;
    settings.exclusive = configuration.exclusive;
    return settings;
}

result<endpoint_kind> classify_uri(std::string_view uri)
{
    VSS_PROFILE_ZONE("ports.serial.classify_uri");
    if (is_listen_uri(uri))
    {
        const auto address = parse_listen_uri(uri);
        if (!address)
            return address.error();
        switch (address->protocol)
        {
        case listen_protocol::tcp:
            return endpoint_kind::tcp;
        case listen_protocol::rfc2217:
            return endpoint_kind::rfc2217;
        case listen_protocol::udp:
            break;
        }
        return endpoint_kind::udp;
    }

    boost::system::error_code ec;
    const auto configuration = vs::parse_uri(std::string(uri), ec);
    if (ec)
        return ec;
    if (configuration.target.empty() && configuration.backend != vs::backend_kind::mock)
        return make_error_code(errc::invalid_uri);
    return map_kind(configuration.backend);
}

serial_transport::serial_transport(const executor_type& executor,
                                   std::string uri, error_code& ec)
    : executor_(executor)
    , uri_(std::move(uri))
{
    VSS_PROFILE_ZONE_NAMED(zone, "ports.serial.open");
    if (zone.active())
        zone.text(uri_);
    boost::system::error_code parse_ec;
    auto configuration = vs::parse_uri(uri_, parse_ec);
    if (parse_ec)
    {
        ec = parse_ec;
        return;
    }

    configuration.device_settings = takes_device_settings(configuration, uri_);
    kind_ = map_kind(configuration.backend);
    target_ = configuration.target;
    settings_.baud_rate = configuration.baud_rate;
    settings_.data_bits = configuration.data_bits;
    settings_.read_timeout = configuration.read_timeout;
    settings_.write_timeout = configuration.write_timeout;
    settings_.exclusive = configuration.exclusive;

    auto port = traced_open(executor_, configuration, parse_ec);
    if (parse_ec)
    {
        ec = parse_ec;
        return;
    }

    port_ = std::make_unique<vs::any_serial_port>(std::move(port));
    // A server that loses its power or its cable says nothing, and a client
    // that only reads would wait for hours. Without this the port still works.
    if (kind_ == endpoint_kind::tcp)
    {
        const auto handle = static_cast<std::uintptr_t>(port_->native_handle());
        static_cast<void>(detail::platform_detect_dead_peer(handle));
        detail::platform_ack_promptly(handle);
    }
    lines_.set(control_line::dtr, true);
    lines_.set(control_line::rts, true);
    watch_for_breaks();
}

serial_transport::serial_transport(const executor_type& executor,
                                   std::string uri,
                                   const serial_settings& settings,
                                   error_code& ec)
    : executor_(executor)
    , uri_(std::move(uri))
{
    VSS_PROFILE_ZONE_NAMED(zone, "ports.serial.open");
    if (zone.active())
        zone.text(uri_);
    if (const error_code invalid = validate(settings))
    {
        ec = invalid;
        return;
    }

    boost::system::error_code parse_ec;
    auto configuration = vs::parse_uri(uri_, parse_ec);
    if (parse_ec)
    {
        ec = parse_ec;
        return;
    }

    configuration.device_settings = takes_device_settings(configuration, uri_);
    if (!configuration.device_settings)
    {
        configuration.baud_rate = settings.baud_rate;
        configuration.data_bits = settings.data_bits;
        configuration.parity = to_vs(settings.parity);
        configuration.stop_bits = to_vs(settings.stop_bits);
        configuration.flow_control = to_vs(settings.flow_control);
    }
    configuration.read_timeout = settings.read_timeout;
    configuration.write_timeout = settings.write_timeout;
    configuration.exclusive = settings.exclusive;

    kind_ = map_kind(configuration.backend);
    target_ = configuration.target;
    settings_ = settings;

    auto port = traced_open(executor_, configuration, parse_ec);
    if (parse_ec)
    {
        ec = parse_ec;
        return;
    }

    port_ = std::make_unique<vs::any_serial_port>(std::move(port));
    // A server that loses its power or its cable says nothing, and a client
    // that only reads would wait for hours. Without this the port still works.
    if (kind_ == endpoint_kind::tcp)
    {
        const auto handle = static_cast<std::uintptr_t>(port_->native_handle());
        static_cast<void>(detail::platform_detect_dead_peer(handle));
        detail::platform_ack_promptly(handle);
    }
    lines_.set(control_line::dtr, true);
    lines_.set(control_line::rts, true);
    watch_for_breaks();
}

serial_transport::serial_transport(
    const executor_type& executor,
    std::unique_ptr<vs::any_serial_port> port, std::string uri,
    endpoint_kind kind, vs::mock_port* mock)
    : executor_(executor)
    , port_(std::move(port))
    , uri_(std::move(uri))
    , kind_(kind)
    , mock_(mock)
{
    lines_.set(control_line::dtr, true);
    lines_.set(control_line::rts, true);
}

std::shared_ptr<serial_transport> serial_transport::make_mock(
    const executor_type& executor, const serial_settings& settings,
    const std::string& target, error_code& ec)
{
    VSS_PROFILE_ZONE("ports.serial.make_mock");
    if (const error_code invalid = validate(settings))
    {
        ec = invalid;
        return nullptr;
    }

    auto configuration = to_serial_config(settings);
    configuration.backend = vs::backend_kind::mock;
    configuration.target = target;

    auto fixture = vs::make_mock_port(executor, configuration);
    auto port = std::make_unique<vs::any_serial_port>(executor, fixture);

    boost::system::error_code open_ec;
    port->open(target, open_ec);
    if (open_ec)
    {
        ec = open_ec;
        return nullptr;
    }

    auto self = std::shared_ptr<serial_transport>(new serial_transport(
        executor, std::move(port), "mock://" + target, endpoint_kind::mock,
        fixture.get()));
    self->target_ = target;
    self->settings_ = settings;
    return self;
}

serial_transport::~serial_transport()
{
    alive_->store(false);
    // Destroying the timer cancels its wait, and cannot throw as cancel can.
    break_timer_.reset();
    if (port_)
    {
        boost::system::error_code ignored;
        port_->close(ignored);
    }
}

std::string serial_transport::describe() const
{
    std::string out = to_string(kind_);
    if (!target_.empty())
        out += " " + target_;
    out += " (" + to_label(settings_) + ")";
    return out;
}

std::string serial_transport::public_path() const
{
    return target_;
}

bool serial_transport::is_open() const
{
    return port_ && port_->is_open();
}

void serial_transport::async_read_some(boost::asio::mutable_buffer buffer,
                                       io_handler handler)
{
    VSS_PROFILE_ZONE("ports.serial.arm_read");
    if (!port_)
    {
        boost::asio::post(executor_, [handler] {
            handler(make_error_code(errc::not_open), 0);
        });
        return;
    }
    if (marked_)
    {
        async_read_marked(buffer, std::move(handler));
        return;
    }
    if (kind_ == endpoint_kind::tcp)
        detail::platform_keep_ack_prompt(
            static_cast<std::uintptr_t>(port_->native_handle()));
    // Pass the handler through untouched: the serial library completes it on
    // the handler's associated executor, which is the endpoint's strand.
    port_->async_read_some(buffer, std::move(handler));
}

void serial_transport::async_read_marked(boost::asio::mutable_buffer buffer,
                                         io_handler handler)
{
    // What the last read of the device held, after its first break or past the
    // end of the caller's buffer.
    if (marked_->decoder.ready())
    {
        boost::asio::post(
            executor_, [marked = marked_, buffer, handler = std::move(handler)]
            { complete_from(marked->decoder, buffer, handler); });
        return;
    }
    port_->async_read_some(
        boost::asio::buffer(marked_->raw),
        [marked = marked_, buffer, handler = std::move(handler)](
            boost::system::error_code ec, std::size_t count)
        {
            if (ec)
            {
                handler(ec, 0);
                return;
            }
            marked->decoder.feed({marked->raw.data(), count});
            // Part of a mark, or a change of the modem lines, is a read with
            // no bytes: the endpoint re-reads the lines and reads on.
            if (!marked->decoder.ready())
            {
                handler({}, 0);
                return;
            }
            complete_from(marked->decoder, buffer, handler);
        });
}

void serial_transport::watch_for_breaks()
{
    if (kind_ != endpoint_kind::physical || !port_ ||
        port_->native_handle() == 0)
        return;
    if (const auto format = native::mark_breaks(port_->native_handle()))
        marked_ = std::make_shared<marked_input>(*format);
}

void serial_transport::stop_watching_for_breaks()
{
    if (!marked_ || !port_ || !port_->is_open())
        return;
    // The port is closing, so a driver that refuses changes nothing.
    static_cast<void>(native::unmark_breaks(port_->native_handle()));
}

void serial_transport::set_notice_sink(notice_sink sink)
{
    if (sink && kind_ == endpoint_kind::physical && port_ &&
        port_->native_handle() != 0 && !marked_)
        sink("this port's driver does not report breaks");
    std::lock_guard lock(follow_mutex_);
    notices_ = std::move(sink);
}

void serial_transport::async_write_some(boost::asio::const_buffer buffer,
                                        io_handler handler)
{
    VSS_PROFILE_ZONE("ports.serial.arm_write");
    if (!port_)
    {
        boost::asio::post(executor_, [handler] {
            handler(make_error_code(errc::not_open), 0);
        });
        return;
    }
    port_->async_write_some(buffer, std::move(handler));
}

bool serial_transport::can_deliver_break() const noexcept
{
    if (kind_ == endpoint_kind::mock)
        return true;
    return kind_ == endpoint_kind::physical && port_ &&
           port_->native_handle() != 0 && native::supported();
}

bool serial_transport::is_break_error(
    boost::system::error_code ec) const noexcept
{
    // A fixture stops on a fault (see is_line_error); the fault injection
    // makes a break item and not an error.
    return kind_ != endpoint_kind::mock &&
           ec.category() == vs::error_category() &&
           static_cast<vs::error>(ec.value()) == vs::error::break_detected;
}

void serial_transport::async_write_break(const line_break& item,
                                         io_handler handler)
{
    const auto finish = [this](io_handler done, boost::system::error_code ec)
    {
        boost::asio::post(executor_,
                          [done = std::move(done), ec] { done(ec, 0); });
    };
    if (kind_ != endpoint_kind::physical)
    {
        finish(std::move(handler), {});
        return;
    }
    VSS_PROFILE_ZONE("ports.serial.write_break");
    const std::intptr_t handle = port_ ? port_->native_handle() : 0;
    if (handle == 0)
    {
        finish(std::move(handler), make_error_code(errc::not_open));
        return;
    }

    // The line is held low from the `begin` to the `end`.  A `complete` item
    // is both, with a timer for its length in between.
    if (item.phase != break_phase::complete)
    {
        const auto done =
            native::set_break(handle, item.phase == break_phase::begin);
        finish(std::move(handler),
               done ? boost::system::error_code{} : done.error());
        return;
    }
    if (const auto started = native::set_break(handle, true); !started)
    {
        finish(std::move(handler), started.error());
        return;
    }
    break_timer_.emplace(executor_, item.duration);
    break_timer_->async_wait(
        [this, alive = alive_, handle,
         handler = std::move(handler)](boost::system::error_code waited) mutable
        {
            if (!alive->load())
                return;
            if (!port_ || !port_->is_open())
            {
                handler(boost::asio::error::operation_aborted, 0);
                return;
            }
            // A cancelled timer still ends the break.
            const auto cleared = native::set_break(handle, false);
            handler(cleared ? waited : cleared.error(), 0);
        });
}

void serial_transport::close()
{
    if (!port_)
        return;
    VSS_PROFILE_ZONE("ports.serial.close");
    stop_watching_for_breaks();
    boost::system::error_code closed;
    trace::call_scope scope("serial.close", 0, target_);
    port_->close(closed);
    scope.finish(closed);
}

bool serial_transport::is_line_error(boost::system::error_code ec) const noexcept
{
    // A fixture stops on a fault: that is what it is for.
    if (kind_ == endpoint_kind::mock || ec.category() != vs::error_category())
        return false;
    switch (static_cast<vs::error>(ec.value()))
    {
    case vs::error::framing_error:
    case vs::error::parity_error:
    case vs::error::overrun:
    case vs::error::break_detected:
        return true;
    default:
        return false;
    }
}

bool serial_transport::follows_peer_format() const noexcept
{
    return kind_ == endpoint_kind::physical && settings_.follow_program;
}

void serial_transport::apply_peer_format(const line_format& format)
{
    if (!follows_peer_format() || !port_ || !port_->is_open())
        return;
    VSS_PROFILE_ZONE("ports.serial.follow_format");

    notice_sink notice;
    line_format wanted = format_of(settings_);
    {
        std::lock_guard lock(follow_mutex_);
        notice = notices_;
        if (followed_)
            wanted = *followed_;
    }
    const line_format before = wanted;
    if (format.baud_rate != 0)
        wanted.baud_rate = format.baud_rate;
    if (format.framing_known)
    {
        wanted.data_bits = format.data_bits;
        wanted.parity = format.parity;
        wanted.stop_bits = format.stop_bits;
    }

    // Asio cannot set mark or space parity and would leave parity off, which
    // is not what the program asked for.
    boost::system::error_code failed;
    if (wanted != before)
    {
        if (wanted.parity == parity_mode::mark ||
            wanted.parity == parity_mode::space)
            failed = make_error_code(errc::unsupported);
        else
            failed = set_device_format(wanted);
        if (failed)
            static_cast<void>(set_device_format(before));
        // Setting the parity turns the marks off again.
        if (marked_)
            static_cast<void>(native::mark_breaks(port_->native_handle()));
    }
    if (!failed)
    {
        std::lock_guard lock(follow_mutex_);
        followed_ = wanted;
    }
    if (!notice || wanted == before)
        return;
    if (failed)
        notice("the program asked for " + to_label(wanted) +
               ", which the device refused (" + failed.message() +
               "); it stays at " + to_label(before));
    else
        notice("the device now runs at " + to_label(wanted) +
               ", as the program asked");
}

boost::system::error_code
serial_transport::set_device_format(const line_format& format)
{
    using base = boost::asio::serial_port_base;
    boost::system::error_code ec;
    auto* device = vs::backend_cast<vs::physical_port>(*port_);
    if (device == nullptr)
        return make_error_code(errc::unsupported);
    // The lines stay as the program or the user set them.
    const auto apply = [&](const auto& option)
    {
        if (!ec)
            device->native_port().set_option(
                with_lines<std::decay_t<decltype(option)>>{
                    option, lines_.test(control_line::dtr),
                    lines_.test(control_line::rts)},
                ec);
    };
    apply(base::baud_rate(format.baud_rate));
    apply(base::character_size(format.data_bits));
    apply(base::parity(format.parity == parity_mode::odd ? base::parity::odd
                       : format.parity == parity_mode::even
                           ? base::parity::even
                           : base::parity::none));
    apply(base::stop_bits(format.stop_bits == stop_bits_mode::two
                              ? base::stop_bits::two
                          : format.stop_bits == stop_bits_mode::one_point_five
                              ? base::stop_bits::onepointfive
                              : base::stop_bits::one));
    return ec;
}

std::optional<line_format> serial_transport::peer_format() const
{
    if (kind_ == endpoint_kind::physical)
    {
        std::lock_guard lock(follow_mutex_);
        return followed_;
    }
    if (kind_ != endpoint_kind::rfc2217 || !port_)
        return std::nullopt;
    auto* backend = vs::backend_cast<vs::rfc2217_port>(*port_);
    if (backend == nullptr)
        return std::nullopt;
    const vs::serial_config options = backend->options();
    // Only what the server said: before its answers, or when Studio set the
    // settings itself, the transport does not know what the device has.
    if (!options.device_settings || !backend->settings_known())
        return std::nullopt;
    line_format format;
    format.baud_rate = options.baud_rate;
    format.data_bits = options.data_bits;
    format.parity = from_vs(options.parity);
    format.stop_bits = from_vs(options.stop_bits);
    return format;
}

void serial_transport::cancel()
{
    if (!port_)
        return;
    boost::system::error_code ignored;
    port_->cancel(ignored);
}

bool serial_transport::supports_control_lines() const noexcept
{
    // A real serial device drives its lines through the driver, which needs an
    // open handle: handle nought means there is nothing to write to.
    if (kind_ == endpoint_kind::physical)
        return port_ && port_->native_handle() != 0 && native::supported();
    // A mock port has no driver to ask, but it has a far side: the fixture of a
    // plugin sets DTR and RTS there, and the hub carries them across the link to
    // whatever is on the port.  The pair is kept here, so a byte pipe (tcp, udp)
    // with no far side still says it has no lines.
    return mock_ != nullptr;
}

void serial_transport::set_control_line(control_line line, bool state)
{
    if (!supports_control_lines())
        return;
    VSS_PROFILE_ZONE("ports.serial.set_line");
    // The mock has no driver to write to: the line is kept, and the hub routes
    // it to the far side of the link.
    if (kind_ != endpoint_kind::physical)
    {
        lines_.set(line, state);
        return;
    }
    if (const auto written = native::write_line(port_->native_handle(), line, state);
        !written)
        return;

    lines_.set(line, state);
    if (line == control_line::rts)
        detail::platform_announce_rts(port_->native_handle(),
                                      lines_.test(control_line::dtr));
}

control_lines serial_transport::lines() const
{
    return lines_;
}

void serial_transport::refresh_lines()
{
    // Only a real device is polled.  A mock has nothing to ask: its own DTR and
    // RTS were set through #set_control_line, and the inputs its far side shows
    // arrive through #set_peer_inputs, which the endpoint keeps on its own copy.
    // Polling here would copy the pair over that merge and lose the inputs.
    if (kind_ != endpoint_kind::physical || !port_)
        return;
    VSS_PROFILE_ZONE("ports.serial.refresh_lines");

    const auto status = native::read_modem_status(port_->native_handle());
    if (!status)
        return;

    lines_.set(control_line::cts, status->cts);
    lines_.set(control_line::dsr, status->dsr);
    lines_.set(control_line::dcd, status->dcd);
    lines_.set(control_line::ri, status->ri);
}

} // namespace vss
