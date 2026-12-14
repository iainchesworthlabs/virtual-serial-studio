//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The messages of a fixture: a plugin that stands in for a device on a port
// the program makes.  `fixture.create`, `fixture.data` and `fixture.line`
// go from the host to the plugin; `fixture.reply`, `fixture.line.set`,
// `fixture.fault`, `fixture.break` and the fixture's `rules.set`, answered
// `rules.result`, come back (vss/plugin/api_fixture.hpp).  docs/plugins.md,
// sections 6.4, 7.5 and 7.9, docs/plugin-api-reference.md, "Fixtures and
// rule sets", and docs/response-timing.md, which owns the rule language, are
// the design.
//
// The fixture's port is the program's, not the plugin's.  The program makes
// it, names it (`place_of`), and tells this handler what arrived on it
// (`data_arrived` and `lines_arrived`), which the handler sends to the
// plugin.  What the plugin answers goes out through the program's functions
// (`write`, `lines`, `fault` and `serial_break`), so the handler never
// touches a port itself.  A function that is not set is an operation this
// engine cannot do, and the plugin is told so: `fixture_capabilities` is
// made from the same set of functions, so what the plugin is told it may use
// and what the handler answers cannot differ.
//
// The delay of a reply is the engine's, and nothing else is.
//
// A `fixture.reply` with `after_us` is not written here.  It is put on the
// timeline of the instance's rule set, which is installed again, so the
// scheduler of `vss_rules` writes it at its time: section 7.5 promises that
// "the engine holds the bytes and writes them at the time, so the delay is
// exact, not a delay of the plugin's", and a round trip to the plugin is
// what that rule exists to avoid.  A place holds one rule set
// (`docs/response-timing.md`), so the set the plugin wrote with `rules.set`
// and the one-off actions the plugin asked for are kept and compiled as one
// set.  Its own timeline entries are held here with their time, so that
// making the set again does not start them again; an entry whose time has
// come was the engine's to do, and it is not promised a second time.  A
// `fixture.break` with `after_us` cannot be held: the rule language has one
// break, of one character time (`line_error` of kind `break`), so a break of
// a chosen length has no rule.  It is counted as not done.
//
// What a plugin may do.
//
// - The instance must be one the host made and the plugin holds, of kind
//   `fixture`, and this handler must have made a fixture for it.  Anything
//   else is `refused`.
// - The place is always the fixture's own port: the plugin names no port in
//   a fixture message, and the owner's `may_act` still decides.
// - `fixture.reply` needs `ports.write`; `fixture.line.set`, `fixture.fault`
//   and `fixture.break` need `faults`; the set needs `faults` when one of its
//   rules raises a line error or sets a line, and `ports.write` when one
//   replies or passes bytes.  Without the permission the answer is
//   `not_granted`.  What the port shows is sent to the plugin as
//   `fixture.data` and `fixture.line` only when it holds `ports.read`.
// - A plugin may do at most `max_fixture_actions_per_second` of these in one
//   second.  The rest are refused.  These messages are notifications, so a
//   refusal is counted (`fixture_counts`) and nothing is answered.
// - The set of a fixture's port is this handler's alone.  A `rules.set` of an
//   instance of kind fixture is this handler's message, and it answers it;
//   any other `rules.set` is left to the engine handler
//   (`engine_point.hpp`), so this handler must come before that one in a
//   plugin's list of handlers.  A set of a fixture must stand as the fixture
//   (`"role": "station"`) on its own port.  When the instance stops or the
//   plugin goes, the set this handler installed is removed.
//
// Threads.  As for every handler: made, called and destroyed on the
// service's strand.  The owner's functions are called on that strand and
// must return at once.  Compiling the set again is bounded by the limits of
// the rule language and by the plugin's budget, and is done on the strand.
//

#pragma once

#include <vss/core/bytes.hpp>
#include <vss/core/error.hpp>
#include <vss/plugin/api_fixture.hpp>
#include <vss/plugin/host/extension.hpp>
#include <vss/rules/compile.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vss::plugin::host
{

/// The most actions of this handler that one plugin may do in a second.
inline constexpr std::size_t max_fixture_actions_per_second = 100;

/// The engine capability that says this host takes the messages of a
/// fixture.  It is offered only when the owner has every function below, so
/// a host that cannot time a reply does not offer it at all.
inline constexpr std::string_view fixture_capability = "fixture";

/// What the program can do for a fixture.  A function that is not set is an
/// operation that this engine does not have.
struct fixture_owner
{
    /// The port the program made for the fixture of `instance`, as the hub
    /// names it, or nothing when it has made none.  Required: without it no
    /// fixture is asked for.  The owner decides this from what the user set
    /// up, never from what the plugin says.
    std::function<std::optional<std::string>(std::uint64_t instance)> place_of;

    /// Whether the instance may act on the port `place`.  Required.
    std::function<bool(std::uint64_t instance, std::string_view place)> may_act;

    /// Writes bytes at the fixture's port, for the program on it to read, as
    /// the device sent them.
    std::function<error_code(std::string_view place, byte_buffer data)> write;
    /// Sets DTR and RTS of the fixture's port, as the device would.  At least
    /// one of the two is given, as the message says.
    std::function<error_code(std::string_view place,
                             const fixture_line_set_message& lines)>
        lines;
    /// Raises a fault at the fixture's port.
    std::function<error_code(std::string_view place, line_fault fault)> fault;
    /// Puts a serial break of `duration_us` out of the fixture's port.
    std::function<error_code(std::string_view place, std::uint64_t duration_us)>
        serial_break;

    /// The generation of the rule set that is on a port, or nothing when
    /// there is none.  Needed with `install_rules`.
    std::function<std::optional<std::uint64_t>(std::string_view place)>
        rules_generation;
    /// Puts a compiled set on the port it names, in the place of the one
    /// there when `replace` is true.  Returns the generation of the new set.
    /// `problems` is filled when the set is refused.  A fixture's set stands
    /// as the fixture (`"role": "station"`): an engine that cannot put such a
    /// set on a port says so here, and the plugin is answered the reason.
    std::function<result<std::uint64_t>(
        std::shared_ptr<const rules::compiled_rule_set> set, bool replace,
        std::vector<rules::problem>& problems)>
        install_rules;
    /// Removes the set on a port, when its generation is still
    /// `generation`.
    std::function<void(std::string_view place, std::uint64_t generation)>
        remove_rules;
};

/// The capability names of the fixture extension point that `owner` has the
/// functions for: one name, because a host that cannot do one of them cannot
/// time a fixture at all.
std::vector<std::string> fixture_capabilities(const fixture_owner& owner);

/// What a handler has done, for the screen and the tests.
struct fixture_counts
{
    /// Fixtures the plugin took (`fixture.create` answered `ok`), and ones
    /// that were not: the program has no port for the instance, the plugin
    /// did not answer, or the message could not be sent.
    std::uint64_t created = 0;
    std::uint64_t create_failed = 0;
    /// Refused for any reason except the three below.
    std::uint64_t refused = 0;
    /// Asked for an operation that this engine does not have.
    std::uint64_t unsupported = 0;
    std::uint64_t not_granted = 0;
    /// Over the budget of actions.
    std::uint64_t busy = 0;
    /// Messages of the host's own side that a plugin sent.
    std::uint64_t wrong_side = 0;
    /// The sets this handler put on a fixture's port, counting a replace.
    std::uint64_t rule_sets = 0;
    /// Bytes written at once, and actions put on the timeline of a set to be
    /// done at their time.
    std::uint64_t written = 0;
    std::uint64_t held = 0;
    /// Lines set, faults raised and breaks made at once.
    std::uint64_t lines_set = 0;
    std::uint64_t faults = 0;
    std::uint64_t breaks = 0;
    /// `fixture.data` and `fixture.line` messages sent to the plugin.
    std::uint64_t forwarded = 0;
    /// Not done: the held list was full, a break asked for a delay, bytes
    /// that did not fit one message, and a set that could not be made again.
    std::uint64_t dropped = 0;
};

/// What a handler of this kind tells the program about itself.
class fixture_point : public extension_handler
{
public:
    /// Brings the fixtures in step with the instances: one is asked for for
    /// each running instance of kind fixture that has none, and one whose
    /// instance is not running any more is let go, taking its rule set with
    /// it.  The owner calls it, on the service's strand, when the instances
    /// changed.  The handler also calls it when the plugin becomes ready and
    /// before it takes a message.
    virtual void sync() = 0;

    virtual fixture_counts counts() const = 0;
    /// The rule sets this handler has on a port now.
    virtual std::size_t installed_sets() const = 0;

    /// Bytes that arrived at the fixture's port, for the plugin to see as
    /// `fixture.data`.  The owner coalesces them, as section 7.5 says: up to
    /// 8 KiB or 1 ms of arrivals in one call.  `ts_ns` is the host's clock in
    /// nanoseconds.  More than one message of bytes is cut, and the bytes
    /// that do not fit are counted.
    virtual void data_arrived(std::uint64_t instance, std::uint64_t ts_ns,
                              bytes_view data) = 0;

    /// The lines the program set on the fixture's port, for the plugin to
    /// see as `fixture.line`.
    virtual void lines_arrived(std::uint64_t instance, std::uint64_t ts_ns,
                               bool dtr, bool rts) = 0;
};

/// The extension point for one plugin.  `now` is the clock of the budget and
/// of the held actions; an empty one is the steady clock.
std::unique_ptr<fixture_point> make_fixture_point(
    const extension_context& context, fixture_owner owner,
    std::function<std::chrono::steady_clock::time_point()> now = {});

} // namespace vss::plugin::host
