//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

// The messages of device sessions (`device.*`) and chosen files (`file.*`).

#include <vss/plugin/api_device.hpp>
#include <vss/plugin/api_file.hpp>

#include "plugin_api_support.hpp"
#include "test_framework.hpp"

#include <cstddef>
#include <string>

using namespace vss;
using namespace vss::plugin;
using namespace vss::plugin_api_test;

TEST_CASE("plugin api: device messages read back as they were written")
{
    (void)round_trip(device_list_message{}, 1);

    device_list_result_message listed;
    (void)round_trip(listed, 1);
    listed_device device;
    device.path = "/dev/ttyUSB0";
    device.description = "CP2102N";
    device.identity = "usb:10c4:ea60:0001";
    device.vid = 0x10c4;
    device.pid = 0;
    device.serial = "0001";
    device.held_by = "Board";
    listed_device other;
    other.path = "COM9";
    other.is_virtual = true;
    listed.devices = {device, other};
    (void)round_trip(listed, 1);

    device_open_message open;
    open.path = "COM5";
    (void)round_trip(open, 2);
    open.identity = "x";
    open.dtr = false;
    open.rts = true;
    open.take_over = true;
    (void)round_trip(open, 2);

    device_opened_message opened;
    opened.session = 3;
    opened.path = "COM5";
    (void)round_trip(opened, 2);

    device_write_message write;
    write.session = 3;
    write.data = {0x00, 0xff};
    (void)round_trip(write, 4);

    device_data_message data;
    data.session = 3;
    data.line_error = true;
    (void)round_trip(data);
    data.data = {0x0e};
    data.t_ns = 77;
    (void)round_trip(data);

    (void)round_trip(device_ack_message{.session = 3, .bytes = 1});

    device_set_message set;
    set.session = 3;
    (void)round_trip(set, 5);
    set.baud = 921600;
    set.dtr = false;
    set.discard = true;
    (void)round_trip(set, 5);

    device_steps_message steps;
    steps.session = 3;
    steps.steps = {
        device_step{.dtr = false, .rts = true, .baud = {}, .wait_ms = 100},
        device_step{.dtr = {}, .rts = {}, .baud = 115200, .wait_ms = 0}};
    (void)round_trip(steps, 6);

    (void)round_trip(device_reopen_message{.session = 3, .timeout_ms = 1}, 7);
    (void)round_trip(device_close_message{.session = 3}, 8);
    (void)round_trip(device_closed_message{
        .session = 3,
        .code = device_closed_code::taken_back,
        .reason = "taken back"});
}

TEST_CASE("plugin api: device messages have their limits")
{
    require_refused<device_open_message>(
        R"({"op":"device.open","id":1,"path":"","baud":9600})",
        "device.open.path");
    require_refused<device_open_message>(
        R"({"op":"device.open","id":1,"path":"COM1"})", "baud: is required");
    require_refused<device_open_message>(
        R"({"op":"device.open","id":1,"path":"COM1","baud":0})",
        "device.open.baud");
    require_refused<device_write_message>(
        R"({"op":"device.write","id":1,"session":1})", "has a blob of 0 bytes");
    require_refused<device_write_message>(
        R"({"op":"device.write","id":1,"session":1})", "has a blob of",
        byte_buffer(max_device_write + 1));
    require_refused<device_data_message>(
        R"({"op":"device.data","session":1,"t_ns":0})",
        "has a blob of 0 bytes");
    require_refused<device_steps_message>(
        R"({"op":"device.steps","id":1,"session":1,"steps":[]})",
        "must not be empty");
    require_refused<device_steps_message>(
        R"({"op":"device.steps","id":1,"session":1,)"
        R"("steps":[{"wait_ms":6000},{"wait_ms":6000}]})",
        "take longer than allowed");
    require_refused<device_closed_message>(
        R"({"op":"device.closed","session":1,"code":"bored"})",
        "device.closed.code");
    device_steps_message many;
    many.session = 1;
    many.steps.resize(max_device_steps + 1);
    require_not_written(many, 1);
}

TEST_CASE("plugin api: file messages read back, and a name stays in its folder")
{
    file_open_message open;
    open.path = "C:\\jobs\\one";
    open.name = "app v2.bin";
    open.access = file_access::write;
    (void)round_trip(open, 1);
    (void)round_trip(file_opened_message{.file = 1, .size = 0}, 1);
    (void)round_trip(
        file_read_message{.file = 1, .offset = 4096, .size = 1}, 1);
    (void)round_trip(file_data_message{}, 1);
    (void)round_trip(file_data_message{.data = {1, 2}}, 1);
    (void)round_trip(file_write_message{.file = 1, .data = {1}}, 1);
    (void)round_trip(file_close_message{.file = 1, .commit = false}, 1);
    (void)round_trip(file_close_message{.file = 1, .commit = true}, 1);

    for (const char* const name : {"..", ".", "../x", "a/b", "a\\b", "x:y"})
    {
        open.name = name;
        require_not_written(open, 1);
    }
    require_refused<file_read_message>(
        R"({"op":"file.read","id":1,"file":1,"offset":0,"size":524289})",
        "file.read.size");
    require_refused<file_open_message>(
        R"({"op":"file.open","id":1,"path":"/a","access":"both"})",
        "file.open.access");
}
