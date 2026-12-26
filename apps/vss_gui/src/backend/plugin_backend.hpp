//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The one narrow interface between the Plugins page and the plugin host
// (docs/gui-design/docs/screens/10-plugins.md). Every request returns at
// once: none of them reads a file, hashes, verifies or waits on the GUI
// thread. The answer arrives as a changed snapshot or as `request_finished`,
// both on the GUI thread through queued connections, and a burst of changes
// is coalesced into one signal.
//

#pragma once

#include "backend/plugin_view.hpp"

#include <vss/core/types.hpp>

#include <QJsonValue>
#include <QList>
#include <QMap>
#include <QObject>
#include <QStringList>

#include <atomic>
#include <map>
#include <mutex>
#include <utility>

namespace vss::gui
{

class PluginBackend : public QObject
{
    Q_OBJECT

public:
    explicit PluginBackend(QObject* parent = nullptr);
    ~PluginBackend() override;

    /// The plugins as they are now. Immutable: a screen keeps the pointer for
    /// as long as it likes. Safe to call from the GUI thread at any time.
    virtual plugin_snapshot_ptr snapshot() const = 0;

    /// Stores the user's decision for the plugin version with `hash` only.
    virtual void decide(const plugin_decision_request& request) = 0;
    /// Switches a plugin on or off. In a build that cannot run plugins this
    /// records the wish and the plugin stays Off.
    virtual void set_enabled(const QString& plugin_id, const QString& hash,
                             bool on) = 0;
    /// Reads a key file the user chose. The answer is `key_file_read` with
    /// the number this returns.
    virtual quint64 read_key_file(const QString& path) = 0;
    /// Approves the key in the file at `path`, when its fingerprint is still
    /// `fingerprint` (the one the user compared). Never switches a plugin on.
    virtual void approve_key(const QString& path,
                             const QString& fingerprint) = 0;
    /// Takes an approved key back; plugins signed with it ask again.
    virtual void remove_key(const QString& key_id) = 0;
    /// Stores, or removes, the choice to run this plugin version without
    /// isolation.
    virtual void set_no_isolation(const QString& plugin_id, const QString& hash,
                                  bool on) = 0;
    virtual void start_again(const QString& plugin_id) = 0;
    virtual void rescan() = 0;
    /// Looks into a plugin folder the user chose and says what it found,
    /// without copying anything. The answer is `plugin_inspected` with the
    /// number this returns.
    virtual quint64 inspect_plugin(const QString& folder) = 0;
    /// Copies a plugin's folder into the user's plugin folder, for this user
    /// only. The page asks for it after the user saw the inspection.
    ///
    /// When the user has a copy of the plugin already, the request is refused
    /// with `already_installed` unless `replace` is set. With `replace` the
    /// plugin is stopped first and the folder takes the place of the user's
    /// copy; its settings and saved data stay. The new copy is a version
    /// nobody decided about, so it does not run until the user decides.
    virtual void add_plugin(const QString& folder, bool replace) = 0;
    /// Stops a plugin and deletes its folder, and its saved data too when
    /// `delete_saved_data`.
    virtual void remove_plugin(const QString& plugin_id, const QString& hash,
                               bool delete_saved_data) = 0;

    /// Asks the plugin for one more instance of the extension point with
    /// this id, with its default settings. Kept for the next start.
    virtual void add_instance(const QString& plugin_id, const QString& point_id,
                              const QMap<QString, QString>& values) = 0;
    /// What a decoder instance has found so far, newest first, or nothing
    /// when there is no such instance. Cheap: it reads a window the store
    /// publishes, never the plugin's threads. On the GUI thread.
    virtual plugin_found_ptr found(const QString& plugin_id,
                                   quint64 instance) const
    {
        static_cast<void>(plugin_id);
        static_cast<void>(instance);
        return nullptr;
    }
    /// The frames a decoder instance found after `after` (0 for all the store
    /// holds), for the Monitor. Costs only what is new. On the GUI thread.
    virtual plugin_frames frames_after(const QString& plugin_id,
                                       quint64 instance, quint64 after) const
    {
        static_cast<void>(plugin_id);
        static_cast<void>(instance);
        return {{}, after};
    }
    /// The names of the ports and links of the setup, for a setting that
    /// names one. On the GUI thread.
    virtual QStringList place_names() const { return {}; }
    /// The names of the ports, or of the links, or of both, for a setting
    /// that may name only those. A backend that cannot tell the kinds apart
    /// gives all the names.
    virtual QStringList place_names_for(plugin_place_kind kind) const
    {
        static_cast<void>(kind);
        return place_names();
    }
    /// Takes the instance with this number away.
    virtual void remove_instance(const QString& plugin_id, quint64 number) = 0;
    /// Takes away the instance of this plugin's extension point `type_id`
    /// whose settings name `place`, when there is one.  Studio's Plugins
    /// page takes an instance back by its number; the canvas does not know
    /// the number it was given, only the port it made, so it asks by name.
    /// A backend that cannot say takes nothing away.
    virtual void drop_instance(const QString& plugin_id,
                               const QString& type_id,
                               const QString& place)
    {
        static_cast<void>(plugin_id);
        static_cast<void>(type_id);
        static_cast<void>(place);
    }

    // -- what was set up at a port that is deleted. All of these may be called
    // from any thread.

    /// The user deleted the port `name`, which had the number `id`. What the
    /// plugins do at it and at its links is taken away with it, so that a port
    /// made later under that name starts with nothing. A port that is made
    /// again under its name at once (a change of a setup does that) keeps
    /// what it had.
    virtual void port_deleted(const QString& name, vss::endpoint_id id)
    {
        static_cast<void>(name);
        static_cast<void>(id);
    }
    /// The ports deleted just now closed with a setup that is saved: what is
    /// set up at them stays, for when the setup is opened again.
    virtual void setup_closed() {}
    /// Undo or Redo made these ports and links again: what `port_deleted`
    /// took away from them is set up again, with the same settings.
    virtual void places_came_back(const QStringList& names)
    {
        static_cast<void>(names);
    }
    /// While this is held, `port_deleted` waits: a change that closes a port
    /// and opens it again under the same name takes its time over it. Use
    /// `deleted_ports_hold`.
    virtual void hold_deleted_ports(bool hold) { static_cast<void>(hold); }
    /// `there` are the ports and links of the setup that was started. An older
    /// Studio kept what was set up at a port after the port was deleted. The
    /// first time this is called, what is left of that is taken away; after
    /// that it does nothing.
    virtual void forget_old_places(const QStringList& there)
    {
        static_cast<void>(there);
    }

    // -- panels (docs/plugin-api-reference.md, "Panels"). The declared panels
    // of a plugin and the latest view of each are in the snapshot
    // (`plugin_view::panels`); a new view arrives as `snapshot_changed`. A
    // backend without panels leaves these as they are and declares none.

    /// The user opened the panel: the plugin is sent `panel.open` and answers
    /// with its view. Opening an open panel sends nothing more.
    virtual void open_panel(const QString& plugin_id, const QString& panel_id)
    {
        static_cast<void>(plugin_id);
        static_cast<void>(panel_id);
    }
    /// The user closed the panel (`panel.close`). Instances the panel made
    /// keep running.
    virtual void close_panel(const QString& plugin_id, const QString& panel_id)
    {
        static_cast<void>(plugin_id);
        static_cast<void>(panel_id);
    }
    /// Sends what the user did (`panel.event`). `value` is a JSON boolean,
    /// number, text or list of text, or undefined for none; `row` is the id of
    /// a row, or empty. Studio changes no value itself: the plugin answers
    /// with a new view.
    virtual void panel_event(const QString& plugin_id, const QString& panel_id,
                             plugin_panel_event_kind kind, const QString& id,
                             const QJsonValue& value, const QString& row)
    {
        static_cast<void>(plugin_id);
        static_cast<void>(panel_id);
        static_cast<void>(kind);
        static_cast<void>(id);
        static_cast<void>(value);
        static_cast<void>(row);
    }

    /// The user's answer to a `secret_requested`: `seen` when the code was on
    /// the screen, false when it could not be shown. Answer each request
    /// once.
    virtual void answer_secret(quint64 id, bool seen) = 0;
    /// The user's answer to a `control_requested`.
    virtual void answer_control(quint64 id, bool allowed) = 0;

    // -- the other computer of a seat (docs/plugin-api-reference.md, "The
    // other computer"). A backend that cannot relay says so with false here
    // and the window shows its controls off with "Not available in this
    // build".

    /// This build offers the Remote plugin a way to send requests to the
    /// other computer and to hear what that computer sends (the capability
    /// `remote_relay`).
    virtual bool remote_supported() const { return false; }
    /// The Remote plugin runs, signed with an official key, and has said
    /// hello: a request can be sent now. On the GUI thread.
    virtual bool remote_ready() const { return false; }
    /// Sends one request of the control API (`status`, `ports.list`, ...) to
    /// the other computer, through the plugin. `args` is the rest of the
    /// request as one JSON object and `data` the bytes of `ports.send`.
    /// Returns a number, never 0, and answers once with `remote_answered`;
    /// 0 when this build cannot (nothing follows).
    virtual quint64 remote_call(const QString& call, const QByteArray& args,
                                const QByteArray& data, int timeout_ms)
    {
        static_cast<void>(call);
        static_cast<void>(args);
        static_cast<void>(data);
        static_cast<void>(timeout_ms);
        return 0;
    }

    // -- a fixture of a plugin standing at a port
    // (docs/plugin-api-reference.md, "Fixtures and rule sets").

    /// This build takes the messages of a fixture for a plugin that provides
    /// one: it makes a fixture at the port the instance's settings name,
    /// tells the plugin what arrives there, and does at that port what the
    /// plugin answers (the engine capability `fixture`). A backend without it
    /// keeps the toolbox tile of such a type disabled, with the reason.
    virtual bool fixture_supported() const { return false; }

    /// Asks a running plugin for one section of a support bundle. Returns
    /// the number of the request at once; the progress and the answer come
    /// as `bundle_section_progress` and `bundle_section_prepared`, on the GUI
    /// thread. The files are read and checked off the GUI thread. A plugin
    /// that is not running, or was not granted `bundle.section`, is answered
    /// with a problem, never silently.
    virtual quint64
    prepare_bundle_section(const plugin_bundle_request& request) = 0;
    /// Cancels a request that has no answer yet. It is answered with
    /// `plugin_bundle_problem::cancelled`, or with the answer that was on its
    /// way. A request that has been answered is not found, and nothing
    /// happens.
    virtual void cancel_bundle_section(quint64 request) = 0;

Q_SIGNALS:
    /// The answer to a `remote_call`. On the GUI thread, once for each call.
    void remote_answered(const vss::gui::plugin_remote_answer& answer);
    /// What the other computer sent on its own, in the order it came, and how
    /// many frames were dropped before the first of them because the window
    /// did not keep up. On the GUI thread; coalesced.
    void remote_events(const QList<vss::gui::plugin_remote_event>& events,
                       quint64 dropped);
    /// The Remote plugin started, or stopped, or became ready. On the GUI
    /// thread.
    void remote_state_changed();
    /// A running plugin asked Studio to show a secret. On the GUI thread. The
    /// receiver shows it and calls `answer_secret`; it keeps the text nowhere
    /// else.
    void secret_requested(const vss::gui::plugin_secret_request& request);
    /// A running plugin asked for a control session. On the GUI thread. The
    /// receiver calls `answer_control`.
    void control_requested(const vss::gui::plugin_control_request& request);
    /// The snapshot changed. Coalesced; on the GUI thread.
    void snapshot_changed();
    void request_finished(const vss::gui::plugin_request_result& result);
    void key_file_read(quint64 request,
                       const vss::gui::plugin_key_file_view& key);
    void plugin_inspected(quint64 request,
                          const vss::gui::plugin_inspection_view& found);
    /// A plugin said how far it is with a section: `done` of `total`. On the
    /// GUI thread, coalesced: only the latest of a burst is delivered.
    void bundle_section_progress(quint64 request, quint64 done, quint64 total);
    /// A request for a section ended. Once for each request, on the GUI
    /// thread.
    void bundle_section_prepared(const vss::gui::plugin_bundle_result& result);

protected:
    /// Safe from any thread: asks the GUI thread to emit `snapshot_changed`
    /// once, however often this is called before it does.
    void notify_snapshot_changed();
    /// Safe from any thread.
    void notify_request_finished(const plugin_request_result& result);
    void notify_key_file_read(quint64 request, const plugin_key_file_view& key);
    void notify_plugin_inspected(quint64 request,
                                 const plugin_inspection_view& found);
    /// Safe from any thread.
    void notify_remote_answered(const plugin_remote_answer& answer);
    /// Safe from any thread. Keeps at most `kMostRemoteEvents` frames and
    /// `kMostRemoteEventBytes` bytes for the GUI thread; past that the
    /// oldest go and are counted.
    void notify_remote_event(plugin_remote_event event);
    /// Safe from any thread.
    void notify_remote_state_changed();

    static constexpr int kMostRemoteEvents = 512;
    static constexpr qsizetype kMostRemoteEventBytes =
        qsizetype{4} * 1024 * 1024;
    /// Safe from any thread. A burst for one request is coalesced.
    void notify_bundle_progress(quint64 request, quint64 done, quint64 total);
    /// Safe from any thread. Delivered after the progress that was reported
    /// before it.
    void notify_bundle_prepared(const plugin_bundle_result& result);

private:
    void deliver_bundle_progress();

    std::atomic<bool> snapshot_pending_{false};
    std::atomic<bool> remote_state_pending_{false};
    std::mutex remote_mutex_;
    QList<plugin_remote_event> remote_waiting_;
    qsizetype remote_waiting_bytes_ = 0;
    quint64 remote_dropped_ = 0;
    bool remote_scheduled_ = false;
    std::mutex bundle_mutex_;
    /// The latest `done` and `total` of each request not yet delivered.
    std::map<quint64, std::pair<quint64, quint64>> bundle_progress_;
};

/// Holds `PluginBackend::port_deleted` back while it exists. `host` may be
/// null.
class deleted_ports_hold final
{
public:
    explicit deleted_ports_hold(PluginBackend* host) : host_(host)
    {
        if (host_ != nullptr)
            host_->hold_deleted_ports(true);
    }
    ~deleted_ports_hold()
    {
        if (host_ != nullptr)
            host_->hold_deleted_ports(false);
    }
    deleted_ports_hold(const deleted_ports_hold&) = delete;
    deleted_ports_hold& operator=(const deleted_ports_hold&) = delete;

private:
    PluginBackend* host_ = nullptr;
};

} // namespace vss::gui
