//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The plugin backend of the real program: a thin adapter between the Plugins
// page and `vss::plugin::host::plugin_service`. The service finds, judges,
// starts and stops plugins on an `io_context` of its own, one thread; its slow
// reading of folders and this adapter's file work run on a pool of one
// thread; neither is the GUI thread. A change in the service is posted to the
// GUI thread as one coalesced signal, and the page reads an immutable
// snapshot. Every request returns at once.
//

#pragma once

#include "backend/licence_view.hpp"
#include "backend/plugin_backend.hpp"
#include "backend/service_mapping.hpp"

#include <vss/core/bytes.hpp>
#include <vss/core/hub.hpp>
#include <vss/license/license.hpp>
#include <vss/plugin/discover.hpp>
#include <vss/plugin/host/adapter_point.hpp>
#include <vss/plugin/host/bundle_point.hpp>
#include <vss/plugin/host/capture_point.hpp>
#include <vss/plugin/host/control_point.hpp>
#include <vss/plugin/host/decode_store.hpp>
#include <vss/plugin/host/decoder_point.hpp>
#include <vss/plugin/host/device_point.hpp>
#include <vss/plugin/host/engine_point.hpp>
#include <vss/plugin/host/fixture_point.hpp>
#include <vss/plugin/host/generator_point.hpp>
#include <vss/plugin/host/licence_point.hpp>
#include <vss/plugin/host/panel_point.hpp>
#include <vss/plugin/host/remote_point.hpp>
#include <vss/plugin/host/secret_point.hpp>
#include <vss/plugin/host/service.hpp>
#include <vss/plugin/host/trigger_log.hpp>
#include <vss/plugin/install.hpp>
#include <vss/ports/serial_enumeration.hpp>

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/thread_pool.hpp>

#include <atomic>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <vector>

namespace vss
{
class studio;
}

namespace vss::gui
{

struct service_plugin_options
{
    /// The plugin folders, widest scope first.
    std::vector<vss::plugin::plugin_root> roots;
    /// The folder of Studio's programs, for the kind of install.
    std::filesystem::path program_directory;
    /// The administrator's policy file. Empty: there is none.
    std::filesystem::path policy_file;
    /// The user's decisions and approved keys.
    std::filesystem::path trust_file;
    /// Where plugins keep their data: `<root>/<plugin id>/data`.
    std::filesystem::path data_root;
    /// The user's own plugin folder, where "Add a plugin" copies to. Empty:
    /// the user has none.
    std::filesystem::path user_root;
    QString user_folder_text;
    QString machine_folder_text;
    std::string studio_version;
    /// Seeds the waits between starts of a plugin that keeps failing.
    std::uint64_t seed = 0;
    /// Studio's hub, for the plugins that record. Null: no plugin can record.
    /// It must outlive the backend.
    vss::hub* hub = nullptr;
    /// Studio, for the engine operations a plugin may ask for (faults, lines,
    /// writes, rule sets, slots). Null: a plugin is told this build cannot do
    /// them. It must outlive the backend.
    vss::studio* studio = nullptr;
    /// The serial devices of this computer, for the plugins that use one by
    /// themselves. Unset: the system is asked. A test sets it.
    std::function<std::vector<vss::serial_device_info>()> serial_devices;
    /// Where the instances the user asked of each plugin are kept, so that
    /// they come back at the next start. Empty: they are not kept.
    std::filesystem::path instances_file;
    /// The folders the licence files are in, so that the file Studio uses
    /// can be handed to a plugin that checks the licence itself.
    std::filesystem::path licence_user_directory;
    std::filesystem::path licence_machine_directory;
    /// Changes what the plugins are judged against, before any plugin is
    /// checked: the service's own `change_context_for_tests`, applied also
    /// where the Plugins page reads the context. Only the UI test program
    /// sets it, to name a test key list as the official one. A program that
    /// ships leaves it unset; setting it there would let it decide what
    /// counts as official.
    std::function<void(vss::plugin::inspect_context&)>
        change_context_for_tests;
};

/// The licence file Studio is using, by name and folder.
struct licence_file_ref
{
    std::string file_name;
    bool machine_wide = false;
};

/// The places a plugin may record, by the name it uses for them: a port by
/// its name, a link by the names of its ends. Immutable once published.
using plugin_place_table =
    std::map<std::string, vss::plugin::host::capture_place, std::less<>>;

/// The ports a plugin may write to, by the name it uses for them. Immutable
/// once published.
using plugin_endpoint_table =
    std::map<std::string, std::shared_ptr<vss::endpoint>, std::less<>>;

/// The bundle handler of each running plugin; defined with the backend.
struct plugin_bundle_points;

/// The licence file in use in what the backend knows of the licence, or
/// nothing for the Community edition.
std::optional<licence_file_ref> licence_file_in_use(const licence_view& view);

/// The folders and files of this computer, for the program.
service_plugin_options default_service_plugin_options();

class ServicePluginBackend final : public PluginBackend
{
    Q_OBJECT

public:
    explicit ServicePluginBackend(service_plugin_options options,
                                  QObject* parent = nullptr);
    ~ServicePluginBackend() override;

    plugin_snapshot_ptr snapshot() const override;

    /// The licence in use. Call it again when the licence changes: the
    /// plugins are judged again.
    /// `file` is the file in use, or nothing for the Community edition.
    /// When the licence is a different one, the official plugins that run
    /// are started again, so that they ask for the new file.
    void set_licence(const vss::license::status& status,
                     const std::optional<licence_file_ref>& file = {});

    /// Stops every plugin, each asked first, waits for them to have gone for
    /// at most seven seconds (the service ends what is left after five), and
    /// stops the threads. Call it when the window is gone and the program is
    /// about to end; it is called again, harmlessly, by the destructor.
    void shut_down();

    void decide(const plugin_decision_request& request) override;
    void set_enabled(const QString& plugin_id, const QString& hash,
                     bool on) override;
    quint64 read_key_file(const QString& path) override;
    void approve_key(const QString& path, const QString& fingerprint) override;
    void remove_key(const QString& key_id) override;
    void set_no_isolation(const QString& plugin_id, const QString& hash,
                          bool on) override;
    void start_again(const QString& plugin_id) override;
    void rescan() override;
    quint64 inspect_plugin(const QString& folder) override;
    void add_plugin(const QString& folder, bool replace) override;
    void remove_plugin(const QString& plugin_id, const QString& hash,
                       bool delete_saved_data) override;
    void add_instance(const QString& plugin_id, const QString& point_id,
                      const QMap<QString, QString>& values) override;
    QStringList place_names() const override;
    plugin_found_ptr found(const QString& plugin_id,
                           quint64 instance) const override;
    plugin_frames frames_after(const QString& plugin_id, quint64 instance,
                               quint64 after) const override;
    void remove_instance(const QString& plugin_id, quint64 number) override;
    void port_deleted(const QString& name, vss::endpoint_id id) override;
    void setup_closed() override;
    void places_came_back(const QStringList& names) override;
    void hold_deleted_ports(bool hold) override;
    void forget_old_places(const QStringList& there) override;
    void drop_instance(const QString& plugin_id, const QString& type_id,
                       const QString& place) override;
    void open_panel(const QString& plugin_id, const QString& panel_id) override;
    void close_panel(const QString& plugin_id,
                     const QString& panel_id) override;
    void panel_event(const QString& plugin_id, const QString& panel_id,
                     plugin_panel_event_kind kind, const QString& id,
                     const QJsonValue& value, const QString& row) override;
    void answer_secret(quint64 id, bool seen) override;
    void answer_control(quint64 id, bool allowed) override;
    bool remote_supported() const override { return true; }
    bool remote_ready() const override;
    /// This build takes the messages of a fixture for a plugin: it makes one
    /// at the port the instance's settings name, tells the plugin what
    /// arrives there, and does what the plugin answers (the capability
    /// `fixture`).  True once the constructor has found that this program can
    /// do every one of those.
    bool fixture_supported() const override { return fixture_offered_; }
    quint64 remote_call(const QString& call, const QByteArray& args,
                        const QByteArray& data, int timeout_ms) override;
    quint64
    prepare_bundle_section(const plugin_bundle_request& request) override;
    void cancel_bundle_section(quint64 request) override;

    /// Publishes the places a plugin may record. Call it from the GUI thread
    /// whenever the ports or links change; the service reads the table it
    /// last got, never a GUI object. A decoder or a tool that was on for a port
    /// or a link that has a new name since the last table goes on under that
    /// name.
    void set_places(std::shared_ptr<const plugin_place_table> places);
    /// Publishes the ports a plugin may write to, the same way.
    void set_writable_ports(std::shared_ptr<const plugin_endpoint_table> ports);

private:
    /// A folder to be added for the user, in place of the user's copy of the
    /// same plugin when `how` is not `none`.
    struct pending_add
    {
        std::string id;
        QString name;
        QString folder;
        plugin_replacement how = plugin_replacement::none;
        /// The copy being replaced was running, so its files may stay in use
        /// for a moment after it has stopped.
        bool was_running = false;
        int attempts = 0;
    };

    void after_change();
    void refresh_extras();
    void delete_data_of_gone_plugins();
    void process_removals();
    void process_replacements();
    /// Looks at the pending removals and replacements again shortly.
    void process_later();
    /// Copies the folder into the user's plugin folder and tells the page how
    /// it went. Slow thread. Returns true when the user's copy is still in use
    /// and the copy is to be tried again shortly.
    bool finish_add(const pending_add& what);
    std::vector<std::unique_ptr<vss::plugin::host::extension_handler>>
    make_handlers(const vss::plugin::host::extension_context& context);
    void ask_secret(const vss::plugin::host::secret_to_show& secret,
                    std::function<void(bool)> done);
    void ask_control(const vss::plugin::host::control_approval_request& request,
                     std::function<void(bool)> done);
    void answer_all_prompts_no();
    /// A request for a section ended on the service's strand: the files, when
    /// there are any, are read and checked on the slow thread, and the page
    /// is told.
    void finish_bundle(quint64 request, vss::plugin::host::bundle_outcome done);
    void load_instances();
    /// Gives the decoders of the ports and links in `renamed` (old name, new
    /// name) their new names. On `slow_`.
    void
    follow_renamed_places(const std::map<std::string, std::string>& renamed);
    /// The settings of a plugin's extension point as its manifest declares
    /// them, or nothing while the plugin is not known. On `slow_`.
    std::vector<vss::plugin::parameter>
    declared_settings(const std::string& plugin_id,
                      const vss::plugin::host::instance_spec& spec) const;
    /// Takes away every instance whose settings name a place for which `goes`
    /// says so, and keeps it in `dropped_` when `keep`. On `slow_`.
    void drop_instances_at(const std::function<bool(const std::string&)>& goes,
                           bool keep);
    /// Writes the list of a setting that names several places where an older
    /// Studio kept one text. Runs on the slow thread.
    void upgrade_saved_instances();
    std::optional<vss::plugin::host::capture_place>
    find_place(std::string_view name) const;
    /// What this program can do for a plugin that decided something (a
    /// fault, a line, a write, a rule set, a slot). Without a studio it has
    /// no function set.
    vss::plugin::host::engine_owner make_engine_owner(
        const std::shared_ptr<const vss::plugin::host::plugin_instances>&
            instances) const;
    /// What this program can do for a plugin that stands in for a device at
    /// one of its ports.  Without a studio, or without the hub the ports
    /// belong to, it has no function set and no fixture is offered.
    vss::plugin::host::fixture_owner make_fixture_owner(
        const std::shared_ptr<const vss::plugin::host::plugin_instances>&
            instances) const;
    /// The port a plugin names, as the hub names it, or nothing when this
    /// setup has no such port.
    std::shared_ptr<vss::endpoint> find_endpoint(std::string_view name) const;
    /// The ports on the far side of the links of the port `name`, which is
    /// what a fixture standing there hears.  Empty for a port with no links.
    std::vector<vss::endpoint_id> find_peers(std::string_view name) const;
    /// Whether the instance may act on the port `place`, from what the user
    /// set up for it and never from what the plugin says.  Both the engine
    /// operations and a fixture ask this.
    bool
    may_act_on(const std::shared_ptr<const vss::plugin::host::plugin_instances>&
                   instances,
               std::uint64_t instance, std::string_view place) const;
    std::shared_ptr<vss::plugin::host::decode_store>
    store_for(const std::string& plugin_id, std::uint64_t instance, bool make);
    void forget_stores(const std::string& plugin_id,
                       std::optional<std::uint64_t> instance);
    void restart_waiting_plugins();
    void save_instances() const;
    vss::plugin::inspect_context context_now() const;

    service_plugin_options options_;
    /// What the service offers a plugin, so that a folder is checked against
    /// the same list before it is added. Set once, by the constructor.
    std::vector<std::string> capabilities_;
    boost::asio::io_context io_;
    boost::asio::executor_work_guard<boost::asio::io_context::executor_type>
        guard_;
    std::thread io_thread_;
    boost::asio::thread_pool slow_{1};
    std::shared_ptr<vss::plugin::host::plugin_service> service_;
    std::atomic<bool> down_{false};
    std::atomic<bool> rescan_asked_{false};
    std::atomic<quint64> next_request_{1};

    mutable std::mutex mutex_;
    vss::license::status licence_ = vss::license::no_licence();
    std::shared_ptr<const service_mapping_inputs> extras_;
    quint64 extras_version_ = 0;
    struct pending_removal
    {
        std::string id;
        bool delete_data = false;
        int attempts = 0;
        /// This copy was the one that ran; false when another copy ran
        /// instead.
        bool was_used = true;
    };
    /// Plugins switched off to be removed once they have stopped.
    std::vector<pending_removal> removals_;
    /// Plugins switched off to be replaced once they have stopped.
    std::vector<pending_add> replacements_;
    /// Every trigger of every decoder of this run, for `triggers.query`.
    std::shared_ptr<vss::plugin::host::trigger_log> triggers_ =
        std::make_shared<vss::plugin::host::trigger_log>();
    std::shared_ptr<const plugin_place_table> places_;
    std::shared_ptr<const plugin_endpoint_table> writable_;
    /// The ports deleted since the last table of places, and how many changes
    /// hold them back.
    std::map<vss::endpoint_id, std::string> deleted_ports_;
    int deletions_held_ = 0;
    /// The answers owed for the dialogs asked for and not yet answered.
    std::map<quint64, std::function<void(bool)>> secret_done_;
    std::map<quint64, std::function<void(bool)>> control_done_;
    std::atomic<quint64> next_prompt_{1};
    std::atomic<quint64> next_remote_call_{1};
    /// The way to the Remote plugin, while one that may have it runs. Null
    /// otherwise. Set and read under `mutex_`.
    std::shared_ptr<vss::plugin::host::remote_relay> remote_relay_;
    /// The bundle handler of each running plugin, by plugin id. Read and
    /// written on the service's strand only; the handlers take themselves out
    /// when they go.
    std::shared_ptr<plugin_bundle_points> bundle_points_;
    /// Set once by the constructor: this program serves the messages of a
    /// fixture, so the service was told the capability `fixture` and every
    /// plugin that starts is given the handler.
    bool fixture_offered_ = false;
    std::atomic<quint64> next_bundle_{1};
    /// The requests for a section that wait for the plugin, on the service's
    /// strand only: the plugin and the section of each.
    std::map<quint64, std::pair<std::string, std::string>> bundle_waiting_;
    /// What the user asked of each plugin, by plugin id. Read and changed on
    /// the slow thread only, after the constructor.
    struct kept_instances
    {
        std::uint64_t next = 1;
        std::vector<vss::plugin::host::instance_spec> list;
    };
    std::map<std::string, kept_instances> instances_;
    /// What was taken away with a port that was deleted, for Undo.
    struct dropped_instance
    {
        std::string plugin_id;
        vss::plugin::host::instance_spec spec;
        std::vector<std::string> places;
    };
    std::vector<dropped_instance> dropped_;
    /// The file has nothing left that an older Studio kept for a deleted port.
    bool old_places_gone_ = true;
    /// What each decoder instance found, kept while the plugin is installed.
    std::map<std::pair<std::string, std::uint64_t>,
             std::shared_ptr<vss::plugin::host::decode_store>>
        stores_;
    /// The bytes of the licence file in use, read on the slow thread; empty
    /// for none. Swapped whole, so the service's strand copies a snapshot.
    std::shared_ptr<const vss::byte_buffer> licence_bytes_;
    /// Which licence the plugins were last told of, to start them again once
    /// for each change.
    std::string licence_key_;
    bool licence_key_known_ = false;
    /// Official plugins stopped for a licence change and not yet started.
    std::set<std::string> restart_;
    /// Plugins taken away whose saved data is to go once they have stopped.
    std::vector<std::string> data_to_delete_;
    mutable plugin_snapshot_ptr cached_;
    mutable std::uint64_t cached_revision_ = 0;
    mutable quint64 cached_extras_ = ~quint64{0};
    /// The panels' hub: the host's half of `panel.*`. Any thread may call it.
    std::shared_ptr<vss::plugin::host::panel_hub> panels_;
    /// The devices that plugins have open. Null without a studio. `shut_down`
    /// destroys it while the studio and the service's thread are there.
    std::shared_ptr<vss::plugin::host::device_hub> devices_;
    /// The latest view of each panel, as the page draws it, by plugin id and
    /// panel id. Guarded by `mutex_`. A change of it is `panel_version_`.
    std::map<std::string, std::map<std::string, plugin_panel_view>>
        panel_views_;
    /// What was wrong with the last view of a panel, when it was refused, by
    /// plugin id and panel id. Guarded and counted as `panel_views_`.
    std::map<std::string, std::map<std::string, QString>> panel_refused_;
    quint64 panel_version_ = 0;
    mutable quint64 cached_panels_ = ~quint64{0};
};

} // namespace vss::gui
