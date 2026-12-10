//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/plugin/api_engine.hpp>

#include "plugin_api_support.hpp"
#include "test_framework.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <variant>

using namespace vss;
using namespace vss::plugin;
using namespace vss::plugin_api_test;

namespace
{

std::string header_of(const api_message& message)
{
    return std::get<other_message>(message.body).header;
}

byte_buffer bytes_of(std::size_t count)
{
    return byte_buffer(count, std::uint8_t{0x41});
}

} // namespace

TEST_CASE("plugin api: engine.fault names a place and a fault")
{
    engine_fault_message body;
    body.instance = 4;
    body.place = "bus-1";
    body.fault = line_fault::break_signal;
    const auto read = round_trip(body, 6);
    REQUIRE_EQ(read.place, std::string("bus-1"));
    REQUIRE(read.fault == line_fault::break_signal);
    const auto written = encode_as(body, 6);
    REQUIRE(written.has_value());
    REQUIRE_EQ(header_of(written.value()),
               std::string(R"({"op":"engine.fault","id":6,"instance":4,)"
                           R"("place":"bus-1","fault":"break"})"));
    REQUIRE(engine_fault_message::from() == api_side::plugin);
    REQUIRE(engine_fault_message::role() == api_role::request);
}

TEST_CASE("plugin api: engine.fault is refused when it is wrong")
{
    using message_type = engine_fault_message;
    (void)accepted<message_type>(
        R"({"op":"engine.fault","id":1,"instance":1,"place":"a","fault":"parity"})");
    require_refused<message_type>(
        R"({"op":"engine.fault","id":1,"instance":0,"place":"a","fault":"parity"})",
        "engine.fault.instance");
    require_refused<message_type>(
        R"({"op":"engine.fault","id":1,"instance":1,"fault":"parity"})",
        "engine.fault.place: is required");
    require_refused<message_type>(
        R"({"op":"engine.fault","id":1,"instance":1,"place":"","fault":"parity"})",
        "engine.fault.place");
    require_refused<message_type>(
        R"({"op":"engine.fault","id":1,"instance":1,"place":"a","fault":"smoke"})",
        "engine.fault.fault");
    require_refused<message_type>(
        R"({"op":"engine.fault","id":1,"instance":1,"place":"a"})",
        "engine.fault.fault: is required");
    require_refused<message_type>(
        R"({"op":"engine.fault","instance":1,"place":"a","fault":"parity"})",
        "must have an id");
    require_refused<message_type>(
        R"({"op":"engine.fault","id":1,"instance":1,"place":"a","fault":"parity"})",
        "has no bytes", bytes_of(1));
    engine_fault_message long_place;
    long_place.instance = 1;
    long_place.place = std::string(max_api_name + 1, 'p');
    require_not_written(long_place, 1);
}

TEST_CASE("plugin api: engine.lines needs one of the four lines")
{
    engine_lines_message body;
    body.instance = 2;
    body.place = "bus-1";
    body.cts = true;
    body.ri = false;
    const auto read = round_trip(body, 7);
    REQUIRE(read.cts.has_value() && *read.cts);
    REQUIRE(!read.dsr.has_value());
    REQUIRE(read.ri.has_value() && !*read.ri);
    const auto written = encode_as(body, 7);
    REQUIRE(written.has_value());
    REQUIRE_EQ(header_of(written.value()),
               std::string(R"({"op":"engine.lines","id":7,"instance":2,)"
                           R"("place":"bus-1","cts":true,"ri":false})"));

    using message_type = engine_lines_message;
    require_refused<message_type>(
        R"({"op":"engine.lines","id":1,"instance":1,"place":"a"})",
        "needs cts, dsr, dcd or ri");
    require_refused<message_type>(
        R"({"op":"engine.lines","id":1,"instance":1,"place":"a","dcd":1})",
        "engine.lines.dcd");
    engine_lines_message none;
    none.instance = 1;
    none.place = "a";
    require_not_written(none, 1);
}

TEST_CASE("plugin api: engine.write carries bytes in the blob")
{
    engine_write_message body;
    body.instance = 3;
    body.place = "bus-1";
    body.data = bytes_of(max_engine_bytes);
    const auto read = round_trip(body, 8);
    REQUIRE_EQ(read.data.size(), max_engine_bytes);

    using message_type = engine_write_message;
    const std::string header =
        R"({"op":"engine.write","id":1,"instance":1,"place":"a"})";
    (void)accepted<message_type>(header, bytes_of(1));
    require_refused<message_type>(header, "has a blob of 0 bytes");
    require_refused<message_type>(header, "has a blob of 4097 bytes",
                                  bytes_of(max_engine_bytes + 1));
    body.data.clear();
    require_not_written(body, 8);
    body.data = bytes_of(max_engine_bytes + 1);
    require_not_written(body, 8);
}

TEST_CASE("plugin api: engine.slot may carry no bytes")
{
    engine_slot_message body;
    body.instance = 3;
    body.place = "bus-1";
    body.slot = "reading";
    body.data = bytes_of(12);
    const auto read = round_trip(body, 9);
    REQUIRE_EQ(read.slot, std::string("reading"));
    REQUIRE_EQ(read.data.size(), std::size_t{12});

    body.data.clear();
    const auto empty = round_trip(body, 9);
    REQUIRE(empty.data.empty());

    using message_type = engine_slot_message;
    const std::string header =
        R"({"op":"engine.slot","id":1,"instance":1,"place":"a","slot":"s"})";
    (void)accepted<message_type>(header, bytes_of(max_engine_bytes));
    require_refused<message_type>(header, "has a blob of 4097 bytes",
                                  bytes_of(max_engine_bytes + 1));
    require_refused<message_type>(
        R"({"op":"engine.slot","id":1,"instance":1,"place":"a"})",
        "engine.slot.slot: is required");
    require_refused<message_type>(
        R"({"op":"engine.slot","id":1,"instance":1,"place":"a","slot":""})",
        "engine.slot.slot");
    body.slot = std::string(max_slot_name + 1, 's');
    require_not_written(body, 9);
}

TEST_CASE("plugin api: engine.done is the answer with an action number")
{
    engine_done_message body;
    body.action = 9;
    const auto read = round_trip(body, 6);
    REQUIRE_EQ(read.action, std::uint64_t{9});
    const auto written = encode_as(body, 6);
    REQUIRE(written.has_value());
    REQUIRE_EQ(header_of(written.value()),
               std::string(R"({"op":"engine.done","re":6,"action":9})"));
    REQUIRE(engine_done_message::from() == api_side::host);
    REQUIRE(engine_done_message::role() == api_role::answer);

    using message_type = engine_done_message;
    require_refused<message_type>(R"({"op":"engine.done","re":6,"action":0})",
                                  "engine.done.action");
    require_refused<message_type>(R"({"op":"engine.done","re":6})",
                                  "engine.done.action: is required");
    require_refused<message_type>(R"({"op":"engine.done","id":6,"action":1})",
                                  "must have a re");
    require_not_written(engine_done_message{}, 6);
}

TEST_CASE("plugin api: modifier.inject and modifier.fault name a direction")
{
    modifier_inject_message inject;
    inject.instance = 5;
    inject.direction = modifier_direction::b_to_a;
    inject.data = bytes_of(3);
    const auto read = round_trip(inject, 2);
    REQUIRE(read.direction == modifier_direction::b_to_a);
    REQUIRE_EQ(read.data.size(), std::size_t{3});
    inject.data.clear();
    require_not_written(inject, 2);

    modifier_fault_message fault;
    fault.instance = 5;
    fault.direction = modifier_direction::a_to_b;
    fault.fault = line_fault::hang_up;
    const auto fault_read = round_trip(fault, 3);
    REQUIRE(fault_read.fault == line_fault::hang_up);
    const auto written = encode_as(fault, 3);
    REQUIRE(written.has_value());
    REQUIRE_EQ(header_of(written.value()),
               std::string(R"({"op":"modifier.fault","id":3,"instance":5,)"
                           R"("direction":"a_to_b","fault":"hang_up"})"));

    require_refused<modifier_inject_message>(
        R"({"op":"modifier.inject","id":1,"instance":1,"direction":"up"})",
        "modifier.inject.direction", bytes_of(1));
    require_refused<modifier_fault_message>(
        R"({"op":"modifier.fault","id":1,"instance":1,"fault":"parity"})",
        "modifier.fault.direction: is required");
}

TEST_CASE("plugin api: update_rules switches rules of a set")
{
    update_rules_message body;
    body.instance = 3;
    body.place = "bus-1";
    body.rules = {{"arm", true}, {"other", false}};
    const auto read = round_trip(body, 4);
    REQUIRE_EQ(read.rules.size(), std::size_t{2});
    REQUIRE(read.rules[0].enabled);
    REQUIRE(!read.rules[1].enabled);
    REQUIRE(update_rules_message::from() == api_side::plugin);
    REQUIRE(update_rules_message::role() == api_role::request);

    using message_type = update_rules_message;
    const std::string head =
        R"({"op":"update_rules","id":1,"instance":1,"place":"a","rules":)";
    (void)accepted<message_type>(head + R"([{"rule":"x","enabled":true}]})");
    require_refused<message_type>(head + "[]}", "must not be empty");
    require_refused<message_type>(
        head + R"([{"rule":"x","enabled":true},{"rule":"x","enabled":false}]})",
        "is given twice");
    require_refused<message_type>(head + R"([{"rule":"x"}]})", "enabled");
    require_refused<message_type>(head + R"([{"enabled":true}]})", "rule");
    body.rules.clear();
    require_not_written(body, 4);
}
