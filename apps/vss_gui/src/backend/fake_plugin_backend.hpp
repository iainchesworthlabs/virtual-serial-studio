//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The in-memory plugin backend: any plugin state can be set, and every
// request is recorded, so a test can see what a dialog sent and what it did
// not. The offscreen pictures of the Plugins page are made from it too.
//

#pragma once

#include "backend/plugin_backend.hpp"

#include <QHash>

#include <functional>
#include <utility>
#include <vector>

namespace vss::gui
{

/// A request for a section of a support bundle, for a test to look at.
struct fake_bundle_request
{
    quint64 number = 0;
    QString plugin_id;
    QString section;
    QString settings;
};

/// What a request carried, for a test to look at.
struct fake_plugin_request
{
    plugin_request_kind kind = plugin_request_kind::rescan;
    QString plugin_id;
    QString hash;
    QString key_id;
    QStringList granted;
    /// Switch on, the choice, "also delete saved data", or, for an add,
    /// "replace the user's copy".
    bool flag = false;
    /// A key file, or a folder.
    QString path;
    QString fingerprint;
    /// An instance number.
    quint64 number = 0;
    /// The settings an instance was asked with.
    QMap<QString, QString> values;
};

/// What one instance of the fake was asked with: the extension point it is
/// of, and the settings it was given.  The real backend keeps the instances
/// it wants; the fake keeps what it was asked, so that taking an instance
/// back by the name of a port finds the same one.
struct asked_instance
{
    QString point_id;
    QMap<QString, QString> values;
};

/// One panel request the fake took, for a test to look at.
struct fake_panel_request
{
    enum class kind_of
    {
        open,
        close,
        event
    };
    kind_of kind = kind_of::open;
    QString plugin_id;
    QString panel_id;
    plugin_panel_event_kind event = plugin_panel_event_kind::change;
    /// The id of the control, the action, the list or the menu entry.
    QString id;
    /// Undefined when the event carried none.
    QJsonValue value{QJsonValue::Undefined};
    QString row;
};

class FakePluginBackend final : public PluginBackend
{
    Q_OBJECT

public:
    explicit FakePluginBackend(QObject* parent = nullptr);

    plugin_snapshot_ptr snapshot() const override { return snapshot_; }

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
    void port_deleted(const QString& name, vss::endpoint_id id) override;
    void places_came_back(const QStringList& names) override;
    void forget_old_places(const QStringList& there) override
    {
        old_places_asked_.append(there);
    }
    void setup_closed() override { ++setups_closed_; }
    /// How often `setup_closed` was called.
    int setups_closed() const { return setups_closed_; }
    /// What `forget_old_places` was called with, for a test to look at.
    const QList<QStringList>& old_places_asked() const
    {
        return old_places_asked_;
    }
    QStringList place_names() const override { return place_names_; }
    plugin_found_ptr found(const QString& plugin_id,
                           quint64 instance) const override
    {
        return found_.value(plugin_id + QLatin1Char('#') +
                            QString::number(instance));
    }
    void set_found(const QString& plugin_id, quint64 instance,
                   plugin_found_ptr what)
    {
        found_.insert(plugin_id + QLatin1Char('#') + QString::number(instance),
                      std::move(what));
    }
    plugin_frames frames_after(const QString& plugin_id, quint64 instance,
                               quint64 after) const override
    {
        const std::vector<plugin_frame_row> held = frames_.value(
            plugin_id + QLatin1Char('#') + QString::number(instance));
        plugin_frames out;
        out.next = static_cast<quint64>(held.size());
        for (std::size_t each = static_cast<std::size_t>(after);
             each < held.size(); ++each)
            out.rows.push_back(held[each]);
        return out;
    }
    /// A decoder instance finds one more frame.
    void add_frame(const QString& plugin_id, quint64 instance,
                   plugin_frame_row frame)
    {
        frames_[plugin_id + QLatin1Char('#') + QString::number(instance)]
            .push_back(std::move(frame));
    }
    void set_place_names(QStringList names) { place_names_ = std::move(names); }
    void remove_instance(const QString& plugin_id, quint64 number) override;
    void drop_instance(const QString& plugin_id, const QString& type_id,
                       const QString& place) override;
    void answer_secret(quint64 id, bool seen) override;
    void answer_control(quint64 id, bool allowed) override;

    // -- panels

    void open_panel(const QString& plugin_id, const QString& panel_id) override;
    void close_panel(const QString& plugin_id,
                     const QString& panel_id) override;
    void panel_event(const QString& plugin_id, const QString& panel_id,
                     plugin_panel_event_kind kind, const QString& id,
                     const QJsonValue& value, const QString& row) override;
    /// Every panel request, in order.
    const std::vector<fake_panel_request>& panel_requests() const noexcept
    {
        return panel_requests_;
    }
    void clear_panel_requests() { panel_requests_.clear(); }
    /// The events among the requests.
    std::vector<fake_panel_request> panel_events() const;
    /// The panel is open: it was opened and not closed since.
    bool panel_open(const QString& plugin_id, const QString& panel_id) const;
    /// The plugin sends a new view of one of its panels. Announced like any
    /// other change. Returns false when the plugin declares no such panel.
    bool set_panel_view(const QString& plugin_id, const QString& panel_id,
                        plugin_panel_view view);
    /// The plugin sends a view that Studio cannot take, for this reason. The
    /// view before it stands.
    void refuse_panel_view(const QString& plugin_id, const QString& panel_id,
                           const QString& reason);
    /// The plugin makes an instance of an extension point that its panel
    /// manages (`panel.instance`): it is in the plugin's instances, marked
    /// transient, and is not asked for with `add_instance`. Returns its
    /// number, or 0 when the plugin is unknown.
    quint64 add_panel_instance(const QString& plugin_id,
                               const QString& point_id);
    quint64
    prepare_bundle_section(const plugin_bundle_request& request) override;
    void cancel_bundle_section(quint64 request) override;

    // -- support bundle sections

    /// Every request for a section, in order.
    const std::vector<fake_bundle_request>& bundle_requests() const noexcept
    {
        return bundle_requests_;
    }
    /// The numbers `cancel_bundle_section` was called with, in order.
    const std::vector<quint64>& bundle_cancels() const noexcept
    {
        return bundle_cancels_;
    }
    /// A plugin reports how far it is with a request.
    void report_bundle_progress(quint64 request, quint64 done, quint64 total);
    /// A plugin has prepared a request's section with these files.
    void finish_bundle(quint64 request, std::vector<plugin_bundle_file> files);
    /// A request ends with a problem.
    void fail_bundle(quint64 request, plugin_bundle_problem problem);

    bool remote_supported() const override { return remote_supported_; }
    bool remote_ready() const override { return remote_ready_; }
    quint64 remote_call(const QString& call, const QByteArray& args,
                        const QByteArray& data, int timeout_ms) override;

    /// What a test sets for the other computer's side. By default the fake
    /// supports it and is ready.
    void set_remote(bool supported, bool ready)
    {
        remote_supported_ = supported;
        remote_ready_ = ready;
        Q_EMIT remote_state_changed();
    }
    /// A request that `remote_call` took and nobody has answered.
    struct remote_request
    {
        quint64 number = 0;
        QString call;
        QByteArray args;
        QByteArray data;
        int timeout_ms = 0;
    };
    const std::vector<remote_request>& remote_requests() const noexcept
    {
        return remote_requests_;
    }
    void clear_remote_requests() { remote_requests_.clear(); }
    /// Answers request `number` as the other computer would: `result` is its
    /// reply as one JSON object.
    void answer_remote(quint64 number, const QByteArray& result);
    /// Answers request `number` with a failure: a code of the control API
    /// (`forbidden`) or of the plugin API (`plugin_unavailable`).
    void fail_remote(quint64 number, const QString& value,
                     const QString& message = {});
    /// The other computer sends a frame on its own.
    void send_remote_event(const QByteArray& event, const QByteArray& data = {},
                           quint64 dropped = 0);

    /// A test asks the page's side to show a secret or a control request, as
    /// the service would.
    void ask_secret(const plugin_secret_request& request);
    void ask_control(const plugin_control_request& request);
    /// The answers given so far, as (request number, answer).
    const std::vector<std::pair<quint64, bool>>& secret_answers() const noexcept
    {
        return secret_answers_;
    }
    const std::vector<std::pair<quint64, bool>>&
    control_answers() const noexcept
    {
        return control_answers_;
    }

    // -- what a test sets

    void set_snapshot(plugin_snapshot snapshot);
    void set_plugins(std::vector<plugin_view> plugins);
    /// Changes one plugin by id and announces it. Returns false when there is
    /// no such plugin.
    bool change(const QString& plugin_id,
                const std::function<void(plugin_view&)>& edit);
    /// What `read_key_file(path)` answers.
    void set_key_file(const QString& path, plugin_key_file_view key);
    /// What `inspect_plugin(folder)` answers. A folder nobody set is not a
    /// plugin.
    void set_inspection(const QString& folder, plugin_inspection_view found);
    /// The error the next `add_plugin` fails with.
    void fail_next_add(plugin_request_error error, const QString& plugin_name);

    const std::vector<fake_plugin_request>& requests() const noexcept
    {
        return requests_;
    }
    void clear_requests() { requests_.clear(); }
    /// The folders `inspect_plugin` was asked about.
    const QStringList& inspected() const noexcept { return inspected_; }
    int count_of(plugin_request_kind kind) const;

    /// Delivers what was queued, so a test sees the signals now.
    void flush();

private:
    void record(const fake_plugin_request& request);
    plugin_view* find(const QString& plugin_id);
    void settle(plugin_view& plugin) const;

    std::shared_ptr<plugin_snapshot> snapshot_;
    std::vector<fake_plugin_request> requests_;
    QStringList place_names_;
    QHash<QString, plugin_found_ptr> found_;
    QHash<QString, std::vector<plugin_frame_row>> frames_;
    /// By plugin id, then by the number the fake gave the instance.
    QHash<QString, QHash<quint64, asked_instance>> asked_;
    /// What was taken away with a deleted port: the plugin and what was asked.
    QList<QPair<QString, asked_instance>> dropped_;
    QList<QStringList> old_places_asked_;
    int setups_closed_ = 0;
    std::vector<fake_panel_request> panel_requests_;
    std::vector<std::pair<quint64, bool>> secret_answers_;
    std::vector<std::pair<quint64, bool>> control_answers_;
    QHash<QString, plugin_key_file_view> key_files_;
    QHash<QString, plugin_inspection_view> inspections_;
    QStringList inspected_;
    quint64 next_request_ = 1;
    bool remote_supported_ = true;
    bool remote_ready_ = true;
    quint64 next_remote_ = 1;
    std::vector<remote_request> remote_requests_;
    std::vector<fake_bundle_request> bundle_requests_;
    std::vector<quint64> bundle_cancels_;
    /// Requests that have no answer yet.
    std::vector<quint64> bundle_open_;
    plugin_request_error add_error_ = plugin_request_error::none;
    QString add_error_name_;
};

/// One plugin in each state of the spec's table, with every row of its detail
/// filled in. For tests and for the pictures.
std::vector<plugin_view> fake_plugin_samples();

/// A plugin in the manner of Diagnostics and replay: it declares a panel
/// "recorder" that makes its recording and replay instances, with one entry
/// for the menu of a port and one for a link. For tests and the pictures.
plugin_view fake_recorder_plugin();

/// A view of the recorder's panel with a control of every kind, two groups, a
/// list, a note and the actions of each role: a text, a check box, an integer,
/// a choice, several places and a folder; a list of two recordings; actions
/// that work on a row, that confirm and that ask. For tests and the
/// accessibility walk.
plugin_panel_view fake_recorder_view();

/// A plugin whose every text is hostile: control characters, direction
/// overrides, markup, a format placeholder and a very long name.
plugin_view fake_hostile_plugin();

} // namespace vss::gui
