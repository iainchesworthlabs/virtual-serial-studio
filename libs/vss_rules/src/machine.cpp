//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/rules/machine.hpp>

#include <vss/core/profile.hpp>

#include <algorithm>
#include <chrono>
#include <numeric>
#include <utility>

namespace vss::rules {

namespace {

time_point after(time_point from, microseconds delay)
{
    return from + std::chrono::duration_cast<clock_type::duration>(delay);
}

std::uint16_t crc16_modbus(bytes_view data)
{
    std::uint16_t crc = 0xffff;
    for (const byte value : data)
    {
        crc = static_cast<std::uint16_t>(crc ^ value);
        for (int bit = 0; bit < 8; ++bit)
        {
            const bool low = (crc & 1U) != 0;
            crc = static_cast<std::uint16_t>(crc >> 1U);
            if (low)
                crc = static_cast<std::uint16_t>(crc ^ 0xa001U);
        }
    }
    return crc;
}

std::uint16_t crc16_ccitt(bytes_view data)
{
    std::uint16_t crc = 0xffff;
    for (const byte value : data)
    {
        crc = static_cast<std::uint16_t>(crc ^ (value << 8U));
        for (int bit = 0; bit < 8; ++bit)
        {
            const bool high = (crc & 0x8000U) != 0;
            crc = static_cast<std::uint16_t>(crc << 1U);
            if (high)
                crc = static_cast<std::uint16_t>(crc ^ 0x1021U);
        }
    }
    return crc;
}

/// Applies a fault to bytes that are about to be sent.
void apply_fault(const fault_spec& fault, byte_buffer& bytes,
                 unsigned& copies)
{
    switch (fault.kind)
    {
    case fault_kind::none:
        break;
    case fault_kind::drop:
        copies = 0;
        break;
    case fault_kind::corrupt:
        for (std::size_t i = 0;
             i < fault.xor_with.size() && fault.at + i < bytes.size(); ++i)
            bytes[fault.at + i] =
                static_cast<byte>(bytes[fault.at + i] ^ fault.xor_with[i]);
        break;
    case fault_kind::truncate:
        if (fault.keep < bytes.size())
            bytes.resize(fault.keep);
        break;
    case fault_kind::duplicate:
        copies = 2;
        break;
    }
}

} // namespace

/// Names the gate and the time of the call that decides firings, for as long
/// as the call lasts.  A call may be made inside another (`feed` ticks).
class machine::gate_scope
{
public:
    gate_scope(machine& owner, firing_gate* gate, time_point when)
        : owner_(owner), gate_(gate), time_(when)
    {
        swap_with_owner();
    }

    gate_scope(const gate_scope&) = delete;
    gate_scope& operator=(const gate_scope&) = delete;

    ~gate_scope() { swap_with_owner(); }

private:
    /// Trades what the owner has for what this holds: on the way in the owner
    /// gets the new gate and time and this holds the old ones, and on the way
    /// out it is the other way round.
    void swap_with_owner() noexcept
    {
        std::swap(owner_.gate_, gate_);
        std::swap(owner_.call_time_, time_);
    }

    machine& owner_;
    firing_gate* gate_;
    time_point time_;
};

void append_check(check_kind kind, bytes_view over, byte_buffer& to)
{
    switch (kind)
    {
    case check_kind::crc16_modbus:
    {
        const std::uint16_t crc = crc16_modbus(over);
        to.push_back(static_cast<byte>(crc & 0xffU));
        to.push_back(static_cast<byte>(crc >> 8U));
        break;
    }
    case check_kind::crc16_ccitt:
    {
        const std::uint16_t crc = crc16_ccitt(over);
        to.push_back(static_cast<byte>(crc >> 8U));
        to.push_back(static_cast<byte>(crc & 0xffU));
        break;
    }
    case check_kind::sum8:
        to.push_back(static_cast<byte>(
            std::accumulate(over.begin(), over.end(), 0U) & 0xffU));
        break;
    case check_kind::xor8:
    {
        unsigned value = 0;
        for (const byte each : over)
            value ^= each;
        to.push_back(static_cast<byte>(value));
        break;
    }
    case check_kind::lrc:
    {
        const unsigned sum = std::accumulate(over.begin(), over.end(), 0U);
        to.push_back(static_cast<byte>((0U - sum) & 0xffU));
        break;
    }
    }
}

machine::machine(std::shared_ptr<const compiled_rule_set> set,
                 std::uint64_t run_seed)
    : set_(std::move(set))
    , seed_(set_->seed.value_or(run_seed))
    , slots_(set_->slot_values)
{
    rules_.reserve(set_->rules.size());
    std::size_t words = 0;
    for (const auto& each : set_->rules)
    {
        rule_state runtime;
        runtime.first_word = words;
        runtime.source =
            generator(derive_stream(seed_, set_->name, each.name));
        runtime.step_runs.assign(each.sequence.size(), 0);
        words += each.words;
        rules_.push_back(std::move(runtime));
    }
    shift_.assign(words, 0);

    for (std::size_t index = 0; index < set_->rules.size(); ++index)
    {
        if (set_->rules[index].kind == trigger_kind::quiet)
            quiet_order_.push_back(index);
    }
    std::stable_sort(quiet_order_.begin(), quiet_order_.end(),
                     [this](std::size_t a, std::size_t b)
                     {
                         return set_->rules[a].quiet < set_->rules[b].quiet;
                     });
}

std::vector<firing> machine::start(time_point origin, firing_gate* gate)
{
    const gate_scope scope(*this, gate, origin);
    origin_ = origin;
    std::vector<std::size_t> order(set_->timeline.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(),
                     [this](std::size_t a, std::size_t b)
                     {
                         return set_->timeline[a].at < set_->timeline[b].at;
                     });

    std::vector<firing> out;
    out.reserve(order.size());
    for (const std::size_t index : order)
    {
        const auto& entry = set_->timeline[index];
        firing entry_firing;
        entry_firing.step = index;
        entry_firing.offset = seen_;
        entry_firing.start = after(origin, entry.at);
        entry_firing.end = entry_firing.start;
        plan(entry.actions, nullptr, 0, {}, entry_firing);
        out.push_back(std::move(entry_firing));
    }
    return out;
}

void machine::feed(bytes_view data, time_point when, std::vector<firing>& out,
                   firing_gate* gate)
{
    VSS_PROFILE_ZONE("rules.feed");

    const gate_scope scope(*this, gate, when);
    tick(when, out, gate);
    if (data.empty())
        return;

    const std::size_t longest = set_->longest_pattern;
    boundaries_.push_back(boundary{
        seen_, when,
        any_seen_ ? when - last_arrival_ : clock_type::duration::max()});
    // A match that ends from here on starts no earlier than `longest` bytes
    // back, so older chunk boundaries are not needed.
    const std::uint64_t oldest = seen_ >= longest ? seen_ - longest : 0;
    std::size_t stale = 0;
    while (stale + 1 < boundaries_.size() &&
           boundaries_[stale + 1].offset <= oldest)
        ++stale;
    boundaries_.erase(boundaries_.begin(),
                      boundaries_.begin() +
                          static_cast<std::ptrdiff_t>(stale));

    for (const byte value : data)
    {
        const std::uint64_t offset = seen_++;
        ++stats_.bytes_seen;
        // A byte ends the silence a rule was waiting for.
        waiting_.reset();
        if (longest == 0)
            continue;

        recent_.push_back(value);
        if (recent_.size() > 2 * longest)
            recent_.erase(recent_.begin(),
                          recent_.end() -
                              static_cast<std::ptrdiff_t>(longest));

        // Every rule sees every byte, so that a rule's partial match does
        // not depend on what the rules before it did with the byte.
        std::size_t now = no_index;
        std::size_t later = no_index;
        for (std::size_t index = 0; index < rules_.size(); ++index)
        {
            const compiled_rule& rule = set_->rules[index];
            if (rule.kind != trigger_kind::bytes || !advance(index, value))
                continue;
            if (rules_[index].finished ||
                (rule.state != no_index && rule.state != state_))
                continue;
            const std::uint64_t first = offset + 1 - rule.length;
            const bool gapped = rule.gap.count() != 0;
            if (gapped && rule.where != gap_where::after &&
                !gap_before_holds(rule, first))
                continue;
            std::size_t& best =
                gapped && rule.where != gap_where::before ? later : now;
            if (best == no_index || rule.length > set_->rules[best].length)
                best = index;
        }

        const std::size_t chosen = now != no_index ? now : later;
        if (chosen == no_index)
            continue;
        const compiled_rule& rule = set_->rules[chosen];
        const std::uint64_t first = offset + 1 - rule.length;
        const bytes_view matched(recent_.data() + recent_.size() -
                                     rule.length,
                                 rule.length);
        if (now != no_index)
        {
            fire(chosen, first, matched, time_of(first), when, out);
            consume();
        }
        else
        {
            waiting_ = waiting{chosen,
                               first,
                               time_of(first),
                               when,
                               after(when, rule.gap),
                               byte_buffer(matched.begin(), matched.end())};
        }
    }

    last_arrival_ = when;
    any_seen_ = true;
    // The bytes ended a silence, and the next one is counted from them.
    for (const std::size_t index : quiet_order_)
        rules_[index].quiet_spent = false;
}

void machine::lines_changed(control_lines before, control_lines after_change,
                            time_point when, std::vector<firing>& out,
                            firing_gate* gate)
{
    const gate_scope scope(*this, gate, when);
    for (std::size_t index = 0; index < rules_.size(); ++index)
    {
        const compiled_rule& rule = set_->rules[index];
        if (rule.kind != trigger_kind::lines || rules_[index].finished ||
            (rule.state != no_index && rule.state != state_))
            continue;
        bool all_hold = true;
        bool any_changed = false;
        for (const auto& wanted : rule.lines)
        {
            all_hold = all_hold &&
                       after_change.test(wanted.which) == wanted.high;
            any_changed = any_changed || before.test(wanted.which) !=
                                             after_change.test(wanted.which);
        }
        if (all_hold && any_changed)
        {
            fire_event_rule(index, when, out);
            return;
        }
    }
}

void machine::port_changed(port_event what, time_point when,
                           std::vector<firing>& out, firing_gate* gate)
{
    const gate_scope scope(*this, gate, when);
    for (std::size_t index = 0; index < rules_.size(); ++index)
    {
        const compiled_rule& rule = set_->rules[index];
        if (rule.kind != trigger_kind::port || rule.port != what ||
            rules_[index].finished ||
            (rule.state != no_index && rule.state != state_))
            continue;
        fire_event_rule(index, when, out);
        return;
    }
}

void machine::signal(std::size_t index, bytes_view carried, time_point cause,
                     time_point when, std::vector<firing>& out,
                     firing_gate* gate)
{
    const gate_scope scope(*this, gate, when);
    if (carried.size() > max_signal_bytes)
        carried = carried.first(max_signal_bytes);
    for (std::size_t each = 0; each < rules_.size(); ++each)
    {
        const compiled_rule& rule = set_->rules[each];
        if (rule.kind != trigger_kind::signal || rule.signal != index ||
            rules_[each].finished ||
            (rule.state != no_index && rule.state != state_))
            continue;
        fire(each, seen_, carried, when, when, out, &cause);
        return;
    }
}

void machine::tick(time_point now, std::vector<firing>& out, firing_gate* gate)
{
    VSS_PROFILE_ZONE("rules.tick");

    const gate_scope scope(*this, gate, now);
    // What became due is taken in the order of its time, because a firing
    // may change the state the next one is judged in.  The order of
    // `quiet_order_` is the order of the deadlines: they are all counted
    // from the last byte.
    std::size_t next = 0;
    for (;;)
    {
        while (next < quiet_order_.size() &&
               (!any_seen_ || rules_[quiet_order_[next]].quiet_spent))
            ++next;
        const bool quiet_due = next < quiet_order_.size() &&
                               quiet_deadline(quiet_order_[next]) <= now;
        // At the same instant the rule that matched bytes goes first.
        if (waiting_ && waiting_->deadline <= now &&
            (!quiet_due ||
             waiting_->deadline <= quiet_deadline(quiet_order_[next])))
        {
            const waiting ready = std::move(*waiting_);
            waiting_.reset();
            fire_waiting(ready, out);
            continue;
        }
        if (!quiet_due)
            return;

        const std::size_t index = quiet_order_[next];
        const compiled_rule& rule = set_->rules[index];
        rules_[index].quiet_spent = true;
        if (rules_[index].finished ||
            (rule.state != no_index && rule.state != state_))
            continue;
        const time_point at = quiet_deadline(index);
        fire(index, seen_, {}, at, at, out);
    }
}

void machine::fire_waiting(const waiting& ready, std::vector<firing>& out)
{
    const compiled_rule& rule = set_->rules[ready.rule];
    // A line rule may have changed the state while this one waited.
    if (rules_[ready.rule].finished ||
        (rule.state != no_index && rule.state != state_))
        return;
    fire(ready.rule, ready.offset, ready.bytes, ready.start, ready.end, out);
    consume();
}

time_point machine::quiet_deadline(std::size_t rule) const
{
    return after(last_arrival_, set_->rules[rule].quiet);
}

std::optional<time_point> machine::next_deadline() const
{
    std::optional<time_point> next;
    if (waiting_)
        next = waiting_->deadline;
    if (any_seen_)
    {
        for (const std::size_t index : quiet_order_)
        {
            if (rules_[index].quiet_spent || rules_[index].finished)
                continue;
            // The first one left is the earliest.
            const time_point due = quiet_deadline(index);
            if (!next || due < *next)
                next = due;
            break;
        }
    }
    return next;
}

bytes_view machine::slot(std::size_t index) const
{
    if (index >= slots_.size())
        return {};
    return slots_[index];
}

result<void> machine::set_slot(std::size_t index, bytes_view value)
{
    if (index >= slots_.size())
        return make_error_code(errc::not_found);
    if (value.size() > max_slot_bytes)
        return make_error_code(errc::invalid_argument);
    slots_[index].assign(value.begin(), value.end());
    return {};
}

result<void> machine::set_state(std::size_t index)
{
    if (index >= set_->states.size())
        return make_error_code(errc::not_found);
    state_ = index;
    return {};
}

byte_buffer machine::unmatched_tail() const
{
    const std::size_t longest = set_->longest_pattern;
    if (longest < 2)
        return {};
    const std::size_t keep = std::min(recent_.size(), longest - 1);
    return byte_buffer(recent_.end() - static_cast<std::ptrdiff_t>(keep),
                       recent_.end());
}

bool machine::advance(std::size_t rule, byte value)
{
    const compiled_rule& compiled = set_->rules[rule];
    std::uint64_t* bits = shift_.data() + rules_[rule].first_word;
    const std::uint64_t* accept =
        compiled.accept.data() + std::size_t{value} * compiled.words;
    // Shift-And: bit i is set when the last i + 1 bytes are the first i + 1
    // of the pattern.
    std::uint64_t carry = 1;
    for (std::size_t word = 0; word < compiled.words; ++word)
    {
        const std::uint64_t shifted = (bits[word] << 1U) | carry;
        carry = bits[word] >> 63U;
        bits[word] = shifted & accept[word];
    }
    const std::size_t last = compiled.length - 1;
    return ((bits[last / 64] >> (last % 64)) & 1U) != 0;
}

bool machine::gap_before_holds(const compiled_rule& rule,
                               std::uint64_t first_offset) const
{
    // Silence is known only at the start of a chunk: bytes inside one
    // arrived together.
    for (auto it = boundaries_.rbegin(); it != boundaries_.rend(); ++it)
    {
        if (it->offset == first_offset)
            return it->quiet >=
                   std::chrono::duration_cast<clock_type::duration>(rule.gap);
        if (it->offset < first_offset)
            break;
    }
    return false;
}

time_point machine::time_of(std::uint64_t offset) const
{
    for (auto it = boundaries_.rbegin(); it != boundaries_.rend(); ++it)
    {
        if (it->offset <= offset)
            return it->when;
    }
    return boundaries_.empty() ? time_point{} : boundaries_.front().when;
}

void machine::take_over(const machine& old, bool carry)
{
    const std::size_t longest = set_->longest_pattern;
    byte_buffer tail = old.unmatched_tail();
    if (longest < 2)
        tail.clear();
    else if (tail.size() > longest - 1)
        tail.erase(tail.begin(),
                   tail.end() - static_cast<std::ptrdiff_t>(longest - 1));

    // The stream as `old` knew it, less the bytes that are fed again below.
    seen_ = old.seen_ - tail.size();
    boundaries_ = old.boundaries_;
    any_seen_ = old.any_seen_;
    last_arrival_ = old.last_arrival_;
    last_due_ = old.last_due_;
    for (const byte value : tail)
    {
        ++seen_;
        recent_.push_back(value);
        for (std::size_t index = 0; index < rules_.size(); ++index)
        {
            if (set_->rules[index].kind == trigger_kind::bytes)
                static_cast<void>(advance(index, value));
        }
    }

    if (!carry)
        return;
    const compiled_rule_set& before = *old.set_;
    if (old.state_ < before.states.size())
    {
        const auto same = std::find(set_->states.begin(), set_->states.end(),
                                    before.states[old.state_]);
        if (same != set_->states.end())
            state_ = static_cast<std::size_t>(same - set_->states.begin());
    }
    for (std::size_t slot = 0; slot < set_->slot_names.size(); ++slot)
    {
        const auto same =
            std::find(before.slot_names.begin(), before.slot_names.end(),
                      set_->slot_names[slot]);
        if (same != before.slot_names.end())
            slots_[slot] = old.slots_[static_cast<std::size_t>(
                same - before.slot_names.begin())];
    }
    for (std::size_t index = 0; index < rules_.size(); ++index)
    {
        const compiled_rule& compiled = set_->rules[index];
        const auto same =
            std::find_if(before.rules.begin(), before.rules.end(),
                         [&](const compiled_rule& each)
                         { return each.name == compiled.name; });
        if (same == before.rules.end())
            continue;
        const rule_state& was =
            old.rules_[static_cast<std::size_t>(same - before.rules.begin())];
        rule_state& runtime = rules_[index];
        runtime.matches = was.matches;
        if (was.step_runs.size() == runtime.step_runs.size())
            runtime.step_runs = was.step_runs;
        const std::uint64_t steps = compiled.sequence.size();
        runtime.finished =
            (compiled.count != 0 && runtime.matches >= compiled.count) ||
            (compiled.then == after_sequence::stop &&
             runtime.matches >= steps);
    }
}

void machine::resync()
{
    consume();
    boundaries_.clear();
    any_seen_ = false;
}

void machine::consume()
{
    std::fill(shift_.begin(), shift_.end(), std::uint64_t{0});
    recent_.clear();
    waiting_.reset();
}

void machine::fire_event_rule(std::size_t rule, time_point when,
                              std::vector<firing>& out)
{
    fire(rule, seen_, {}, when, when, out);
}

void machine::fire(std::size_t rule, std::uint64_t offset, bytes_view matched,
                   time_point start, time_point end, std::vector<firing>& out,
                   const time_point* cause)
{
    // Asked before anything changes: a refused firing is only counted, so
    // the set is as it was, and no reply of it is built.  The caller goes on
    // as after a firing: it consumes the match, marks a quiet rule spent and
    // drops a match that was waiting for its gap.
    if (gate_ != nullptr && !gate_->admit_firing(call_time_))
    {
        ++stats_.firings;
        ++stats_.refused;
        return;
    }

    const compiled_rule& compiled = set_->rules[rule];
    rule_state& runtime = rules_[rule];

    const std::uint64_t position = runtime.matches++;
    const std::uint64_t steps = compiled.sequence.size();
    std::uint64_t step = position;
    if (compiled.then == after_sequence::repeat)
        step = position % steps;
    else if (compiled.then == after_sequence::hold)
        step = std::min(position, steps - 1);
    runtime.finished =
        (compiled.count != 0 && runtime.matches >= compiled.count) ||
        (compiled.then == after_sequence::stop && runtime.matches >= steps);

    firing fired;
    fired.rule = rule;
    fired.step = static_cast<std::size_t>(step);
    fired.ordinal = runtime.matches;
    fired.offset = offset;
    fired.start = start;
    fired.end = end;
    ++stats_.firings;
    if (cause != nullptr)
    {
        fired.signal = compiled.signal;
        fired.cause = *cause;
        fired.signal_bytes = matched.size();
    }
    else
    {
        fired.length = matched.size();
        stats_.bytes_matched += matched.size();
    }

    const compiled_step& chosen = compiled.sequence[fired.step];
    if (chosen.chance_ppm < chance_always &&
        runtime.source.between(0, chance_always - 1) >= chosen.chance_ppm)
    {
        fired.skipped = true;
        ++stats_.skipped;
    }
    else
    {
        plan(chosen.actions, &runtime, runtime.step_runs[fired.step]++, matched,
             fired);
    }
    out.push_back(std::move(fired));
}

void machine::plan(const std::vector<compiled_action>& actions,
                   rule_state* runtime, std::uint64_t position,
                   bytes_view matched, firing& into)
{
    // The timeline has no rule and draws nothing: its actions take no delay.
    generator unused;
    generator& source = runtime != nullptr ? runtime->source : unused;
    time_point previous = into.end;

    for (std::size_t index = 0; index < actions.size(); ++index)
    {
        const compiled_action& action = actions[index];
        planned_action planned;
        planned.kind = action.kind;
        planned.index = index;
        planned.how = action.when.how;
        planned.source = &action;
        planned.due = into.end;

        if (action.kind == action_kind::set_state)
        {
            // At a match the state changes now.  On the timeline it changes
            // at the entry's time, which the engine does with set_state().
            if (runtime != nullptr)
                state_ = action.state;
        }
        else if (action.kind == action_kind::set_slot)
        {
            if (action.slot < slots_.size() && action.last < matched.size())
                slots_[action.slot].assign(
                    matched.begin() +
                        static_cast<std::ptrdiff_t>(action.first),
                    matched.begin() +
                        static_cast<std::ptrdiff_t>(action.last + 1));
        }
        else
        {
            planned.drawn = draw_delay(action.when.delay, source, position);
            time_point from = into.end;
            if (action.when.after == edge::match_start)
                from = into.start;
            else if (action.when.after == edge::previous)
                from = previous;
            else if (action.when.after == edge::run_start)
                from = origin_;
            else if (action.when.after == edge::cause)
                from = into.cause;
            planned.due = after(from, planned.drawn);
            // The timeline and absolute times are not held back by replies.
            if (runtime != nullptr && set_->order == ordering::fifo &&
                action.when.after != edge::run_start)
            {
                planned.due = std::max(planned.due, last_due_);
                last_due_ = planned.due;
            }
            previous = planned.due;
        }

        // What waits is asked for: a rule's `set_state` and `set_slot` have
        // been done and wait for nothing.  The draw above was taken, so the
        // seeded stream is the same whatever was refused.
        const bool waits =
            runtime == nullptr || (action.kind != action_kind::set_state &&
                                   action.kind != action_kind::set_slot);
        // Under a gate the ones that do not wait are not kept either: nothing
        // reads them, and a chunk may carry out thousands of firings of
        // sixteen of them.
        if (gate_ != nullptr && (!waits || !gate_->admit_action()))
            continue;

        if (action.kind == action_kind::reply)
        {
            planned.bytes = render(action, matched, planned.cut);
            planned.fault = action.fault.kind;
            apply_fault(action.fault, planned.bytes, planned.copies);
            ++stats_.replies;
            stats_.reply_bytes += planned.bytes.size() * planned.copies;
            if (action.fault.kind != fault_kind::none)
                ++stats_.faults;
        }
        else if (action.kind == action_kind::pass)
        {
            planned.bytes.assign(matched.begin(), matched.end());
            planned.fault = action.fault.kind;
            apply_fault(action.fault, planned.bytes, planned.copies);
            if (action.fault.kind != fault_kind::none)
                ++stats_.faults;
        }
        into.actions.push_back(std::move(planned));
    }
}

byte_buffer machine::render(const compiled_action& action, bytes_view matched,
                            bool& cut) const
{
    // The bytes a part adds, for all but a check.
    const auto contents = [&](const compiled_part& each) -> bytes_view
    {
        const reply_part& part = each.part;
        if (part.kind == part_kind::literal)
            return part.bytes;
        if (part.kind == part_kind::slot && each.slot < slots_.size())
            return slots_[each.slot];
        if (part.kind == part_kind::match && part.last < matched.size() &&
            part.first <= part.last)
            return matched.subspan(part.first, part.last - part.first + 1);
        return {};
    };

    // The buffer is made once, at the size the reply will have and no larger
    // than a reply may be, and it is never grown past it: what does not fit
    // is not built, so the buffer that is kept is as small as the reply.
    std::size_t wanted = 0;
    for (const compiled_part& each : action.parts)
        wanted += each.part.kind == part_kind::check ? std::size_t{2}
                                                     : contents(each).size();
    byte_buffer out;
    out.reserve(std::min(wanted, max_reply_bytes));

    const auto append = [&](bytes_view what)
    {
        const std::size_t room = max_reply_bytes - out.size();
        if (what.size() > room)
        {
            what = what.first(room);
            cut = true;
        }
        out.insert(out.end(), what.begin(), what.end());
    };

    for (const compiled_part& each : action.parts)
    {
        // Full, and something was left out: the rest is left out too.
        if (cut)
            break;
        const reply_part& part = each.part;
        if (part.kind != part_kind::check)
        {
            append(contents(each));
            continue;
        }
        // A check past the end is cut, so its value is not worked out.
        if (out.size() >= max_reply_bytes)
        {
            cut = true;
            break;
        }
        std::size_t first = 0;
        std::size_t count = out.size();
        if (!part.whole)
        {
            // `last` may be past the end, and as large as a size can be.
            first = std::min(part.first, out.size());
            const std::size_t end =
                part.last < out.size() ? part.last + 1 : out.size();
            count = end > first ? end - first : 0;
        }
        // The check is worked out before it is appended: `out` may move.
        byte_buffer value;
        append_check(part.check, bytes_view(out.data() + first, count), value);
        append(value);
    }
    return out;
}

} // namespace vss::rules
