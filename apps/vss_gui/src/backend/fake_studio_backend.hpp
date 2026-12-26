//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_GUI_BACKEND_FAKE_STUDIO_BACKEND_HPP
#define VSS_GUI_BACKEND_FAKE_STUDIO_BACKEND_HPP

#include "backend/fake_plugin_backend.hpp"
#include "backend/studio_backend.hpp"

#include <QByteArray>
#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>

#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace vss::gui
{

/// In-memory `StudioBackend` for dialog and model tests.
///
/// It mirrors the real backend's contract, including unique port names,
/// owner validation, event signals and the tri-state peer value.  Failures
/// can be injected per call with `fail_next`, so error paths are testable
/// without touching the engine.
class FakeStudioBackend final : public StudioBackend
{
public:
    explicit FakeStudioBackend(QObject* parent = nullptr);
    ~FakeStudioBackend() override;

    void set_capabilities(const capabilities& value) { caps_ = value; }

    /// The plugin host of the fake: any plugin state, and a record of every
    /// request. Present only while `capabilities::plugins` is on.
    PluginBackend* plugin_backend() const override;
    FakePluginBackend& fake_plugins();
    /// As the engine does for a setup it applied: the fake keeps what a
    /// plugin provides at each port, and `snapshot` writes it back.
    void
    set_port_plugins(
        const QString& name,
        const std::vector<vss::config::plugin_binding>& plugins) override;
    void set_peer_state(vss::endpoint_id id, peer_state state);
    /// Unplugs the device of a serial port, or plugs it in again.
    void set_waiting_for_device(vss::endpoint_id id, bool waiting);
    /// Lets a port be stopped and started, as a port made from an address
    /// can be.
    void set_stoppable(vss::endpoint_id id, bool stoppable);
    vss::result<void> set_port_running(vss::endpoint_id id, bool run) override;
    vss::result<void> set_port_paused(vss::endpoint_id id,
                                      bool paused) override;
    /// Makes a port a network client in this state.
    void set_connection(vss::endpoint_id id, const connection_view& connection);
    /// COM numbers that another device has, so a driver port cannot take them.
    void set_taken_com_numbers(QSet<unsigned> numbers)
    {
        taken_com_numbers_ = std::move(numbers);
    }
    /// COM numbers that another device has but that `reserved_com_numbers`
    /// does not report (the database could not be read in full): a driver port
    /// still cannot take them.
    void set_hidden_com_numbers(QSet<unsigned> numbers)
    {
        hidden_com_numbers_ = std::move(numbers);
    }
    /// The backend cannot say which COM numbers Windows keeps (the window
    /// then does not offer numbers).
    void set_reservations_unknown(bool unknown)
    {
        reservations_unknown_ = unknown;
    }
    /// What holds each COM number, as `vss::com_number_holders` would say.
    /// Without it the backend cannot say, and `reserved_com_numbers` is used.
    void set_com_number_holders(std::vector<vss::com_number_holder> holders)
    {
        com_number_holders_ = std::move(holders);
    }
    /// The program that has a driver port open, as the driver would name it.
    void set_holder(vss::endpoint_id id, std::optional<holder_view> holder);
    /// The releases asked for so far, in order.
    const std::vector<std::pair<vss::endpoint_id, release_method>>&
    releases() const noexcept
    {
        return releases_;
    }
    /// Marks ports as lost, as a restart of the Windows driver would.
    void set_lost_ports(std::vector<vss::endpoint_id> ids);
    std::vector<vss::endpoint_id> lost_ports() const override;
    vss::result<std::size_t> recreate_lost_ports() override;
    void set_devices(std::vector<device_view> devices);
    void set_facts(const setup_facts& facts) { facts_ = facts; }
    /// How long the setup report may be reused (see
    /// `StudioBackend::probe_cache_age`); zero, the default, asks every time.
    void set_probe_cache_age(std::chrono::milliseconds age)
    {
        probe_cache_age_ = age;
    }
    /// Windows-style free driver pairs for `share_serial`; -1 keeps the
    /// pseudo-terminal behaviour.  Matches the share plan's free-pair count
    /// in tests that exercise the read-only warning and studio-only rows.
    void set_free_pairs(int count) { free_pairs_ = count; }
    /// Makes `share_serial` fail while creating this listener, after the
    /// source and earlier listeners exist, so the rollback path is exercised.
    void fail_share_listener(int index, vss::error_code error)
    {
        share_failure_ = {index, error};
    }
    /// Counts `bytes` as dropped by the port itself (a write it refused or
    /// discarded), as the engine's endpoint does, and tells the views.
    void add_port_dropped(vss::endpoint_id id, std::uint64_t bytes);
    /// Sets the longest delay of a port's data, and tells the views.
    void set_port_delay(vss::endpoint_id id,
                        std::optional<std::chrono::microseconds> delay);
    /// Counts `bytes` as dropped by a link (not forwarded), and tells the views.
    void add_link_dropped(vss::link_id id, std::uint64_t bytes);
    /// Making a virtual port takes this long, like Windows installing a
    /// device.  Set it before the work starts: a worker thread reads it.
    void set_create_delay(std::chrono::milliseconds delay)
    {
        create_delay_ = delay;
    }
    /// The next fallible call returns this error and consumes it.
    void fail_next(vss::error_code error)
    {
        next_error_ = error;
        calls_before_error_ = 0;
    }
    /// When a `replace` fails because of `fail_next`, the port of this name
    /// is gone afterwards, as it is when the engine cannot put back a port it
    /// had to remove.
    void lose_port_on_failed_replace(const QString& name)
    {
        lose_on_failed_replace_ = name;
    }
    /// When a `replace` fails because of `fail_next`, the first link is
    /// removed and made again, as the engine's put-back does: it has a new id
    /// and comes last.  Nothing else changes.
    void remake_link_on_failed_replace(bool on = true)
    {
        remake_link_on_failed_replace_ = on;
    }
    /// The fallible call after `calls` more fallible calls returns this
    /// error and consumes it, so a test can fail the second step of an
    /// operation that makes several backend calls.
    void fail_after(int calls, vss::error_code error)
    {
        next_error_ = error;
        calls_before_error_ = calls;
    }

    /// How the next benchmark ends, for tests.  `lost` bytes never arrive and
    /// the run takes about `duration` in ten steps, so a test can cancel it.
    /// Set these before a run starts: the run reads them from a worker thread
    /// and the fake does not look at any port.
    void set_benchmark_outcome(std::uint64_t lost,
                               std::chrono::milliseconds duration)
    {
        benchmark_lost_ = lost;
        benchmark_duration_ = duration;
    }
    /// The options of the most recent benchmark, or none.
    const std::optional<vss::benchmark_options>& last_benchmark() const
    {
        return benchmark_seen_;
    }

    const std::vector<QByteArray>& sent() const noexcept { return sent_; }
    /// The port each entry of `sent()` went to, in the same order.
    const std::vector<vss::endpoint_id>& sent_to() const noexcept
    {
        return sent_to_;
    }
    /// The faults injected so far, in order.
    const std::vector<vss::fault_kind>& injected() const noexcept
    {
        return injected_;
    }
    int refresh_interval_ms() const noexcept { return refresh_interval_ms_; }

    capabilities caps() const override { return caps_; }

    vss::result<vss::endpoint_id>
    create_virtual_port(const QString& name, vss::virtual_port_kind kind,
                        bool capture) override;
    vss::result<vss::endpoint_id> create_auto_port(const QString& name,
                                                   bool capture) override;
    vss::result<vss::endpoint_id>
    create_mock_port(const QString& name, const vss::serial_settings& settings,
                     const QString& target) override;
    vss::result<vss::endpoint_id>
    attach_serial(const QString& name, const QString& uri,
                  const vss::serial_settings& settings, bool capture) override;
    vss::result<void> remove_port(vss::endpoint_id id) override;
    vss::result<vss::endpoint_id>
    create_driver_port(const QString& name, bool capture,
                       unsigned com_number) override;
    vss::result<QString> set_com_number(vss::endpoint_id id,
                                        unsigned com_number) override;
    std::optional<holder_view> port_holder(vss::endpoint_id id) const override;
    vss::result<void> release_port(vss::endpoint_id id,
                                   release_method method) override;
    vss::result<void> rename_port(vss::endpoint_id id,
                                  const QString& name) override;
    vss::result<void>
    set_port_settings(vss::endpoint_id id,
                      const vss::serial_settings& settings) override;

    std::vector<port_view> ports() const override
    {
        const std::lock_guard<std::recursive_mutex> lock(mutex_);
        return ports_;
    }
    std::vector<link_view> links() const override
    {
        const std::lock_guard<std::recursive_mutex> lock(mutex_);
        return links_;
    }
    std::vector<device_view> devices() const override { return devices_; }
    std::optional<std::vector<vss::com_number_holder>>
    com_number_holders() const override
    {
        return com_number_holders_;
    }
    std::optional<std::vector<unsigned>> reserved_com_numbers() const override
    {
        if (reservations_unknown_)
            return std::nullopt;
        std::vector<unsigned> numbers(taken_com_numbers_.begin(),
                                      taken_com_numbers_.end());
        return numbers;
    }
    std::vector<traffic_view> traffic(int limit) const override;
    setup_facts facts() const override { return facts_; }
    std::chrono::milliseconds probe_cache_age() const override
    {
        return probe_cache_age_;
    }
    std::optional<port_view> port(vss::endpoint_id id) const override;
    std::optional<link_view> link(vss::link_id id) const override;

    vss::result<vss::link_id>
    connect_ports(vss::endpoint_id first, vss::endpoint_id second,
                  const vss::link_options& options) override;
    vss::result<vss::link_id>
    split(vss::endpoint_id source, const std::vector<vss::endpoint_id>& targets,
          const vss::link_options& options) override;
    vss::result<vss::link_id> join(const std::vector<vss::endpoint_id>& sources,
                                   vss::endpoint_id target,
                                   const vss::link_options& options) override;
    vss::result<vss::link_id>
    redirect(vss::endpoint_id from, vss::endpoint_id to,
             const vss::link_options& options) override;
    vss::result<vss::link_id> monitor(vss::endpoint_id from,
                                      vss::endpoint_id to) override;
    vss::result<vss::link_id> bus(const std::vector<vss::endpoint_id>& members,
                                  const vss::link_options& options) override;
    vss::result<void> disconnect(vss::link_id id) override;
    vss::result<void> add_target(vss::link_id link,
                                 vss::endpoint_id target) override;
    vss::result<void> remove_target(vss::link_id link,
                                    vss::endpoint_id target) override;
    vss::result<void> add_source(vss::link_id link,
                                 vss::endpoint_id source) override;
    vss::result<void> remove_source(vss::link_id link,
                                    vss::endpoint_id source) override;
    vss::result<void> add_member(vss::link_id link,
                                 vss::endpoint_id member) override;
    vss::result<void> remove_member(vss::link_id link,
                                    vss::endpoint_id member) override;
    vss::result<void>
    set_link_options(vss::link_id link,
                     const vss::link_options& options) override;
    vss::result<void> set_owner(vss::link_id id,
                                vss::endpoint_id owner) override;
    vss::result<void> release_owner(vss::link_id id) override;

    std::optional<line_wiring> link_wiring(vss::link_id id) const override;
    vss::result<void> set_link_wiring(vss::link_id id,
                                      const line_wiring& wiring) override;

    vss::result<void> send(vss::endpoint_id id,
                           const QByteArray& data) override;
    qint64 queued_bytes(vss::endpoint_id /*id*/) const override
    {
        return queued_bytes_;
    }
    /// What `queued_bytes` answers: a port that is slower than what it gets.
    void set_queued_bytes(qint64 bytes) { queued_bytes_ = bytes; }
    vss::result<void> set_line(vss::endpoint_id id, vss::control_line line,
                               bool state) override;
    void refresh_lines(vss::endpoint_id id) override;

    vss::result<vss::benchmark_result>
    run_benchmark(vss::endpoint_id from, vss::endpoint_id to,
                  const vss::benchmark_options& options,
                  const vss::benchmark_progress_handler& progress,
                  const std::atomic<bool>* cancel) override;
    vss::result<void> set_echo(vss::endpoint_id id, bool on) override;
    bool echo(vss::endpoint_id id) const override;
    vss::result<void> set_port_script(vss::endpoint_id id,
                                      const QString& script) override;
    QString port_script(vss::endpoint_id id) const override;
    std::optional<vss::port_script_counts>
    port_script_stats(vss::endpoint_id id) const override;
    vss::result<void> inject_fault(vss::endpoint_id id,
                                   vss::fault_kind fault) override;
    vss::result<void> send_break(vss::endpoint_id id, int length_us) override;
    /// The breaks sent so far, in order: the port and the length.
    const std::vector<std::pair<vss::endpoint_id, int>>& breaks_sent() const
    {
        return breaks_sent_;
    }
    /// Lets a test say that a port can show a break, as a real serial port
    /// can.  A fixture and a loopback port can already.
    void set_can_send_break(vss::endpoint_id id, bool can);

    vss::config::document snapshot() const override;
    vss::config::window_notes window_notes() const override;
    vss::result<void>
    set_window_notes(const vss::config::window_notes& notes) override;
    vss::result<void> apply(const vss::config::document& document,
                            bool rollback_on_error) override;
    vss::result<void> replace(const vss::config::document& document) override;

    vss::result<share_view> share_serial(const QString& uri,
                                         int listeners) override;
    vss::result<vss::link_id> bridge(const QString& from_uri,
                                     const QString& to_uri,
                                     bool follow_program) override;
    vss::result<network_attach_view> attach_network(vss::endpoint_id existing,
                                                    const QString& name,
                                                    const QString& uri,
                                                    bool keep_trying) override;
    vss::result<network_attach_view>
    attach_network_alone(const QString& name, const QString& uri,
                         const vss::serial_settings& settings,
                         bool keep_trying) override;
    vss::result<void> set_network_address(vss::endpoint_id id,
                                          const QString& uri,
                                          bool keep_trying) override;
    vss::result<void> check_listen_free(const QString& uri,
                                        vss::endpoint_id ignore,
                                        bool probe) const override;
    vss::result<void> create_com0com_pair() override;

    // -- licence ------------------------------------------------------------

    /// What `licence()` returns next. Emits `licence_changed`.
    void set_licence(licence_view view);
    /// What `import_licence` returns next. When the outcome is `imported`
    /// and `then` is given, the licence becomes `then`.
    void set_import_result(licence_import_result result,
                           std::optional<licence_view> then = std::nullopt);
    /// The paths `import_licence` was called with, oldest first.
    const QStringList& imported_paths() const { return imported_paths_; }
    /// The file names `remove_licence` was called with, oldest first.
    const QStringList& removed_licences() const { return removed_licences_; }

    licence_view licence() const override { return licence_; }
    licence_import_result import_licence(const QString& path) override;
    bool remove_licence(const QString& file_name) override;

    bool hub_running() const override { return true; }
    void refresh() override;
    void set_refresh_interval(int milliseconds) override;

private:
    /// The work of `apply` (`additive`) and `replace`: the state is changed in
    /// one step, or not at all.
    vss::result<void> build_document(const vss::config::document& document,
                                     bool additive);
    QString unique_name(const QString& base) const;
    std::optional<vss::error_code> take_error();
    port_view* find_port(vss::endpoint_id id);
    link_view* find_link(vss::link_id id);
    vss::link_id add_link(link_shape shape, vss::link_mode mode,
                          const std::vector<vss::endpoint_id>& sources,
                          const std::vector<vss::endpoint_id>& targets,
                          const vss::link_options& options);

    capabilities caps_;
    std::unique_ptr<FakePluginBackend> plugins_;
    licence_view licence_;
    licence_import_result import_result_;
    std::optional<licence_view> licence_after_import_;
    QStringList imported_paths_;
    QStringList removed_licences_;
    std::uint64_t benchmark_lost_ = 0;
    std::chrono::milliseconds benchmark_duration_{0};
    std::optional<vss::benchmark_options> benchmark_seen_;
    std::vector<port_view> ports_;
    /// What a plugin provides at each port, by name: what a document brought
    /// and what `set_port_plugins` recorded.  `snapshot` writes it, and a
    /// record of a port that is gone is dropped, as the engine does.
    mutable std::map<std::string, std::vector<vss::config::plugin_binding>>
        port_plugins_;
    std::vector<vss::endpoint_id> lost_;
    std::vector<link_view> links_;
    std::vector<device_view> devices_;
    std::vector<traffic_view> traffic_;
    setup_facts facts_;
    std::chrono::milliseconds probe_cache_age_{};
    std::vector<QByteArray> sent_;
    std::vector<vss::endpoint_id> sent_to_;
    qint64 queued_bytes_ = 0;
    std::vector<vss::endpoint_id> echoing_;
    std::map<vss::endpoint_id, std::string> scripts_;
    std::vector<vss::fault_kind> injected_;
    std::vector<std::pair<vss::endpoint_id, int>> breaks_sent_;
    QHash<vss::link_id, line_wiring> wiring_;
    vss::config::window_notes window_notes_;
    std::chrono::milliseconds create_delay_{0};
    QString lose_on_failed_replace_;
    bool remake_link_on_failed_replace_ = false;
    /// Guards the ports and links: a job on a worker thread changes them while
    /// the GUI thread reads them.  Recursive, as the mutators call each other.
    mutable std::recursive_mutex mutex_;
    std::optional<vss::error_code> next_error_;
    int calls_before_error_ = 0;
    vss::endpoint_id next_port_ = 1;
    vss::link_id next_link_ = 1;
    int refresh_interval_ms_ = 250;
    int free_pairs_ = -1;
    int next_com_number_ = 7;
    QSet<unsigned> taken_com_numbers_;
    QSet<unsigned> hidden_com_numbers_;
    bool reservations_unknown_ = false;
    std::optional<std::vector<vss::com_number_holder>> com_number_holders_;
    QHash<vss::endpoint_id, holder_view> holders_;
    std::vector<std::pair<vss::endpoint_id, release_method>> releases_;
    std::optional<std::pair<int, vss::error_code>> share_failure_;
};

} // namespace vss::gui

#endif // VSS_GUI_BACKEND_FAKE_STUDIO_BACKEND_HPP
