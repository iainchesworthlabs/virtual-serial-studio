//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What this program does for a plugin that uses a serial device of this
// computer by itself (docs/plugins.md, section 7.11): the list of devices,
// with the port that holds each, the opening, and the stopping and starting
// of a port that gives its device up for a while.
//

#pragma once

#include <vss/plugin/api_device.hpp>
#include <vss/plugin/host/device_point.hpp>
#include <vss/ports/serial_enumeration.hpp>

#include <functional>
#include <vector>

namespace vss
{
class hub;
class studio;
} // namespace vss

namespace vss::gui
{

/// The device as a plugin is told of it: its USB numbers and serial number
/// are read from the identity and the hardware id.  `held_by` is left empty.
vss::plugin::listed_device device_for_plugin(const serial_device_info& device);

/// `hub` is the studio's.  Both must outlive what is returned.  `devices`
/// says what is plugged in.
vss::plugin::host::device_owner make_device_owner(
    vss::studio& studio, vss::hub& hub,
    std::function<std::vector<serial_device_info>()> devices =
        [] { return enumerate_serial_devices(); });

} // namespace vss::gui
