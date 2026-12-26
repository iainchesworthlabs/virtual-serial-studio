//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/plugin/panel_view.hpp>

#include "test_framework.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

using namespace vss;
using namespace vss::plugin;

namespace
{

/// The view in `json`, which must be accepted, and which must be written
/// again as text that reads back as an equal view.
panel_view accepted(std::string_view json)
{
    std::string detail = "stale";
    const auto read = parse_panel_view(json, &detail);
    if (read.has_error())
        throw vss_test::failure("refused: " + detail + "\n  view: " +
                                std::string(json.substr(0, 300)));
    REQUIRE_EQ(detail, std::string{});
    const std::string written = to_json(read.value());
    const auto again = parse_panel_view(written, &detail);
    if (again.has_error())
        throw vss_test::failure("what was written is refused: " + detail +
                                "\n  written: " + written.substr(0, 300));
    REQUIRE(again.value() == read.value());
    // And the second writing is the same text.
    REQUIRE_EQ(to_json(again.value()), written);
    return read.value();
}

/// `json` is refused as `bad_request` and the line for the log holds
/// `fragment`.
void refused(std::string_view json, std::string_view fragment)
{
    std::string detail;
    const auto read = parse_panel_view(json, &detail);
    REQUIRE(read.has_error());
    REQUIRE(read.error() == api_errc::bad_request);
    if (detail.find(fragment) == std::string::npos)
        throw vss_test::failure("the detail for " +
                                std::string(json.substr(0, 200)) +
                                "\n  is: " + detail +
                                "\n  expected to hold: " +
                                std::string(fragment));
    // Printable ASCII only, so that it goes into a log as it is.
    for (const char c : detail)
        REQUIRE(c >= 0x20 && c <= 0x7e);
    // The same answer when there is nowhere to put the detail.
    REQUIRE(parse_panel_view(json).has_error());
}

/// A view with one control in it.
std::string with_control(std::string_view control)
{
    return R"({"controls":[)" + std::string(control) + "]}";
}

std::string with_list(std::string_view list)
{
    return R"({"lists":[)" + std::string(list) + "]}";
}

std::string with_action(std::string_view action)
{
    return R"({"actions":[)" + std::string(action) + "]}";
}

std::string repeated(char c, std::size_t count)
{
    return std::string(count, c);
}

} // namespace

TEST_CASE("panel view: an empty view is a view")
{
    const panel_view view = accepted("{}");
    REQUIRE(view.status.empty());
    REQUIRE(view.activity == panel_activity::idle);
    REQUIRE(!view.progress.has_value());
    REQUIRE(view.controls.empty());
    REQUIRE(view.lists.empty());
    REQUIRE(view.notes.empty());
    REQUIRE(view.actions.empty());
    REQUIRE_EQ(to_json(view), std::string("{}"));
    (void)accepted(" { } ");
}

TEST_CASE("panel view: a whole view is read and written")
{
    const panel_view view = accepted(R"({
      "status": "Recording: 2 places",
      "activity": "recording",
      "progress": 0.25,
      "controls": [
        {"id":"name","label":"Name","type":"text","value":"take",
         "max_length":40,"help":"The name of the recording.","group":"Record"},
        {"id":"ring","label":"Ring","type":"bool","value":true,
         "enabled":false,"group":"Record"},
        {"id":"minutes","label":"Minutes","type":"int","value":10,
         "min":1,"max":60,"step":1,"unit":"min"},
        {"id":"scale","label":"Speed","type":"number","value":0.5,
         "min":0.01,"max":100},
        {"id":"mode","label":"Mode","type":"choice","value":"b",
         "options":[{"value":"a","label":"A"},{"value":"b","label":"B"}]},
        {"id":"one","label":"Port","type":"place","value":"COM1",
         "kinds":"port"},
        {"id":"many","label":"Places","type":"places",
         "value":["COM1","link 2"],"kinds":"any"},
        {"id":"folder","label":"Folder","type":"path","value":"C:\\rec",
         "kind":"directory","access":"write"}
      ],
      "lists": [
        {"id":"recordings","label":"Recordings",
         "columns":[{"id":"name","label":"Name"},{"id":"size","label":"Size"}],
         "rows":[{"id":"take 1","cells":["take 1","2 kB"]},
                 {"id":"take 2","cells":["take 2","3 kB"]}],
         "selected":"take 2","empty":"No recordings."}
      ],
      "notes": [
        {"id":"help","label":"Help","text":"One\nTwo\tthree","mono":true}
      ],
      "actions": [
        {"id":"record","label":"Record","role":"primary"},
        {"id":"play","label":"Play","row":"recordings","enabled":false},
        {"id":"delete","label":"Delete","role":"danger","row":"recordings",
         "confirm":"Delete this recording?"},
        {"id":"rename","label":"Rename","role":"quiet","row":"recordings",
         "ask":{"type":"text","label":"New name","value":"take"}},
        {"id":"export","label":"Export","ask":{"type":"path","label":"File",
         "kind":"file","access":"write"}}
      ]
    })");
    REQUIRE_EQ(view.status, std::string("Recording: 2 places"));
    REQUIRE(view.activity == panel_activity::recording);
    REQUIRE(view.progress.has_value());
    if (view.progress)
        REQUIRE(*view.progress == 0.25);
    REQUIRE_EQ(view.controls.size(), std::size_t{8});
    REQUIRE(view.controls[0].type == panel_control_type::text);
    REQUIRE_EQ(view.controls[0].group, std::string("Record"));
    REQUIRE(view.controls[0].max_length == 40u);
    REQUIRE_EQ(std::get<std::string>(view.controls[0].value),
               std::string("take"));
    REQUIRE(!view.controls[1].enabled);
    REQUIRE_EQ(std::get<std::int64_t>(view.controls[2].value),
               std::int64_t{10});
    REQUIRE(view.controls[2].min == 1.0);
    REQUIRE_EQ(view.controls[2].unit, std::string("min"));
    REQUIRE(std::get<double>(view.controls[3].value) == 0.5);
    REQUIRE_EQ(view.controls[4].options.size(), std::size_t{2});
    REQUIRE(view.controls[5].kinds == panel_place_kind::port);
    REQUIRE_EQ(std::get<std::vector<std::string>>(view.controls[6].value),
               (std::vector<std::string>{"COM1", "link 2"}));
    REQUIRE(view.controls[7].kind == path_kind::directory);
    REQUIRE(view.controls[7].access == path_access::write);
    REQUIRE_EQ(view.lists[0].rows.size(), std::size_t{2});
    REQUIRE_EQ(view.lists[0].selected, std::string("take 2"));
    REQUIRE_EQ(view.lists[0].rows[1].cells[1], std::string("3 kB"));
    REQUIRE(view.notes[0].mono);
    REQUIRE_EQ(view.notes[0].text, std::string("One\nTwo\tthree"));
    REQUIRE_EQ(view.actions.size(), std::size_t{5});
    REQUIRE(view.actions[0].role == panel_action_role::primary);
    REQUIRE(!view.actions[1].enabled);
    REQUIRE_EQ(view.actions[1].row_list, std::string("recordings"));
    REQUIRE_EQ(view.actions[2].confirm, std::string("Delete this recording?"));
    REQUIRE(view.actions[3].ask.has_value());
    REQUIRE(view.actions[4].ask.has_value());
    const auto& path_ask = view.actions[4].ask;
    if (path_ask.has_value())
    {
        REQUIRE(path_ask->type == panel_ask_type::path);
        REQUIRE(path_ask->access == path_access::write);
    }
}

TEST_CASE("panel view: what is not a view is refused")
{
    refused("", "view: ");
    refused("[]", "view: must be a JSON object");
    refused("3", "view: must be a JSON object");
    refused("{", "view: ");
    refused(R"({"status":"a","status":"b"})", "view: has a key given twice");
    refused(R"({} {})", "view: ");
    // A view is at most 64 KiB.
    refused(R"({"status":")" + repeated('a', max_panel_view_bytes) + R"("})",
            "view: is longer than 65536 bytes");
}

TEST_CASE("panel view: a member that is not listed is refused")
{
    refused(R"({"title":"x"})", "has the member \"title\"");
    refused(with_control(R"({"id":"a","label":"A","type":"bool","value":true,)"
                         R"("colour":"red"})"),
            "controls[0]: has the member \"colour\"");
    refused(with_action(R"({"id":"a","label":"A","script":"x"})"),
            "actions[0]: has the member \"script\"");
    refused(with_list(R"({"id":"l","label":"L","columns":[{"id":"c",)"
                      R"("label":"C","width":3}],"rows":[]})"),
            "columns[0]: has the member");
    refused(R"({"notes":[{"id":"n","label":"N","text":"t","html":"<b>"}]})",
            "notes[0]: has the member \"html\"");
    // The name that is quoted is cut and made safe.
    refused(R"({"a-very-long-name-that-goes-on-and-on-and-on-and-on-and-on":1})",
            "...");
    refused("{\"caf\xc3\xa9\":1}", "caf??");
}

TEST_CASE("panel view: status, activity and progress")
{
    (void)accepted(R"({"status":""})");
    const panel_view edge =
        accepted(R"({"status":")" + repeated('s', max_panel_status) + R"("})");
    REQUIRE_EQ(edge.status.size(), max_panel_status);
    refused(R"({"status":")" + repeated('s', max_panel_status + 1) + R"("})",
            "status: is longer than 200");
    refused(R"({"status":7})", "status: must be a string");
    refused("{\"status\":\"a\\nb\"}", "status: must be plain text");
    // U+202E, the right-to-left override, built from its bytes.
    const std::string override_mark{'\xe2', '\x80', '\xae'};
    refused("{\"status\":\"a" + override_mark + "b\"}",
            "status: must be plain text");
    for (const char* name : {"idle", "recording", "playing"})
        (void)accepted(std::string(R"({"activity":")") + name + R"("})");
    refused(R"({"activity":"busy"})", "activity: must be idle");
    refused(R"({"activity":1})", "activity: must be idle");
    (void)accepted(R"({"progress":0})");
    (void)accepted(R"({"progress":1})");
    refused(R"({"progress":1.5})", "progress: must be a number from 0 to 1");
    refused(R"({"progress":-0.1})", "progress: must be a number from 0 to 1");
    refused(R"({"progress":"half"})", "progress: must be a finite number");
}

TEST_CASE("panel view: a number with many digits reads back as itself")
{
    // Found by fuzz_plugin_message: the quick number reader of Boost.JSON put
    // this one step from the nearest double, so the view that was written read
    // back as a different view.
    const panel_view view = accepted(R"({"progress":0.0104000551169135980})");
    REQUIRE(view.progress.has_value());
    if (view.progress)
        REQUIRE(*view.progress == 0.0104000551169135980);
}

TEST_CASE("panel view: items have an id and a label")
{
    using std::string;
    refused(with_control(R"({"label":"A","type":"bool","value":true})"),
            "controls[0].id: is required");
    refused(with_control(R"({"id":"a","type":"bool","value":true})"),
            "controls[0].label: is required");
    refused(with_control(R"({"id":"A","label":"A","type":"bool","value":true})"),
            "controls[0].id: must be 1 to 64");
    refused(with_control(R"({"id":"a","label":"","type":"bool","value":true})"),
            "controls[0].label: must not be empty");
    refused(with_control(R"({"id":"a","label":")" + repeated('l', 101) +
                         R"(","type":"bool","value":true})"),
            "controls[0].label: is longer than 100");
    refused(with_control(R"({"id":"a","label":"A","group":"",)"
                         R"("type":"bool","value":true})"),
            "controls[0].group: must not be empty");
    refused(with_control("{\"id\":\"a\",\"label\":\"A\\u0007\","
                         "\"type\":\"bool\",\"value\":true}"),
            "controls[0].label: must be plain text");
    refused(R"({"controls":[7]})", "controls[0]: must be an object");
    refused(R"({"controls":{}})", "controls: must be a list");
    // An id is used once in the view, whatever the kind of item.
    refused(R"({"controls":[{"id":"a","label":"A","type":"bool",)"
            R"("value":true}],"actions":[{"id":"a","label":"A"}]})",
            "actions[0].id: is used by another item");
    refused(R"({"notes":[{"id":"n","label":"N","text":""},)"
            R"({"id":"n","label":"M","text":""}]})",
            "notes[1].id: is used by another item");
    // The limits of the lists.
    std::string many = R"({"controls":[)";
    for (std::size_t i = 0; i < max_panel_controls; ++i)
    {
        many += i == 0 ? "" : ",";
        many += R"({"id":"c)" + std::to_string(i) +
                R"(","label":"C","type":"bool","value":false})";
    }
    (void)accepted(many + "]}");
    refused(many + R"(,{"id":"x","label":"X","type":"bool","value":false}]})",
            "controls: has more than 64 entries");
    std::string actions = R"({"actions":[)";
    for (std::size_t i = 0; i <= max_panel_actions; ++i)
    {
        actions += i == 0 ? "" : ",";
        actions += R"({"id":"a)" + std::to_string(i) + R"(","label":"A"})";
    }
    refused(actions + "]}", "actions: has more than 32 entries");
}

TEST_CASE("panel view: controls hold what their type says")
{
    const auto bool_control = [](std::string_view rest)
    {
        return with_control(R"({"id":"a","label":"A",)" + std::string(rest) +
                            "}");
    };
    refused(bool_control(R"("value":true)"), "controls[0].type: is required");
    refused(bool_control(R"("type":"slider","value":1)"),
            "controls[0].type: must be bool");
    refused(bool_control(R"("type":"bool")"), "controls[0].value: is required");
    refused(bool_control(R"("type":"bool","value":1)"),
            "controls[0].value: must be true or false");
    refused(bool_control(R"("type":"bool","value":true,"help":7)"),
            "controls[0].help: must be a string");
    refused(bool_control(R"("type":"bool","value":true,"enabled":"yes")"),
            "controls[0].enabled: must be true or false");
    // A member of another type is not listed for this one.
    refused(bool_control(R"("type":"bool","value":true,"min":1)"),
            "controls[0]: has the member \"min\"");
    refused(bool_control(R"("type":"text","value":"x","options":[])"),
            "controls[0]: has the member \"options\"");
    refused(bool_control(R"("type":"int","value":1,"max_length":3)"),
            "controls[0]: has the member \"max_length\"");

    // int
    (void)accepted(bool_control(R"("type":"int","value":-5)"));
    (void)accepted(bool_control(R"("type":"int","value":9007199254740991)"));
    refused(bool_control(R"("type":"int","value":9007199254740992)"),
            "controls[0].value: must be a whole number");
    refused(bool_control(R"("type":"int","value":1.5)"),
            "controls[0].value: must be a whole number");
    refused(bool_control(R"("type":"int","value":2.0)"),
            "controls[0].value: must be a whole number");
    refused(bool_control(R"("type":"int","value":"1")"),
            "controls[0].value: must be a finite number");
    refused(bool_control(R"("type":"int","value":3,"min":4)"),
            "controls[0].value: is below min");
    refused(bool_control(R"("type":"int","value":9,"max":8)"),
            "controls[0].value: is above max");
    refused(bool_control(R"("type":"int","value":5,"min":9,"max":8)"),
            "controls[0].min: is above max");
    refused(bool_control(R"("type":"int","value":5,"step":0)"),
            "controls[0].step: must be above 0");
    refused(bool_control(R"("type":"int","value":5,"min":1.5)"),
            "controls[0].min: must be a whole number");
    refused(bool_control(R"("type":"int","value":5,"unit":")" +
                         repeated('u', 33) + R"(")"),
            "controls[0].unit: is longer than 32");
    // number
    const panel_view real =
        accepted(bool_control(R"("type":"number","value":3,"min":0,"max":5)"));
    REQUIRE(std::get<double>(real.controls[0].value) == 3.0);
    refused(bool_control(R"("type":"number","value":5.5,"max":5)"),
            "controls[0].value: is above max");
    refused(bool_control(R"("type":"number","value":1e999)"),
            "controls[0].value: must be a finite number");
    // text
    (void)accepted(bool_control(R"("type":"text","value":"")"));
    (void)accepted(bool_control(R"("type":"text","value":"abc","max_length":3)"));
    refused(bool_control(R"("type":"text","value":"abcd","max_length":3)"),
            "controls[0].value: is longer than 3");
    refused(bool_control(R"("type":"text","value":"a","max_length":0)"),
            "controls[0].max_length: must be a whole number");
    refused(bool_control(R"("type":"text","value":"a","max_length":4097)"),
            "controls[0].max_length: must be a whole number");
    refused(bool_control(R"("type":"text","value":")" +
                         repeated('a', max_panel_text_value + 1) + R"(")"),
            "controls[0].value: is longer than 4096");
    refused(bool_control(R"("type":"text","value":"a\nb")"),
            "controls[0].value: must be plain text");
    refused(bool_control(R"("type":"text","value":5)"),
            "controls[0].value: must be a string");
    // choice
    const std::string options =
        R"("options":[{"value":"a","label":"A"},{"value":"b","label":"B"}])";
    (void)accepted(bool_control(R"("type":"choice","value":"a",)" + options));
    refused(bool_control(R"("type":"choice","value":"c",)" + options),
            "controls[0].value: is not the value of an option");
    refused(bool_control(R"("type":"choice","value":"a")"),
            "controls[0].options: is required");
    refused(bool_control(R"("type":"choice","value":"a","options":[])"),
            "controls[0].options: must not be empty");
    refused(bool_control(R"("type":"choice","value":"a","options":[)"
                         R"({"value":"a","label":"A"},)"
                         R"({"value":"a","label":"B"}])"),
            "controls[0].options[1].value: is given twice");
    refused(bool_control(R"("type":"choice","value":"a","options":[)"
                         R"({"value":"a"}])"),
            "controls[0].options[0].label: is required");
    refused(bool_control(R"("type":"choice","value":"a","options":[)"
                         R"({"value":"a","label":"A","x":1}])"),
            "controls[0].options[0]: has the member \"x\"");
    // place and places
    (void)accepted(bool_control(R"("type":"place","value":"")"));
    (void)accepted(bool_control(R"("type":"place","value":"COM1","kinds":"link")"));
    refused(bool_control(R"("type":"place","value":"COM1","kinds":"all")"),
            "controls[0].kinds: must be port, link or any");
    refused(bool_control(R"("type":"place","value":["COM1"])"),
            "controls[0].value: must be a string");
    (void)accepted(bool_control(R"("type":"places","value":[])"));
    refused(bool_control(R"("type":"places","value":"COM1")"),
            "controls[0].value: must be a list");
    refused(bool_control(R"("type":"places","value":["a","a"])"),
            "controls[0].value: names a place twice");
    refused(bool_control(R"("type":"places","value":[""])"),
            "controls[0].value[0]: must be 1 to 128");
    std::string names = R"("type":"places","value":[)";
    for (std::size_t i = 0; i <= max_panel_places; ++i)
        names += (i == 0 ? "\"p" : ",\"p") + std::to_string(i) + "\"";
    refused(bool_control(names + "]"), "controls[0].value: has more than 128");
    // path
    (void)accepted(bool_control(R"("type":"path","value":"")"));
    (void)accepted(bool_control(
        R"("type":"path","value":"/x","kind":"directory","access":"write")"));
    refused(bool_control(R"("type":"path","value":"/x","kind":"dir")"),
            "controls[0].kind: must be file or directory");
    refused(bool_control(R"("type":"path","value":"/x","access":"rw")"),
            "controls[0].access: must be read or write");
    refused(bool_control(R"("type":"path","value":")" +
                         repeated('p', max_panel_path + 1) + R"(")"),
            "controls[0].value: is longer than 1024");
}

TEST_CASE("panel view: lists")
{
    const std::string columns =
        R"("columns":[{"id":"a","label":"A"},{"id":"b","label":"B"}])";
    const auto list = [&](std::string_view rest)
    {
        return with_list(R"({"id":"l","label":"L",)" + columns + "," +
                         std::string(rest) + "}");
    };
    (void)accepted(list(R"("rows":[])"));
    (void)accepted(list(R"("rows":[{"id":"r","cells":["1","2"]}],"selected":"r")"));
    refused(with_list(R"({"id":"l","label":"L","rows":[]})"),
            "lists[0].columns: is required");
    refused(with_list(R"({"id":"l","label":"L","columns":[],"rows":[]})"),
            "lists[0].columns: must not be empty");
    refused(with_list(R"({"id":"l","label":"L",)" + columns + "}"),
            "lists[0].rows: is required");
    refused(list(R"("rows":[{"id":"r","cells":["1"]}])"),
            "lists[0].rows[0].cells: must have one text for each column");
    refused(list(R"("rows":[{"id":"r","cells":["1","2","3"]}])"),
            "lists[0].rows[0].cells: must have one text for each column");
    refused(list(R"("rows":[{"id":"r","cells":["1",2]}])"),
            "lists[0].rows[0].cells[1]: must be a string");
    refused(list(R"("rows":[{"id":"r","cells":["1","a\nb"]}])"),
            "lists[0].rows[0].cells[1]: must be plain text");
    refused(list(R"("rows":[{"id":"r","cells":["1",")" +
                 repeated('c', max_panel_cell + 1) + R"("]}])"),
            "lists[0].rows[0].cells[1]: must be plain text of at most 200");
    refused(list(R"("rows":[{"id":"r","cells":["1","2"]},)"
                 R"({"id":"r","cells":["3","4"]}])"),
            "lists[0].rows[1].id: is given twice");
    refused(list(R"("rows":[{"cells":["1","2"]}])"),
            "lists[0].rows[0].id: is required");
    refused(list(R"("rows":[{"id":"","cells":["1","2"]}])"),
            "lists[0].rows[0].id: must not be empty");
    refused(list(R"("rows":[{"id":"r","cells":["1","2"],"x":0}])"),
            "lists[0].rows[0]: has the member \"x\"");
    refused(list(R"("rows":[],"selected":"r")"),
            "lists[0].selected: is not the id of a row");
    refused(list(R"("rows":[],"empty":")" +
                 repeated('e', max_panel_sentence + 1) + R"(")"),
            "lists[0].empty: is longer than 200");
    refused(with_list(R"({"id":"l","label":"L","columns":[{"id":"a",)"
                      R"("label":"A"},{"id":"a","label":"B"}],"rows":[]})"),
            "lists[0].columns[1].id: is given twice");
    std::string columns13 = R"("columns":[)";
    for (std::size_t i = 0; i <= max_panel_columns; ++i)
        columns13 += (i == 0 ? "" : ",") + std::string(R"({"id":"c)") +
                     std::to_string(i) + R"(","label":"C"})";
    refused(with_list(R"({"id":"l","label":"L",)" + columns13 +
                      R"(],"rows":[]})"),
            "lists[0].columns: has more than 12");
    // 500 rows are fine, 501 are not.
    std::string rows = R"("rows":[)";
    for (std::size_t i = 0; i < max_panel_rows; ++i)
        rows += (i == 0 ? "" : ",") + std::string(R"({"id":"r)") +
                std::to_string(i) + R"(","cells":["","" ]})";
    (void)accepted(list(rows + "]"));
    refused(list(rows + R"(,{"id":"x","cells":["",""]}])"),
            "lists[0].rows: has more than 500");
    std::string lists = R"({"lists":[)";
    for (std::size_t i = 0; i <= max_panel_lists; ++i)
        lists += (i == 0 ? "" : ",") + std::string(R"({"id":"l)") +
                 std::to_string(i) +
                 R"(","label":"L","columns":[{"id":"c","label":"C"}],"rows":[]})";
    refused(lists + "]}", "lists: has more than 4");
}

TEST_CASE("panel view: notes")
{
    (void)accepted(R"({"notes":[{"id":"n","label":"N","text":""}]})");
    const panel_view view = accepted(
        R"({"notes":[{"id":"n","label":"N","text":"a\nb\tc"}]})");
    REQUIRE_EQ(view.notes[0].text, std::string("a\nb\tc"));
    REQUIRE(!view.notes[0].mono);
    refused(R"({"notes":[{"id":"n","label":"N"}]})", "notes[0].text: is required");
    refused(R"({"notes":[{"id":"n","label":"N","text":"a\rb"}]})",
            "notes[0].text: must be plain text");
    refused(R"({"notes":[{"id":"n","label":"N","text":"a\u0000b"}]})",
            "notes[0].text: must be plain text");
    refused(R"({"notes":[{"id":"n","label":"N","text":3}]})",
            "notes[0].text: must be a string");
    refused(R"({"notes":[{"id":"n","label":"N","text":"x","mono":1}]})",
            "notes[0].mono: must be true or false");
    refused(R"({"notes":[{"id":"n","label":"N","text":")" +
                repeated('t', max_panel_note_text + 1) + R"("}]})",
            "notes[0].text: is longer than 4096");
    (void)accepted(R"({"notes":[{"id":"n","label":"N","text":")" +
                   repeated('t', max_panel_note_text) + R"("}]})");
    std::string notes = R"({"notes":[)";
    for (std::size_t i = 0; i <= max_panel_notes; ++i)
        notes += (i == 0 ? "" : ",") + std::string(R"({"id":"n)") +
                 std::to_string(i) + R"(","label":"N","text":"t"})";
    refused(notes + "]}", "notes: has more than 4");
}

TEST_CASE("panel view: actions")
{
    const std::string list =
        R"("lists":[{"id":"l","label":"L","columns":[{"id":"c","label":"C"}],)"
        R"("rows":[]}],)";
    const auto with = [&](std::string_view action)
    {
        return "{" + list + R"("actions":[{"id":"a","label":"A",)" +
               std::string(action) + "}]}";
    };
    for (const char* role : {"primary", "quiet", "danger"})
        (void)accepted(with(std::string(R"("role":")") + role + R"(")"));
    refused(with(R"("role":"loud")"),
            "actions[0].role: must be primary, quiet or danger");
    (void)accepted(with(R"("row":"l")"));
    refused(with(R"("row":"missing")"),
            "actions[0].row: is not the id of a list of this view");
    refused(with(R"("row":"L")"), "actions[0].row: must be 1 to 64");
    (void)accepted(with(R"("confirm":"Sure?")"));
    refused(with(R"("confirm":")" + repeated('c', max_panel_sentence + 1) +
                 R"(")"),
            "actions[0].confirm: is longer than 200");
    (void)accepted(with(R"("ask":{"type":"text","label":"Q"})"));
    (void)accepted(with(R"("ask":{"type":"path","label":"Q","kind":"directory",)"
                        R"("access":"write","value":"/x"})"));
    refused(with(R"("ask":{"label":"Q"})"), "actions[0].ask.type: is required");
    refused(with(R"("ask":{"type":"number","label":"Q"})"),
            "actions[0].ask.type: must be text or path");
    refused(with(R"("ask":{"type":"text"})"),
            "actions[0].ask.label: is required");
    refused(with(R"("ask":{"type":"text","label":"Q","kind":"file"})"),
            "actions[0].ask: has the member \"kind\"");
    refused(with(R"("ask":{"type":"text","label":"Q","value":")" +
                 repeated('v', max_panel_text_value + 1) + R"("})"),
            "actions[0].ask.value: is longer than 4096");
    refused(with(R"("ask":"why")"), "actions[0].ask: must be an object");
    refused(with(R"("enabled":0)"), "actions[0].enabled: must be true or false");
}

TEST_CASE("panel view: the largest view that is allowed is read")
{
    // 64 controls with the longest help, to be about 33 KiB, and then more
    // until the limit: what is over 64 KiB is refused before it is read.
    std::string text = R"({"controls":[)";
    for (std::size_t i = 0; i < max_panel_controls; ++i)
    {
        text += (i == 0 ? "" : ",") + std::string(R"({"id":"c)") +
                std::to_string(i) + R"(","label":")" +
                repeated('l', max_panel_label) +
                R"(","type":"text","help":")" + repeated('h', max_panel_help) +
                R"(","value":")" + repeated('v', 100) + R"("})";
    }
    text += "]}";
    REQUIRE(text.size() < max_panel_view_bytes);
    const panel_view view = accepted(text);
    REQUIRE_EQ(view.controls.size(), max_panel_controls);
    text.insert(text.size() - 2, repeated(' ', max_panel_view_bytes));
    refused(text, "view: is longer than 65536");
}

TEST_CASE("panel view: the names that to_string gives")
{
    REQUIRE_EQ(to_string(panel_activity::playing), std::string_view("playing"));
    REQUIRE_EQ(to_string(panel_control_type::boolean), std::string_view("bool"));
    REQUIRE_EQ(to_string(panel_control_type::integer), std::string_view("int"));
    REQUIRE_EQ(to_string(panel_action_role::danger), std::string_view("danger"));
    REQUIRE_EQ(to_string(panel_ask_type::path), std::string_view("path"));
}

TEST_CASE("panel view: a badge, a finding, a row to look at and a column of "
          "numbers")
{
    const std::string text =
        R"({"status":"4 devices","badge":"1 finding",)"
        R"("lists":[{"id":"l","label":"L",)"
        R"("columns":[{"id":"a","label":"A"},)"
        R"({"id":"b","label":"B","number":true}],)"
        R"("rows":[{"id":"1","cells":["x","1"]},)"
        R"({"id":"2","cells":["y","2"],"attention":true}]}],)"
        R"("notes":[{"id":"n","label":"Look at y","text":"It is late.",)"
        R"("finding":true}]})";
    const panel_view view = accepted(text);
    REQUIRE_EQ(view.badge, std::string("1 finding"));
    REQUIRE(!view.lists[0].columns[0].number);
    REQUIRE(view.lists[0].columns[1].number);
    REQUIRE(!view.lists[0].rows[0].attention);
    REQUIRE(view.lists[0].rows[1].attention);
    REQUIRE(view.notes[0].finding);
    REQUIRE_EQ(to_json(view), text);

    (void)accepted(R"({"badge":")" + repeated('b', max_panel_badge) + R"("})");
    refused(R"({"badge":")" + repeated('b', max_panel_badge + 1) + R"("})",
            "badge");
    refused(R"({"notes":[{"id":"n","label":"N","text":"x","finding":1}]})",
            "notes[0].finding: must be true or false");
}
