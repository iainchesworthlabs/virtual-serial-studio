//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/plugin/host/engine_point.hpp>

#include <vss/core/bytes.hpp>
#include <vss/core/error.hpp>
#include <vss/plugin/api_engine.hpp>
#include <vss/plugin/api_fixture.hpp>
#include <vss/plugin/api_message.hpp>
#include <vss/plugin/host/extension.hpp>
#include <vss/plugin/manifest.hpp>
#include <vss/plugin/protocol.hpp>
#include <vss/rules/compile.hpp>
#include <vss/rules/parse.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vss::plugin::host
{

std::vector<std::string> engine_capabilities(const engine_owner& owner)
{
    std::vector<std::string> out;
    if (!owner.may_act)
        return out;
    if (owner.fault)
        out.emplace_back(engine_fault_capability);
    if (owner.lines)
        out.emplace_back(engine_lines_capability);
    if (owner.write)
        out.emplace_back(engine_write_capability);
    if (owner.slot)
        out.emplace_back(engine_slot_capability);
    if (owner.rules_generation && owner.install_rules && owner.remove_rules)
        out.emplace_back("engine_rules");
    if (owner.update_rules)
        out.emplace_back(rules_update_capability);
    if (owner.modifier_fault)
        out.emplace_back(modifier_fault_capability);
    if (owner.inject)
        out.emplace_back(modifier_inject_capability);
    return out;
}

namespace
{

/// What a rule set does, in the terms of the permissions.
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
        out = "the engine refused it";
    return out;
}

class engine_point final : public engine_handler
{
public:
    using clock_type = std::chrono::steady_clock;

    engine_point(extension_context context, engine_owner owner,
                 std::function<clock_type::time_point()> now)
        : context_(std::move(context)), owner_(std::move(owner)),
          now_(std::move(now))
    {
    }

    ~engine_point() override { remove_all(); }

    bool take(const api_message& message) override
    {
        if (message.op == engine_fault_message::op())
        {
            fault(message);
            return true;
        }
        if (message.op == engine_lines_message::op())
        {
            lines(message);
            return true;
        }
        if (message.op == engine_write_message::op())
        {
            write(message);
            return true;
        }
        if (message.op == engine_slot_message::op())
        {
            slot(message);
            return true;
        }
        if (message.op == update_rules_message::op())
        {
            update_rules(message);
            return true;
        }
        if (message.op == modifier_inject_message::op())
        {
            inject(message);
            return true;
        }
        if (message.op == modifier_fault_message::op())
        {
            modifier_fault(message);
            return true;
        }
        if (message.op == rules_set_message::op())
        {
            rules_set(message);
            return true;
        }
        return false;
    }

    void instances_changed() override
    {
        // A set belongs to an instance: when the instance stops, so does its
        // set.
        for (auto it = sets_.begin(); it != sets_.end();)
        {
            if (context_.instances &&
                context_.instances->running(it->second.instance))
            {
                ++it;
                continue;
            }
            remove_set(it->first, it->second);
            it = sets_.erase(it);
        }
    }

    void plugin_gone() override { remove_all(); }

    engine_counts counts() const override { return counts_; }
    std::size_t installed_sets() const override { return sets_.size(); }

private:
    /// A rule set this plugin put on a port.
    struct installed
    {
        std::uint64_t instance = 0;
        std::uint64_t generation = 0;
    };

    void remove_set(const std::string& place, const installed& set)
    {
        if (!owner_.remove_rules)
            return;
        try
        {
            owner_.remove_rules(place, set.generation);
        }
        catch (...)
        {
            // The program's own failure leaves a set that stays until the
            // port goes; nothing more can be done here.
            return;
        }
    }

    void remove_all()
    {
        for (const auto& [place, set] : sets_)
            remove_set(place, set);
        sets_.clear();
    }

    void answer(std::uint64_t id, api_message message)
    {
        if (id != 0)
            context_.link.answer(id, std::move(message));
    }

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

    void finish(std::uint64_t id)
    {
        engine_done_message body;
        body.action = ++next_action_;
        auto message = encode_as(body, id);
        if (!message)
        {
            refuse(id, api_errc::refused, "the answer could not be sent");
            return;
        }
        ++counts_.done;
        answer(id, std::move(*message));
    }

    /// The budget: the actions of the second that began at `window_`.
    bool within_budget()
    {
        const auto now = now_ ? now_() : clock_type::now();
        if (!window_.has_value() || now - *window_ >= std::chrono::seconds(1) ||
            now < *window_)
        {
            window_ = now;
            in_window_ = 0;
        }
        if (in_window_ >= max_engine_actions_per_second)
            return false;
        ++in_window_;
        return true;
    }

    /// The checks that every operation shares.  True when it may go on; when
    /// not, the request was answered.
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
        if (!place.empty() && !may_act(instance, place))
        {
            refuse(id, api_errc::refused,
                   "the instance may not act on that place");
            return false;
        }
        if (!within_budget())
        {
            refuse(id, api_errc::busy, "too many engine actions in a second");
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

    void settle(std::uint64_t id, const error_code& result)
    {
        if (result)
            refuse(id, api_errc::refused, plain(result.message()));
        else
            finish(id);
    }

    void fault(const api_message& message)
    {
        const auto asked = decode_as<engine_fault_message>(message);
        if (!asked)
        {
            refuse(message.id, api_errc::bad_request,
                   "the fault was not asked for as it must be");
            return;
        }
        if (!allowed(message.id, asked->instance, asked->place,
                     static_cast<bool>(owner_.fault), permission::faults,
                     "raise a fault"))
            return;
        settle(message.id,
               call([&] { return owner_.fault(asked->place, asked->fault); }));
    }

    void lines(const api_message& message)
    {
        const auto asked = decode_as<engine_lines_message>(message);
        if (!asked)
        {
            refuse(message.id, api_errc::bad_request,
                   "the lines were not asked for as they must be");
            return;
        }
        if (!allowed(message.id, asked->instance, asked->place,
                     static_cast<bool>(owner_.lines), permission::faults,
                     "set lines"))
            return;
        settle(message.id,
               call([&] { return owner_.lines(asked->place, *asked); }));
    }

    void write(const api_message& message)
    {
        auto asked = decode_as<engine_write_message>(message);
        if (!asked)
        {
            refuse(message.id, api_errc::bad_request,
                   "the write was not asked for as it must be");
            return;
        }
        if (!allowed(message.id, asked->instance, asked->place,
                     static_cast<bool>(owner_.write), permission::ports_write,
                     "write to a port"))
            return;
        settle(message.id, call(
                               [&]
                               {
                                   return owner_.write(asked->place,
                                                       std::move(asked->data));
                               }));
    }

    void slot(const api_message& message)
    {
        const auto asked = decode_as<engine_slot_message>(message);
        if (!asked)
        {
            refuse(message.id, api_errc::bad_request,
                   "the slot was not asked for as it must be");
            return;
        }
        if (!allowed(message.id, asked->instance, asked->place,
                     static_cast<bool>(owner_.slot), permission::ports_write,
                     "fill a slot"))
            return;
        // Only the set that this plugin put on the port has a slot it may
        // fill.
        const auto mine = sets_.find(asked->place);
        if (mine == sets_.end() || mine->second.instance != asked->instance ||
            !still_there(asked->place, mine->second))
        {
            refuse(message.id, api_errc::refused,
                   "the instance has no rule set on that port");
            return;
        }
        settle(message.id, call(
                               [&]
                               {
                                   return owner_.slot(asked->place, asked->slot,
                                                      asked->data);
                               }));
    }

    void update_rules(const api_message& message)
    {
        const auto asked = decode_as<update_rules_message>(message);
        if (!asked)
        {
            refuse(message.id, api_errc::bad_request,
                   "the rules were not asked for as they must be");
            return;
        }
        // Either permission will do: the set that is switched was installed
        // with the permissions that it needed.
        const permission needed = context_.may(permission::ports_write)
                                      ? permission::ports_write
                                      : permission::faults;
        if (!allowed(message.id, asked->instance, asked->place,
                     static_cast<bool>(owner_.update_rules), needed,
                     "switch rules"))
            return;
        const auto mine = sets_.find(asked->place);
        if (mine == sets_.end() || mine->second.instance != asked->instance ||
            !still_there(asked->place, mine->second))
        {
            refuse(message.id, api_errc::refused,
                   "the instance has no rule set on that port");
            return;
        }
        settle(
            message.id,
            call([&]
                 { return owner_.update_rules(asked->place, asked->rules); }));
    }

    void inject(const api_message& message)
    {
        auto asked = decode_as<modifier_inject_message>(message);
        if (!asked)
        {
            refuse(message.id, api_errc::bad_request,
                   "the inject was not asked for as it must be");
            return;
        }
        if (!allowed(message.id, asked->instance, {},
                     static_cast<bool>(owner_.inject), permission::ports_write,
                     "write into a link"))
            return;
        settle(message.id, call(
                               [&]
                               {
                                   return owner_.inject(asked->instance,
                                                        asked->direction,
                                                        std::move(asked->data));
                               }));
    }

    void modifier_fault(const api_message& message)
    {
        const auto asked = decode_as<modifier_fault_message>(message);
        if (!asked)
        {
            refuse(message.id, api_errc::bad_request,
                   "the fault was not asked for as it must be");
            return;
        }
        if (!allowed(message.id, asked->instance, {},
                     static_cast<bool>(owner_.modifier_fault),
                     permission::faults, "raise a fault on a link"))
            return;
        settle(message.id, call(
                               [&]
                               {
                                   return owner_.modifier_fault(
                                       asked->instance, asked->direction,
                                       asked->fault);
                               }));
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

    bool still_there(const std::string& place, const installed& set)
    {
        if (!owner_.rules_generation)
            return false;
        try
        {
            const auto now = owner_.rules_generation(place);
            return now.has_value() && *now == set.generation;
        }
        catch (...)
        {
            return false;
        }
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

    void rules_set(const api_message& message)
    {
        const auto asked = decode_as<rules_set_message>(message);
        if (!asked)
        {
            refuse(message.id, api_errc::bad_request,
                   "the rule set was not sent as it must be");
            return;
        }
        if (!context_.instances ||
            !context_.instances->running(asked->instance))
        {
            refuse(message.id, api_errc::refused, "the instance does not run");
            return;
        }
        const bool have = owner_.rules_generation && owner_.install_rules &&
                          owner_.remove_rules;
        if (!have)
        {
            refuse(message.id, api_errc::unsupported,
                   "this engine cannot run rule sets for a plugin");
            return;
        }
        // What is wrong with the set is told first, as it is for a fixture.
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
            return;
        }
        std::string text(asked->data.begin(), asked->data.end());
        std::vector<rules::problem> problems;
        auto compiled = rules::compile_rule_set(text, &problems);
        if (!compiled)
        {
            not_accepted(message.id,
                         problems.empty()
                             ? std::string("the set was not accepted")
                             : problems.front().message);
            return;
        }
        const std::shared_ptr<const rules::compiled_rule_set> set =
            compiled.value();
        const std::string place = set->attach.port;
        if (set->attach.as != rules::role::peer || place.empty())
        {
            not_accepted(message.id, "only a set for a port can be put there",
                         {}, "attach");
            return;
        }
        const set_needs needs = needs_of(*set);
        if ((needs.faults && !context_.may(permission::faults)) ||
            (needs.write && !context_.may(permission::ports_write)))
        {
            refuse(message.id, api_errc::not_granted,
                   "the plugin may not do what the rule set does");
            return;
        }
        if (!may_act(asked->instance, place))
        {
            refuse(message.id, api_errc::refused,
                   "the instance may not act on that port");
            return;
        }
        if (!within_budget())
        {
            refuse(message.id, api_errc::busy,
                   "too many engine actions in a second");
            return;
        }
        // A set that is there and is not this plugin's is the user's, or
        // another plugin's: it is not replaced.
        std::optional<std::uint64_t> present;
        try
        {
            present = owner_.rules_generation(place);
        }
        catch (...)
        {
            present.reset();
        }
        bool replace = false;
        if (present.has_value())
        {
            const auto mine = sets_.find(place);
            if (mine == sets_.end() || mine->second.generation != *present ||
                mine->second.instance != asked->instance)
            {
                not_accepted(message.id,
                             "the port has a rule set that is not this "
                             "instance's",
                             {}, "attach.port");
                return;
            }
            replace = true;
        }
        problems.clear();
        result<std::uint64_t> made = make_error_code(errc::internal);
        try
        {
            made = owner_.install_rules(set, replace, problems);
        }
        catch (...)
        {
            made = make_error_code(errc::internal);
        }
        if (!made)
        {
            not_accepted(
                message.id,
                problems.empty() ? made.error().message()
                                 : problems.front().message,
                {}, problems.empty() ? std::string{} : problems.front().path);
            return;
        }
        sets_[place] = installed{asked->instance, made.value()};
        ++counts_.rule_sets;
        rules_result_message accepted;
        accepted.accepted = true;
        auto reply = encode_as(accepted, message.id);
        if (!reply)
        {
            refuse(message.id, api_errc::refused,
                   "the answer could not be sent");
            return;
        }
        answer(message.id, std::move(*reply));
    }

    extension_context context_;
    engine_owner owner_;
    std::function<clock_type::time_point()> now_;
    engine_counts counts_;
    std::uint64_t next_action_ = 0;
    std::optional<clock_type::time_point> window_;
    std::size_t in_window_ = 0;
    /// The sets this plugin put on a port, by the name of the port.
    std::map<std::string, installed, std::less<>> sets_;
};

} // namespace

std::unique_ptr<engine_handler>
make_engine_point(const extension_context& context, engine_owner owner,
                  std::function<std::chrono::steady_clock::time_point()> now)
{
    return std::make_unique<engine_point>(context, std::move(owner),
                                          std::move(now));
}

} // namespace vss::plugin::host
