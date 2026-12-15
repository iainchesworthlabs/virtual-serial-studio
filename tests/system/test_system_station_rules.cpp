//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A rule set that stands as the device: two mock fixtures joined by a link,
// with a station set on one of them.  A plugin's fixture is such a port.  What
// the far end says reaches the near fixture through the hub, and that is what
// the set is shown.  What the set asks for is spoken by the fixture it stands
// for, at the time the rule asked for and not when the bytes arrived: bytes,
// and the two lines a device drives.
//

#include "support/test_support.hpp"

#include <vss/core/bytes.hpp>
#include <vss/core/event.hpp>
#include <vss/rules/parse.hpp>
#include <vss/studio/studio.hpp>

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using namespace vss;
using namespace vss::testkit;
using namespace vss_test_support;

namespace {
using namespace std::chrono_literals;

/// The set stands for the meter.  It answers the query with what the meter
/// would say, 300 ms after the query reached it, and it says nothing else.
const char* const station_json = R"j({
  "version": 1,
  "name": "meter",
  "attach": {"role": "station", "port": "meter"},
  "late_after_us": 200000,
  "rules": [
    {"name": "read", "when": {"bytes": "01 02"},
     "do": [{"reply": ["aa bb"], "delay": {"fixed_us": 300000}}]}
  ]
})j";

/// The same meter, asked to put its two lines down and up again.  A device
/// drives DTR and RTS; CTS, DSR and DCD are what the program on the far side
/// of the link drives, and RI reaches nothing.
const char* const station_lines_json = R"j({
  "version": 1,
  "name": "meter lines",
  "attach": {"role": "station", "port": "meter"},
  "rules": [
    {"name": "hands", "when": {"bytes": "02"},
     "do": [{"lines": {"dtr": true, "rts": true}}]},
    {"name": "away", "when": {"bytes": "01"},
     "do": [{"lines": {"dtr": false, "rts": false}}]}
  ]
})j";

std::shared_ptr<const rules::compiled_rule_set> make_set(std::string_view text)
{
    std::vector<rules::problem> problems;
    const auto set = rules::compile_rule_set(text, &problems);
    if (!set)
    {
        std::string why = "rejected:";
        for (const auto& each : problems)
            why += "\n  " + each.path + ": " + each.message;
        throw vss_test::failure(why);
    }
    return *set;
}

std::string raw(std::string_view hex_text)
{
    const auto parsed = from_hex(hex_text);
    REQUIRE(parsed);
    return to_string(bytes_view(*parsed));
}

/// The bytes of every data event on `port` going `direction`, joined.
std::string data_on(const event_recorder& events, const std::string& port,
                    data_direction direction)
{
    std::string joined;
    for (const auto& event : events.snapshot())
    {
        if (event.kind == event_kind::data && event.name == port &&
            event.direction == direction && event.data)
            joined.append(event.data->begin(), event.data->end());
    }
    return joined;
}

/// The times of the data events on `port` going `direction`, in order.
std::vector<time_point> data_times(const event_recorder& events,
                                   const std::string& port,
                                   data_direction direction)
{
    std::vector<time_point> out;
    for (const auto& event : events.snapshot())
    {
        if (event.kind == event_kind::data && event.name == port &&
            event.direction == direction && event.data)
            out.push_back(event.when);
    }
    return out;
}

} // namespace

TEST_CASE("system: a station rule set answers as the fixture, at its time")
{
    studio app;
    const auto meter = app.create_mock_port("meter");
    const auto tool = app.create_mock_port("tool");
    REQUIRE(meter);
    REQUIRE(tool);
    REQUIRE(app.connect("tool", "meter"));

    event_recorder events;
    app.engine().subscribe({}, [recorder = events](const endpoint_event& e)
                           { recorder.record(e); });

    std::vector<rules::problem> problems;
    const auto installed =
        app.install_rules(make_set(station_json), rules_install_options{},
                          &problems);
    REQUIRE(installed);
    REQUIRE(problems.empty());
    REQUIRE_EQ(installed->place, (*meter)->id());

    // The program at the far end of the link asks the meter for a reading.
    REQUIRE(app.inject_data((*tool)->id(), as_bytes(raw("01 02"))));
    REQUIRE(wait_until(
        [&]
        {
            return data_on(events, "tool", data_direction::rx) == raw("01 02");
        },
        5000ms));
    const std::vector<time_point> asked =
        data_times(events, "tool", data_direction::rx);
    REQUIRE_EQ(asked.size(), std::size_t{1});

    // The query has travelled the link and the engine has written it into the
    // meter port, which is what a set that stands as the device is shown.
    REQUIRE(wait_until(
        [&]
        {
            return data_on(events, "meter", data_direction::tx) == raw("01 02");
        },
        5000ms));
    auto stats = app.rule_stats((*meter)->id());
    REQUIRE(stats);
    REQUIRE_EQ(stats->machine.bytes_seen, std::uint64_t{2});
    REQUIRE_EQ(stats->scheduled, std::uint64_t{1});
    REQUIRE_EQ(stats->done, std::uint64_t{0});

    // A third of the way through the delay the meter has said nothing.  The
    // engine holds the action until its time comes.
    std::this_thread::sleep_for(100ms);
    REQUIRE_EQ(data_on(events, "tool", data_direction::tx), std::string());
    stats = app.rule_stats((*meter)->id());
    REQUIRE(stats);
    REQUIRE_EQ(stats->done, std::uint64_t{0});

    // The answer comes out of the fixture, as the device would speak it, and
    // no earlier than the delay the rule asked for.
    REQUIRE(wait_until(
        [&]
        {
            return data_on(events, "tool", data_direction::tx) == raw("aa bb");
        },
        5000ms));
    const std::vector<time_point> said =
        data_times(events, "tool", data_direction::tx);
    REQUIRE_EQ(said.size(), std::size_t{1});
    REQUIRE(said[0] >= asked[0] + 300ms);
    REQUIRE(said[0] <= asked[0] + 300ms + 3s);

    stats = app.rule_stats((*meter)->id());
    REQUIRE(stats);
    REQUIRE_EQ(stats->scheduled, std::uint64_t{1});
    REQUIRE_EQ(stats->done, std::uint64_t{1});
    REQUIRE_EQ(stats->late, std::uint64_t{0});
    REQUIRE_EQ(stats->overrun, std::uint64_t{0});
    REQUIRE_EQ(stats->cancelled, std::uint64_t{0});

    // What the fixture says for itself passes by: a set answers what its
    // links deliver, not the device it stands for.
    REQUIRE(app.inject_data((*meter)->id(), as_bytes(raw("01 02"))));
    REQUIRE(wait_until(
        [&]
        {
            const std::string spoken =
                data_on(events, "tool", data_direction::tx);
            return spoken.find(raw("01 02")) != std::string::npos;
        },
        5000ms));
    std::this_thread::sleep_for(100ms);
    stats = app.rule_stats((*meter)->id());
    REQUIRE(stats);
    REQUIRE_EQ(stats->machine.bytes_seen, std::uint64_t{2});
    REQUIRE_EQ(stats->scheduled, std::uint64_t{1});
    REQUIRE_EQ(stats->done, std::uint64_t{1});
}

TEST_CASE("system: a station rule set drives DTR and RTS, and the port on the "
          "far side of the link sees its inputs move")
{
    studio app;
    const auto meter = app.create_mock_port("meter");
    const auto tool = app.create_mock_port("tool");
    REQUIRE(meter);
    REQUIRE(tool);
    REQUIRE(app.connect("tool", "meter"));

    event_recorder events;
    app.engine().subscribe({}, [recorder = events](const endpoint_event& e)
                           { recorder.record(e); });

    std::vector<rules::problem> problems;
    const auto installed = app.install_rules(
        make_set(station_lines_json), rules_install_options{}, &problems);
    REQUIRE(installed);
    REQUIRE(problems.empty());

    // The program at the far end asks, and the meter answers with its lines.
    // Nothing else raises them: the wire of DTR makes DSR and DCD high at the
    // tool, and the wire of RTS makes CTS high.
    REQUIRE(app.inject_data((*tool)->id(), as_bytes(raw("02"))));
    REQUIRE(wait_until(
        [&]
        {
            const control_lines shown = (*tool)->lines();
            return shown.dsr() && shown.dcd() && shown.cts();
        },
        5000ms));
    REQUIRE(!(*tool)->lines().ri());
    REQUIRE(wait_until([&] { return events.count(event_kind::lines) >= 1; },
                       5000ms));
    REQUIRE((*meter)->lines().dtr());
    REQUIRE((*meter)->lines().rts());

    // The other rule takes the pair away, and the inputs at the tool go with
    // it.  RI is wired to nothing, so it stays low throughout.
    REQUIRE(app.inject_data((*tool)->id(), as_bytes(raw("01"))));
    REQUIRE(wait_until(
        [&]
        {
            const control_lines shown = (*tool)->lines();
            return !shown.dsr() && !shown.dcd() && !shown.cts() && !shown.ri();
        },
        5000ms));
    REQUIRE(!(*meter)->lines().dtr());
    REQUIRE(!(*meter)->lines().rts());

    // What the set reaches for is only what a device drives.  Reaching for a
    // line of the program is refused when the set is installed, so a set that
    // would say nothing is never put on the port.
    std::vector<rules::problem> refused;
    const auto wrong = app.install_rules(make_set(R"j({
          "version": 1,
          "name": "meter lines wrong",
          "attach": {"role": "station", "port": "tool"},
          "rules": [
            {"name": "wrong", "when": {"bytes": "01"},
             "do": [{"lines": {"cts": true}}]}
          ]
        })j"),
                                         rules_install_options{}, &refused);
    REQUIRE(!wrong);
    REQUIRE_EQ(wrong.error(), errc::unsupported);
    REQUIRE_EQ(refused.size(), std::size_t{1});
    REQUIRE_EQ(
        refused[0].message,
        std::string("a \"station\" set drives the lines a device drives: "
                    "DTR and RTS"));
    REQUIRE(!app.rules_generation((*tool)->id()).has_value());
}
