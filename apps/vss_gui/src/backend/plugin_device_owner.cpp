//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "backend/plugin_device_owner.hpp"

#include <vss/core/endpoint.hpp>
#include <vss/core/hub.hpp>
#include <vss/ports/serial_transport.hpp>
#include <vss/studio/studio.hpp>

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace vss::gui
{
namespace
{

constexpr std::string_view kSerialScheme = "serial://";

std::optional<std::uint32_t> hex_of(std::string_view text)
{
    std::uint32_t value = 0;
    const char* const begin = text.data();
    const char* const end = begin + text.size();
    const auto [stopped, problem] = std::from_chars(begin, end, value, 16);
    if (text.empty() || problem != std::errc{} || stopped != end)
        return std::nullopt;
    return value;
}

/// The four hexadecimal digits after `mark` in a Windows id.
std::optional<std::uint32_t> number_after(std::string_view id,
                                          std::string_view mark)
{
    const auto at = id.find(mark);
    if (at == std::string_view::npos || id.size() < at + mark.size() + 4)
        return std::nullopt;
    return hex_of(id.substr(at + mark.size(), 4));
}

/// `usb:<vendor>:<product>:<serial number>:<interface>:<port>`, with `@` and
/// the socket in place of the serial number where there is none.
void read_linux_identity(std::string_view identity, plugin::listed_device& out)
{
    constexpr std::string_view kMark = "usb:";
    // The vendor, a colon, the product, and the sign after it.
    constexpr std::size_t kNumbers = 4 + 1 + 4;
    if (!identity.starts_with(kMark))
        return;
    identity.remove_prefix(kMark.size());
    if (identity.size() <= kNumbers)
        return;
    out.vid = hex_of(identity.substr(0, 4));
    out.pid = hex_of(identity.substr(5, 4));
    if (identity[kNumbers] != ':')
        return;
    // A serial number can hold colons, so the two last parts are cut off.
    std::string_view serial = identity.substr(kNumbers + 1);
    for (int part = 0; part < 2; ++part)
    {
        const auto colon = serial.rfind(':');
        if (colon == std::string_view::npos)
            return;
        serial = serial.substr(0, colon);
    }
    out.serial = std::string(serial);
}

/// `USB\VID_1A86&PID_55D3\5C84366241`.  Windows makes up the last part of a
/// device without a serial number, and of one interface of a device with
/// several; what it makes up has an `&` in it.  The serial number of a device
/// with several interfaces is in the id of the whole device, `parent`.
void read_windows_identity(std::string_view identity, std::string_view parent,
                           std::string_view hardware_id,
                           plugin::listed_device& out)
{
    for (const std::string_view from : {identity, hardware_id})
    {
        if (!out.vid)
            out.vid = number_after(from, "VID_");
        if (!out.pid)
            out.pid = number_after(from, "PID_");
    }
    const std::string_view whole = parent.empty() ? identity : parent;
    if (!whole.starts_with("USB\\"))
        return;
    const std::string_view last = whole.substr(whole.rfind('\\') + 1);
    if (last.find('&') == std::string_view::npos)
        out.serial = std::string(last);
}

/// A port made from the address of a serial device, which is open or waits to
/// be opened again.
struct device_port
{
    endpoint_id id = 0;
    std::string name;
    std::string path;
};

std::vector<device_port> device_ports(const studio& studio, const hub& hub)
{
    std::vector<device_port> out;
    for (const auto& each : hub.endpoints())
    {
        const auto made = studio.connection(each->id());
        if (!made || !made->uri.starts_with(kSerialScheme))
            continue;
        // A port that is stopped or paused has let go of its device.
        if (studio.port_stopped(each->id()).value_or(false) ||
            studio.port_paused(each->id()).value_or(false))
            continue;
        std::string path = made->uri.substr(kSerialScheme.size());
        path.resize(std::min(path.size(), path.find('?')));
        out.push_back({each->id(), each->name(), std::move(path)});
    }
    return out;
}

} // namespace

plugin::listed_device device_for_plugin(const serial_device_info& device)
{
    plugin::listed_device out;
    out.path = device.path;
    out.description = device.description;
    out.identity = device.identity;
    out.is_virtual = device.virtual_device || device.com0com;
    if (device.identity.starts_with("usb:"))
        read_linux_identity(device.identity, out);
    else
        read_windows_identity(device.identity, device.parent_identity,
                              device.hardware_id, out);
    return out;
}

plugin::host::device_owner
make_device_owner(studio& studio, hub& hub,
                  std::function<std::vector<serial_device_info>()> devices)
{
    plugin::host::device_owner owner;
    owner.list = [&studio, &hub, devices = std::move(devices)]
    {
        const std::vector<serial_device_info> present = devices();
        std::vector<plugin::listed_device> out;
        out.reserve(present.size());
        for (const serial_device_info& each : present)
            out.push_back(device_for_plugin(each));
        for (const device_port& port : device_ports(studio, hub))
        {
            // The address can name the device through a link to it.
            const auto known = remember_device(present, port.path);
            for (plugin::listed_device& each : out)
            {
                if (each.path == port.path ||
                    (known && !known->identity.empty() &&
                     known->identity == each.identity))
                    each.held_by = port.name;
            }
        }
        return out;
    };
    owner.open = [](const transport::executor_type& executor,
                    const std::string& path,
                    std::uint32_t baud) -> result<std::shared_ptr<transport>>
    {
        serial_settings settings;
        settings.baud_rate = baud;
        // So that the session can change the speed of the open device.
        settings.follow_program = true;
        error_code ec;
        auto made = std::make_shared<serial_transport>(
            executor, std::string(kSerialScheme) + path, settings, ec);
        if (ec)
            return ec;
        return std::shared_ptr<transport>(std::move(made));
    };
    owner.stop_port = [&studio, &hub](const std::string& name) -> result<void>
    {
        const auto port = hub.find_endpoint(std::string_view(name));
        if (!port)
            return make_error_code(errc::not_found);
        return studio.stop_port(port->id());
    };
    owner.start_port = [&studio, &hub](const std::string& name)
    {
        // A port that was deleted in the meantime is not started, and one
        // that can't open shows its own error in the window.
        if (const auto port = hub.find_endpoint(std::string_view(name)))
            static_cast<void>(studio.start_port(port->id()));
    };
    return owner;
}

} // namespace vss::gui
