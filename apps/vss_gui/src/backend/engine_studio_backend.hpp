//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_GUI_BACKEND_ENGINE_STUDIO_BACKEND_HPP
#define VSS_GUI_BACKEND_ENGINE_STUDIO_BACKEND_HPP

#include "backend/licence_store.hpp"
#include "backend/plugin_backend.hpp"
#include "backend/studio_backend.hpp"

#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QVector>
#include <QString>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

class QTimer;

namespace vss
{
class studio_access;
} // namespace vss

namespace vss::gui
{

class EventBridge;

/// The real adapter over `vss::studio`.
///
/// The studio must outlive the backend and the backend must outlive the
/// engine's event deliveries, which the application's construction order
/// already guarantees: the studio is created before the main window.
class EngineStudioBackend final : public StudioBackend
{
public:
    explicit EngineStudioBackend(vss::studio& studio,
                                 QObject* parent = nullptr);
    /// Over a studio that may be in another process.
    explicit EngineStudioBackend(std::unique_ptr<vss::studio_access> studio,
                                 QObject* parent = nullptr);
    ~EngineStudioBackend() override;

    /// The studio is in the background agent: `caps()` says so, and the agent
    /// opens an unplugged device again as a window does.
    void set_background_agent(bool on);
    /// The studio in the agent has gone, or there is one again.  Both on the
    /// GUI thread.
    void note_engine_lost();
    void note_engine_back();

    capabilities caps() const override;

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
    vss::result<void>
    set_port_settings(vss::endpoint_id id,
                      const vss::serial_settings& settings) override;
    vss::result<void> set_port_running(vss::endpoint_id id, bool run) override;
    vss::result<void> set_port_paused(vss::endpoint_id id,
                                      bool paused) override;
    vss::result<void> rename_port(vss::endpoint_id id,
                                  const QString& name) override;
    std::vector<vss::endpoint_id> lost_ports() const override;
    vss::result<std::size_t> recreate_lost_ports() override;

    std::vector<port_view> ports() const override;
    std::vector<link_view> links() const override;
    std::vector<device_view> devices() const override;
    std::optional<std::vector<unsigned>> reserved_com_numbers() const override
    {
        return vss::unavailable_com_numbers();
    }
    std::optional<std::vector<unsigned>> kept_com_numbers() const override
    {
        return vss::reserved_com_numbers();
    }
    std::optional<std::vector<vss::com_number_holder>>
    com_number_holders() const override
    {
        return vss::com_number_holders();
    }
    std::vector<traffic_view> traffic(int limit) const override;
    setup_facts facts() const override;

    /// Gives the backend its licence files. Without a store the backend is
    /// the Community edition and `caps().licences` is false. The store is
    /// read at once and again every hour, so a licence that ends while the
    /// window is open is noticed.
    void set_licence_store(std::unique_ptr<licence_store> store);
    licence_view licence() const override;
    licence_import_result import_licence(const QString& path) override;
    bool remove_licence(const QString& file_name) override;
    /// Gives the backend its plugin host. Without one `caps().plugins` is
    /// false and the Plugins page is not available.
    void set_plugin_backend(std::unique_ptr<PluginBackend> host);
    PluginBackend* plugin_backend() const override { return plugins_.get(); }
    void
    set_port_plugins(
        const QString& name,
        const std::vector<vss::config::plugin_binding>& plugins) override;
    driver_check check_driver() const override;
    std::chrono::milliseconds probe_cache_age() const override
    {
        return std::chrono::seconds(5);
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

    vss::result<void> send(vss::endpoint_id id,
                           const QByteArray& data) override;
    qint64 queued_bytes(vss::endpoint_id id) const override;
    vss::result<void> set_line(vss::endpoint_id id, vss::control_line line,
                               bool state) override;
    void refresh_lines(vss::endpoint_id id) override;

    vss::result<vss::benchmark_result>
    run_benchmark(vss::endpoint_id from, vss::endpoint_id to,
                  const vss::benchmark_options& options,
                  const vss::benchmark_progress_handler& progress,
                  const std::atomic<bool>* cancel) override;
    std::optional<line_wiring> link_wiring(vss::link_id id) const override;
    vss::result<void> set_link_wiring(vss::link_id id,
                                      const line_wiring& wiring) override;
    vss::result<void> inject_fault(vss::endpoint_id id,
                                   vss::fault_kind fault) override;
    vss::result<void> send_break(vss::endpoint_id id, int length_us) override;
    vss::result<void> set_echo(vss::endpoint_id id, bool on) override;
    bool echo(vss::endpoint_id id) const override;
    vss::result<void> set_port_script(vss::endpoint_id id,
                                      const QString& script) override;
    QString port_script(vss::endpoint_id id) const override;
    std::optional<vss::port_script_counts>
    port_script_stats(vss::endpoint_id id) const override;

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

    bool hub_running() const override;
    void refresh() override;
    void set_refresh_interval(int milliseconds) override;

private:
    /// Makes a virtual port, asking the Windows driver for a COM number that
    /// is not a legacy port (see `com_numbers.hpp`) where it has one to give.
    vss::result<vss::endpoint_id>
    create_port_with_com_number(const QString& name,
                                vss::virtual_port_kind kind, bool capture);

    void rebuild();
    /// Remembers why a network client failed, from an engine event.
    void note_failure(const gui_event& event);
    /// Adds what the user did with a network client to its history, if it has
    /// one.
    void note_user_event(vss::endpoint_id id, const QString& text);
    /// The target and state of a network client, or empty for any other port.
    /// Call it with `history_mutex_` held.
    std::optional<connection_view>
    connection_of(const port_view& port,
                  const std::optional<vss::studio::connection_status>& status);
    /// Looks at the engine soon, once for however many batches arrive until
    /// then.  The slices of a flood would otherwise each pay for a look.
    void schedule_rebuild();

    std::unique_ptr<vss::studio_access> studio_;
    std::unique_ptr<EventBridge> bridge_;
    /// Looks for a program that opened a pseudo terminal; null where the
    /// platform cannot tell.
    QTimer* peer_timer_ = nullptr;
    /// Guards the history of the network clients and `shown_look_`: a job that
    /// runs off the GUI thread looks at the engine too.  Taken before
    /// `snapshot_mutex_`, and never held while the engine is asked or a signal
    /// is sent.
    std::mutex history_mutex_;
    /// Why each network client last failed, from its error events, for a
    /// connection that the reconnector has no reason for.  Guarded by
    /// `history_mutex_`.
    QHash<vss::endpoint_id, QString> last_errors_;
    /// What Studio has seen of each network client's connections, for the
    /// time it came up, the counters at that time and how often it came up
    /// again.  Guarded by `history_mutex_`.
    struct connection_history
    {
        bool connected = false;
        bool base_pending = false;
        unsigned opens = 0;
        QDateTime since;
        vss::endpoint_stats base;
        QString error_code;
        /// The last events, oldest first, ten at most.
        QVector<connection_event> events;
        /// The state the window shows, and since when, so a state is held
        /// for a moment.
        std::optional<connect_phase> shown;
        std::chrono::steady_clock::time_point shown_at;
        bool retry_active = false;
        unsigned retry_attempts = 0;
        QDateTime next_try_at;
    };
    /// Guarded by `history_mutex_`.
    bool hold_refresh_pending_ = false;
    /// Call it with `history_mutex_` held.
    void note_connection_event(vss::endpoint_id id, const QString& text);
    QHash<vss::endpoint_id, connection_history> histories_;
    std::unique_ptr<licence_store> licences_;
    std::unique_ptr<PluginBackend> plugins_;
    /// What a plugin provides at each port the window made by hand, by name.
    /// The studio keeps the list of a setup it applied and gives no way to
    /// name one for a port made here, so this holds those and `snapshot`
    /// writes them.  A record of a port that is gone is dropped.  GUI thread.
    mutable std::map<std::string, std::vector<vss::config::plugin_binding>>
        port_plugins_;
    QTimer* licence_timer_ = nullptr;
    bool rebuild_scheduled_ = false;
    /// When the counters were last read because of traffic.
    QElapsedTimer last_rebuild_;
    int refresh_ms_ = 250;
    bool background_agent_ = false;
    /// Between a studio that went and the window that knows of the next one:
    /// its empty lists are not what the window shows yet.  Workers read it.
    std::atomic<bool> away_{false};
    /// Guards `ports_` and `links_`: a job that runs off the GUI thread (making
    /// a port installs a device and takes seconds) rebuilds them too.
    mutable std::mutex snapshot_mutex_;
    /// COM numbers of driver ports this window removed, and when.  Windows
    /// takes about half a minute to finish removing a device and the number
    /// counts as taken until then, so a port made straight afterwards waits
    /// for it instead of taking another number.
    std::mutex removed_mutex_;
    std::map<unsigned, std::chrono::steady_clock::time_point> removed_numbers_;
    /// The last setup the studio gave, for when it is in another process and
    /// has gone: a window must not save an empty setup over it.
    mutable vss::config::document last_snapshot_;
    std::vector<port_view> ports_;
    std::vector<link_view> links_;
    /// Counts the looks at the engine, from 1, in the order they began.
    std::atomic<std::uint64_t> next_look_{0};
    /// The look that `ports_` and `links_` are from.  Guarded by
    /// `history_mutex_`.
    std::uint64_t shown_look_ = 0;
};

} // namespace vss::gui

#endif // VSS_GUI_BACKEND_ENGINE_STUDIO_BACKEND_HPP
