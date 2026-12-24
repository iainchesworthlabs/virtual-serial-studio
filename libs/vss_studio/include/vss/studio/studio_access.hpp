//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_STUDIO_STUDIO_ACCESS_HPP
#define VSS_STUDIO_STUDIO_ACCESS_HPP

#include <vss/config/document.hpp>
#include <vss/core/endpoint.hpp>
#include <vss/core/error.hpp>
#include <vss/core/event.hpp>
#include <vss/core/link.hpp>
#include <vss/core/serial_settings.hpp>
#include <vss/core/traffic_log.hpp>
#include <vss/core/types.hpp>
#include <vss/ports/peer_open.hpp>
#include <vss/ports/vcom_driver.hpp>
#include <vss/ports/virtual_port.hpp>
#include <vss/studio/benchmark.hpp>
#include <vss/studio/studio.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vss
{

/// One port and everything a window shows about it, read at one moment.
struct port_status
{
    endpoint_info info;
    /// Whether a program has the port open, where the platform can tell.
    peer_open_state peer = peer_open_state::unknown;
    /// The name of a port of the Studio driver, such as `COM17`.
    std::optional<std::string> driver_name;
    /// Empty for a port that cannot be stopped.
    std::optional<bool> stopped;
    bool paused = false;
    /// For a port made from a network address, and for a real device, which
    /// `retrying` says the studio waits for.
    std::optional<studio::connection_status> connection;
    /// The settings the user gave the port, which may be newer than the ones
    /// in `info`.
    std::optional<serial_settings> settings;
};

/// Every port and link.
struct studio_status
{
    std::vector<port_status> ports;
    std::vector<link_info> links;
};

/// What a window does with a studio, whichever process the studio is in.
///
/// It deals in ids, values and copies only, and never gives a live object.
/// `make_local_access` calls a studio of this process and
/// `vss::agent::connect_studio` one in the user's agent (docs/agent.md).
///
/// Every function may be called from any thread.  Those marked "slow" can
/// take seconds, because a port, a device or a connection opens or closes, and
/// a window does not call them on its own thread.
class studio_access
{
public:
    virtual ~studio_access();
    studio_access(const studio_access&) = delete;
    studio_access& operator=(const studio_access&) = delete;

    /// The studio when it is in this process, for the parts that need one: the
    /// plugin host and the debug server.  Null when it is not.
    virtual studio* local() noexcept { return nullptr; }

    // -- what there is -------------------------------------------------------

    /// The engine runs and can be reached.
    virtual bool running() const = 0;
    virtual result<studio_status> status() const = 0;
    /// The newest `limit` chunks, oldest first.
    virtual result<std::vector<traffic_record>>
    traffic(std::size_t limit) const = 0;
    virtual std::vector<endpoint_id> lost_ports() const = 0;
    virtual bool fixture_echo(endpoint_id id) const = 0;
    /// The script of a port as JSON text, or empty for none.
    virtual byte_buffer port_script(endpoint_id id) const = 0;
    virtual std::optional<port_script_counts>
    port_script_stats(endpoint_id id) const = 0;
    /// The bytes that were given to a port and are not written yet.
    virtual std::uint64_t queued_bytes(endpoint_id id) const = 0;
    virtual std::optional<driver_peer_info>
    driver_holder(endpoint_id id) const = 0;

    /// Starts to give every engine event to `sink`, on a thread of the studio
    /// or of the connection.  The rule of `hub::subscribe` holds: a sink may
    /// still run once after `unsubscribe` returns.
    virtual subscriber_id subscribe(event_sink sink) = 0;
    virtual void unsubscribe(subscriber_id id) = 0;

    // -- ports ---------------------------------------------------------------

    /// Slow.
    virtual result<endpoint_id> create_virtual_port(const std::string& name,
                                                    virtual_port_kind kind,
                                                    bool capture,
                                                    unsigned com_number) = 0;
    virtual result<endpoint_id>
    create_mock_port(const std::string& name, const serial_settings& settings,
                     const std::string& target) = 0;
    /// Slow.
    virtual result<endpoint_id> attach_serial(const std::string& name,
                                              const std::string& uri,
                                              const serial_settings& settings,
                                              bool capture) = 0;
    virtual result<endpoint_id>
    attach_waiting(const std::string& name, const std::string& uri,
                   const serial_settings& settings) = 0;
    /// Slow.
    virtual result<studio::network_attachment>
    attach_network(endpoint_id existing, const std::string& name,
                   const std::string& uri, bool keep_trying) = 0;
    virtual result<void> remove_port(endpoint_id id) = 0;
    virtual result<void> rename_port(endpoint_id id,
                                     const std::string& name) = 0;
    /// Slow.
    virtual result<std::string> set_com_number(endpoint_id id,
                                               unsigned com_number) = 0;
    /// Slow.
    virtual result<void> reconfigure_port(endpoint_id id,
                                          const serial_settings& settings) = 0;
    /// Slow.
    virtual result<void> set_address(endpoint_id id, const std::string& uri,
                                     bool keep_trying) = 0;
    virtual result<void> check_listen_free(const std::string& uri,
                                           endpoint_id ignore,
                                           bool probe) const = 0;
    virtual result<void> start_port(endpoint_id id) = 0;
    virtual result<void> stop_port(endpoint_id id) = 0;
    virtual result<void> pause_port(endpoint_id id) = 0;
    virtual result<void> resume_port(endpoint_id id) = 0;
    virtual result<std::uint32_t> revoke_port(endpoint_id id) = 0;
    /// Slow.  Makes the ports whose device went away again, and gives how many
    /// it made, or the first error.
    virtual result<std::size_t> recreate_lost_ports() = 0;

    // -- links ---------------------------------------------------------------

    virtual result<link_id> connect(endpoint_id first, endpoint_id second,
                                    const link_options& options) = 0;
    virtual result<link_id> split(endpoint_id source,
                                  const std::vector<endpoint_id>& targets,
                                  const link_options& options) = 0;
    virtual result<link_id> join(const std::vector<endpoint_id>& sources,
                                 endpoint_id target,
                                 const link_options& options) = 0;
    virtual result<link_id> redirect(endpoint_id from, endpoint_id to,
                                     const link_options& options) = 0;
    virtual result<link_id> monitor(endpoint_id from, endpoint_id to) = 0;
    virtual result<link_id> bus(const std::vector<endpoint_id>& members,
                                const link_options& options) = 0;
    virtual result<void> disconnect(link_id id) = 0;
    virtual result<void> add_target(link_id link, endpoint_id target) = 0;
    virtual result<void> remove_target(link_id link, endpoint_id target) = 0;
    virtual result<void> add_source(link_id link, endpoint_id source) = 0;
    virtual result<void> remove_source(link_id link, endpoint_id source) = 0;
    virtual result<void> add_member(link_id link, endpoint_id member) = 0;
    virtual result<void> remove_member(link_id link, endpoint_id member) = 0;
    virtual result<void> set_link_options(link_id link,
                                          const link_options& options) = 0;
    virtual result<void> set_link_wiring(link_id link,
                                         const modem_wiring& wiring) = 0;
    virtual result<void> set_owner(link_id link, endpoint_id owner) = 0;
    virtual result<void> release_owner(link_id link) = 0;

    // -- traffic and control lines -------------------------------------------

    /// Bytes for an open port.  A mock fixture is a pretend device, so there
    /// the bytes are what the device says.
    virtual result<void> send(endpoint_id id, bytes_view data) = 0;
    virtual result<void> send_break(endpoint_id id,
                                    std::chrono::microseconds length) = 0;
    virtual result<void> set_line(endpoint_id id, control_line line,
                                  bool state) = 0;
    virtual result<void> refresh_lines(endpoint_id id) = 0;
    virtual result<void> inject_fault(endpoint_id id, fault_kind fault) = 0;
    virtual result<void> set_fixture_echo(endpoint_id id, bool on) = 0;
    /// `script` is JSON text, and an empty one ends the script.
    virtual result<void> set_port_script(endpoint_id id, bytes_view script) = 0;

    /// Whether `run_benchmark` works here.
    virtual bool can_benchmark() const noexcept { return true; }
    /// Slow.
    virtual result<benchmark_result>
    run_benchmark(endpoint_id from, endpoint_id to,
                  const benchmark_options& options,
                  const benchmark_progress_handler& progress,
                  const std::atomic<bool>* cancel) = 0;

    /// Whether a serial device that is unplugged opens again when it is back.
    virtual result<void> set_device_reconnect(bool enabled) = 0;

    // -- setups --------------------------------------------------------------

    virtual result<config::document> snapshot() const = 0;
    virtual config::window_notes window_notes() const = 0;
    virtual result<void>
    set_window_notes(const config::window_notes& notes) = 0;
    /// Slow.
    virtual result<void> apply(const config::document& value,
                               bool rollback_on_error) = 0;
    /// Slow.
    virtual result<void> replace(const config::document& value) = 0;
    /// Slow.
    virtual result<studio::share_result> share_serial(const std::string& uri,
                                                      int listeners) = 0;
    /// Slow.
    virtual result<link_id> bridge(const std::string& from_uri,
                                   const std::string& to_uri,
                                   bool follow_program) = 0;

protected:
    studio_access() = default;
};

/// Access to a studio of this process, which outlives it.
std::unique_ptr<studio_access> make_local_access(studio& app);

} // namespace vss

#endif // VSS_STUDIO_STUDIO_ACCESS_HPP
