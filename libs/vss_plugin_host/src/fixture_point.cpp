//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/plugin/host/fixture_point.hpp>

#include <vss/core/bytes.hpp>
#include <vss/core/control_lines.hpp>
#include <vss/core/error.hpp>
#include <vss/plugin/api_fixture.hpp>
#include <vss/plugin/api_message.hpp>
#include <vss/plugin/host/extension.hpp>
#include <vss/plugin/host/instances.hpp>
#include <vss/plugin/manifest.hpp>
#include <vss/plugin/protocol.hpp>
#include <vss/rules/compile.hpp>
#include <vss/rules/model.hpp>
#include <vss/rules/parse.hpp>

#include <boost/json.hpp>
#include <boost/system/error_code.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace vss::plugin::host
{

std::vector<std::string> fixture_capabilities(const fixture_owner& owner)
{
    // One name for the whole point.  A fixture whose replies cannot be timed,
    // or whose lines cannot be set, is not a fixture this host can run, so
    // half of it is not offered: what the plugin is told and what the
    // handler can answer then still agree.
    if (!owner.place_of || !owner.may_act || !owner.write || !owner.lines ||
        !owner.fault || !owner.serial_break || !owner.rules_generation ||
        !owner.install_rules || !owner.remove_rules)
    {
        return {};
    }
    return {std::string(fixture_capability)};
}

namespace
{

/// The number a request is written with.  The session gives every request
/// its real number when it is sent.
constexpr std::uint64_t placeholder_id = 1;

/// How long the plugin has to answer `fixture.create`.  A fixture is asked
/// for while a setup is opened, so it has as long as a generator.
constexpr std::chrono::milliseconds create_timeout{10000};

/// Parameters as a message carries them: the same JSON with no spaces.
std::string as_sent(const std::string& params)
{
    boost::system::error_code failed;
    const boost::json::value parsed = boost::json::parse(params, failed);
    if (failed || !parsed.is_object())
        return params;
    return boost::json::serialize(parsed);
}

/// What a rule set does, in the terms of the permissions.  The same rule the
/// engine point holds a set of a plugin to: a fixture's set is a set of a
/// plugin, whatever the role it stands in.
struct set_needs
{
    bool faults = false;
    bool write = false;
};

void look_at(const rules::compiled_action& action, set_needs& needs)
{
    switch (action.kind)
    {
    case rules::action_kind::reply:
    case rules::action_kind::pass:
        needs.write = true;
        break;
    case rules::action_kind::set_lines:
    case rules::action_kind::raise_error:
        needs.faults = true;
        break;
    case rules::action_kind::set_state:
    case rules::action_kind::set_slot:
    case rules::action_kind::mark:
    case rules::action_kind::ask:
        break;
    }
    for (const rules::compiled_action& each : action.on_timeout)
        look_at(each, needs);
}

set_needs needs_of(const rules::compiled_rule_set& set)
{
    set_needs needs;
    for (const rules::compiled_rule& rule : set.rules)
    {
        for (const rules::compiled_step& step : rule.sequence)
        {
            for (const rules::compiled_action& action : step.actions)
                look_at(action, needs);
        }
    }
    for (const rules::compiled_timeline_entry& entry : set.timeline)
    {
        for (const rules::compiled_action& action : entry.actions)
            look_at(action, needs);
    }
    return needs;
}

/// Plain ASCII of 1 to `max_api_text` bytes, for the reason of a refusal.
std::string plain(std::string_view text)
{
    std::string out;
    for (const char c : text)
    {
        if (out.size() >= max_api_text)
            break;
        const auto byte = static_cast<unsigned char>(c);
        out.push_back(byte >= 0x20 && byte < 0x7f ? c : '?');
    }
    if (out.empty())
        out = "the fixture was not done";
    return out;
}

class fixture_handler final : public fixture_point
{
public:
    using clock_type = std::chrono::steady_clock;

    fixture_handler(extension_context context, fixture_owner owner,
                    std::function<clock_type::time_point()> now)
        : context_(std::move(context)), owner_(std::move(owner)),
          now_(std::move(now)), alive_(std::make_shared<bool>(true))
    {
    }

    ~fixture_handler() override
    {
        *alive_ = false;
        try
        {
            remove_all();
        }
        catch (...)
        {
            // The program's own failure leaves a set that stays until the
            // port goes; nothing more can be done here.
            runs_.clear();
        }
    }

    bool take(const api_message& message) override
    {
        if (message.op == fixture_reply_message::op())
        {
            reply(message);
            return true;
        }
        if (message.op == fixture_line_set_message::op())
        {
            line_set(message);
            return true;
        }
        if (message.op == fixture_fault_message::op())
        {
            fault(message);
            return true;
        }
        if (message.op == fixture_break_message::op())
        {
            serial_break(message);
            return true;
        }
        if (message.op == rules_set_message::op())
            return rules_set(message);
        if (message.op == fixture_create_message::op() ||
            message.op == fixture_data_message::op() ||
            message.op == fixture_line_message::op())
        {
            // These are the host's to send.
            ++counts_.wrong_side;
            refuse(message.id, api_errc::bad_request,
                   "that message is the host's to send");
            return true;
        }
        return false;
    }

    void plugin_ready() override { sync(); }

    void instances_changed() override { sync(); }

    /// The plugin has gone.  There is no message to tell it so: a fixture
    /// with no plugin keeps its rule set, and the set goes with the port.
    void plugin_gone() override { remove_all(); }

    void sync() override
    {
        if (!context_.instances)
            return;
        // A set belongs to an instance: when the instance stops, so does its
        // set.
        std::vector<std::uint64_t> gone;
        for (const auto& [number, current] : runs_)
        {
            if (!context_.instances->running(number))
                gone.push_back(number);
        }
        // An instance that is not running is tried afresh when it is.
        std::erase_if(failed_, [this](std::uint64_t number)
                      { return !context_.instances->running(number); });
        std::erase_if(unplaced_, [this](std::uint64_t number)
                      { return !context_.instances->running(number); });
        for (const std::uint64_t number : gone)
            end_run(number);
        for (const instance_view& view : context_.instances->views())
        {
            if (view.spec.kind != extension_kind::fixture ||
                !context_.instances->running(view.spec.instance) ||
                runs_.contains(view.spec.instance))
            {
                continue;
            }
            begin(view.spec);
        }
    }

    void data_arrived(std::uint64_t instance, std::uint64_t ts_ns,
                      bytes_view data) override
    {
        if (!context_.may(permission::ports_read))
            return;
        fixture_run* current = find_running(instance);
        if (current == nullptr)
            return;
        const std::size_t count =
            std::min<std::size_t>(data.size(), max_fixture_data);
        if (count < data.size())
            ++counts_.dropped;
        fixture_data_message body;
        body.instance = instance;
        body.ts_ns = ts_ns;
        const auto last = data.begin() + static_cast<std::ptrdiff_t>(count);
        body.data = byte_buffer(data.begin(), last);
        auto encoded = encode_as(body);
        if (!encoded)
        {
            ++counts_.dropped;
            return;
        }
        ++counts_.forwarded;
        context_.link.notify(std::move(*encoded));
    }

    void lines_arrived(std::uint64_t instance, std::uint64_t ts_ns, bool dtr,
                       bool rts) override
    {
        if (!context_.may(permission::ports_read))
            return;
        fixture_run* current = find_running(instance);
        if (current == nullptr)
            return;
        fixture_line_message body;
        body.instance = instance;
        body.ts_ns = ts_ns;
        body.dtr = dtr;
        body.rts = rts;
        auto encoded = encode_as(body);
        if (!encoded)
        {
            ++counts_.dropped;
            return;
        }
        ++counts_.forwarded;
        context_.link.notify(std::move(*encoded));
    }

    fixture_counts counts() const override { return counts_; }

    std::size_t installed_sets() const override
    {
        std::size_t out = 0;
        for (const auto& [number, current] : runs_)
        {
            if (current.set_generation != 0)
                ++out;
        }
        return out;
    }

private:
    /// The actions the engine is to do at one time of its own, in the words
    /// of the rule model: one entry of a set's timeline.
    struct held_action
    {
        clock_type::time_point due{};
        std::vector<rules::action> what;
    };

    /// One fixture of this plugin, and the set of its port.  `runs_` is keyed
    /// by the instance, so the fixture does not carry its own number.
    struct fixture_run
    {
        /// Tells this fixture from an earlier one of the same instance.
        std::uint64_t generation = 0;
        /// The port of the fixture, as the hub names it.
        std::string place;
        /// `fixture.create` was answered `ok`.
        bool created = false;
        /// The set the plugin sent, with its timeline taken out: those
        /// entries are held in `held`, with the time each is due.
        std::optional<rules::rule_set_source> script;
        /// The actions that have not been done and whose time has not come,
        /// in the order they were asked for.
        std::vector<held_action> held{};
        /// The generation of the set this handler put on the port; zero when
        /// it has put none there.
        std::uint64_t set_generation = 0;
    };

    // -- the answers -----------------------------------------------------

    void answer(std::uint64_t id, api_message message)
    {
        if (id != 0)
            context_.link.answer(id, std::move(message));
    }

    /// Counts a refusal and answers a request with it.  These messages are
    /// notifications, so for most of them `id` is zero and only the count
    /// moves: the plugin is told nothing it could react to.
    void refuse(std::uint64_t id, api_errc code, const std::string& text)
    {
        switch (code)
        {
        case api_errc::unsupported:
            ++counts_.unsupported;
            break;
        case api_errc::not_granted:
            ++counts_.not_granted;
            break;
        case api_errc::busy:
            ++counts_.busy;
            break;
        default:
            ++counts_.refused;
            break;
        }
        answer(id, error_answer(code, text));
    }

    void not_accepted(std::uint64_t id, std::string_view reason,
                      std::optional<std::uint64_t> rule = {},
                      std::string path = {})
    {
        ++counts_.refused;
        rules_result_message body;
        body.accepted = false;
        body.rule = rule;
        body.path = std::move(path);
        body.reason = plain(reason);
        auto message = encode_as(body, id);
        if (!message)
        {
            answer(id, error_answer(api_errc::refused,
                                    "the answer could not be sent"));
            return;
        }
        answer(id, std::move(*message));
    }

    /// The owner said no to an action.  A notification is only counted.
    void failed(std::uint64_t id, const error_code& why)
    {
        refuse(id, api_errc::refused, plain(why.message()));
    }

    // -- the checks every message shares ---------------------------------

    /// The budget: the actions of the second that began at `window_`.
    bool within_budget()
    {
        const auto now = clock_now();
        if (!window_.has_value() || now - *window_ >= std::chrono::seconds(1) ||
            now < *window_)
        {
            window_ = now;
            in_window_ = 0;
        }
        if (in_window_ >= max_fixture_actions_per_second)
            return false;
        ++in_window_;
        return true;
    }

    /// The checks that every operation shares.  True when it may go on; when
    /// not, a request was answered and a notification was counted.
    bool allowed(std::uint64_t id, std::uint64_t instance,
                 std::string_view place, bool have, permission needed,
                 const char* what)
    {
        if (!context_.instances || !context_.instances->running(instance))
        {
            refuse(id, api_errc::refused, "the instance does not run");
            return false;
        }
        if (!have)
        {
            refuse(id, api_errc::unsupported,
                   std::string("this engine cannot ") + what);
            return false;
        }
        if (!context_.may(needed))
        {
            refuse(id, api_errc::not_granted,
                   std::string("the plugin may not ") + what);
            return false;
        }
        if (!may_act(instance, place))
        {
            refuse(id, api_errc::refused,
                   "the instance may not act on that place");
            return false;
        }
        if (!within_budget())
        {
            refuse(id, api_errc::busy, "too many fixture actions in a second");
            return false;
        }
        return true;
    }

    bool may_act(std::uint64_t instance, std::string_view place)
    {
        if (!owner_.may_act)
            return false;
        try
        {
            return owner_.may_act(instance, place);
        }
        catch (...)
        {
            return false;
        }
    }

    template <class F> error_code call(F&& function)
    {
        try
        {
            return function();
        }
        catch (...)
        {
            return make_error_code(errc::internal);
        }
    }

    clock_type::time_point clock_now() const
    {
        return now_ ? now_() : clock_type::now();
    }

    clock_type::time_point due_in(std::uint64_t us) const
    {
        return clock_now() + std::chrono::microseconds(us);
    }

    /// The fixture of an instance the plugin holds and runs, of kind
    /// fixture, and that this handler made.  Nothing, with the reason told,
    /// when there is none.
    fixture_run* find_ready(std::uint64_t id, std::uint64_t instance)
    {
        const auto found = context_.instances
                               ? context_.instances->find(instance)
                               : std::nullopt;
        if (!found || !context_.instances->running(instance) ||
            found->spec.kind != extension_kind::fixture)
        {
            refuse(id, api_errc::refused,
                   "the instance is not a running fixture");
            return nullptr;
        }
        const auto here = runs_.find(instance);
        if (here == runs_.end())
        {
            refuse(id, api_errc::refused,
                   "this fixture was not made: the program has no port for it");
            return nullptr;
        }
        return &here->second;
    }

    /// The same, for what the owner reports: nothing is told and nothing is
    /// counted, because no plugin asked for it.
    fixture_run* find_running(std::uint64_t instance)
    {
        if (!context_.instances || !context_.instances->running(instance))
            return nullptr;
        const auto here = runs_.find(instance);
        return here == runs_.end() ? nullptr : &here->second;
    }

    // -- making a fixture ------------------------------------------------

    void begin(const instance_spec& spec)
    {
        if (failed_.contains(spec.instance))
            return;
        if (!context_.may(permission::ports_write))
        {
            // A fixture stands in for a device: it answers on the port.
            ++counts_.not_granted;
            failed_.insert(spec.instance);
            return;
        }
        std::optional<std::string> place;
        try
        {
            place =
                owner_.place_of ? owner_.place_of(spec.instance) : std::nullopt;
        }
        catch (...)
        {
            place.reset();
        }
        if (!place.has_value() || place->empty())
        {
            // Its port may not be there yet: a setup that is opening makes
            // the plugin ready before it makes its ports. The instance is
            // asked about again at the next `sync`, and counted once.
            if (unplaced_.insert(spec.instance).second)
                ++counts_.create_failed;
            return;
        }
        unplaced_.erase(spec.instance);
        fixture_run fresh;
        fresh.generation = ++generations_;
        fresh.place = *place;
        const std::uint64_t generation = fresh.generation;
        runs_.insert_or_assign(spec.instance, std::move(fresh));
        fixture_run& current = runs_.at(spec.instance);

        fixture_create_message body;
        body.instance = spec.instance;
        body.place = current.place;
        body.params = as_sent(spec.params);
        auto encoded = encode_as(body, placeholder_id);
        if (!encoded)
        {
            ++counts_.create_failed;
            runs_.erase(spec.instance);
            failed_.insert(spec.instance);
            return;
        }
        context_.link.request(
            std::move(*encoded),
            [alive = alive_, this, number = spec.instance,
             generation](error_code failure, const api_message& answer)
            {
                if (*alive)
                    created(number, generation, failure, answer);
            },
            create_timeout);
    }

    void created(std::uint64_t number, std::uint64_t generation,
                 error_code failure, const api_message& answer)
    {
        fixture_run* current = find_run(number, generation);
        if (current == nullptr)
            return;
        if (failure || std::holds_alternative<error_message>(answer.body))
        {
            ++counts_.create_failed;
            failed_.insert(number);
            end_run(number);
            return;
        }
        ++counts_.created;
        current->created = true;
    }

    fixture_run* find_run(std::uint64_t instance, std::uint64_t generation)
    {
        const auto here = runs_.find(instance);
        if (here == runs_.end() || here->second.generation != generation)
            return nullptr;
        return &here->second;
    }

    // -- what the plugin asks for ----------------------------------------

    void reply(const api_message& message)
    {
        const auto asked = decode_as<fixture_reply_message>(message);
        if (!asked)
        {
            refuse(message.id, api_errc::bad_request,
                   "the reply was not sent as it must be");
            return;
        }
        sync();
        fixture_run* current = find_ready(message.id, asked->instance);
        if (current == nullptr)
            return;
        if (!allowed(message.id, asked->instance, current->place,
                     static_cast<bool>(owner_.write), permission::ports_write,
                     "write to a port"))
        {
            return;
        }
        const std::uint64_t delay = asked->after_us.value_or(0);
        if (delay == 0)
        {
            const auto out =
                call([&] { return owner_.write(current->place, asked->data); });
            if (out)
            {
                failed(message.id, out);
                return;
            }
            ++counts_.written;
            return;
        }
        // The delay is the engine's: the bytes go onto the timeline of the
        // instance's set, and its scheduler writes them at their time.
        rules::action what;
        what.kind = rules::action_kind::reply;
        rules::reply_part part;
        part.kind = rules::part_kind::literal;
        part.bytes = asked->data;
        what.parts.push_back(std::move(part));
        hold(*current, due_in(delay), {std::move(what)});
    }

    void line_set(const api_message& message)
    {
        const auto asked = decode_as<fixture_line_set_message>(message);
        if (!asked)
        {
            refuse(message.id, api_errc::bad_request,
                   "the lines were not sent as they must be");
            return;
        }
        sync();
        fixture_run* current = find_ready(message.id, asked->instance);
        if (current == nullptr)
            return;
        if (!allowed(message.id, asked->instance, current->place,
                     static_cast<bool>(owner_.lines), permission::faults,
                     "set the lines of a fixture"))
        {
            return;
        }
        const std::uint64_t delay = asked->after_us.value_or(0);
        if (delay == 0)
        {
            const auto out =
                call([&] { return owner_.lines(current->place, *asked); });
            if (out)
            {
                failed(message.id, out);
                return;
            }
            ++counts_.lines_set;
            return;
        }
        rules::action what;
        what.kind = rules::action_kind::set_lines;
        if (asked->dtr.has_value())
        {
            what.lines.push_back(
                rules::line_value{control_line::dtr, *asked->dtr});
        }
        if (asked->rts.has_value())
        {
            what.lines.push_back(
                rules::line_value{control_line::rts, *asked->rts});
        }
        hold(*current, due_in(delay), {std::move(what)});
    }

    void fault(const api_message& message)
    {
        const auto asked = decode_as<fixture_fault_message>(message);
        if (!asked)
        {
            refuse(message.id, api_errc::bad_request,
                   "the fault was not sent as it must be");
            return;
        }
        sync();
        fixture_run* current = find_ready(message.id, asked->instance);
        if (current == nullptr)
            return;
        if (!allowed(message.id, asked->instance, current->place,
                     static_cast<bool>(owner_.fault), permission::faults,
                     "raise a fault"))
        {
            return;
        }
        const auto out =
            call([&] { return owner_.fault(current->place, asked->fault); });
        if (out)
        {
            failed(message.id, out);
            return;
        }
        ++counts_.faults;
    }

    void serial_break(const api_message& message)
    {
        const auto asked = decode_as<fixture_break_message>(message);
        if (!asked)
        {
            refuse(message.id, api_errc::bad_request,
                   "the break was not sent as it must be");
            return;
        }
        sync();
        fixture_run* current = find_ready(message.id, asked->instance);
        if (current == nullptr)
            return;
        if (!allowed(message.id, asked->instance, current->place,
                     static_cast<bool>(owner_.serial_break), permission::faults,
                     "make a break"))
        {
            return;
        }
        if (asked->after_us.value_or(0) != 0)
        {
            // The rule language has one break: the `line_error` of kind
            // `break`, which is one character time.  A break of a chosen
            // length has no rule, so its delay cannot be the engine's, and it
            // is not done rather than done late or at the wrong length.
            ++counts_.dropped;
            return;
        }
        const auto out = call(
            [&]
            {
                return owner_.serial_break(current->place, asked->duration_us);
            });
        if (out)
        {
            failed(message.id, out);
            return;
        }
        ++counts_.breaks;
    }

    /// The rule set of an instance of kind fixture is this handler's, because
    /// it is the device the plugin is standing in for and because a place
    /// holds one set, which this handler also uses for the delayed actions.
    /// Anything else is left to the engine handler, which is answered there.
    bool rules_set(const api_message& message)
    {
        const auto asked = decode_as<rules_set_message>(message);
        if (!asked)
            return false;
        const auto found = context_.instances
                               ? context_.instances->find(asked->instance)
                               : std::nullopt;
        if (!found || !context_.instances->running(asked->instance) ||
            found->spec.kind != extension_kind::fixture)
        {
            return false;
        }
        const auto here = runs_.find(asked->instance);
        if (here == runs_.end())
        {
            refuse(message.id, api_errc::refused,
                   "this fixture was not made: the program has no port for it");
            return true;
        }
        fixture_run& current = here->second;
        const bool have = owner_.rules_generation && owner_.install_rules &&
                          owner_.remove_rules;
        if (!have)
        {
            refuse(message.id, api_errc::unsupported,
                   "this engine cannot run rule sets for a fixture");
            return true;
        }
        // The document is read three times, as the engine handler reads it
        // (`engine_point.cpp`), and each reading answers in its own words.
        // `check_rule_set` is the shared gate of the plugin API: it reads and
        // compiles the text and turns the first problem into a reason and a
        // path that are safe to put on the wire.  The parse and the compile
        // below need the model, to check the role and the port the plugin
        // named and to change its timeline, and they report the problem at
        // the path the plugin wrote.  A set arrives when an instance is made
        // or changed, never with the bytes, so the reading is not paid for in
        // traffic.
        const rules_result_message checked = check_rule_set(*asked);
        if (!checked.accepted)
        {
            ++counts_.refused;
            auto text = encode_as(checked, message.id);
            if (text)
                answer(message.id, std::move(*text));
            else
                refuse(message.id, api_errc::refused,
                       "the rule set was not accepted");
            return true;
        }
        const std::string text(asked->data.begin(), asked->data.end());
        std::vector<rules::problem> problems;
        const auto parsed = rules::parse_rule_set(text, &problems);
        if (!parsed)
        {
            not_accepted(
                message.id,
                problems.empty() ? std::string("the set was not accepted")
                                 : problems.front().message,
                {}, problems.empty() ? std::string{} : problems.front().path);
            return true;
        }
        rules::rule_set_source script = parsed.value();
        if (script.attach.as != rules::role::station)
        {
            not_accepted(message.id,
                         "a fixture's set stands as the fixture, so its role "
                         "is \"station\"",
                         {}, "attach.role");
            return true;
        }
        if (script.attach.port != current.place)
        {
            not_accepted(message.id,
                         "the set must name the fixture's own port \"" +
                             current.place + "\"",
                         {}, "attach.port");
            return true;
        }
        // The set is compiled as the plugin wrote it, so that a problem is
        // told at the path the plugin will look at.
        problems.clear();
        const auto compiled = rules::compile(script, &problems);
        if (!compiled)
        {
            not_accepted(
                message.id,
                problems.empty() ? std::string("the set was not accepted")
                                 : problems.front().message,
                {}, problems.empty() ? std::string{} : problems.front().path);
            return true;
        }
        const set_needs needs = needs_of(*compiled.value());
        if ((needs.faults && !context_.may(permission::faults)) ||
            (needs.write && !context_.may(permission::ports_write)))
        {
            refuse(message.id, api_errc::not_granted,
                   "the plugin may not do what the rule set does");
            return true;
        }
        if (!may_act(asked->instance, current.place))
        {
            refuse(message.id, api_errc::refused,
                   "the instance may not act on that port");
            return true;
        }
        if (!within_budget())
        {
            refuse(message.id, api_errc::busy,
                   "too many fixture actions in a second");
            return true;
        }
        // A set that is there and is not this handler's is the user's, or
        // another plugin's: it is not replaced.
        std::optional<std::uint64_t> present;
        try
        {
            present = owner_.rules_generation(current.place);
        }
        catch (...)
        {
            present.reset();
        }
        if (present.has_value() &&
            (current.set_generation == 0 || *present != current.set_generation))
        {
            not_accepted(message.id,
                         "the port has a rule set that is not this "
                         "instance's",
                         {}, "attach.port");
            return true;
        }
        // The timeline of the new set is kept here, with the time each entry
        // is due, so that making the set again for a delayed reply does not
        // start it again.  What the old set held goes with the old set, as
        // the API says a new set replaces the old one.  An entry at the start
        // of the run is due now, and one microsecond from now keeps it on the
        // set that is being made.
        current.held.clear();
        const auto now = clock_now();
        for (const rules::timeline_entry& entry : script.timeline)
        {
            current.held.push_back(
                held_action{now + std::max(entry.at, rules::microseconds{1}),
                            entry.actions});
        }
        script.timeline.clear();
        current.script = script;
        if (!install(current, message.id))
            return true;
        rules_result_message accepted;
        accepted.accepted = true;
        auto reply_message = encode_as(accepted, message.id);
        if (!reply_message)
        {
            refuse(message.id, api_errc::refused,
                   "the answer could not be sent");
            return true;
        }
        answer(message.id, std::move(*reply_message));
        return true;
    }

    // -- the set, and what is held on it ---------------------------------

    /// Puts one timeline entry on the instance's set, so that the engine does
    /// it at `due`.  Nothing is promised when the set cannot be made again.
    void hold(fixture_run& current, clock_type::time_point due,
              std::vector<rules::action> what)
    {
        if (current.held.size() >= rules::max_timeline)
        {
            ++counts_.dropped;
            return;
        }
        current.held.push_back(held_action{due, std::move(what)});
        if (!install(current, 0))
        {
            current.held.pop_back();
            ++counts_.dropped;
            return;
        }
        ++counts_.held;
    }

    /// Compiles what the set of the instance's port should be now: the set
    /// the plugin wrote, with every action that has not been done and whose
    /// time has not come put at its time from now.  A request `id` is
    /// answered with what went wrong; a held action (whose `id` is zero) is
    /// only counted.  True when the set is on the port.
    bool install(fixture_run& current, std::uint64_t id)
    {
        const auto now = clock_now();
        std::vector<held_action> still;
        rules::rule_set_source merged;
        if (current.script.has_value())
            merged = *current.script;
        else
        {
            merged.attach.as = rules::role::station;
            merged.attach.port = current.place;
        }
        merged.timeline.clear();
        for (const held_action& each : current.held)
        {
            // An entry whose time has come was the engine's to do: it is not
            // promised a second time.
            if (each.due <= now)
                continue;
            still.push_back(each);
            rules::timeline_entry entry;
            entry.at =
                std::chrono::duration_cast<rules::microseconds>(each.due - now);
            entry.actions = each.what;
            merged.timeline.push_back(std::move(entry));
        }
        current.held.swap(still);
        if (merged.rules.empty() && merged.timeline.empty())
        {
            // Nothing to run: the same answer the compiler gives for such a
            // set, so that a request is always answered.
            if (id != 0)
                not_accepted(id, "the set has nothing to run", {}, "timeline");
            return false;
        }
        std::vector<rules::problem> problems;
        // The set to put on the port is not the one that was read above: its
        // timeline holds the actions of the plugin whose time has not come,
        // which is a different document and is compiled as one.
        const auto compiled = rules::compile(merged, &problems);
        if (!compiled)
        {
            if (id != 0)
            {
                not_accepted(
                    id,
                    problems.empty() ? std::string("the set was not accepted")
                                     : problems.front().message,
                    {},
                    problems.empty() ? std::string{} : problems.front().path);
            }
            else
                ++counts_.dropped;
            return false;
        }
        bool replace = current.set_generation != 0;
        if (replace && !still_there(current.place, current.set_generation))
        {
            // Someone took the set off: what is put there now is a new set,
            // not a replacement.
            current.set_generation = 0;
            replace = false;
        }
        std::shared_ptr<const rules::compiled_rule_set> set = compiled.value();
        std::vector<rules::problem> found;
        result<std::uint64_t> made = make_error_code(errc::internal);
        try
        {
            made = owner_.install_rules(set, replace, found);
        }
        catch (...)
        {
            made = make_error_code(errc::internal);
        }
        if (!made)
        {
            if (id != 0)
            {
                not_accepted(
                    id,
                    found.empty() ? made.error().message()
                                  : found.front().message,
                    {}, found.empty() ? std::string{} : found.front().path);
            }
            return false;
        }
        current.set_generation = made.value();
        ++counts_.rule_sets;
        return true;
    }

    bool still_there(const std::string& place, std::uint64_t generation)
    {
        if (!owner_.rules_generation)
            return false;
        try
        {
            const auto present = owner_.rules_generation(place);
            return present.has_value() && *present == generation;
        }
        catch (...)
        {
            return false;
        }
    }

    // -- the end ---------------------------------------------------------

    void remove_set(fixture_run& current)
    {
        if (current.set_generation == 0 || !owner_.remove_rules)
            return;
        try
        {
            owner_.remove_rules(current.place, current.set_generation);
        }
        catch (...)
        {
            // The program's own failure leaves a set that stays until the
            // port goes; nothing more can be done here.
            return;
        }
        current.set_generation = 0;
    }

    void end_run(std::uint64_t number)
    {
        const auto here = runs_.find(number);
        if (here == runs_.end())
            return;
        remove_set(here->second);
        runs_.erase(here);
    }

    void remove_all()
    {
        for (auto& [number, current] : runs_)
            remove_set(current);
        runs_.clear();
        failed_.clear();
        unplaced_.clear();
    }

    extension_context context_;
    fixture_owner owner_;
    std::function<clock_type::time_point()> now_;
    /// False once this object has gone, for what was asked of the plugin and
    /// answers later.  Read and written on the service's strand only.
    std::shared_ptr<bool> alive_;
    std::map<std::uint64_t, fixture_run> runs_;
    /// Instances this handler could not make a fixture for: not asked for
    /// again until the instance is made again.
    std::set<std::uint64_t> failed_;
    /// Instances whose port was not found: `sync` asks again.
    std::set<std::uint64_t> unplaced_;
    std::uint64_t generations_ = 0;
    fixture_counts counts_;
    std::optional<clock_type::time_point> window_;
    std::size_t in_window_ = 0;
};

} // namespace

std::unique_ptr<fixture_point>
make_fixture_point(const extension_context& context, fixture_owner owner,
                   std::function<std::chrono::steady_clock::time_point()> now)
{
    return std::make_unique<fixture_handler>(context, std::move(owner),
                                             std::move(now));
}

} // namespace vss::plugin::host
