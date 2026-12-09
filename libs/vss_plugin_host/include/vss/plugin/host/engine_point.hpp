//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The engine operations a plugin asks for: the messages `engine.fault`,
// `engine.lines`, `engine.write`, `engine.slot`, `modifier.inject`,
// `modifier.fault` (vss/plugin/api_engine.hpp) and `rules.set` with its
// answer `rules.result` (vss/plugin/api_fixture.hpp).  docs/plugins.md,
// sections 7.5, 7.6, 7.7 and 20.8 (d), are the design, and
// docs/plugin-api-reference.md, "Engine operations", lists the messages.
//
// This handler decides who may do what and does nothing to a port itself.
// The program that owns the ports gives it an `engine_owner`: one function
// for each operation that the program can do.  A function that is not set
// is an operation this engine cannot do, and the plugin is answered
// `unsupported`.  The same set of functions makes the engine capabilities
// that the program names to the plugin (`engine_capabilities`), so what the
// plugin is told it may use and what the handler answers cannot differ.
//
// What a plugin may do.
//
// - The instance must be one the host made and the plugin holds, and it
//   must run.  Any kind of instance may act: a decoder reacting to a trigger
//   is the case this is for (section 20.8 (d), form 1).
// - The place must be one that the owner says the instance may act on
//   (`may_act`).  A name the plugin made up is `refused`.
// - `engine.fault` and `engine.lines` need the permission `faults`.
//   `engine.write` and `engine.slot` need `ports.write`.  A rule set needs
//   `faults` when one of its rules raises a line error or sets a line, and
//   `ports.write` when one replies or passes bytes.  Without the permission
//   the answer is `not_granted`.
// - `update_rules` needs `faults` or `ports.write`, and a set of this instance
//   on the port, as `engine.slot` does.
// - A plugin may do at most `max_engine_actions_per_second` of these in one
//   second.  The rest are answered `busy`, and counted.
// - The set of a port is the plugin's only when the plugin put it there.
//   A port that has a rule set that is not this plugin's is refused, and
//   the set of the user is never replaced.  When the instance stops or the
//   plugin goes, the sets it installed are removed.
//
// Every operation that works is answered `engine.done`, with the number of
// the action, from 1.  A `rules.set` is answered `rules.result`.
//
// Threads.  As for every handler: made, called and destroyed on the
// service's strand.  The owner's functions are called on that strand and
// must return at once.  Compiling a rule set is bounded by the limits of
// the rule language (256 KiB of text), and is done on the strand.
//

#pragma once

#include <vss/core/bytes.hpp>
#include <vss/core/error.hpp>
#include <vss/plugin/api_engine.hpp>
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

/// The most operations of this handler that one plugin may do in a second.
inline constexpr std::size_t max_engine_actions_per_second = 100;

/// What the program can do for a plugin.  A function that is not set is an
/// operation that this engine does not have.
struct engine_owner
{
    /// Whether the instance may act on the port `place`.  Required: without
    /// it nothing is done.  The owner decides from what the user set up for
    /// the instance, never from what the plugin says.
    std::function<bool(std::uint64_t instance, std::string_view place)> may_act;

    /// Raises a fault on a port.
    std::function<error_code(std::string_view place, line_fault fault)> fault;
    /// Sets the lines a device drives on a port.
    std::function<error_code(std::string_view place,
                             const engine_lines_message& lines)>
        lines;
    /// Writes bytes to a port, to be read by the program on it.
    std::function<error_code(std::string_view place, byte_buffer data)> write;
    /// Fills a slot of the rule set that is on a port.
    std::function<error_code(std::string_view place, std::string_view slot,
                             bytes_view value)>
        slot;

    /// The generation of the rule set that is on a port, or nothing when
    /// there is none.  Needed with `install_rules`.
    std::function<std::optional<std::uint64_t>(std::string_view place)>
        rules_generation;
    /// Puts a compiled set on the port it names, in the place of the one
    /// there when `replace` is true.  Returns the generation of the new set.
    /// `problems` is filled when the set is refused.
    std::function<result<std::uint64_t>(
        std::shared_ptr<const rules::compiled_rule_set> set, bool replace,
        std::vector<rules::problem>& problems)>
        install_rules;
    /// Switches rules of the set on a port on or off, at a chunk boundary.
    /// Not set: this engine cannot (`rules_update`), and a plugin installs
    /// the set again with `rules.set`.
    std::function<error_code(std::string_view place,
                             const std::vector<rule_switch>& rules)>
        update_rules;
    /// Removes the set on a port, when its generation is still
    /// `generation`.
    std::function<void(std::string_view place, std::uint64_t generation)>
        remove_rules;

    /// Writes bytes into one direction of the link of an async modifier.
    std::function<error_code(std::uint64_t instance,
                             modifier_direction direction, byte_buffer data)>
        inject;
    /// Raises a fault on one direction of the link of an async modifier.
    std::function<error_code(std::uint64_t instance,
                             modifier_direction direction, line_fault fault)>
        modifier_fault;
};

/// The engine capabilities (api_engine.hpp, `engine_rules` of the reference)
/// that `owner` has the functions for.
std::vector<std::string> engine_capabilities(const engine_owner& owner);

/// What a handler has done, for the screen and the tests.
struct engine_counts
{
    std::uint64_t done = 0;
    /// Refused for any reason except the three below.
    std::uint64_t refused = 0;
    /// Asked for an operation that this engine does not have.
    std::uint64_t unsupported = 0;
    std::uint64_t not_granted = 0;
    /// Over the budget of actions.
    std::uint64_t busy = 0;
    std::uint64_t rule_sets = 0;

    friend bool operator==(const engine_counts&,
                           const engine_counts&) = default;
};

/// What a handler of this kind tells the program about itself.
class engine_handler : public extension_handler
{
public:
    virtual engine_counts counts() const = 0;
    /// The rule sets of the plugin that are on a port now.
    virtual std::size_t installed_sets() const = 0;
};

/// The extension point for one plugin.  `now` is the clock of the budget; an
/// empty one is the steady clock.
std::unique_ptr<engine_handler> make_engine_point(
    const extension_context& context, engine_owner owner,
    std::function<std::chrono::steady_clock::time_point()> now = {});

} // namespace vss::plugin::host
