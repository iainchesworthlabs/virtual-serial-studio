//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/agent/remote_studio.hpp>

#include "local_error.hpp"
#include "studio_codec.hpp"

#include <vss/agent/client.hpp>

#include <atomic>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vss::agent
{
namespace
{

/// How long the event thread waits before it looks whether it is to stop.
constexpr std::chrono::milliseconds event_wait{100};
/// Between two tries to reach an agent that is starting, and between two
/// times that one is started.
constexpr std::chrono::milliseconds connect_pause{50};
constexpr std::chrono::milliseconds start_pause{2000};

/// One connection, used by one call at a time.
struct line
{
    std::mutex mutex;
    std::unique_ptr<client> connection;
};

time_point time_from(std::uint64_t nanoseconds)
{
    return time_point(std::chrono::duration_cast<time_point::duration>(
        std::chrono::nanoseconds(static_cast<std::int64_t>(nanoseconds))));
}

endpoint_event to_event(event_record&& record)
{
    endpoint_event out;
    out.kind = record.kind;
    out.endpoint = record.endpoint;
    out.name = std::move(record.name);
    out.direction = record.direction;
    if (record.kind == event_kind::data)
        out.data = std::make_shared<const byte_buffer>(std::move(record.data));
    out.lines = control_lines::from_bits(record.lines);
    if (record.error != wire_error{})
        out.error = local_error(record.error);
    out.message = std::move(record.message);
    out.when = time_from(record.when_ns);
    out.phase = record.phase;
    out.start = time_from(record.start_ns);
    out.duration =
        std::chrono::nanoseconds(static_cast<std::int64_t>(record.duration_ns));
    out.measured = record.measured;
    return out;
}

/// What was asked for, or an empty value when the agent did not give it: for
/// the questions that have no way to say that they failed.
template <class T> T or_nothing(result<T> answer)
{
    return answer ? std::move(*answer) : T{};
}

class remote_access final : public studio_access
{
public:
    explicit remote_access(remote_studio_options options)
        : options_(std::move(options))
    {
    }

    ~remote_access() override
    {
        stopping_.store(true);
        if (event_thread_.joinable())
            event_thread_.join();
    }

    /// Connects, and starts an agent first where that is asked for.
    error_code open()
    {
        const auto until = clock::now() + options_.start_timeout;
        auto next_start = clock::now();
        for (;;)
        {
            const error_code failed = connect(events_);
            if (!failed)
                break;
            // Only an agent that is not there, or is on its way out, is worth
            // a wait.  One of another version stays that.
            if (!options_.start_agent || !worth_another_try(failed) ||
                clock::now() >= until)
                return failed;
            start_when_due(failed, next_start);
            std::this_thread::sleep_for(connect_pause);
        }
        event_thread_ = std::thread([this] { follow(); });
        return {};
    }

    // -- what there is -------------------------------------------------------

    bool running() const override { return connected_.load(); }

    result<studio_status> status() const override
    {
        return ask<studio_status>(quick_, "status");
    }

    result<std::vector<traffic_record>>
    traffic(std::size_t limit) const override
    {
        return ask<std::vector<traffic_record>>(quick_, "traffic", limit);
    }

    std::vector<endpoint_id> lost_ports() const override
    {
        return or_nothing(ask<std::vector<endpoint_id>>(quick_, "lost_ports"));
    }

    bool fixture_echo(endpoint_id id) const override
    {
        return or_nothing(ask<bool>(quick_, "fixture_echo", id));
    }

    byte_buffer port_script(endpoint_id id) const override
    {
        return or_nothing(ask<byte_buffer>(quick_, "port_script", id));
    }

    std::optional<port_script_counts>
    port_script_stats(endpoint_id id) const override
    {
        return or_nothing(ask<std::optional<port_script_counts>>(
            quick_, "port_script_stats", id));
    }

    std::uint64_t queued_bytes(endpoint_id id) const override
    {
        return or_nothing(ask<std::uint64_t>(quick_, "queued_bytes", id));
    }

    std::optional<driver_peer_info> driver_holder(endpoint_id id) const override
    {
        return or_nothing(
            ask<std::optional<driver_peer_info>>(quick_, "driver_holder", id));
    }

    subscriber_id subscribe(event_sink sink) override
    {
        const std::lock_guard lock(sinks_mutex_);
        const subscriber_id id = next_sink_++;
        sinks_.emplace(id, std::make_shared<event_sink>(std::move(sink)));
        return id;
    }

    void unsubscribe(subscriber_id id) override
    {
        const std::lock_guard lock(sinks_mutex_);
        sinks_.erase(id);
    }

    // -- calls ---------------------------------------------------------------

    result<endpoint_id> create_virtual_port(const std::string& name,
                                            virtual_port_kind kind,
                                            bool capture,
                                            unsigned com_number) override
    {
        return ask<endpoint_id>(slow_, "create_virtual_port", name, kind,
                                capture, com_number);
    }

    result<endpoint_id> create_mock_port(const std::string& name,
                                         const serial_settings& settings,
                                         const std::string& target) override
    {
        return ask<endpoint_id>(quick_, "create_mock_port", name, settings,
                                target);
    }

    result<endpoint_id> attach_serial(const std::string& name,
                                      const std::string& uri,
                                      const serial_settings& settings,
                                      bool capture) override
    {
        return ask<endpoint_id>(slow_, "attach_serial", name, uri, settings,
                                capture);
    }

    result<endpoint_id> attach_waiting(const std::string& name,
                                       const std::string& uri,
                                       const serial_settings& settings) override
    {
        return ask<endpoint_id>(quick_, "attach_waiting", name, uri, settings);
    }

    result<studio::network_attachment> attach_network(endpoint_id existing,
                                                      const std::string& name,
                                                      const std::string& uri,
                                                      bool keep_trying) override
    {
        return ask<studio::network_attachment>(
            slow_, "attach_network", existing, name, uri, keep_trying);
    }

    result<void> remove_port(endpoint_id id) override
    {
        return ask<void>(quick_, "remove_port", id);
    }

    result<void> rename_port(endpoint_id id, const std::string& name) override
    {
        return ask<void>(quick_, "rename_port", id, name);
    }

    result<std::string> set_com_number(endpoint_id id,
                                       unsigned com_number) override
    {
        return ask<std::string>(slow_, "set_com_number", id, com_number);
    }

    result<void> reconfigure_port(endpoint_id id,
                                  const serial_settings& settings) override
    {
        return ask<void>(slow_, "reconfigure_port", id, settings);
    }

    result<void> set_address(endpoint_id id, const std::string& uri,
                             bool keep_trying) override
    {
        return ask<void>(slow_, "set_address", id, uri, keep_trying);
    }

    result<void> check_listen_free(const std::string& uri, endpoint_id ignore,
                                   bool probe) const override
    {
        return ask<void>(quick_, "check_listen_free", uri, ignore, probe);
    }

    result<void> start_port(endpoint_id id) override
    {
        return ask<void>(quick_, "start_port", id);
    }

    result<void> stop_port(endpoint_id id) override
    {
        return ask<void>(quick_, "stop_port", id);
    }

    result<void> pause_port(endpoint_id id) override
    {
        return ask<void>(quick_, "pause_port", id);
    }

    result<void> resume_port(endpoint_id id) override
    {
        return ask<void>(quick_, "resume_port", id);
    }

    result<std::uint32_t> revoke_port(endpoint_id id) override
    {
        return ask<std::uint32_t>(quick_, "revoke_port", id);
    }

    result<std::size_t> recreate_lost_ports() override
    {
        return ask<std::size_t>(slow_, "recreate_lost_ports");
    }

    result<link_id> connect(endpoint_id first, endpoint_id second,
                            const link_options& options) override
    {
        return ask<link_id>(quick_, "connect", first, second, options);
    }

    result<link_id> split(endpoint_id source,
                          const std::vector<endpoint_id>& targets,
                          const link_options& options) override
    {
        return ask<link_id>(quick_, "split", source, targets, options);
    }

    result<link_id> join(const std::vector<endpoint_id>& sources,
                         endpoint_id target,
                         const link_options& options) override
    {
        return ask<link_id>(quick_, "join", sources, target, options);
    }

    result<link_id> redirect(endpoint_id from, endpoint_id to,
                             const link_options& options) override
    {
        return ask<link_id>(quick_, "redirect", from, to, options);
    }

    result<link_id> monitor(endpoint_id from, endpoint_id to) override
    {
        return ask<link_id>(quick_, "monitor", from, to);
    }

    result<link_id> bus(const std::vector<endpoint_id>& members,
                        const link_options& options) override
    {
        return ask<link_id>(quick_, "bus", members, options);
    }

    result<void> disconnect(link_id id) override
    {
        return ask<void>(quick_, "disconnect", id);
    }

    result<void> add_target(link_id link, endpoint_id target) override
    {
        return ask<void>(quick_, "add_target", link, target);
    }

    result<void> remove_target(link_id link, endpoint_id target) override
    {
        return ask<void>(quick_, "remove_target", link, target);
    }

    result<void> add_source(link_id link, endpoint_id source) override
    {
        return ask<void>(quick_, "add_source", link, source);
    }

    result<void> remove_source(link_id link, endpoint_id source) override
    {
        return ask<void>(quick_, "remove_source", link, source);
    }

    result<void> add_member(link_id link, endpoint_id member) override
    {
        return ask<void>(quick_, "add_member", link, member);
    }

    result<void> remove_member(link_id link, endpoint_id member) override
    {
        return ask<void>(quick_, "remove_member", link, member);
    }

    result<void> set_link_options(link_id link,
                                  const link_options& options) override
    {
        return ask<void>(quick_, "set_link_options", link, options);
    }

    result<void> set_link_wiring(link_id link,
                                 const modem_wiring& wiring) override
    {
        return ask<void>(quick_, "set_link_wiring", link, wiring);
    }

    result<void> set_owner(link_id link, endpoint_id owner) override
    {
        return ask<void>(quick_, "set_owner", link, owner);
    }

    result<void> release_owner(link_id link) override
    {
        return ask<void>(quick_, "release_owner", link);
    }

    result<void> send(endpoint_id id, bytes_view data) override
    {
        return ask<void>(quick_, "send", id, data);
    }

    result<void> send_break(endpoint_id id,
                            std::chrono::microseconds length) override
    {
        return ask<void>(quick_, "send_break", id, length);
    }

    result<void> set_line(endpoint_id id, control_line line,
                          bool state) override
    {
        return ask<void>(quick_, "set_line", id, line, state);
    }

    result<void> refresh_lines(endpoint_id id) override
    {
        return ask<void>(quick_, "refresh_lines", id);
    }

    result<void> inject_fault(endpoint_id id, fault_kind fault) override
    {
        return ask<void>(quick_, "inject_fault", id, fault);
    }

    result<void> set_fixture_echo(endpoint_id id, bool on) override
    {
        return ask<void>(quick_, "set_fixture_echo", id, on);
    }

    result<void> set_port_script(endpoint_id id, bytes_view script) override
    {
        return ask<void>(quick_, "set_port_script", id, script);
    }

    result<config::document> snapshot() const override
    {
        return ask<config::document>(quick_, "snapshot");
    }

    result<void> set_device_reconnect(bool enabled) override
    {
        return ask<void>(quick_, "set_device_reconnect", enabled);
    }

    config::window_notes window_notes() const override
    {
        return or_nothing(ask<config::window_notes>(quick_, "window_notes"));
    }

    result<void> set_window_notes(const config::window_notes& notes) override
    {
        return ask<void>(quick_, "set_window_notes", notes);
    }

    result<void> apply(const config::document& value,
                       bool rollback_on_error) override
    {
        return ask<void>(slow_, "apply", value, rollback_on_error);
    }

    result<void> replace(const config::document& value) override
    {
        return ask<void>(slow_, "replace", value);
    }

    result<studio::share_result> share_serial(const std::string& uri,
                                              int listeners) override
    {
        return ask<studio::share_result>(slow_, "share_serial", uri, listeners);
    }

    result<link_id> bridge(const std::string& from_uri,
                           const std::string& to_uri,
                           bool follow_program) override
    {
        return ask<link_id>(slow_, "bridge", from_uri, to_uri, follow_program);
    }

    /// The run needs its progress and its cancel to cross the connection,
    /// which they do not yet.
    bool can_benchmark() const noexcept override { return false; }

    result<benchmark_result> run_benchmark(endpoint_id, endpoint_id,
                                           const benchmark_options&,
                                           const benchmark_progress_handler&,
                                           const std::atomic<bool>*) override
    {
        return make_error_code(errc::unsupported);
    }

private:
    using clock = std::chrono::steady_clock;

    static bool worth_another_try(const error_code& failed)
    {
        return failed == protocol_errc::not_running ||
               failed == protocol_errc::connection_closed ||
               failed == errc::timeout;
    }

    void start_when_due(const error_code& failed, clock::time_point& next)
    {
        if (failed != protocol_errc::not_running || clock::now() < next)
            return;
        options_.start_agent();
        next = clock::now() + start_pause;
    }

    /// Makes the three connections, or changes nothing.
    error_code connect(std::unique_ptr<client>& events)
    {
        auto listening = make_client(options_.quick_timeout);
        if (!listening)
            return listening.error();
        const auto subscribed =
            (*listening)->subscribe(true, options_.event_interval_ms);
        if (!subscribed)
            return subscribed.error();
        auto quick = make_client(options_.quick_timeout);
        if (!quick)
            return quick.error();
        auto slow = make_client(options_.slow_timeout);
        if (!slow)
            return slow.error();
        {
            const std::scoped_lock lock(quick_.mutex, slow_.mutex);
            quick_.connection = std::move(*quick);
            slow_.connection = std::move(*slow);
        }
        events = std::move(*listening);
        connected_.store(true);
        return {};
    }

    result<std::unique_ptr<client>>
    make_client(std::chrono::milliseconds timeout) const
    {
        client_options options;
        options.instance = options_.instance;
        options.name = options_.name;
        options.timeout = timeout;
        return client::connect(options);
    }

    /// Calls a function of the studio in the agent and waits for its answer.
    template <class T> result<T> ask(line& on, const char* method) const
    {
        return ask_with<T>(on, method, {}, {});
    }

    template <class T, class... Arguments>
        requires(sizeof...(Arguments) > 0)
    result<T> ask(line& on, const char* method,
                  const Arguments&... arguments) const
    {
        codec::writer out;
        codec::json::array items;
        (items.push_back(out(arguments)), ...);
        if (out.failed)
            return out.failed;
        return ask_with<T>(on, method, items, std::move(out.data));
    }

    template <class T>
    result<T> ask_with(line& on, const char* method,
                       const codec::json::array& items, byte_buffer data) const
    {
        call_request asked;
        asked.method = method;
        asked.arguments = codec::json::serialize(items);
        asked.data = std::move(data);

        const std::unique_lock lock(on.mutex);
        auto answer = on.connection->call_studio(std::move(asked));
        if (!answer)
        {
            if (answer.error() == protocol_errc::connection_closed ||
                answer.error() == errc::timeout)
                connected_.store(false);
            return answer.error();
        }
        if constexpr (std::is_void_v<T>)
        {
            return {};
        }
        else
        {
            const auto parsed = codec::parse(answer->value);
            codec::reader in(answer->data);
            T value{};
            if (!parsed || !in(*parsed, value) || !in.finished())
                return in.failed
                           ? in.failed
                           : make_error_code(protocol_errc::malformed_message);
            return value;
        }
    }

    /// The event thread: gives each event to every sink, and looks after the
    /// agent where that is asked for, until the access goes.
    void follow() noexcept
    {
        try
        {
            while (!stopping_.load())
            {
                listen();
                connected_.store(false);
                if (stopping_.load())
                    return;
                if (options_.on_lost)
                    options_.on_lost();
                if (!options_.start_agent || !connect_again())
                    return;
                if (options_.on_back)
                    options_.on_back();
            }
        }
        catch (...)
        {
            // Out of memory: no more events, which the window shows as an
            // agent that has gone.
            connected_.store(false);
        }
    }

    /// Until the access goes or the agent does.
    void listen()
    {
        // A call that waited too long gave the agent up as well.
        while (!stopping_.load() && connected_.load())
        {
            auto batch = events_->next_events(event_wait);
            if (batch)
            {
                for (event_record& record : batch->events)
                    give(to_event(std::move(record)));
                continue;
            }
            if (batch.error() != errc::timeout)
                return;
        }
    }

    /// False when the access goes first.
    bool connect_again()
    {
        auto next_start = clock::now();
        while (!stopping_.load())
        {
            const error_code failed = connect(events_);
            if (!failed)
                return true;
            start_when_due(failed, next_start);
            std::this_thread::sleep_for(connect_pause);
        }
        return false;
    }

    void give(const endpoint_event& event)
    {
        std::vector<std::shared_ptr<event_sink>> sinks;
        {
            const std::lock_guard lock(sinks_mutex_);
            sinks.reserve(sinks_.size());
            for (const auto& [id, sink] : sinks_)
                sinks.push_back(sink);
        }
        // Without the lock: a sink may unsubscribe.
        for (const auto& sink : sinks)
            (*sink)(event);
    }

    const remote_studio_options options_;
    mutable std::atomic<bool> connected_{false};
    std::atomic<bool> stopping_{false};
    mutable line quick_;
    mutable line slow_;
    /// Used by the event thread alone, once it runs.
    std::unique_ptr<client> events_;
    std::mutex sinks_mutex_;
    std::unordered_map<subscriber_id, std::shared_ptr<event_sink>> sinks_;
    subscriber_id next_sink_ = 1;
    std::thread event_thread_;
};

} // namespace

result<std::unique_ptr<studio_access>>
connect_studio(const remote_studio_options& options)
{
    auto made = std::make_unique<remote_access>(options);
    if (const error_code failed = made->open())
        return failed;
    return std::unique_ptr<studio_access>(std::move(made));
}

} // namespace vss::agent
