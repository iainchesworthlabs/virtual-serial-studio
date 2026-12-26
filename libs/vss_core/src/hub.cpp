//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "bus_wire.hpp"
#include "delay_line.hpp"
#include "platform/io_thread_platform.hpp"
#include "platform/timer_period_platform.hpp"

#include <vss/core/bus_line.hpp>
#include <vss/core/wire_time.hpp>
#include <vss/core/hub.hpp>
#include <vss/core/profile.hpp>

#include <boost/asio/bind_executor.hpp>
#include <boost/asio/post.hpp>

#include <algorithm>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>

namespace vss {
namespace {

bool contains(const std::vector<endpoint_id>& values, endpoint_id value)
{
    return std::find(values.begin(), values.end(), value) != values.end();
}

/// Whether `id` may own a link under `merge_policy::owner`: it is one of the
/// endpoints whose routes meet at one endpoint.  A one-way link merges its
/// sources into its target; a duplex link merges its targets' replies into
/// its one source.
bool may_own(link_mode mode, const std::vector<endpoint_id>& sources,
             const std::vector<endpoint_id>& targets, endpoint_id id)
{
    return contains(mode == link_mode::duplex ? targets : sources, id);
}

/// True when the owner policy arbitrates the routes that leave `from`: the
/// ones that meet at one endpoint, which are all of a one-way link's and, on a
/// duplex link, the ones from its targets.  What the single source of a duplex
/// link sends is never arbitrated.
bool arbitrates(merge_policy policy, link_mode mode,
                const std::vector<endpoint_id>& sources,
                const std::vector<endpoint_id>& targets, endpoint_id from)
{
    return policy == merge_policy::owner &&
           may_own(mode, sources, targets, from);
}

/// Marks a node of the cycle graph as a bus rather than an endpoint.  Endpoint
/// and link ids count up from one, so they never reach this bit.
constexpr endpoint_id bus_node_tag = endpoint_id{1} << 63;

/// What a half-duplex bus says about a chunk that was not a clean
/// transmission.  `other` is the member that was in the way, or empty.
std::string describe_fault(bus_fault fault, std::size_t bytes,
                           const std::string& other, bool garble,
                           bool is_break = false)
{
    std::string sent =
        is_break ? std::string("sent a break")
                 : "sent " + std::to_string(bytes) +
                       (bytes == 1 ? " byte" : " bytes");
    switch (fault)
    {
    case bus_fault::overlap:
        return sent + " while " + other + " was sending" +
               (garble ? ": both were garbled" : "");
    case bus_fault::too_soon:
        return sent + " inside the turn-around time after " + other +
               (garble ? ": garbled" : "");
    case bus_fault::line_held:
        return sent + " while " + other + " held RTS high" +
               (garble ? ": garbled" : "");
    case bus_fault::transmitter_off:
        return sent + " with RTS low: the bus did not carry them";
    case bus_fault::overrun:
        return sent + " too far ahead of the line rate: dropped";
    case bus_fault::none:
        break;
    }
    return sent;
}

/// The number of events that wait when the dispatcher is far behind
/// (hub::set_dispatcher_pace).
constexpr std::size_t dispatcher_behind = 1024;

/// How often the wait for a worker thread is measured, and for how long after
/// the last read (hub::worst_wait).
constexpr std::chrono::milliseconds wait_interval{50};
constexpr std::chrono::seconds watch_after_read{1};

unsigned default_thread_count()
{
    const unsigned hardware = std::thread::hardware_concurrency();
    return hardware == 0 ? 2u : std::max(2u, hardware);
}

} // namespace

hub::hub(hub_options options)
    : options_(std::move(options))
    , traffic_(options_.traffic_capacity)
{
}

hub::~hub()
{
    stop();
    join();
}

void hub::start()
{
    if (running_.exchange(true))
        return;

    stopping_.store(false);
    wait_session_.fetch_add(1);
    // Before the first thread runs, so that no timer is set on the coarse tick.
    if (options_.fine_timers)
        timer_period_ = std::make_shared<platform::timer_period>();
    io_.restart();
    work_ = std::make_unique<
        boost::asio::executor_work_guard<boost::asio::io_context::executor_type>>(
        io_.get_executor());

    events_.restart();
    events_work_ = std::make_unique<boost::asio::executor_work_guard<
        boost::asio::io_context::executor_type>>(events_.get_executor());

    const unsigned count =
        options_.io_threads == 0 ? default_thread_count() : options_.io_threads;
    threads_.reserve(count);
    VSS_PROFILE_MESSAGE("hub.started");
    for (unsigned index = 0; index < count; ++index)
    {
        threads_.emplace_back(
            [this]
            {
                VSS_PROFILE_THREAD("vss.hub.io");
                if (options_.prompt_io)
                    platform::raise_io_thread();
                io_.run();
            });
    }
    watching_waits_ = false;
    // One thread, so the sinks see one event after another.
    dispatcher_raised_ = false;
    dispatcher_ = std::thread(
        [this]
        {
            VSS_PROFILE_THREAD("vss.hub.events");
            events_.run();
        });
}

void hub::stop()
{
    if (!running_.exchange(false))
        return;

    VSS_PROFILE_ZONE("hub.stop");
    VSS_PROFILE_MESSAGE("hub.stopping");

    // The work guard stays until join(). Releasing it here would let the worker
    // threads leave an idle io_context before the shutdown handlers below are
    // posted, so those handlers would never run and an endpoint with a parked
    // read would keep itself alive through its transport.

    // Ask every endpoint to close itself on its own strand: transports are
    // single-threaded objects, so closing them from this thread while a read
    // is in flight would race the serial library.  The io_context is stopped
    // once every shutdown has finished, including the ones remove_endpoint()
    // started earlier, so a transport that never completes cannot hang
    // shutdown and a queued shutdown is never thrown away.
    std::vector<std::shared_ptr<endpoint>> endpoints;
    {
        std::shared_lock lock(mutex_);
        endpoints.reserve(endpoints_.size());
        for (const auto& entry : endpoints_)
            endpoints.push_back(entry.second);
    }

    closing_.fetch_add(endpoints.size());
    stopping_.store(true);
    // Nothing is delivered from here on (see dispatch()).
    events_.stop();
    if (closing_.load() == 0)
        io_.stop();

    for (const auto& entry : endpoints)
        entry->shutdown([this] { endpoint_closed(); });
}

time_point hub::now() const
{
    return options_.clock ? options_.clock() : clock_type::now();
}

std::chrono::microseconds hub::worst_wait() const
{
    const time_point at = now();
    std::lock_guard lock(waits_mutex_);
    return waits_.worst(at).value_or(std::chrono::microseconds::zero());
}

void hub::watch_waits()
{
    last_read_.store(clock_type::now().time_since_epoch().count(),
                     std::memory_order_relaxed);
    if (watching_waits_.load(std::memory_order_relaxed) ||
        watching_waits_.exchange(true))
        return;
    boost::asio::post(events_, [this, session = wait_session_.load()]
                      { measure_wait(session); });
}

void hub::measure_wait(std::uint64_t session)
{
    if (session != wait_session_.load())
        return;
    const time_point posted = clock_type::now();
    if (posted.time_since_epoch() -
            clock_type::duration(last_read_.load(std::memory_order_relaxed)) >
        watch_after_read)
    {
        watching_waits_ = false;
        return;
    }
    // The same way to a worker thread as the completion of a read takes.
    boost::asio::post(io_,
                      [this, session, posted]
                      {
                          if (session != wait_session_.load())
                              return;
                          const auto waited = clock_type::now() - posted;
                          const time_point at = now();
                          std::lock_guard lock(waits_mutex_);
                          waits_.record(at, waited);
                      });
    wait_timer_.expires_after(wait_interval);
    wait_timer_.async_wait(
        [this, session](const boost::system::error_code& ec)
        {
            if (!ec)
                measure_wait(session);
        });
}

void hub::endpoint_closed()
{
    if (closing_.fetch_sub(1) == 1 && stopping_.load())
        io_.stop();
}

void hub::join()
{
    VSS_PROFILE_ZONE("hub.join");
    for (auto& thread : threads_)
    {
        if (thread.joinable())
            thread.join();
    }
    threads_.clear();
    work_.reset();
    if (dispatcher_.joinable())
        dispatcher_.join();
    events_work_.reset();
    // After the threads: nothing of this hub is waiting on a timer any more.
    timer_period_.reset();
}

result<std::shared_ptr<endpoint>> hub::add_endpoint(
    const std::string& name, endpoint_kind kind,
    std::shared_ptr<transport> transport,
    const endpoint_options& options)
{
    VSS_PROFILE_ZONE_NAMED(zone, "hub.add_endpoint");
    if (zone.active())
        zone.text(name);
    if (name.empty())
        return make_error_code(errc::invalid_argument);
    if (!transport)
        return make_error_code(errc::invalid_argument);

    std::shared_ptr<endpoint> created;
    {
        std::unique_lock lock(mutex_);
        if (names_.find(name) != names_.end())
            return make_error_code(errc::already_exists);
        if (endpoints_.size() >= 4096)
            return make_error_code(errc::port_exhausted);

        const endpoint_id id = next_endpoint_id_++;
        created = std::shared_ptr<endpoint>(
            new endpoint(*this, id, name, kind, std::move(transport), options));
        endpoints_.emplace(id, created);
        names_.emplace(name, id);
        VSS_PROFILE_PLOT("hub.endpoints", endpoints_.size());
    }

    VSS_PROFILE_MESSAGE_TEXT(std::string("hub.endpoint_added ") + name);
    created->start();
    return created;
}

result<void> hub::remove_endpoint(endpoint_id id)
{
    VSS_PROFILE_ZONE("hub.remove_endpoint");
    std::shared_ptr<endpoint> victim;
    {
        std::unique_lock lock(mutex_);
        auto it = endpoints_.find(id);
        if (it == endpoints_.end())
            return make_error_code(errc::not_found);

        victim = it->second;

        for (auto link = links_.begin(); link != links_.end();)
        {
            auto& record = *link->second;
            if (record.mode == link_mode::bus)
            {
                // A bus loses the member and goes on; with fewer than two
                // left it is not a bus any more.
                if (!contains(record.sources, id))
                {
                    ++link;
                    continue;
                }
                record.sources.erase(std::remove(record.sources.begin(),
                                                 record.sources.end(), id),
                                     record.sources.end());
                bus_of_.erase(id);
                if (record.line)
                {
                    record.line->remove(id);
                    record.wire->forget(id);
                }
                if (record.sources.size() >= 2)
                {
                    ++link;
                    continue;
                }
                for (endpoint_id member : record.sources)
                    bus_of_.erase(member);
                const link_id removed = link->first;
                link = links_.erase(link);
                erase_routes(removed);
            }
            else if (contains(record.sources, id) ||
                     contains(record.targets, id))
            {
                const link_id removed = link->first;
                link = links_.erase(link);
                erase_routes(removed);
            }
            else
            {
                ++link;
            }
        }

        routes_.erase(id);
        for (auto& entry : routes_)
        {
            auto& routes = entry.second;
            routes.erase(std::remove_if(routes.begin(), routes.end(),
                                        [id](const route_entry& route) {
                                            return route.to == id;
                                        }),
                         routes.end());
        }

        names_.erase(victim->name());
        endpoints_.erase(it);
        settle_echoes();
        VSS_PROFILE_PLOT("hub.endpoints", endpoints_.size());
        VSS_PROFILE_PLOT("hub.links", links_.size());
    }
    VSS_PROFILE_MESSAGE_TEXT(std::string("hub.endpoint_removed ") +
                             victim->name());

    closing_.fetch_add(1);
    victim->shutdown([this] { endpoint_closed(); });
    settle_formats();
    return {};
}

result<void> hub::rename_endpoint(endpoint_id id, const std::string& name)
{
    VSS_PROFILE_ZONE("hub.rename_endpoint");
    if (name.empty())
        return make_error_code(errc::invalid_argument);

    std::unique_lock lock(mutex_);
    auto it = endpoints_.find(id);
    if (it == endpoints_.end())
        return make_error_code(errc::not_found);
    if (names_.find(name) != names_.end())
        return make_error_code(errc::already_exists);

    names_.erase(it->second->name());
    names_.emplace(name, id);
    it->second->set_name(name);
    return {};
}

std::shared_ptr<endpoint> hub::find_endpoint(endpoint_id id) const
{
    std::shared_lock lock(mutex_);
    auto it = endpoints_.find(id);
    return it == endpoints_.end() ? nullptr : it->second;
}

std::shared_ptr<endpoint> hub::find_endpoint(std::string_view name) const
{
    std::shared_lock lock(mutex_);
    auto it = names_.find(std::string(name));
    if (it == names_.end())
        return nullptr;
    auto endpoint_it = endpoints_.find(it->second);
    return endpoint_it == endpoints_.end() ? nullptr : endpoint_it->second;
}

std::vector<std::shared_ptr<endpoint>> hub::endpoints() const
{
    std::shared_lock lock(mutex_);
    std::vector<std::shared_ptr<endpoint>> out;
    out.reserve(endpoints_.size());
    for (const auto& entry : endpoints_)
        out.push_back(entry.second);
    std::sort(out.begin(), out.end(),
              [](const auto& lhs, const auto& rhs) { return lhs->id() < rhs->id(); });
    return out;
}

result<link_id> hub::connect(endpoint_id a, endpoint_id b,
                             const link_options& options)
{
    return add_link(link_mode::duplex, {a}, {b}, options);
}

result<link_id> hub::split(endpoint_id source,
                           const std::vector<endpoint_id>& targets,
                           const link_options& options)
{
    return add_link(link_mode::duplex, {source}, targets, options);
}

result<link_id> hub::join(const std::vector<endpoint_id>& sources,
                          endpoint_id target, const link_options& options)
{
    return add_link(link_mode::one_way, sources, {target}, options);
}

result<link_id> hub::redirect(endpoint_id from, endpoint_id to,
                              const link_options& options)
{
    return add_link(link_mode::one_way, {from}, {to}, options);
}

result<link_id> hub::monitor(endpoint_id from, endpoint_id to,
                             link_options options)
{
    options.emulate_modem_lines = false;
    return add_link(link_mode::one_way, {from}, {to}, options);
}

result<link_id> hub::bus(const std::vector<endpoint_id>& members,
                         link_options options)
{
    VSS_PROFILE_ZONE("hub.add_bus");
    if (members.size() < 2 || members.size() > max_bus_members)
        return make_error_code(errc::invalid_argument);
    if (options.policy != merge_policy::interleave ||
        options.direction != monitor_direction::both)
        return make_error_code(errc::unsupported);
    if (!valid_latency(options) || !valid_half_duplex(options.half_duplex) ||
        !valid_wire_timing(options.wire_timing))
        return make_error_code(errc::invalid_argument);
    // A bus has a wire of its own.
    if (options.wire_timing.enabled)
        return make_error_code(errc::unsupported);

    const std::unordered_set<endpoint_id> unique(members.begin(),
                                                 members.end());
    if (unique.size() != members.size())
        return make_error_code(errc::invalid_argument);

    // A multi-drop wire pair has no modem lines to cross.
    options.emulate_modem_lines = false;

    std::unique_lock lock(mutex_);

    for (endpoint_id id : members)
    {
        if (endpoints_.find(id) == endpoints_.end())
            return make_error_code(errc::not_found);
        if (bus_of_.find(id) != bus_of_.end())
            return make_error_code(errc::already_exists);
    }
    if (bus_would_create_cycle(members))
        return make_error_code(errc::cycle_detected);

    auto record = std::make_shared<link_record>();
    record->id = next_link_id_++;
    record->mode = link_mode::bus;
    record->options = options;
    record->sources = members;
    if (options.half_duplex.enabled)
    {
        record->line = std::make_shared<bus_line>(options.half_duplex);
        record->wire = std::make_shared<bus_wire>(
            io_.get_executor(), options_.clock, record->line->garbled(),
            make_forwarder());
        for (endpoint_id id : members)
            record->line->set_rts(id, endpoints_.at(id)->peer_rts());
    }

    links_.emplace(record->id, record);
    VSS_PROFILE_PLOT("hub.links", links_.size());
    VSS_PROFILE_MESSAGE("hub.bus_added");

    for (endpoint_id from : members)
    {
        bus_of_.emplace(from, record->id);
        for (endpoint_id to : members)
        {
            if (from != to)
                add_route(*record, from, to);
        }
    }

    settle_echoes();
    const link_id created = record->id;
    lock.unlock();
    settle_formats();
    return created;
}

result<link_id> hub::add_link(link_mode mode,
                              const std::vector<endpoint_id>& sources,
                              const std::vector<endpoint_id>& targets,
                              const link_options& options)
{
    VSS_PROFILE_ZONE("hub.add_link");
    if (sources.empty() || targets.empty())
        return make_error_code(errc::invalid_argument);
    if (!valid_latency(options) || !valid_wire_timing(options.wire_timing))
        return make_error_code(errc::invalid_argument);
    // Only a bus is one wire that its members take turns on.
    if (options.half_duplex.enabled)
        return make_error_code(errc::unsupported);
    // Only a monitor chooses which bytes of its port it copies.
    if (options.direction != monitor_direction::both &&
        (mode != link_mode::one_way || sources.size() != 1 ||
         options.emulate_modem_lines))
        return make_error_code(errc::unsupported);

    std::unique_lock lock(mutex_);

    for (endpoint_id id : sources)
    {
        if (endpoints_.find(id) == endpoints_.end())
            return make_error_code(errc::not_found);
        if (contains(targets, id))
            return make_error_code(errc::invalid_argument);
    }
    for (endpoint_id id : targets)
    {
        if (endpoints_.find(id) == endpoints_.end())
            return make_error_code(errc::not_found);
    }

    const bool duplex = mode == link_mode::duplex;
    for (endpoint_id source : sources)
    {
        for (endpoint_id target : targets)
        {
            if (would_create_cycle(source, target)
                || (duplex && would_create_cycle(target, source)))
                return make_error_code(errc::cycle_detected);
        }
    }

    auto record = std::make_shared<link_record>();
    record->id = next_link_id_++;
    record->mode = mode;
    record->options = options;
    record->sources = sources;
    record->targets = targets;

    links_.emplace(record->id, record);
    VSS_PROFILE_PLOT("hub.links", links_.size());
    VSS_PROFILE_MESSAGE("hub.link_added");

    for (endpoint_id source : sources)
    {
        for (endpoint_id target : targets)
        {
            add_route(*record, source, target);
            if (duplex)
                add_route(*record, target, source);
        }
    }

    // A target that can pass a format on learns the one a source has set
    // now, not at the next change.
    settle_echoes();
    const link_id created = record->id;
    lock.unlock();
    for (endpoint_id source : sources)
        route_format(source);
    if (duplex)
    {
        for (endpoint_id target : targets)
            route_format(target);
    }
    settle_formats();
    return created;
}

endpoint_id hub::cycle_node(endpoint_id id) const
{
    const auto it = bus_of_.find(id);
    return it == bus_of_.end() ? id : (bus_node_tag | it->second);
}

bool hub::reaches(endpoint_id start,
                  const std::unordered_set<endpoint_id>& goals) const
{
    VSS_PROFILE_ZONE("hub.cycle_check");
    std::unordered_set<endpoint_id> visited;
    std::vector<endpoint_id> pending{start};

    while (!pending.empty())
    {
        const endpoint_id current = pending.back();
        pending.pop_back();
        if (goals.count(current) != 0)
            return true;
        if (!visited.insert(current).second)
            continue;

        // A bus node stands for all of its members; any of them may leave it.
        std::vector<endpoint_id> members{current};
        if ((current & bus_node_tag) != 0)
        {
            const auto bus = links_.find(current & ~bus_node_tag);
            if (bus == links_.end())
                continue;
            members = bus->second->sources;
        }

        for (endpoint_id member : members)
        {
            const auto it = routes_.find(member);
            if (it == routes_.end())
                continue;
            for (const auto& route : it->second)
                pending.push_back(cycle_node(route.to));
        }
    }
    return false;
}

bool hub::would_create_cycle(endpoint_id from, endpoint_id to) const
{
    // Endpoints of one bus are one node, so a route between two of them
    // (which would deliver twice) is refused like a route to itself.
    return reaches(cycle_node(to), {cycle_node(from)});
}

bool hub::bus_would_create_cycle(const std::vector<endpoint_id>& members) const
{
    // The members become one node.  Any existing route that leaves one of
    // them and arrives at a different one, directly or through other links,
    // would be a loop through the bus.  A route that comes back to the member
    // it left is not: a two-way link is a pair of routes, so the way back to
    // the same member always exists, and the bus never sends to the member a
    // byte came from.  None of the members is in a bus yet, so each stands for
    // itself.
    for (endpoint_id member : members)
    {
        const auto it = routes_.find(member);
        if (it == routes_.end())
            continue;
        std::unordered_set<endpoint_id> goals(members.begin(), members.end());
        goals.erase(member);
        for (const auto& route : it->second)
        {
            if (reaches(cycle_node(route.to), goals))
                return true;
        }
    }
    return false;
}

std::shared_ptr<delay_line> hub::make_delay(
    const std::shared_ptr<pacing_counters>& pacing, endpoint_id from, endpoint_id to,
                                            const link_options& options)
{
    if (!options.needs_delay_line())
        return nullptr;
    // The caller holds the lock and has checked that `to` exists.
    const auto target = endpoints_.find(to);
    if (target == endpoints_.end())
        return nullptr;
    std::shared_ptr<endpoint> source;
    if (const auto sender = endpoints_.find(from); sender != endpoints_.end())
        source = sender->second;
    return std::make_shared<delay_line>(
        io_.get_executor(), target->second, options.delay_ms,
        options.jitter_ms, options_.clock, make_forwarder(),
        options.wire_timing, std::move(source), pacing, spin_budget_,
        [this, to](std::string message)
        {
            endpoint_event event;
            event.kind = event_kind::log_message;
            event.endpoint = to;
            event.message = std::move(message);
            event.when = now();
            publish(std::move(event));
        });
}

hub::route_entry hub::make_route(const link_record& link, endpoint_id from,
                                 endpoint_id to)
{
    route_entry route;
    route.link = link.id;
    route.to = to;
    route.delay = make_delay(link.pacing, from, to, link.options);
    route.arbitrated = arbitrates(link.options.policy, link.mode, link.sources,
                                  link.targets, from);
    return route;
}

void hub::add_route(const link_record& link, endpoint_id from, endpoint_id to)
{
    routes_[from].push_back(make_route(link, from, to));
}

result<void> hub::add_target(link_id id, endpoint_id target)
{
    VSS_PROFILE_ZONE("hub.add_target");
    std::shared_ptr<endpoint> source_end;
    std::shared_ptr<endpoint> target_end;
    modem_wiring wiring;
    {
        std::unique_lock lock(mutex_);
        const auto found = links_.find(id);
        if (found == links_.end())
            return make_error_code(errc::not_found);
        auto& record = *found->second;
        if (record.mode != link_mode::duplex)
            return make_error_code(errc::unsupported);
        const auto added = endpoints_.find(target);
        if (added == endpoints_.end())
            return make_error_code(errc::not_found);

        // A duplex link has one source: connect() and split() make no other.
        const endpoint_id source = record.sources.front();
        if (target == source)
            return make_error_code(errc::invalid_argument);
        if (contains(record.targets, target))
            return make_error_code(errc::already_exists);
        if (would_create_cycle(source, target) ||
            would_create_cycle(target, source))
            return make_error_code(errc::cycle_detected);

        // Everything that can fail happens before the first change, so a
        // refusal (or an allocation that fails) leaves no half of a route.
        // The target joins the list first: its reply route is arbitrated by
        // the owner policy only once it is one of the targets.
        record.targets.reserve(record.targets.size() + 1);
        auto& forward_routes = routes_[source];
        forward_routes.reserve(forward_routes.size() + 1);
        auto& reply_routes = routes_[target];
        reply_routes.reserve(reply_routes.size() + 1);
        record.targets.push_back(target);
        route_entry forward;
        route_entry reply;
        try
        {
            forward = make_route(record, source, target);
            reply = make_route(record, target, source);
        }
        catch (...)
        {
            record.targets.pop_back();
            throw;
        }
        // Room was reserved above, so neither of these can fail.  (A rehash
        // of the map moves no element, so both references are still good.)
        forward_routes.push_back(std::move(forward));
        reply_routes.push_back(std::move(reply));
        settle_echoes();
        VSS_PROFILE_MESSAGE("hub.target_added");

        if (record.options.emulate_modem_lines)
        {
            const auto origin = endpoints_.find(source);
            if (origin != endpoints_.end())
                source_end = origin->second;
            target_end = added->second;
            wiring = record.options.wiring;
        }
    }

    // The new target must see what the source drives now, not at the
    // source's next change.
    if (source_end && target_end)
        target_end->set_peer_inputs(
            wiring.apply(source_end->lines_for_peers()));
    settle_formats();
    return {};
}

result<void> hub::remove_target(link_id id, endpoint_id target)
{
    VSS_PROFILE_ZONE("hub.remove_target");

    struct line_driver
    {
        std::shared_ptr<endpoint> from;
        modem_wiring wiring;
    };

    std::vector<std::shared_ptr<delay_line>> held;
    std::shared_ptr<endpoint> source_end;
    std::shared_ptr<endpoint> target_end;
    // What still drives the removed target's inputs, and the source's.
    std::vector<line_driver> target_drivers;
    std::vector<line_driver> source_drivers;
    {
        std::unique_lock lock(mutex_);
        const auto found = links_.find(id);
        if (found == links_.end())
            return make_error_code(errc::not_found);
        auto& record = *found->second;
        if (record.mode != link_mode::duplex)
            return make_error_code(errc::unsupported);
        const endpoint_id source = record.sources.front();
        if (target == source)
            return make_error_code(errc::invalid_argument);
        if (!contains(record.targets, target))
            return make_error_code(errc::not_found);
        if (record.targets.size() == 1)
            return make_error_code(errc::invalid_argument);

        record.targets.erase(
            std::remove(record.targets.begin(), record.targets.end(), target),
            record.targets.end());

        take_routes(source, id, target, held);
        take_routes(target, id, source, held);

        // An owner that is no longer on the link would silence it for good.
        endpoint_id owner = target;
        record.owner.compare_exchange_strong(owner, 0);
        settle_echoes();
        VSS_PROFILE_MESSAGE("hub.target_removed");

        if (record.options.emulate_modem_lines)
        {
            const auto end_of = [&](endpoint_id which)
            {
                const auto it = endpoints_.find(which);
                return it == endpoints_.end() ? nullptr : it->second;
            };
            source_end = end_of(source);
            target_end = end_of(target);
            for (const endpoint_id other : record.targets)
            {
                if (auto from = end_of(other))
                    source_drivers.push_back(
                        {std::move(from), record.options.wiring});
            }
            for (const auto& [from, routes] : routes_)
            {
                for (const auto& route : routes)
                {
                    if (route.to != target)
                        continue;
                    const auto link = links_.find(route.link);
                    if (link == links_.end() ||
                        !link->second->options.emulate_modem_lines)
                        continue;
                    if (auto driver = end_of(from))
                        target_drivers.push_back(
                            {std::move(driver), link->second->options.wiring});
                }
            }
        }
    }

    // After this nothing the removed routes still held can reach an
    // endpoint, so a target that is added again starts from an empty line.
    for (const auto& line : held)
        line->close();

    if (target_end)
    {
        // The cable is out: the inputs it drove drop, unless another link
        // drives them, and then they show that link's sender.
        if (target_drivers.empty())
            target_end->set_peer_inputs(control_lines{});
        for (const auto& driver : target_drivers)
            target_end->set_peer_inputs(
                driver.wiring.apply(driver.from->lines_for_peers()));
    }
    if (source_end)
    {
        // The source may have been showing the removed target's lines.
        for (const auto& driver : source_drivers)
            source_end->set_peer_inputs(
                driver.wiring.apply(driver.from->lines_for_peers()));
    }
    settle_formats();
    return {};
}

void hub::take_routes(endpoint_id from, link_id link, endpoint_id to,
                      std::vector<std::shared_ptr<delay_line>>& held)
{
    const auto it = routes_.find(from);
    if (it == routes_.end())
        return;
    auto& routes = it->second;
    const auto matches = [&](const route_entry& route)
    { return route.link == link && (to == 0 || route.to == to); };

    // The delay lines come out first: `remove_if` leaves the elements it
    // drops in an unspecified state, so they cannot be read afterwards.
    for (auto& route : routes)
    {
        if (matches(route) && route.delay)
            held.push_back(std::move(route.delay));
    }
    routes.erase(std::remove_if(routes.begin(), routes.end(), matches),
                 routes.end());
    if (routes.empty())
        routes_.erase(it);
}

result<void> hub::add_source(link_id id, endpoint_id source)
{
    VSS_PROFILE_ZONE("hub.add_source");
    std::unique_lock lock(mutex_);
    const auto found = links_.find(id);
    if (found == links_.end())
        return make_error_code(errc::not_found);
    auto& record = *found->second;
    if (record.mode != link_mode::one_way)
        return make_error_code(errc::unsupported);
    if (endpoints_.find(source) == endpoints_.end())
        return make_error_code(errc::not_found);
    if (contains(record.targets, source))
        return make_error_code(errc::invalid_argument);
    if (contains(record.sources, source))
        return make_error_code(errc::already_exists);
    for (const endpoint_id target : record.targets)
    {
        if (would_create_cycle(source, target))
            return make_error_code(errc::cycle_detected);
    }

    // Everything that can fail happens before the first change that stays, so
    // a refusal (or an allocation that fails) leaves no half of a route.  The
    // source joins the list before its routes are made: the owner policy
    // arbitrates a one-way link's routes by their source being listed.
    record.sources.reserve(record.sources.size() + 1);
    auto& routes = routes_[source];
    std::vector<route_entry> fresh;
    bool listed = false;
    try
    {
        routes.reserve(routes.size() + record.targets.size());
        fresh.reserve(record.targets.size());
        record.sources.push_back(source);
        listed = true;
        for (const endpoint_id target : record.targets)
            fresh.push_back(make_route(record, source, target));
    }
    catch (...)
    {
        if (listed)
            record.sources.pop_back();
        if (routes.empty())
            routes_.erase(source);
        throw;
    }
    // Room was reserved above, so these cannot fail.
    for (auto& route : fresh)
        routes.push_back(std::move(route));
    settle_echoes();
    VSS_PROFILE_MESSAGE("hub.source_added");
    lock.unlock();
    settle_formats();
    return {};
}

result<void> hub::remove_source(link_id id, endpoint_id source)
{
    VSS_PROFILE_ZONE("hub.remove_source");

    struct line_driver
    {
        std::shared_ptr<endpoint> from;
        modem_wiring wiring;
    };

    std::vector<std::shared_ptr<delay_line>> held;
    // The targets whose inputs the removed source may have been driving, and
    // the sources that drive them now.
    std::vector<std::shared_ptr<endpoint>> target_ends;
    std::vector<line_driver> drivers;
    {
        std::unique_lock lock(mutex_);
        const auto found = links_.find(id);
        if (found == links_.end())
            return make_error_code(errc::not_found);
        auto& record = *found->second;
        if (record.mode != link_mode::one_way)
            return make_error_code(errc::unsupported);
        if (!contains(record.sources, source))
            return make_error_code(errc::not_found);
        if (record.sources.size() == 1)
            return make_error_code(errc::invalid_argument);

        record.sources.erase(
            std::remove(record.sources.begin(), record.sources.end(), source),
            record.sources.end());
        for (const endpoint_id target : record.targets)
            take_routes(source, id, target, held);

        // An owner that is no longer on the link would silence it for good.
        endpoint_id owner = source;
        record.owner.compare_exchange_strong(owner, 0);
        settle_echoes();
        VSS_PROFILE_MESSAGE("hub.source_removed");

        if (record.options.emulate_modem_lines)
        {
            const auto end_of = [&](endpoint_id which)
            {
                const auto it = endpoints_.find(which);
                return it == endpoints_.end() ? nullptr : it->second;
            };
            for (const endpoint_id target : record.targets)
            {
                if (auto end = end_of(target))
                    target_ends.push_back(std::move(end));
            }
            for (const endpoint_id other : record.sources)
            {
                if (auto from = end_of(other))
                    drivers.push_back({std::move(from), record.options.wiring});
            }
        }
    }

    // After this nothing the removed route still held can reach the target,
    // so a source that is added again starts from an empty line.
    for (const auto& line : held)
        line->close();

    // The target may have been showing the removed source's lines.
    for (const auto& end : target_ends)
    {
        for (const auto& driver : drivers)
            end->set_peer_inputs(
                driver.wiring.apply(driver.from->lines_for_peers()));
    }
    settle_formats();
    return {};
}

result<void> hub::add_member(link_id id, endpoint_id member)
{
    VSS_PROFILE_ZONE("hub.add_member");
    std::unique_lock lock(mutex_);
    const auto found = links_.find(id);
    if (found == links_.end())
        return make_error_code(errc::not_found);
    auto& record = *found->second;
    if (record.mode != link_mode::bus)
        return make_error_code(errc::unsupported);
    const auto added = endpoints_.find(member);
    if (added == endpoints_.end())
        return make_error_code(errc::not_found);
    // A member of this bus or of another: an endpoint is on one bus at most.
    if (bus_of_.find(member) != bus_of_.end())
        return make_error_code(errc::already_exists);
    if (record.sources.size() >= max_bus_members)
        return make_error_code(errc::invalid_argument);

    // The endpoint becomes part of the bus node.  Every route in the table
    // joins two nodes of a graph that has no cycle, with the endpoint and the
    // bus as two of them; making them one node closes a loop exactly when
    // one reaches the other, however long the way.
    const endpoint_id bus_node = bus_node_tag | id;
    if (reaches(member, {bus_node}) || reaches(bus_node, {member}))
        return make_error_code(errc::cycle_detected);

    // Everything that can fail happens before the first change that stays:
    // the delay lines, the room for the 2 * n routes and the entry in
    // `bus_of_`.  What follows only moves into reserved space.
    const std::vector<endpoint_id> members = record.sources;
    std::vector<std::pair<endpoint_id, route_entry>> fresh;
    fresh.reserve(2 * members.size());
    for (const endpoint_id other : members)
    {
        fresh.emplace_back(other, make_route(record, other, member));
        fresh.emplace_back(member, make_route(record, member, other));
    }

    auto& own_routes = routes_[member];
    try
    {
        own_routes.reserve(own_routes.size() + members.size());
        for (const endpoint_id other : members)
        {
            auto& routes = routes_[other];
            routes.reserve(routes.size() + 1);
        }
        record.sources.reserve(record.sources.size() + 1);
        // A half-duplex line is told whether the new member's transmitter
        // is on, as it is for the members the bus was made with.
        if (record.line)
            record.line->set_rts(member, added->second->peer_rts());
        bus_of_.emplace(member, id);
    }
    catch (...)
    {
        if (record.line)
            record.line->remove(member);
        if (own_routes.empty())
            routes_.erase(member);
        throw;
    }

    // Room was reserved above, and every entry of `routes_` used here exists,
    // so none of this can fail.
    for (auto& [from, route] : fresh)
        routes_[from].push_back(std::move(route));
    record.sources.push_back(member);
    settle_echoes();
    VSS_PROFILE_MESSAGE("hub.member_added");
    lock.unlock();
    settle_formats();
    return {};
}

result<void> hub::remove_member(link_id id, endpoint_id member)
{
    VSS_PROFILE_ZONE("hub.remove_member");
    std::vector<std::shared_ptr<delay_line>> held;
    {
        std::unique_lock lock(mutex_);
        const auto found = links_.find(id);
        if (found == links_.end())
            return make_error_code(errc::not_found);
        auto& record = *found->second;
        if (record.mode != link_mode::bus)
            return make_error_code(errc::unsupported);
        if (!contains(record.sources, member))
            return make_error_code(errc::not_found);
        if (record.sources.size() <= 2)
            return make_error_code(errc::invalid_argument);

        record.sources.erase(
            std::remove(record.sources.begin(), record.sources.end(), member),
            record.sources.end());
        bus_of_.erase(member);
        // What it still has on a half-duplex wire goes with it, and stops
        // counting against the others.
        if (record.line)
        {
            record.line->remove(member);
            record.wire->forget(member);
        }

        take_routes(member, id, 0, held);
        for (const endpoint_id other : record.sources)
            take_routes(other, id, member, held);
        settle_echoes();
        VSS_PROFILE_MESSAGE("hub.member_removed");
    }

    // After this nothing the removed routes still held can reach an
    // endpoint, so a member that is added again starts from empty lines.
    for (const auto& line : held)
        line->close();
    settle_formats();
    return {};
}

void hub::erase_routes(link_id link)
{
    for (auto& entry : routes_)
    {
        auto& routes = entry.second;
        routes.erase(std::remove_if(routes.begin(), routes.end(),
                                    [link](const route_entry& route) {
                                        return route.link == link;
                                    }),
                     routes.end());
    }
}

result<void> hub::disconnect(link_id id)
{
    VSS_PROFILE_ZONE("hub.disconnect");
    std::unique_lock lock(mutex_);
    const auto found = links_.find(id);
    if (found == links_.end())
        return make_error_code(errc::not_found);
    if (found->second->mode == link_mode::bus)
    {
        for (endpoint_id member : found->second->sources)
            bus_of_.erase(member);
    }
    links_.erase(found);
    erase_routes(id);
    VSS_PROFILE_PLOT("hub.links", links_.size());
    settle_echoes();
    VSS_PROFILE_MESSAGE("hub.link_removed");
    lock.unlock();
    settle_formats();
    return {};
}

link_info hub::describe(const link_record& record) const
{
    link_info info;
    info.id = record.id;
    info.mode = record.mode;
    info.options = record.options;
    info.sources = record.sources;
    info.targets = record.targets;
    info.owner = record.owner.load();
    info.stats.bytes = record.bytes.load();
    info.stats.messages = record.messages.load();
    info.stats.dropped = record.dropped.load();
    info.stats.breaks = record.breaks.load();
    if (record.pacing)
    {
        info.stats.paced_releases = record.pacing->releases.load();
        info.stats.late_releases = record.pacing->late.load();
        info.stats.max_late_us = record.pacing->max_late_us.load();
        info.stats.spin_refused = record.pacing->spin_refused.load();
    }
    if (record.line)
    {
        info.stats.collisions = record.line->collisions();
        info.stats.garbled = record.line->garbled()->load();
    }
    return info;
}

std::vector<link_info> hub::links() const
{
    std::shared_lock lock(mutex_);
    std::vector<link_info> out;
    out.reserve(links_.size());
    for (const auto& entry : links_)
        out.push_back(describe(*entry.second));
    std::sort(out.begin(), out.end(),
              [](const link_info& lhs, const link_info& rhs) { return lhs.id < rhs.id; });
    return out;
}

std::optional<link_info> hub::find_link(link_id id) const
{
    std::shared_lock lock(mutex_);
    auto it = links_.find(id);
    if (it == links_.end())
        return std::nullopt;
    return describe(*it->second);
}

result<void> hub::set_owner(link_id id, endpoint_id owner)
{
    std::unique_lock lock(mutex_);
    auto it = links_.find(id);
    if (it == links_.end())
        return make_error_code(errc::not_found);
    auto& record = *it->second;
    if (record.mode == link_mode::bus)
        return make_error_code(errc::unsupported);
    if (!may_own(record.mode, record.sources, record.targets, owner))
        return make_error_code(errc::invalid_argument);
    record.owner.store(owner);
    lock.unlock();
    settle_formats();
    return {};
}

result<void> hub::release_owner(link_id id)
{
    std::unique_lock lock(mutex_);
    auto it = links_.find(id);
    if (it == links_.end())
        return make_error_code(errc::not_found);
    it->second->owner.store(0);
    return {};
}

result<void> hub::set_link_wiring(link_id id, const modem_wiring& wiring)
{
    VSS_PROFILE_ZONE("hub.set_link_wiring");
    std::vector<std::pair<endpoint_id, control_lines>> senders;
    {
        std::unique_lock lock(mutex_);
        auto it = links_.find(id);
        if (it == links_.end())
            return make_error_code(errc::not_found);
        if (it->second->mode == link_mode::bus)
            return make_error_code(errc::unsupported);
        it->second->options.wiring = wiring;

        for (const auto& [from, routes] : routes_)
        {
            const bool uses = std::any_of(
                routes.begin(), routes.end(),
                [id](const route_entry& route) { return route.link == id; });
            if (!uses)
                continue;
            const auto sender = endpoints_.find(from);
            if (sender != endpoints_.end())
                senders.emplace_back(from, sender->second->lines_for_peers());
        }
    }

    // The peers must see what the new wires carry now, not at the next change.
    for (const auto& [from, lines] : senders)
        route_lines(from, lines);
    return {};
}

result<void> hub::set_link_options(link_id id, const link_options& options)
{
    VSS_PROFILE_ZONE("hub.set_link_options");
    if (!valid_latency(options) || !valid_half_duplex(options.half_duplex) ||
        !valid_wire_timing(options.wire_timing))
        return make_error_code(errc::invalid_argument);

    struct line_driver
    {
        std::shared_ptr<endpoint> from;
        modem_wiring wiring;
    };
    // An endpoint the link stops driving, and what else drives it.
    struct released_input
    {
        std::shared_ptr<endpoint> target;
        std::vector<line_driver> drivers;
    };
    // Lowers the link's retiming count when the old lines are closed, or when
    // the scope is left some other way.
    struct gate_lifter
    {
        std::shared_ptr<link_record>& record;
        ~gate_lifter()
        {
            if (record)
                record->retiming.fetch_sub(1, std::memory_order_release);
        }
    };

    std::vector<std::shared_ptr<delay_line>> held;
    std::shared_ptr<bus_wire> old_wire;
    std::shared_ptr<link_record> gated;
    std::vector<std::pair<endpoint_id, control_lines>> senders;
    std::vector<released_input> released;
    {
        std::unique_lock lock(mutex_);
        const auto found = links_.find(id);
        if (found == links_.end())
            return make_error_code(errc::not_found);
        const std::shared_ptr<link_record> record = found->second;
        const bool bus = record->mode == link_mode::bus;
        if (bus && options.policy != merge_policy::interleave)
            return make_error_code(errc::unsupported);
        // A bus has a wire of its own.
        if (bus && options.wire_timing.enabled)
            return make_error_code(errc::unsupported);
        // Only a bus is one wire that its members take turns on.
        if (!bus && options.half_duplex.enabled)
            return make_error_code(errc::unsupported);
        // Only a monitor chooses which bytes of its port it copies.
        if (options.direction != monitor_direction::both &&
            (record->mode != link_mode::one_way ||
             record->sources.size() != 1 || options.emulate_modem_lines))
            return make_error_code(errc::unsupported);

        // A bus has no modem lines to switch or wire.
        link_options next = options;
        if (bus)
        {
            next.emulate_modem_lines = false;
            next.wiring = record->options.wiring;
        }
        const link_options previous = record->options;
        const bool retime = next.delay_ms != previous.delay_ms ||
                            next.jitter_ms != previous.jitter_ms ||
                            next.wire_timing != previous.wire_timing;
        const bool lines_on =
            next.emulate_modem_lines &&
            (!previous.emulate_modem_lines || next.wiring != previous.wiring);
        const bool lines_off =
            !next.emulate_modem_lines && previous.emulate_modem_lines;
        // The half-duplex line of a bus is made again when anything about it
        // changes while it is, or becomes, on.
        const bool rewire =
            bus && next.half_duplex != previous.half_duplex &&
            (next.half_duplex.enabled || previous.half_duplex.enabled);

        struct slot
        {
            endpoint_id from = 0;
            route_entry* route = nullptr;
        };
        std::vector<slot> mine;
        for (auto& [from, routes] : routes_)
        {
            for (auto& route : routes)
            {
                if (route.link == id)
                    mine.push_back({from, &route});
            }
        }

        // Everything that can fail happens before the first stored change,
        // so a failure (an allocation) leaves the link as it was.
        std::vector<std::shared_ptr<delay_line>> fresh;
        if (retime)
        {
            fresh.reserve(mine.size());
            held.reserve(mine.size());
            for (const auto& entry : mine)
                fresh.push_back(make_delay(record->pacing, entry.from, entry.route->to, next));
        }
        std::shared_ptr<bus_line> line;
        std::shared_ptr<bus_wire> wire;
        if (rewire && next.half_duplex.enabled)
        {
            line = std::make_shared<bus_line>(next.half_duplex);
            wire = std::make_shared<bus_wire>(io_.get_executor(),
                                              options_.clock, line->garbled(),
                                              make_forwarder());
            for (const endpoint_id member : record->sources)
            {
                const auto end = endpoints_.find(member);
                if (end != endpoints_.end())
                    line->set_rts(member, end->second->peer_rts());
            }
        }
        if (lines_on)
        {
            for (const auto& entry : mine)
            {
                if (!senders.empty() && senders.back().first == entry.from)
                    continue;
                const auto sender = endpoints_.find(entry.from);
                if (sender != endpoints_.end())
                    senders.emplace_back(entry.from,
                                         sender->second->lines_for_peers());
            }
        }
        if (lines_off)
        {
            std::unordered_set<endpoint_id> seen;
            for (const auto& entry : mine)
            {
                const endpoint_id to = entry.route->to;
                const auto target = endpoints_.find(to);
                if (target == endpoints_.end() || !seen.insert(to).second)
                    continue;
                released_input input{target->second, {}};
                for (const auto& [from, routes] : routes_)
                {
                    for (const auto& route : routes)
                    {
                        if (route.to != to || route.link == id)
                            continue;
                        const auto other = links_.find(route.link);
                        if (other == links_.end() ||
                            !other->second->options.emulate_modem_lines)
                            continue;
                        const auto driver = endpoints_.find(from);
                        if (driver != endpoints_.end())
                            input.drivers.push_back(
                                {driver->second,
                                 other->second->options.wiring});
                    }
                }
                released.push_back(std::move(input));
            }
        }

        // From here nothing can fail.
        if (retime)
        {
            for (std::size_t at = 0; at < mine.size(); ++at)
            {
                auto& route = *mine[at].route;
                if (route.delay)
                    held.push_back(std::move(route.delay));
                route.delay = std::move(fresh[at]);
            }
        }
        if (rewire)
        {
            old_wire = std::move(record->wire);
            record->line = std::move(line);
            record->wire = std::move(wire);
        }
        // Chunks routed from now until the old lines and the old wire are
        // closed are discarded, so none takes the new route and passes a
        // chunk that an old one is still writing.
        if (!held.empty() || old_wire)
        {
            record->retiming.fetch_add(1, std::memory_order_acq_rel);
            gated = record;
        }
        for (const auto& entry : mine)
            entry.route->arbitrated =
                arbitrates(next.policy, record->mode, record->sources,
                           record->targets, entry.from);
        // A link that interleaves has no owner to name.
        if (previous.policy == merge_policy::owner &&
            next.policy != merge_policy::owner)
            record->owner.store(0);
        record->options = next;
        settle_echoes();
        VSS_PROFILE_MESSAGE("hub.link_options_changed");
    }

    // After this nothing the old wire or the old lines held can reach an
    // endpoint, and the link takes chunks again.  The wire goes first: it
    // hands its chunks to the lines.
    {
        const gate_lifter lifter{gated};
        if (old_wire)
            old_wire->close();
        for (const auto& line : held)
            line->close();
    }

    // The receivers lose what the link drove, unless another link drives it.
    for (const auto& input : released)
    {
        if (input.drivers.empty())
            input.target->set_peer_inputs(control_lines{});
        for (const auto& driver : input.drivers)
            input.target->set_peer_inputs(
                driver.wiring.apply(driver.from->lines_for_peers()));
    }
    // The peers must see what the wires carry now, not at the next change.
    for (const auto& [from, lines] : senders)
        route_lines(from, lines);
    settle_formats();
    return {};
}

void hub::route_data(endpoint_id from, bytes_view data)
{
    if (data.empty())
        return;
    route_data(from, data_view{data}, now());
}

void hub::route_data(endpoint_id from, data_view data, time_point when)
{
    route_chunk(from, data, when, nullptr);
}

void hub::route_break(endpoint_id from, const line_break& item)
{
    route_chunk(from, item, item.when(), nullptr);
}

std::function<void(endpoint_id, const stream_item&,
                   const std::shared_ptr<const visited_chunk>&, time_point)>
hub::make_forwarder()
{
    return [this](endpoint_id at, const stream_item& item,
                  const std::shared_ptr<const visited_chunk>& seen,
                  time_point when) { route_chunk(at, item, when, seen.get()); };
}

void hub::route_chunk(endpoint_id from, const stream_item& item,
                      time_point when, const visited_chunk* visited)
{
    VSS_PROFILE_ZONE("hub.route");

    // What the item is: bytes, with a size, or a break.  The size of a break
    // is zero, so the byte counters of a link do not move for it.
    const auto* const shown_data = std::get_if<data_view>(&item);
    const auto* const shown_break = std::get_if<line_break>(&item);
    if (shown_data && shown_data->bytes.empty())
        return;
    const std::size_t size = shown_data ? shown_data->bytes.size() : 0;
    // A break is counted when it ends, once for each port it reaches.
    const bool counts_break = shown_break && shown_break->ends_break();
    if (shown_data)
        VSS_PROFILE_PLOT("hub.route_bytes", size);

    struct delivery
    {
        std::shared_ptr<endpoint> target;
        std::shared_ptr<delay_line> delay;
    };

    std::vector<delivery> deliveries;
    // Where the chunk goes, and whether any of those endpoints has links of
    // its own, in which case the chunk is carried on from there.
    std::vector<endpoint_id> reached;
    bool carry_on = false;
    // The sender became the owner of a link with this chunk.
    bool took_link = false;

    // For a sender on a half-duplex bus: what the line said of the chunk,
    // and where the wire takes it.  An endpoint is on one bus at most.
    std::shared_ptr<bus_wire> wire;
    std::vector<bus_wire::delivery> on_wire;
    bus_verdict verdict;
    std::optional<endpoint_event> fault;
    std::shared_ptr<const visited_chunk> carried;
    std::vector<link_id> crossed;
    {
        std::shared_lock lock(mutex_);
        auto it = routes_.find(from);
        if (it == routes_.end())
            return;

        const auto has_routes = [this](endpoint_id id)
        {
            const auto found = routes_.find(id);
            return found != routes_.end() && !found->second.empty();
        };

        const auto count_delivery = [&](link_record& record)
        {
            if (shown_break)
            {
                if (counts_break)
                    record.breaks.fetch_add(1);
                return;
            }
            record.bytes.fetch_add(size);
            record.messages.fetch_add(1);
        };

        for (const auto& route : it->second)
        {
            auto link_it = links_.find(route.link);
            if (link_it == links_.end())
                continue;
            auto& record = *link_it->second;

            // A chunk that is being carried on is not sent to an endpoint
            // that has had it, or that it was read from, nor over a link it
            // came by.
            if (visited &&
                (visited->trace->seen(route.to) ||
                 std::find(visited->via.begin(), visited->via.end(),
                           route.link) != visited->via.end()))
                continue;

            // A monitor copies the bytes its port reads (transmit), the bytes
            // links write into it (receive), or both.
            if (record.options.direction != monitor_direction::both &&
                (record.options.direction == monitor_direction::transmit) ==
                    (visited != nullptr))
                continue;

            // set_link_options is closing the lines it replaced.
            if (record.retiming.load(std::memory_order_acquire) != 0)
                continue;

            if (route.arbitrated)
            {
                // A link with no owner goes to the first publisher on one
                // of its arbitrated routes.  A failed exchange leaves the
                // winner in `owner`.
                endpoint_id owner = record.owner.load();
                if (owner == 0 &&
                    record.owner.compare_exchange_strong(owner, from))
                {
                    owner = from;
                    took_link = true;
                }
                if (owner != from)
                {
                    record.dropped.fetch_add(size);
                    continue;
                }
            }

            if (record.line)
            {
                // A bus acts on a break when it ends, with its length: the
                // wire is held for that long and the members hear it then.
                // The begin of a running break is not carried on a bus.
                if (shown_break && !counts_break)
                    continue;
                // One verdict for the chunk, however many members hear it.
                if (!wire)
                {
                    wire = record.wire;
                    // The sender's own characters are what the wire carries.
                    wire_framing framing;
                    if (const auto sender = endpoints_.find(from);
                        sender != endpoints_.end())
                    {
                        if (const auto format = sender->second->peer_format())
                            framing = framing_of(*format);
                    }
                    verdict =
                        shown_break
                            ? record.line->transmit_break(
                                  from, shown_break->duration,
                                  shown_break->measured, shown_break->start,
                                  framing)
                            : record.line->transmit(from, size, when, framing);
                    if (verdict.fault != bus_fault::none)
                    {
                        const auto name_of = [this](endpoint_id id)
                        {
                            const auto found = endpoints_.find(id);
                            return found == endpoints_.end()
                                       ? std::string()
                                       : found->second->name();
                        };
                        fault.emplace();
                        fault->kind = event_kind::bus_fault;
                        fault->endpoint = from;
                        fault->name = name_of(from);
                        fault->fault = verdict.fault;
                        fault->link = record.id;
                        fault->message = describe_fault(
                            verdict.fault, size, name_of(verdict.other),
                            record.options.half_duplex.on_collision ==
                                collision_action::garble,
                            shown_break != nullptr);
                    }
                }
                if (!verdict.carried)
                {
                    record.dropped.fetch_add(size);
                    continue;
                }
                // Another branch of the chunk may have got there first.
                if (visited && !visited->trace->claim(route.to))
                    continue;
                count_delivery(record);

                auto target = endpoints_.find(route.to);
                if (target != endpoints_.end())
                {
                    on_wire.push_back({target->second, route.delay});
                    reached.push_back(route.to);
                    crossed.push_back(route.link);
                    carry_on = carry_on || has_routes(route.to);
                }
                continue;
            }

            if (visited && !visited->trace->claim(route.to))
                continue;
            count_delivery(record);

            auto target = endpoints_.find(route.to);
            if (target != endpoints_.end())
            {
                deliveries.push_back({target->second, route.delay});
                reached.push_back(route.to);
                crossed.push_back(route.link);
                carry_on = carry_on || has_routes(route.to);
            }
        }

        // Only a chunk that some endpoint it reaches can carry on needs the
        // set; the others pay for nothing.
        if (carry_on)
        {
            auto hop = std::make_shared<visited_chunk>();
            if (visited)
            {
                hop->trace = visited->trace;
                hop->via = visited->via;
            }
            else
            {
                // A chunk read from `from`: it and everything it reaches
                // have it.
                hop->trace = std::make_shared<chunk_trace>();
                hop->trace->add(from);
                for (const endpoint_id id : reached)
                    hop->trace->add(id);
            }
            hop->via.insert(hop->via.end(), crossed.begin(), crossed.end());
            carried = std::move(hop);
        }

        // Onto the wire before the lock is let go.  A member that is taken
        // off the bus has what it sent taken off the wire with it, under the
        // other lock, so a chunk the line has judged must be on the wire by
        // then: put there afterwards, it would be heard after its sender
        // had left.
        if (wire && !on_wire.empty())
            wire->push(from, verdict.ends, item,
                       std::move(verdict.transmission), std::move(on_wire),
                       carried);
    }

    // A device that runs at its owner's speed changes before it gets this.
    if (took_link)
        settle_formats();

    for (const auto& entry : deliveries)
    {
        if (entry.delay)
        {
            entry.delay->push(item, carried);
            continue;
        }
        // Carried on before it is written, as a delay line does, so the
        // bytes are read once from the caller's buffer.
        if (carried)
            route_chunk(entry.target->id(), item, when, carried.get());
        if (shown_break)
            entry.target->write_break(*shown_break);
        else if (shown_data)
            entry.target->queue_data(
                {{shown_data->bytes.begin(), shown_data->bytes.end()},
                 shown_data->ninth},
                {}, when);
    }

    if (fault)
    {
        fault->when = when;
        publish(std::move(*fault));
    }
}

void hub::route_lines(endpoint_id from, control_lines lines)
{
    VSS_PROFILE_ZONE("hub.route_lines");
    struct update
    {
        std::shared_ptr<endpoint> target;
        control_lines inputs;
    };

    std::vector<update> updates;
    {
        std::shared_lock lock(mutex_);

        // A half-duplex bus carries no lines either, but its line is told
        // whether this member's transmitter is on.
        if (const auto bus = bus_of_.find(from); bus != bus_of_.end())
        {
            const auto record = links_.find(bus->second);
            const auto sender = endpoints_.find(from);
            if (record != links_.end() && record->second->line &&
                sender != endpoints_.end())
            {
                record->second->line->set_rts(
                    from, sender->second->peer_rts().has_value()
                              ? std::optional<bool>(lines.rts())
                              : std::nullopt);
            }
        }

        auto it = routes_.find(from);
        if (it == routes_.end())
            return;

        for (const auto& route : it->second)
        {
            auto link_it = links_.find(route.link);
            if (link_it == links_.end())
                continue;
            if (!link_it->second->options.emulate_modem_lines)
                continue;
            auto target = endpoints_.find(route.to);
            if (target != endpoints_.end())
                updates.push_back(
                    {target->second,
                     link_it->second->options.wiring.apply(lines)});
        }
    }

    for (const auto& update : updates)
        update.target->set_peer_inputs(update.inputs);
}

void hub::route_format(endpoint_id from)
{
    VSS_PROFILE_ZONE("hub.route_format");
    struct receiver
    {
        std::shared_ptr<endpoint> target;
        bool follows = false;
        bool only_from_here = false;
    };

    std::vector<receiver> receivers;
    std::shared_ptr<endpoint> sender;
    {
        std::shared_lock lock(mutex_);
        const auto found = endpoints_.find(from);
        if (found == endpoints_.end())
            return;
        sender = found->second;
        const auto it = routes_.find(from);
        if (it == routes_.end())
            return;
        for (const auto& route : it->second)
        {
            const auto target = endpoints_.find(route.to);
            if (target == endpoints_.end())
                continue;
            const bool follows = target->second->follows_format();
            receivers.push_back({target->second, follows,
                                 follows && sole_writer(route.to) == from});
        }
    }

    const auto format = sender->peer_format();
    if (!format)
        return;
    for (const auto& to : receivers)
    {
        if (!to.follows)
        {
            to.target->set_peer_format(*format);
            continue;
        }
        if (to.only_from_here)
        {
            to.target->follow_format(*format);
            continue;
        }
        endpoint_event event;
        event.kind = event_kind::log_message;
        event.endpoint = to.target->id();
        event.message = sender->name() + " asked for " + to_label(*format) +
                        "; this port keeps its speed, because other ports "
                        "can write to it too";
        event.when = now();
        publish(std::move(event));
    }
}

endpoint_id hub::sole_writer(endpoint_id target) const
{
    endpoint_id only = 0;
    for (const auto& [from, routes] : routes_)
    {
        const bool writes =
            std::ranges::any_of(routes,
                                [&, sender = from](const route_entry& route)
                                {
                                    if (route.to != target)
                                        return false;
                                    if (!route.arbitrated)
                                        return true;
                                    const auto link = links_.find(route.link);
                                    if (link == links_.end())
                                        return false;
                                    const endpoint_id owner =
                                        link->second->owner.load();
                                    return owner == 0 || owner == sender;
                                });
        if (!writes)
            continue;
        if (only != 0)
            return 0;
        only = from;
    }
    return only;
}

bool hub::carries_lines(endpoint_id from, endpoint_id target) const
{
    const auto routes = routes_.find(from);
    return routes != routes_.end() &&
           std::ranges::any_of(
               routes->second,
               [&](const route_entry& route)
               {
                   const auto link = links_.find(route.link);
                   return route.to == target && link != links_.end() &&
                          link->second->options.emulate_modem_lines;
               });
}

void hub::settle_echoes()
{
    VSS_PROFILE_ZONE("hub.settle_echoes");
    std::unordered_set<endpoint_id> buses;
    std::unordered_set<endpoint_id> watching;
    for (const auto& [id, record] : links_)
    {
        if (record->mode == link_mode::bus)
            buses.insert(bus_node_tag | id);
        else if (record->mode == link_mode::one_way &&
                 !record->options.emulate_modem_lines)
            watching.insert(record->targets.begin(), record->targets.end());
    }
    for (const auto& [id, end] : endpoints_)
        end->set_echo(watching.count(id) == 0 &&
                      !reaches(cycle_node(id), buses));
}

void hub::settle_formats()
{
    VSS_PROFILE_ZONE("hub.settle_formats");
    std::vector<std::pair<std::shared_ptr<endpoint>, std::shared_ptr<endpoint>>>
        pairs;
    {
        std::shared_lock lock(mutex_);
        for (const auto& [id, target] : endpoints_)
        {
            if (!target->follows_format())
                continue;
            const auto writer = endpoints_.find(sole_writer(id));
            if (writer != endpoints_.end())
                pairs.emplace_back(writer->second, target);
        }
    }
    for (const auto& [writer, target] : pairs)
    {
        if (const auto format = writer->peer_format())
            target->follow_format(*format);
    }
    settle_lines();
}

void hub::settle_lines()
{
    VSS_PROFILE_ZONE("hub.settle_lines");
    std::vector<std::pair<std::shared_ptr<endpoint>, std::shared_ptr<endpoint>>>
        pairs;
    {
        std::shared_lock lock(mutex_);
        for (const auto& [id, target] : endpoints_)
        {
            if (!target->follows_format())
                continue;
            const auto writer = endpoints_.find(sole_writer(id));
            pairs.emplace_back(writer != endpoints_.end() &&
                                       carries_lines(writer->first, id)
                                   ? writer->second
                                   : nullptr,
                               target);
        }
    }
    for (const auto& [writer, target] : pairs)
        target->follow_lines(writer ? writer->program_lines() : std::nullopt);
}

void hub::route_program_lines(endpoint_id from)
{
    VSS_PROFILE_ZONE("hub.route_program_lines");
    settle_lines();

    std::string program;
    std::vector<std::shared_ptr<endpoint>> shared;
    {
        std::shared_lock lock(mutex_);
        const auto sender = endpoints_.find(from);
        const auto routes = routes_.find(from);
        if (sender == endpoints_.end() || routes == routes_.end() ||
            !sender->second->program_lines())
            return;
        program = sender->second->name();
        for (const auto& route : routes->second)
        {
            const auto target = endpoints_.find(route.to);
            if (target != endpoints_.end() &&
                target->second->follows_format() &&
                carries_lines(from, route.to) && sole_writer(route.to) != from)
                shared.push_back(target->second);
        }
    }
    for (const auto& target : shared)
    {
        if (!target->first_unfollowed_lines())
            continue;
        endpoint_event event;
        event.kind = event_kind::log_message;
        event.endpoint = target->id();
        event.message = program +
                        " set DTR and RTS; this port does not follow them, "
                        "because other ports can write to it too";
        event.when = now();
        publish(std::move(event));
    }
}

void hub::publish(endpoint_event event)
{
    if (event.kind == event_kind::data && event.data)
    {
        traffic_.push(traffic_record{event.endpoint, event.name,
                                     event.direction, event.data, event.when,
                                     event.ninth});
    }
    // The counter moves whether or not anyone is recording, so it stays
    // balanced when recording starts between a post and its delivery.
    [[maybe_unused]] const auto queued = pending_events_.up();
    VSS_PROFILE_PLOT("hub.dispatch_queue", queued);
    dispatch_depth_.fetch_add(1, std::memory_order_relaxed);
    boost::asio::post(
        events_,
        [this, event = std::move(event)]() mutable
        {
            set_dispatcher_pace(
                dispatch_depth_.fetch_sub(1, std::memory_order_relaxed) - 1);
            [[maybe_unused]] const auto left = pending_events_.down();
            VSS_PROFILE_PLOT("hub.dispatch_queue", left);
            dispatch(event);
        });
}

void hub::set_dispatcher_pace(std::size_t waiting)
{
    if (!options_.prompt_io)
        return;
    if (!dispatcher_raised_ && waiting >= dispatcher_behind)
    {
        platform::raise_io_thread();
        dispatcher_raised_ = true;
    }
    else if (dispatcher_raised_ && waiting == 0)
    {
        platform::lower_io_thread();
        dispatcher_raised_ = false;
    }
}

void hub::dispatch(const endpoint_event& event)
{
    VSS_PROFILE_ZONE("hub.dispatch");

    // Once stop() has been called the subscribers may already be tearing down
    // their own state; delivering a late completion would run a sink over
    // dangling captures.  Shutdown traffic is dropped deliberately.
    if (!running_.load())
        return;

    std::vector<subscription> snapshot;
    {
        std::lock_guard lock(subscriber_mutex_);
        snapshot = subscribers_;
    }

    for (const auto& entry : snapshot)
    {
        if (!entry.filter.matches(event))
            continue;
        try
        {
            entry.sink(event);
        }
        catch (...) // NOLINT(bugprone-empty-catch)
        {
            // A subscriber must never take the hub down.
        }
    }
}

subscriber_id hub::subscribe(event_filter filter, event_sink sink)
{
    VSS_PROFILE_ZONE("hub.subscribe");
    std::lock_guard lock(subscriber_mutex_);
    const subscriber_id id = next_subscriber_id_++;
    subscribers_.push_back(subscription{id, filter, std::move(sink)});
    return id;
}

void hub::unsubscribe(subscriber_id id)
{
    std::lock_guard lock(subscriber_mutex_);
    subscribers_.erase(std::remove_if(subscribers_.begin(), subscribers_.end(),
                                      [id](const subscription& entry) {
                                          return entry.id == id;
                                      }),
                       subscribers_.end());
}

std::vector<traffic_record> hub::traffic(std::size_t limit) const
{
    VSS_PROFILE_ZONE("hub.traffic_snapshot");
    return traffic_.snapshot(limit);
}

void hub::clear_traffic()
{
    traffic_.clear();
}

} // namespace vss
