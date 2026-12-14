//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/rules/scheduler.hpp>

#include <vss/core/profile.hpp>

#include <boost/asio/post.hpp>

#include <algorithm>
#include <chrono>
#include <utility>

namespace vss::rules {

namespace
{

/// How often a scheduler on a clock that is not the steady clock looks at
/// it, as the delay line does.
constexpr std::chrono::milliseconds foreign_clock_poll{1};

/// The firings a scheduler keeps room for between calls, so that the path of
/// the bytes does not allocate each time.  A burst that needed more gives the
/// room back when its call ends.
constexpr std::size_t scratch_firings_kept = 64;

/// Empties a call's list of firings when the call ends, whichever way it
/// ends, and lets go of its room when that is large.  What a call decided is
/// scheduled or counted by then, so a set that the call suspended, and is not
/// called again, holds nothing of it.
class scratch_release
{
public:
    explicit scratch_release(std::vector<firing>& list) noexcept : list_(list)
    {
    }

    scratch_release(const scratch_release&) = delete;
    scratch_release& operator=(const scratch_release&) = delete;

    ~scratch_release()
    {
        list_.clear();
        if (list_.capacity() > scratch_firings_kept)
            std::vector<firing>().swap(list_);
    }

private:
    std::vector<firing>& list_;
};

} // namespace

scheduler::scheduler(const boost::asio::any_io_executor& executor,
                     std::shared_ptr<const compiled_rule_set> set,
                     std::uint64_t run_seed, scheduler_hooks hooks,
                     scheduler_limits limits)
    : strand_(boost::asio::make_strand(executor))
    , timer_(strand_)
    , set_(std::move(set))
    , hooks_(std::move(hooks))
    , firings_per_second_(
          std::max<std::uint32_t>(limits.firings_per_second, 1))
    , machine_(set_, run_seed)
    , budget_(firings_per_second_)
{
    queue_.reserve(max_waiting_actions);
}

bool scheduler::later(const item& a, const item& b) noexcept
{
    if (a.due != b.due)
        return a.due > b.due;
    return a.sequence > b.sequence;
}

void scheduler::start(time_point origin)
{
    {
        std::lock_guard lock(mutex_);
        if (started_ || closed_)
            return;
        started_ = true;
        budget_at_ = origin;
        std::vector<firing> timeline = machine_.start(origin, open_gate());
        schedule(timeline);
    }
    wake_if_sooner();
}

void scheduler::on_read(endpoint_id from, bytes_view data,
                        time_point when) noexcept
{
    VSS_PROFILE_ZONE("rules.on_read");

    // The stage is on the path of the port's bytes and must not throw.  The
    // one thing that can go wrong here is memory, and then the chunk goes on
    // its way unmatched and is counted.
    try
    {
        // One look under one lock: a set is either still matching or has a
        // successor, and a chunk goes to exactly one of the two.
        std::shared_ptr<scheduler> successor;
        {
            std::lock_guard lock(mutex_);
            // Asked before anything else: a set that was replaced and then
            // closed still stands in for the one that replaced it.
            successor = successor_;
            if (!successor)
            {
                if (!started_ || closed_ || retired_ ||
                    suspended_ != suspend_reason::none)
                    return;
                const scratch_release release(scratch_);
                machine_.feed(data, when, scratch_, open_gate());
                schedule(scratch_);
            }
        }
        if (successor)
        {
            successor->on_read(from, data, when);
            return;
        }
        wake_if_sooner();
    }
    catch (...)
    {
        missed_chunks_.fetch_add(1, std::memory_order_relaxed);
    }
}

void scheduler::lines_changed(control_lines before, control_lines after,
                              time_point when)
{
    {
        std::lock_guard lock(mutex_);
        if (!started_ || closed_ || retired_ ||
            suspended_ != suspend_reason::none)
            return;
        const scratch_release release(scratch_);
        machine_.lines_changed(before, after, when, scratch_, open_gate());
        schedule(scratch_);
    }
    wake_if_sooner();
}

void scheduler::port_changed(port_event what, time_point when)
{
    {
        std::lock_guard lock(mutex_);
        if (!started_ || closed_ || retired_ ||
            suspended_ != suspend_reason::none)
            return;
        const scratch_release release(scratch_);
        machine_.port_changed(what, when, scratch_, open_gate());
        schedule(scratch_);
    }
    wake_if_sooner();
}

result<void> scheduler::set_slot(std::size_t index, bytes_view value)
{
    std::lock_guard lock(mutex_);
    if (closed_ || retired_)
        return make_error_code(errc::not_found);
    return machine_.set_slot(index, value);
}

result<void> scheduler::signal(std::size_t index, bytes_view carried,
                               time_point cause, time_point when)
{
    if (index >= set_->signals.size())
        return make_error_code(errc::not_found);
    {
        std::lock_guard lock(mutex_);
        if (!started_ || closed_ || retired_ ||
            suspended_ != suspend_reason::none)
            return {};
        const scratch_release release(scratch_);
        machine_.signal(index, carried, cause, when, scratch_, open_gate());
        schedule(scratch_);
    }
    wake_if_sooner();
    return {};
}

void scheduler::start_in_place_of(scheduler& old, time_point when,
                                  bool keep_actions, bool carry)
{
    {
        // The old set's lock first, then this one's.  Nothing else holds
        // two schedulers' locks, and nothing else knows this scheduler yet.
        std::lock_guard theirs(old.mutex_);
        std::lock_guard lock(mutex_);
        if (started_ || closed_)
            return;
        started_ = true;
        budget_at_ = when;
        if (old.started_ && !old.closed_ && !old.retired_)
        {
            machine_.take_over(old.machine_, carry);
            // A suspended set was not shown the stream, so what it last saw
            // is not the start of anything.
            if (old.suspended_ != suspend_reason::none)
                machine_.resync();
            old.retired_ = true;
            old.successor_ = shared_from_this();
            // The heap is rebuilt from what is kept.
            std::vector<item> kept;
            kept.reserve(max_waiting_actions);
            for (item& each : old.queue_)
            {
                if (keep_actions && each.rule != no_index)
                    kept.push_back(std::move(each));
                else
                    ++old.stats_.cancelled;
            }
            std::make_heap(kept.begin(), kept.end(), &scheduler::later);
            old.queue_ = std::move(kept);
        }
        std::vector<firing> timeline = machine_.start(when, open_gate());
        schedule(timeline);
    }
    wake_if_sooner();
}

void scheduler::suspend(time_point when)
{
    std::lock_guard lock(mutex_);
    if (!started_ || closed_ || retired_ ||
        suspended_ != suspend_reason::none)
        return;
    suspend_locked(suspend_reason::asked, when);
}

bool scheduler::resume(time_point when)
{
    {
        std::lock_guard lock(mutex_);
        if (closed_ || suspended_ == suspend_reason::none)
            return false;
        suspended_ = suspend_reason::none;
        budget_ = firings_per_second_;
        budget_at_ = when;
        machine_.resync();
    }
    wake_if_sooner();
    return true;
}

void scheduler::close()
{
    std::lock_guard delivering(deliver_mutex_);
    std::lock_guard lock(mutex_);
    if (closed_)
        return;
    closed_ = true;
    stats_.cancelled += queue_.size();
    queue_.clear();
}

std::uint64_t scheduler::seed() const
{
    std::lock_guard lock(mutex_);
    return machine_.seed();
}

scheduler_stats scheduler::stats() const
{
    std::lock_guard lock(mutex_);
    scheduler_stats out = stats_;
    out.machine = machine_.stats();
    out.suspended_firings = out.machine.refused;
    out.missed_chunks = missed_chunks_.load(std::memory_order_relaxed);
    out.suspended = suspended_;
    return out;
}

std::size_t scheduler::waiting() const
{
    std::lock_guard lock(mutex_);
    return queue_.size();
}

std::size_t scheduler::scratch_size() const
{
    std::lock_guard lock(mutex_);
    return scratch_.size();
}

std::size_t scheduler::scratch_capacity() const
{
    std::lock_guard lock(mutex_);
    return scratch_.capacity();
}

// Called with `mutex_` held, by the machine, before it fires a rule.  The
// firing that finds the budget spent suspends the set, and it and those
// behind it are refused: nothing of them is built.
bool scheduler::admit_firing(time_point when)
{
    if (suspended_ != suspend_reason::none)
        return false;
    if (take_firing(when))
        return true;
    suspend_locked(suspend_reason::budget, when);
    return false;
}

// Called with `mutex_` held, by the machine, before it builds an action that
// has to wait.  The queue's free room, less what this call has been given.
bool scheduler::admit_action()
{
    if (queue_.size() + admitted_ >= max_waiting_actions)
    {
        ++stats_.overrun;
        return false;
    }
    ++admitted_;
    return true;
}

// Called with `mutex_` held.
firing_gate* scheduler::open_gate() noexcept
{
    admitted_ = 0;
    return this;
}

// Called with `mutex_` held.  True when the set may fire once more at
// `when`, which uses up one firing of its budget.
bool scheduler::take_firing(time_point when)
{
    using std::chrono::nanoseconds;
    constexpr std::uint64_t second = 1000000000;
    if (when > budget_at_)
    {
        const auto elapsed = static_cast<std::uint64_t>(
            std::chrono::duration_cast<nanoseconds>(when - budget_at_)
                .count());
        // Whole firings only: the time that earned less than one stays
        // counted, so a slow trickle is not rounded away.
        const std::uint64_t gained =
            elapsed >= second ? firings_per_second_
                              : elapsed * firings_per_second_ / second;
        if (budget_ + gained >= firings_per_second_)
        {
            budget_ = firings_per_second_;
            budget_at_ = when;
        }
        else if (gained != 0)
        {
            budget_ += static_cast<std::uint32_t>(gained);
            budget_at_ += std::chrono::duration_cast<clock_type::duration>(
                nanoseconds(static_cast<std::int64_t>(
                    gained * second / firings_per_second_)));
        }
    }
    if (budget_ == 0)
        return false;
    --budget_;
    return true;
}

// Called with `mutex_` held.
void scheduler::suspend_locked(suspend_reason why, time_point when)
{
    suspended_ = why;
    ++stats_.suspensions;
    stats_.cancelled += queue_.size();
    queue_.clear();
    if (!hooks_.suspended)
        return;
    // Told on the scheduler's strand, never on the path of the bytes.
    boost::asio::post(strand_, [weak = weak_from_this(), why, when]
                      {
                          const auto self = weak.lock();
                          if (!self)
                              return;
                          // As for an action: a close waits for it, and
                          // nothing is told after one.
                          std::lock_guard delivering(self->deliver_mutex_);
                          {
                              std::lock_guard lock(self->mutex_);
                              if (self->closed_)
                                  return;
                          }
                          self->hooks_.suspended(why, when);
                      });
}

// Called with `mutex_` held, with what the machine decided in one call.  The
// budget and the queue's room were applied as it decided, so what is here is
// bounded.  When the set was suspended during the call, what the call planned
// before the suspension is discarded and counted, as the queue's content is.
void scheduler::schedule(std::vector<firing>& firings)
{
    for (firing& fired : firings)
    {
        const bool timeline = fired.rule == no_index;
        for (planned_action& planned : fired.actions)
        {
            // A rule's state and slot changed at the match, in the machine.
            // On the timeline a state changes when its entry is due.
            const bool instant = planned.kind == action_kind::set_state ||
                                 planned.kind == action_kind::set_slot;
            if (instant && !timeline)
                continue;
            if (suspended_ != suspend_reason::none)
            {
                ++stats_.scheduled;
                ++stats_.cancelled;
                continue;
            }
            item entry;
            entry.due = planned.due;
            entry.sequence = sequence_++;
            entry.rule = fired.rule;
            entry.step = fired.step;
            entry.ordinal = fired.ordinal;
            entry.action = std::move(planned);
            queue_.push_back(std::move(entry));
            std::push_heap(queue_.begin(), queue_.end(), &scheduler::later);
            ++stats_.scheduled;
        }
    }
}

// Called with `mutex_` held.
std::optional<time_point> scheduler::next_wake() const
{
    if (suspended_ != suspend_reason::none)
        return std::nullopt;
    // A set that was replaced only carries out what it had promised.
    std::optional<time_point> next;
    if (!retired_)
        next = machine_.next_deadline();
    if (!queue_.empty() && (!next || queue_.front().due < *next))
        next = queue_.front().due;
    return next;
}

void scheduler::wake_if_sooner()
{
    {
        std::lock_guard lock(mutex_);
        const std::optional<time_point> next = next_wake();
        if (!next || (armed_for_ && *armed_for_ <= *next))
            return;
        // Claimed here, so that a burst of chunks posts once.
        armed_for_ = next;
    }
    // The scheduler holds the timer's strand, which holds the scheduler: the
    // handlers keep only a weak reference, so a set that is removed takes
    // its queue with it.
    boost::asio::post(strand_, [weak = weak_from_this()]
                      {
                          if (const auto self = weak.lock())
                              self->arm();
                      });
}

void scheduler::arm()
{
    time_point due;
    {
        std::lock_guard lock(mutex_);
        const std::optional<time_point> next = next_wake();
        if (!next)
        {
            armed_for_.reset();
            return;
        }
        armed_for_ = next;
        due = *next;
    }

    if (hooks_.poll_clock)
    {
        const bool ready = due <= hooks_.now();
        timer_.expires_after(ready ? std::chrono::milliseconds(0)
                                   : foreign_clock_poll);
    }
    else
    {
        timer_.expires_at(due);
    }
    timer_.async_wait([weak = weak_from_this()](boost::system::error_code ec)
                      {
                          // Asked again for another time: that wait runs.
                          if (ec)
                              return;
                          if (const auto self = weak.lock())
                              self->fire();
                      });
}

void scheduler::fire()
{
    // Only this strand and close() take it, so it is free unless the set is
    // being removed.
    std::lock_guard delivering(deliver_mutex_);
    std::vector<item> ready;
    {
        std::lock_guard lock(mutex_);
        if (closed_ || suspended_ != suspend_reason::none)
        {
            armed_for_.reset();
            return;
        }
        const time_point current = hooks_.now();
        // Silence that is complete may fire a rule, whose actions may be
        // due already.
        if (!retired_)
        {
            const scratch_release release(scratch_);
            machine_.tick(current, scratch_, open_gate());
            schedule(scratch_);
        }
        while (!queue_.empty() && queue_.front().due <= current)
        {
            std::pop_heap(queue_.begin(), queue_.end(), &scheduler::later);
            item& next = queue_.back();
            if (next.rule == no_index &&
                next.action.kind == action_kind::set_state &&
                next.action.source != nullptr)
                (void)machine_.set_state(next.action.source->state);
            ready.push_back(std::move(next));
            queue_.pop_back();
        }
    }

    for (const item& each : ready)
    {
        if (each.action.kind != action_kind::set_state &&
            each.action.kind != action_kind::set_slot)
            hooks_.act(each.action);

        action_report report;
        report.rule = each.rule;
        report.step = each.step;
        report.ordinal = each.ordinal;
        report.index = each.action.index;
        report.kind = each.action.kind;
        report.bytes = each.action.bytes.size() * each.action.copies;
        report.due = each.due;
        report.done = hooks_.now();
        const clock_type::duration lateness = report.done - report.due;
        report.late = set_->late_after.count() != 0 &&
                      lateness > std::chrono::duration_cast<
                                     clock_type::duration>(set_->late_after);
        {
            std::lock_guard lock(mutex_);
            ++stats_.done;
            if (report.late)
                ++stats_.late;
            stats_.worst_lateness = std::max(stats_.worst_lateness, lateness);
        }
        if (hooks_.done)
            hooks_.done(report);
    }

    arm();
}

} // namespace vss::rules
