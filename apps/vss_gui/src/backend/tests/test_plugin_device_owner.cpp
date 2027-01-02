//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the window does for a plugin that uses a serial device by itself: the
// list it is given, and the port that gives its device up for a while.
//

#include "backend/plugin_device_owner.hpp"

#include <vss/ports/virtual_port.hpp>
#include <vss/studio/studio.hpp>

#include "test_framework.hpp"

#include <boost/asio/io_context.hpp>

#include <string>
#include <vector>

using namespace vss::gui;

namespace
{

vss::serial_device_info usb_device(const std::string& path,
                                   const std::string& identity,
                                   const std::string& hardware_id = {})
{
    vss::serial_device_info out;
    out.path = path;
    out.description = "A board";
    out.identity = identity;
    out.hardware_id = hardware_id;
    return out;
}

} // namespace

TEST_CASE("plugin devices: the USB numbers and the serial number are read")
{
    const auto adapter = device_for_plugin(
        usb_device("COM11", "USB\\VID_1A86&PID_55D3\\0123456789"));
    REQUIRE_EQ(adapter.path, std::string("COM11"));
    REQUIRE_EQ(adapter.vid.value_or(0), 0x1A86u);
    REQUIRE_EQ(adapter.pid.value_or(0), 0x55D3u);
    REQUIRE_EQ(adapter.serial, std::string("0123456789"));

    // Windows makes up the last part where there is no serial number.
    const auto bare = device_for_plugin(
        usb_device("COM14", "USB\\VID_1A86&PID_7523\\5&2A&0&3"));
    REQUIRE_EQ(bare.pid.value_or(0), 0x7523u);
    REQUIRE(bare.serial.empty());

    // One interface of a device with several, such as the USB port in an
    // ESP32-S3: the serial number is in the id of the whole device.
    auto part =
        usb_device("COM16", "USB\\VID_303A&PID_1001&MI_00\\8&1A&0&0000");
    REQUIRE(device_for_plugin(part).serial.empty());
    part.parent_identity = "USB\\VID_303A&PID_1001\\02:00:00:00:00:01";
    REQUIRE_EQ(device_for_plugin(part).pid.value_or(0), 0x1001u);
    REQUIRE_EQ(device_for_plugin(part).serial,
               std::string("02:00:00:00:00:01"));
    part.parent_identity = "USB\\VID_303A&PID_1001\\7&2B&0&2";
    REQUIRE(device_for_plugin(part).serial.empty());

    const auto ftdi = device_for_plugin(
        usb_device("COM5", "FTDIBUS\\VID_0403+PID_6001+A1B2C3A\\0000"));
    REQUIRE_EQ(ftdi.vid.value_or(0), 0x0403u);
    REQUIRE(ftdi.serial.empty());

    // The serial number of a board with its own USB port is its address.
    const auto linux_board = device_for_plugin(
        usb_device("/dev/ttyACM0", "usb:303a:1001:02:00:00:00:00:01:00:"));
    REQUIRE_EQ(linux_board.vid.value_or(0), 0x303Au);
    REQUIRE_EQ(linux_board.pid.value_or(0), 0x1001u);
    REQUIRE_EQ(linux_board.serial, std::string("02:00:00:00:00:01"));

    const auto socket =
        device_for_plugin(usb_device("/dev/ttyUSB0", "usb:1a86:7523@1-2:00:"));
    REQUIRE_EQ(socket.pid.value_or(0), 0x7523u);
    REQUIRE(socket.serial.empty());

    const auto board_uart =
        device_for_plugin(usb_device("COM1", "ACPI\\PNP0501\\0"));
    REQUIRE(!board_uart.vid.has_value());
    REQUIRE(board_uart.serial.empty());
    const auto damaged = device_for_plugin(usb_device("x", "usb:1a"));
    REQUIRE(!damaged.vid.has_value());
}

TEST_CASE("plugin devices: a port gives its device up and has it back")
{
    boost::asio::io_context io;
    if (!vss::supports(vss::virtual_port_kind::pty))
        VSS_SKIP("no pseudo terminal to stand in for a device here");
    const auto made = vss::create_virtual_port(
        io.get_executor(), vss::virtual_port_kind::pty, "board");
    REQUIRE(made);
    const std::string path = made->path;

    vss::studio studio;
    const auto port =
        studio.attach_serial("Board", "serial://" + path + "?baud=9600");
    REQUIRE(port);
    const auto owner = make_device_owner(
        studio, studio.engine(),
        [path]
        {
            return std::vector<vss::serial_device_info>{
                usb_device(path, "usb:1a86:55d3:0123456789:00:"),
                usb_device("/dev/other", "usb:1a86:55d3:9876543210:00:")};
        });

    auto devices = owner.list();
    REQUIRE_EQ(devices.size(), 2u);
    REQUIRE_EQ(devices[0].held_by, std::string("Board"));
    REQUIRE(devices[1].held_by.empty());

    REQUIRE(owner.stop_port("Board"));
    REQUIRE_EQ(studio.port_stopped((*port)->id()).value_or(false), true);
    REQUIRE(owner.list()[0].held_by.empty());
    {
        const auto opened = owner.open(io.get_executor(), path, 115200);
        REQUIRE(opened);
        REQUIRE((*opened)->is_open());
        static_cast<void>((*opened)->close());
    }
    owner.start_port("Board");
    REQUIRE_EQ(studio.port_stopped((*port)->id()).value_or(true), false);
    REQUIRE_EQ(owner.list()[0].held_by, std::string("Board"));

    REQUIRE(!owner.stop_port("No such port"));
    owner.start_port("No such port");
}
