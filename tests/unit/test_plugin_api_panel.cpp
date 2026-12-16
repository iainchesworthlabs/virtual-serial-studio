//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/plugin/api_panel.hpp>
#include <vss/plugin/panel_view.hpp>

#include "plugin_api_support.hpp"
#include "test_framework.hpp"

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

} // namespace

TEST_CASE("plugin api: panel.open and panel.close are written and read")
{
    panel_open_message open;
    open.panel = "recorder";
    (void)round_trip(open);
    const auto written = encode_as(open);
    REQUIRE(written.has_value());
    REQUIRE_EQ(header_of(written.value()),
               std::string(R"({"op":"panel.open","panel":"recorder"})"));

    panel_close_message close;
    close.panel = "recorder";
    (void)round_trip(close);
    REQUIRE_EQ(header_of(encode_as(close).value()),
               std::string(R"({"op":"panel.close","panel":"recorder"})"));

    // Both are notifications: they have no id.
    require_not_written(open, 1);
    require_not_written(close, 1);
    require_refused<panel_open_message>(R"({"op":"panel.open"})",
                                        "panel.open.panel: is required");
    require_refused<panel_open_message>(
        R"({"op":"panel.open","id":1,"panel":"a"})", "is a notification");
    require_refused<panel_open_message>(R"({"op":"panel.open","panel":"A"})",
                                        "panel.open.panel: must be 1 to 64");
    require_refused<panel_open_message>(R"({"op":"panel.open","panel":""})",
                                        "panel.open.panel: must be 1 to 64");
    require_refused<panel_open_message>(R"({"op":"panel.open","panel":7})",
                                        "panel.open.panel: must be a string");
    require_refused<panel_close_message>(
        R"({"op":"panel.close","panel":"a"})", "has no bytes", {1});
    require_refused<panel_close_message>(
        std::string(R"({"op":"panel.close","panel":")") + std::string(65, 'a') +
            R"("})",
        "panel.close.panel: must be 1 to 64");

    open.panel = std::string(64, 'a');
    (void)round_trip(open);
    open.panel.clear();
    require_not_written(open);
}

TEST_CASE("plugin api: panel.state carries the view as an object")
{
    panel_state_message body;
    body.panel = "recorder";
    body.view = R"({"status":"Ready","controls":[]})";
    const auto read = round_trip(body);
    REQUIRE_EQ(read.view, body.view);
    REQUIRE_EQ(header_of(encode_as(body).value()),
               std::string(R"({"op":"panel.state","panel":"recorder",)"
                           R"("view":{"status":"Ready","controls":[]}})"));

    panel_state_message empty;
    empty.panel = "p";
    REQUIRE_EQ(empty.view, std::string("{}"));
    (void)round_trip(empty);

    require_refused<panel_state_message>(R"({"op":"panel.state","panel":"p"})",
                                         "panel.state.view: is required");
    require_refused<panel_state_message>(
        R"({"op":"panel.state","panel":"p","view":[]})",
        "panel.state.view: must be a JSON object");
    require_refused<panel_state_message>(
        R"({"op":"panel.state","panel":"p","view":"{}"})",
        "panel.state.view: must be a JSON object");
    require_refused<panel_state_message>(
        R"({"op":"panel.state","id":3,"panel":"p","view":{}})",
        "is a notification");
    require_refused<panel_state_message>(
        R"({"op":"panel.state","panel":"p","view":{}})", "has no bytes", {9});

    // The codec does not read inside the view: a view with a member that is
    // not listed is the host's to drop, not a bad frame.
    (void)accepted<panel_state_message>(
        R"({"op":"panel.state","panel":"p","view":{"nonsense":true}})");

    // A view with spaces would not read back as itself.
    body.view = R"({"a": 1})";
    require_not_written(body);
    body.view = "[]";
    require_not_written(body);
}

TEST_CASE("plugin api: a view over the limit is not carried")
{
    // The header holds at most 64 KiB, so the view cannot be larger than it.
    panel_state_message body;
    body.panel = "p";
    body.view = R"({"status":")" + std::string(max_header_size, 'v') + R"("})";
    require_not_written(body);
    body.view = R"({"status":")" + std::string(60000, 'v') + R"("})";
    (void)round_trip(body);
}

TEST_CASE("plugin api: panel.event is written and read")
{
    panel_event_message change;
    change.panel = "recorder";
    change.kind = panel_event_kind::change;
    change.item = "places";
    change.value = R"(["COM1","COM2"])";
    (void)round_trip(change);
    REQUIRE_EQ(header_of(encode_as(change).value()),
               std::string(R"({"op":"panel.event","panel":"recorder",)"
                           R"("kind":"change","item":"places",)"
                           R"("value":["COM1","COM2"]})"));

    // Every kind of value.
    for (const std::string_view value :
         {"true", "false", "3", "-4", "5E-1", "\"text\"", "[]", "[\"a\"]"})
    {
        panel_event_message one;
        one.panel = "p";
        one.kind = panel_event_kind::action;
        one.item = "go";
        one.value = std::string(value);
        const auto read = round_trip(one);
        // The text is the writer's: 0.5 is written 5E-1.
        REQUIRE(!read.value.empty());
    }

    panel_event_message select;
    select.panel = "p";
    select.kind = panel_event_kind::select;
    select.item = "recordings";
    select.row = "take 1.jsonl";
    (void)round_trip(select);
    REQUIRE_EQ(header_of(encode_as(select).value()),
               std::string(R"({"op":"panel.event","panel":"p",)"
                           R"("kind":"select","item":"recordings",)"
                           R"("row":"take 1.jsonl"})"));

    for (const panel_event_kind kind :
         {panel_event_kind::change, panel_event_kind::action,
          panel_event_kind::select, panel_event_kind::place})
    {
        panel_event_message one;
        one.panel = "p";
        one.kind = kind;
        one.item = "x";
        REQUIRE(round_trip(one).kind == kind);
    }
    require_not_written(select, 1);
}

TEST_CASE("plugin api: panel.event is refused when it is wrong")
{
    using message_type = panel_event_message;
    const std::string head = R"({"op":"panel.event","panel":"p",)";
    require_refused<message_type>(head + R"("item":"x"})",
                                  "panel.event.kind: is required");
    require_refused<message_type>(head + R"("kind":"press","item":"x"})",
                                  "panel.event.kind: must be change");
    require_refused<message_type>(head + R"("kind":"change"})",
                                  "panel.event.item: is required");
    require_refused<message_type>(head + R"("kind":"change","item":"X"})",
                                  "panel.event.item: must be 1 to 64");
    require_refused<message_type>(
        head + R"("kind":"change","item":"x","value":null})",
        "panel.event.value: must be a boolean");
    require_refused<message_type>(
        head + R"("kind":"change","item":"x","value":{}})",
        "panel.event.value: must be a boolean");
    require_refused<message_type>(
        head + R"("kind":"change","item":"x","value":[1]})",
        "panel.event.value: must be a boolean");
    require_refused<message_type>(
        head + R"("kind":"change","item":"x","value":"a\nb"})",
        "panel.event.value: must be a boolean");
    require_refused<message_type>(
        head + R"("kind":"change","item":"x","value":["a\u0000"]})",
        "panel.event.value: must be a boolean");
    require_refused<message_type>(
        head + R"("kind":"change","item":"x","value":")" +
            std::string(max_panel_event_value, 'v') + R"("})",
        "panel.event.value: is longer than 4096 bytes");
    require_refused<message_type>(
        head + R"("kind":"select","item":"x","row":""})",
        "panel.event.row: must not be empty");
    require_refused<message_type>(
        head + R"("kind":"select","item":"x","row":")" + std::string(129, 'r') +
            R"("})",
        "panel.event.row: is longer than 128");
    require_refused<message_type>(
        R"({"op":"panel.event","id":1,"panel":"p","kind":"change","item":"x"})",
        "is a notification");

    // A value of exactly the limit is carried: two quotes and the text.
    const auto edge = accepted<message_type>(
        head + R"("kind":"change","item":"x","value":")" +
        std::string(max_panel_event_value - 2, 'v') + R"("})");
    REQUIRE_EQ(edge.value.size(), max_panel_event_value);

    panel_event_message body;
    body.panel = "p";
    body.item = "x";
    body.value = R"( 1)";
    require_not_written(body);
    body.value = R"({"a":1})";
    require_not_written(body);
    body.value = "null";
    require_not_written(body);
    body.value = R"(["a\n"])";
    require_not_written(body);
}

TEST_CASE("plugin api: panel.instance is written and read")
{
    panel_instance_message create;
    create.panel = "recorder";
    create.action = panel_instance_action::create;
    create.type = "recorder";
    create.params = R"({"places":"COM1"})";
    (void)round_trip(create, 5);
    REQUIRE_EQ(header_of(encode_as(create, 5).value()),
               std::string(R"({"op":"panel.instance","id":5,)"
                           R"("panel":"recorder","action":"create",)"
                           R"("type":"recorder","params":{"places":"COM1"}})"));

    panel_instance_message stop;
    stop.panel = "recorder";
    stop.action = panel_instance_action::stop;
    stop.type = "recorder";
    (void)round_trip(stop, 6);
    stop.instance = 12;
    (void)round_trip(stop, 6);
    REQUIRE_EQ(header_of(encode_as(stop, 6).value()),
               std::string(R"({"op":"panel.instance","id":6,)"
                           R"("panel":"recorder","action":"stop",)"
                           R"("type":"recorder","instance":12})"));

    // A member that the action does not use is passed over, and is not
    // written: a message that would read back as another is refused.
    const auto loose = accepted<panel_instance_message>(
        R"({"op":"panel.instance","id":1,"panel":"p","action":"stop",)"
        R"("type":"t","params":{"a":1},"instance":3})");
    REQUIRE_EQ(loose.params, std::string("{}"));
    REQUIRE(loose.instance.has_value());
    const auto also = accepted<panel_instance_message>(
        R"({"op":"panel.instance","id":1,"panel":"p","action":"create",)"
        R"("type":"t","instance":3})");
    REQUIRE(!also.instance.has_value());
    create.instance = 3;
    require_not_written(create, 1);
    create.instance.reset();
    stop.params = R"({"a":1})";
    require_not_written(stop, 1);
    require_not_written(create, 0);
}

TEST_CASE("plugin api: panel.instance is refused when it is wrong")
{
    using message_type = panel_instance_message;
    const std::string head = R"({"op":"panel.instance","id":1,)";
    require_refused<message_type>(head + R"("action":"create","type":"t"})",
                                  "panel.instance.panel: is required");
    require_refused<message_type>(head + R"("panel":"p","type":"t"})",
                                  "panel.instance.action: is required");
    require_refused<message_type>(
        head + R"("panel":"p","action":"restart","type":"t"})",
        "panel.instance.action: must be create or stop");
    require_refused<message_type>(head + R"("panel":"p","action":"stop"})",
                                  "panel.instance.type: is required");
    require_refused<message_type>(
        head + R"("panel":"p","action":"create","type":"T"})",
        "panel.instance.type: must be 1 to 64");
    require_refused<message_type>(
        head + R"("panel":"p","action":"create","type":"t","params":[]})",
        "panel.instance.params: must be a JSON object");
    require_refused<message_type>(
        head + R"("panel":"p","action":"stop","type":"t","instance":0})",
        "panel.instance.instance: must be a whole number");
    require_refused<message_type>(
        head + R"("panel":"p","action":"stop","type":"t","instance":"2"})",
        "panel.instance.instance: must be a whole number");
    require_refused<message_type>(
        R"({"op":"panel.instance","panel":"p","action":"stop","type":"t"})",
        "must have an id");
    require_refused<message_type>(
        head + R"("panel":"p","action":"stop","type":"t"})", "has no bytes",
        {1});
}

TEST_CASE("plugin api: the messages of a panel come from the right side")
{
    REQUIRE(panel_open_message::from() == api_side::host);
    REQUIRE(panel_close_message::from() == api_side::host);
    REQUIRE(panel_event_message::from() == api_side::host);
    REQUIRE(panel_state_message::from() == api_side::plugin);
    REQUIRE(panel_instance_message::from() == api_side::plugin);
    REQUIRE(panel_instance_message::role() == api_role::request);
    REQUIRE(panel_state_message::role() == api_role::notification);
}
