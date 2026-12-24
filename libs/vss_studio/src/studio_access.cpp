//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/studio/studio_access.hpp>

#include <unordered_map>
#include <utility>

namespace vss
{

studio_access::~studio_access() = default;

namespace
{

result<endpoint_id> id_of(const result<std::shared_ptr<endpoint>>& made)
{
    if (!made)
        return made.error();
    return (*made)->id();
}

class local_access final : public studio_access
{
public:
    explicit local_access(studio& app) : app_(app) {}

    studio* local() noexcept override { return &app_; }

    // -- what there is -------------------------------------------------------

    bool running() const override { return app_.engine().running(); }

    result<studio_status> status() const override
    {
        studio_status out;
        const auto infos = app_.endpoint_infos();
        const auto peers =
            peer_open_supported()
                ? app_.peer_states()
                : std::unordered_map<endpoint_id, peer_open_state>{};
        const auto drivers = app_.driver_ports();
        out.ports.reserve(infos.size());
        for (const endpoint_info& info : infos)
        {
            port_status port;
            port.info = info;
            if (const auto peer = peers.find(info.id); peer != peers.end())
                port.peer = peer->second;
            if (const auto driver = drivers.find(info.id);
                driver != drivers.end())
                port.driver_name = driver->second;
            port.stopped = app_.port_stopped(info.id);
            if (port.stopped)
                port.paused = app_.port_paused(info.id).value_or(false);
            const bool reaches = info.kind == endpoint_kind::physical ||
                                 info.kind == endpoint_kind::tcp ||
                                 info.kind == endpoint_kind::udp ||
                                 info.kind == endpoint_kind::rfc2217;
            if (reaches)
                port.connection = app_.connection(info.id);
            port.settings = app_.port_settings(info.id);
            out.ports.push_back(std::move(port));
        }
        out.links = app_.link_infos();
        return out;
    }

    result<std::vector<traffic_record>>
    traffic(std::size_t limit) const override
    {
        return app_.engine().traffic(limit);
    }

    std::vector<endpoint_id> lost_ports() const override
    {
        return app_.lost_ports();
    }

    bool fixture_echo(endpoint_id id) const override
    {
        return app_.fixture_echo(id);
    }

    byte_buffer port_script(endpoint_id id) const override
    {
        const std::string text = app_.port_script(id);
        const bytes_view bytes = as_bytes(text);
        return {bytes.begin(), bytes.end()};
    }

    std::optional<port_script_counts>
    port_script_stats(endpoint_id id) const override
    {
        return app_.port_script_stats(id);
    }

    std::uint64_t queued_bytes(endpoint_id id) const override
    {
        const auto endpoint = app_.engine().find_endpoint(id);
        return endpoint ? endpoint->write_queue().bytes : 0;
    }

    std::optional<driver_peer_info> driver_holder(endpoint_id id) const override
    {
        return app_.driver_holder(id);
    }

    subscriber_id subscribe(event_sink sink) override
    {
        return app_.engine().subscribe({}, std::move(sink));
    }

    void unsubscribe(subscriber_id id) override
    {
        app_.engine().unsubscribe(id);
    }

    // -- ports ---------------------------------------------------------------

    result<endpoint_id> create_virtual_port(const std::string& name,
                                            virtual_port_kind kind,
                                            bool capture,
                                            unsigned com_number) override
    {
        return id_of(app_.create_virtual_port(name, kind, options_for(capture),
                                              com_number));
    }

    result<endpoint_id> create_mock_port(const std::string& name,
                                         const serial_settings& settings,
                                         const std::string& target) override
    {
        return id_of(app_.create_mock_port(name, settings, target));
    }

    result<endpoint_id> attach_serial(const std::string& name,
                                      const std::string& uri,
                                      const serial_settings& settings,
                                      bool capture) override
    {
        return id_of(
            app_.attach_serial(name, uri, settings, options_for(capture)));
    }

    result<endpoint_id> attach_waiting(const std::string& name,
                                       const std::string& uri,
                                       const serial_settings& settings) override
    {
        return id_of(app_.attach_waiting(name, uri, settings));
    }

    result<studio::network_attachment> attach_network(endpoint_id existing,
                                                      const std::string& name,
                                                      const std::string& uri,
                                                      bool keep_trying) override
    {
        return app_.attach_network(existing, name, uri, keep_trying);
    }

    result<void> remove_port(endpoint_id id) override
    {
        return app_.remove_port(id);
    }

    result<void> rename_port(endpoint_id id, const std::string& name) override
    {
        return app_.rename_port(id, name);
    }

    result<std::string> set_com_number(endpoint_id id,
                                       unsigned com_number) override
    {
        return app_.set_com_number(id, com_number);
    }

    result<void> reconfigure_port(endpoint_id id,
                                  const serial_settings& settings) override
    {
        return app_.reconfigure_port(id, settings);
    }

    result<void> set_address(endpoint_id id, const std::string& uri,
                             bool keep_trying) override
    {
        return app_.set_address(id, uri, keep_trying);
    }

    result<void> check_listen_free(const std::string& uri, endpoint_id ignore,
                                   bool probe) const override
    {
        return app_.check_listen_free(uri, ignore, probe);
    }

    result<void> start_port(endpoint_id id) override
    {
        return app_.start_port(id);
    }

    result<void> stop_port(endpoint_id id) override
    {
        return app_.stop_port(id);
    }

    result<void> pause_port(endpoint_id id) override
    {
        return app_.pause_port(id);
    }

    result<void> resume_port(endpoint_id id) override
    {
        return app_.resume_port(id);
    }

    result<std::uint32_t> revoke_port(endpoint_id id) override
    {
        return app_.revoke_port(id);
    }

    result<std::size_t> recreate_lost_ports() override
    {
        const auto report = app_.recreate_lost_ports();
        if (!report.failed.empty())
            return report.failed.front().second;
        return report.recreated.size();
    }

    // -- links ---------------------------------------------------------------

    result<link_id> connect(endpoint_id first, endpoint_id second,
                            const link_options& options) override
    {
        return app_.engine().connect(first, second, options);
    }

    result<link_id> split(endpoint_id source,
                          const std::vector<endpoint_id>& targets,
                          const link_options& options) override
    {
        return app_.engine().split(source, targets, options);
    }

    result<link_id> join(const std::vector<endpoint_id>& sources,
                         endpoint_id target,
                         const link_options& options) override
    {
        return app_.engine().join(sources, target, options);
    }

    result<link_id> redirect(endpoint_id from, endpoint_id to,
                             const link_options& options) override
    {
        return app_.engine().redirect(from, to, options);
    }

    result<link_id> monitor(endpoint_id from, endpoint_id to) override
    {
        return app_.engine().monitor(from, to);
    }

    result<link_id> bus(const std::vector<endpoint_id>& members,
                        const link_options& options) override
    {
        return app_.engine().bus(members, options);
    }

    result<void> disconnect(link_id id) override
    {
        return app_.engine().disconnect(id);
    }

    result<void> add_target(link_id link, endpoint_id target) override
    {
        return app_.engine().add_target(link, target);
    }

    result<void> add_source(link_id link, endpoint_id source) override
    {
        return app_.engine().add_source(link, source);
    }

    result<void> add_member(link_id link, endpoint_id member) override
    {
        return app_.engine().add_member(link, member);
    }

    result<void> remove_target(link_id link, endpoint_id target) override
    {
        return app_.engine().remove_target(link, target);
    }

    result<void> remove_source(link_id link, endpoint_id source) override
    {
        return app_.engine().remove_source(link, source);
    }

    result<void> remove_member(link_id link, endpoint_id member) override
    {
        return app_.engine().remove_member(link, member);
    }

    result<void> set_link_options(link_id link,
                                  const link_options& options) override
    {
        return app_.engine().set_link_options(link, options);
    }

    result<void> set_link_wiring(link_id link,
                                 const modem_wiring& wiring) override
    {
        return app_.engine().set_link_wiring(link, wiring);
    }

    result<void> set_owner(link_id link, endpoint_id owner) override
    {
        return app_.engine().set_owner(link, owner);
    }

    result<void> release_owner(link_id link) override
    {
        return app_.engine().release_owner(link);
    }

    // -- traffic and control lines -------------------------------------------

    result<void> send(endpoint_id id, bytes_view data) override
    {
        const auto target = app_.engine().find_endpoint(id);
        if (!target)
            return make_error_code(errc::not_found);
        if (!target->is_open())
            return make_error_code(errc::not_open);
        // Writing to a mock fixture hands the bytes to the pretend device,
        // which only records them.  To send from the fixture is the device
        // speaking: the bytes arrive on it and the hub carries them along its
        // links.
        if (target->kind() == endpoint_kind::mock)
            return app_.inject_data(id, data);
        // A queue that is full is published as an error event of the port.
        target->write(data);
        return {};
    }

    result<void> send_break(endpoint_id id,
                            std::chrono::microseconds length) override
    {
        return app_.send_break(id, length);
    }

    result<void> set_line(endpoint_id id, control_line line,
                          bool state) override
    {
        const auto target = app_.engine().find_endpoint(id);
        if (!target)
            return make_error_code(errc::not_found);
        if (!target->info().supports_control_lines)
            return make_error_code(errc::unsupported);
        if (const auto failed = target->set_line(line, state))
            return failed;
        return {};
    }

    result<void> refresh_lines(endpoint_id id) override
    {
        const auto target = app_.engine().find_endpoint(id);
        if (!target)
            return make_error_code(errc::not_found);
        target->refresh_lines();
        return {};
    }

    result<void> inject_fault(endpoint_id id, fault_kind fault) override
    {
        return app_.inject_fault(id, fault);
    }

    result<void> set_fixture_echo(endpoint_id id, bool on) override
    {
        return app_.set_fixture_echo(id, on);
    }

    result<void> set_port_script(endpoint_id id, bytes_view script) override
    {
        return app_.set_port_script(id, to_string(script));
    }

    result<benchmark_result>
    run_benchmark(endpoint_id from, endpoint_id to,
                  const benchmark_options& options,
                  const benchmark_progress_handler& progress,
                  const std::atomic<bool>* cancel) override
    {
        // The endpoints are held here, so a removal cannot free them.
        const auto sender = app_.engine().find_endpoint(from);
        const auto receiver = app_.engine().find_endpoint(to);
        if (!sender || !receiver)
            return make_error_code(errc::not_found);
        return vss::run_benchmark(*sender, *receiver, options, progress,
                                  cancel);
    }

    // -- setups --------------------------------------------------------------

    result<config::document> snapshot() const override
    {
        return app_.snapshot();
    }

    result<void> set_device_reconnect(bool enabled) override
    {
        app_.set_device_reconnect(enabled);
        return {};
    }

    config::window_notes window_notes() const override
    {
        return app_.window_notes();
    }

    result<void> set_window_notes(const config::window_notes& notes) override
    {
        return app_.set_window_notes(notes);
    }

    result<void> apply(const config::document& value,
                       bool rollback_on_error) override
    {
        return app_.apply(value, rollback_on_error);
    }

    result<void> replace(const config::document& value) override
    {
        return app_.replace(value);
    }

    result<studio::share_result> share_serial(const std::string& uri,
                                              int listeners) override
    {
        return app_.share_serial(uri, listeners);
    }

    result<link_id> bridge(const std::string& from_uri,
                           const std::string& to_uri,
                           bool follow_program) override
    {
        return app_.bridge(from_uri, to_uri, follow_program);
    }

private:
    endpoint_options options_for(bool capture) const
    {
        endpoint_options options = app_.default_options();
        options.capture_traffic = capture;
        return options;
    }

    studio& app_;
};

} // namespace

std::unique_ptr<studio_access> make_local_access(studio& app)
{
    return std::make_unique<local_access>(app);
}

} // namespace vss
