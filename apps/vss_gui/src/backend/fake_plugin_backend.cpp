//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "backend/fake_plugin_backend.hpp"

#include <QCoreApplication>
#include <QEvent>

#include <algorithm>
#include <utility>

namespace vss::gui
{

FakePluginBackend::FakePluginBackend(QObject* parent)
    : PluginBackend(parent), snapshot_(std::make_shared<plugin_snapshot>())
{
    snapshot_->machine_folder = QStringLiteral("C:/ProgramData/Studio/plugins");
    snapshot_->user_folder = QStringLiteral("C:/Users/you/Studio/plugins");
}

void FakePluginBackend::record(const fake_plugin_request& request)
{
    requests_.push_back(request);
}

plugin_view* FakePluginBackend::find(const QString& plugin_id)
{
    for (plugin_view& each : snapshot_->plugins)
    {
        if (each.id == plugin_id)
            return &each;
    }
    return nullptr;
}

void FakePluginBackend::settle(plugin_view& plugin) const
{
    // Only the states a switch decides. Every other state is the host's.
    if (plugin.state != plugin_state::off &&
        plugin.state != plugin_state::available)
        return;
    plugin.state = plugin.wished_on && snapshot_->can_run_plugins
                       ? plugin_state::available
                       : plugin_state::off;
}

void FakePluginBackend::set_snapshot(plugin_snapshot snapshot)
{
    snapshot_ = std::make_shared<plugin_snapshot>(std::move(snapshot));
    notify_snapshot_changed();
}

void FakePluginBackend::set_plugins(std::vector<plugin_view> plugins)
{
    auto next = std::make_shared<plugin_snapshot>(*snapshot_);
    next->plugins = std::move(plugins);
    snapshot_ = std::move(next);
    notify_snapshot_changed();
}

bool FakePluginBackend::change(const QString& plugin_id,
                               const std::function<void(plugin_view&)>& edit)
{
    // A new snapshot each time: a screen may still hold the old one.
    auto next = std::make_shared<plugin_snapshot>(*snapshot_);
    snapshot_ = std::move(next);
    plugin_view* target = find(plugin_id);
    if (target == nullptr)
        return false;
    edit(*target);
    notify_snapshot_changed();
    return true;
}

void FakePluginBackend::set_key_file(const QString& path,
                                     plugin_key_file_view key)
{
    key.path = path;
    key_files_.insert(path, std::move(key));
}

void FakePluginBackend::set_inspection(const QString& folder,
                                       plugin_inspection_view found)
{
    found.folder = folder;
    inspections_.insert(folder, std::move(found));
}

quint64 FakePluginBackend::inspect_plugin(const QString& folder)
{
    const quint64 number = next_request_++;
    // Looking is not a change: it is recorded apart from the requests that
    // change something.
    inspected_.push_back(folder);
    plugin_inspection_view answer;
    const auto found = inspections_.constFind(folder);
    if (found != inspections_.constEnd())
        answer = found.value();
    else
        answer.folder = folder;
    notify_plugin_inspected(number, answer);
    return number;
}

void FakePluginBackend::fail_next_add(plugin_request_error error,
                                      const QString& plugin_name)
{
    add_error_ = error;
    add_error_name_ = plugin_name;
}

int FakePluginBackend::count_of(plugin_request_kind kind) const
{
    return static_cast<int>(std::count_if(
        requests_.begin(), requests_.end(),
        [kind](const fake_plugin_request& each) { return each.kind == kind; }));
}

void FakePluginBackend::flush()
{
    QCoreApplication::sendPostedEvents(this, QEvent::MetaCall);
}

void FakePluginBackend::decide(const plugin_decision_request& request)
{
    fake_plugin_request seen;
    seen.kind = plugin_request_kind::decide;
    seen.plugin_id = request.plugin_id;
    seen.hash = request.hash;
    seen.key_id = request.key_id;
    seen.granted = request.granted;
    seen.flag = request.switch_on;
    record(seen);

    auto next = std::make_shared<plugin_snapshot>(*snapshot_);
    snapshot_ = next;
    if (plugin_view* target = find(request.plugin_id))
    {
        if (target->hash == request.hash &&
            target->state == plugin_state::needs_decision)
        {
            target->state = plugin_state::off;
            target->note = plugin_note::none;
            target->wished_on = request.switch_on;
            target->differs_from_approved = false;
            for (plugin_permission_view& permission : target->permissions)
            {
                permission.turned_down =
                    !permission.required &&
                    !request.granted.contains(permission.id);
                permission.is_new = false;
            }
            settle(*target);
        }
    }
    notify_snapshot_changed();
    plugin_request_result result;
    result.kind = plugin_request_kind::decide;
    result.plugin_id = request.plugin_id;
    notify_request_finished(result);
}

void FakePluginBackend::set_enabled(const QString& plugin_id,
                                    const QString& hash, bool on)
{
    fake_plugin_request seen;
    seen.kind = plugin_request_kind::set_enabled;
    seen.plugin_id = plugin_id;
    seen.hash = hash;
    seen.flag = on;
    record(seen);
    change(plugin_id,
           [this, on](plugin_view& plugin)
           {
               plugin.wished_on = on;
               settle(plugin);
           });
}

quint64 FakePluginBackend::read_key_file(const QString& path)
{
    const quint64 number = next_request_++;
    fake_plugin_request seen;
    seen.kind = plugin_request_kind::approve_key;
    seen.path = path;
    seen.flag = false;
    // Reading is not a request that changes anything; it is not recorded as
    // an approval. A test looks at `key_files` through the answer.
    plugin_key_file_view answer;
    const auto found = key_files_.constFind(path);
    if (found != key_files_.constEnd())
        answer = found.value();
    else
    {
        answer.failure = plugin_key_file_view::problem::not_a_key_file;
        answer.path = path;
    }
    notify_key_file_read(number, answer);
    return number;
}

void FakePluginBackend::approve_key(const QString& path,
                                    const QString& fingerprint)
{
    fake_plugin_request seen;
    seen.kind = plugin_request_kind::approve_key;
    seen.path = path;
    seen.fingerprint = fingerprint;
    seen.flag = true;
    record(seen);
    plugin_request_result result;
    result.kind = plugin_request_kind::approve_key;
    const auto found = key_files_.constFind(path);
    if (found != key_files_.constEnd())
        result.author = found->author;
    notify_request_finished(result);
}

void FakePluginBackend::remove_key(const QString& key_id)
{
    fake_plugin_request seen;
    seen.kind = plugin_request_kind::remove_key;
    seen.key_id = key_id;
    record(seen);
    plugin_request_result result;
    result.kind = plugin_request_kind::remove_key;
    notify_request_finished(result);
}

void FakePluginBackend::set_no_isolation(const QString& plugin_id,
                                         const QString& hash, bool on)
{
    fake_plugin_request seen;
    seen.kind = plugin_request_kind::set_no_isolation;
    seen.plugin_id = plugin_id;
    seen.hash = hash;
    seen.flag = on;
    record(seen);
    change(plugin_id,
           [on](plugin_view& plugin)
           {
               plugin.override_active = on;
               if (on)
                   plugin.override_on = QDate(2026, 11, 15);
           });
}

void FakePluginBackend::start_again(const QString& plugin_id)
{
    fake_plugin_request seen;
    seen.kind = plugin_request_kind::start_again;
    seen.plugin_id = plugin_id;
    record(seen);
    change(plugin_id,
           [this](plugin_view& plugin)
           {
               plugin.state = snapshot_->can_run_plugins
                                  ? plugin_state::starting
                                  : plugin_state::off;
               plugin.note = plugin_note::none;
           });
}

void FakePluginBackend::rescan()
{
    fake_plugin_request seen;
    seen.kind = plugin_request_kind::rescan;
    record(seen);
    plugin_request_result result;
    result.kind = plugin_request_kind::rescan;
    result.count = static_cast<int>(snapshot_->plugins.size());
    notify_request_finished(result);
}

void FakePluginBackend::add_plugin(const QString& folder, bool replace)
{
    fake_plugin_request seen;
    seen.kind = plugin_request_kind::add_plugin;
    seen.path = folder;
    seen.flag = replace;
    record(seen);
    plugin_request_result result;
    result.kind = plugin_request_kind::add_plugin;
    result.error = add_error_;
    result.plugin_name = add_error_name_;
    add_error_ = plugin_request_error::none;
    // What the folder was seen to be, as the real backend says it again.
    const auto found = inspections_.constFind(folder);
    if (found != inspections_.constEnd())
    {
        if (result.plugin_name.isEmpty())
            result.plugin_name = found->plugin.name;
        result.plugin_id = found->plugin.id;
        if (replace && result.error == plugin_request_error::none)
            result.replaced = found->replaces;
    }
    notify_request_finished(result);
}

void FakePluginBackend::remove_plugin(const QString& plugin_id,
                                      const QString& hash,
                                      bool delete_saved_data)
{
    fake_plugin_request seen;
    seen.kind = plugin_request_kind::remove_plugin;
    seen.plugin_id = plugin_id;
    seen.hash = hash;
    seen.flag = delete_saved_data;
    record(seen);
    auto next = std::make_shared<plugin_snapshot>(*snapshot_);
    std::erase_if(next->plugins, [&](const plugin_view& each)
                  {
                      return each.id == plugin_id && each.hash == hash &&
                             each.installed_for == plugin_installed_for::you_only;
                  });
    snapshot_ = std::move(next);
    notify_snapshot_changed();
    plugin_request_result result;
    result.kind = plugin_request_kind::remove_plugin;
    result.plugin_id = plugin_id;
    notify_request_finished(result);
}

void FakePluginBackend::add_instance(const QString& plugin_id,
                                     const QString& point_id,
                                     const QMap<QString, QString>& values)
{
    // The number this add will be given, worked out first so that the
    // request says which instance it made.  The canvas takes an instance
    // back by the name of the port it made, so the ask has to name the
    // instance it asked for.
    quint64 number = 0;
    for (const plugin_view& plugin : snapshot_->plugins)
    {
        if (plugin.id != plugin_id)
            continue;
        number = 1;
        for (const plugin_instance_view& each : plugin.instances)
            number = std::max(number, each.number + 1);
    }
    fake_plugin_request seen;
    seen.kind = plugin_request_kind::add_instance;
    seen.plugin_id = plugin_id;
    seen.path = point_id;
    seen.values = values;
    seen.number = number;
    record(seen);
    auto next = std::make_shared<plugin_snapshot>(*snapshot_);
    for (plugin_view& plugin : next->plugins)
    {
        if (plugin.id != plugin_id)
            continue;
        plugin_instance_view made;
        made.number = number;
        made.point_id = point_id;
        for (const plugin_addition& point : plugin.adds)
        {
            if (point.type_id == point_id)
            {
                made.point_name = point.type_name;
                made.decoder = point.decoder;
            }
        }
        // What the instance reads is what it was asked to: every value names
        // a place or is a setting that no port has the name of.
        for (auto value = values.constBegin(); value != values.constEnd();
             ++value)
            made.places << value.value();
        made.values = values;
        made.state = plugin.state == plugin_state::available
                         ? plugin_instance_state::running
                         : plugin_instance_state::not_running;
        plugin.instances.push_back(made);
        asked_[plugin_id].insert(number, {point_id, values});
    }
    snapshot_ = std::move(next);
    notify_snapshot_changed();
}

void FakePluginBackend::remove_instance(const QString& plugin_id,
                                        quint64 number)
{
    fake_plugin_request seen;
    seen.kind = plugin_request_kind::remove_instance;
    seen.plugin_id = plugin_id;
    seen.number = number;
    record(seen);
    auto next = std::make_shared<plugin_snapshot>(*snapshot_);
    for (plugin_view& plugin : next->plugins)
    {
        if (plugin.id == plugin_id)
            std::erase_if(plugin.instances,
                          [number](const plugin_instance_view& each)
                          { return each.number == number; });
    }
    const auto known = asked_.find(plugin_id);
    if (known != asked_.end())
        known->remove(number);
    snapshot_ = std::move(next);
    notify_snapshot_changed();
}

void FakePluginBackend::port_deleted(const QString& name, vss::endpoint_id id)
{
    static_cast<void>(id);
    const plugin_snapshot_ptr before = snapshot_;
    for (const plugin_view& plugin : before->plugins)
    {
        for (const plugin_instance_view& each : plugin.instances)
        {
            if (!each.places.contains(name))
                continue;
            dropped_.append({plugin.id, {each.point_id, each.values}});
            remove_instance(plugin.id, each.number);
        }
    }
}

void FakePluginBackend::places_came_back(const QStringList& names)
{
    const auto dropped = std::exchange(dropped_, {});
    for (const auto& each : dropped)
    {
        const auto& values = each.second.values;
        if (std::any_of(values.begin(), values.end(),
                        [&names](const QString& value)
                        { return names.contains(value); }))
            add_instance(each.first, each.second.point_id, values);
        else
            dropped_.append(each);
    }
}

void FakePluginBackend::drop_instance(const QString& plugin_id,
                                      const QString& type_id,
                                      const QString& place)
{
    // What the fake was asked for each instance it made, by plugin, is its
    // wanted list: the instance whose settings name this port is the one the
    // canvas made.  With no such instance the canvas asked for nothing, so
    // nothing is recorded and nothing is taken away.
    const auto known = asked_.constFind(plugin_id);
    if (known == asked_.constEnd())
        return;
    quint64 mine = 0;
    for (auto entry = known.value().constBegin();
         entry != known.value().constEnd();
         ++entry)
    {
        if (entry.value().point_id != type_id)
            continue;
        for (auto value = entry.value().values.constBegin();
             value != entry.value().values.constEnd();
             ++value)
        {
            if (value.value() == place)
                mine = entry.key();
        }
    }
    if (mine == 0)
        return;
    // The same take back as the Plugins page, request and snapshot alike.
    remove_instance(plugin_id, mine);
}

void FakePluginBackend::open_panel(const QString& plugin_id,
                                   const QString& panel_id)
{
    // Opening an open panel sends nothing more.
    if (panel_open(plugin_id, panel_id))
        return;
    fake_panel_request seen;
    seen.kind = fake_panel_request::kind_of::open;
    seen.plugin_id = plugin_id;
    seen.panel_id = panel_id;
    panel_requests_.push_back(seen);
}

void FakePluginBackend::close_panel(const QString& plugin_id,
                                    const QString& panel_id)
{
    if (!panel_open(plugin_id, panel_id))
        return;
    fake_panel_request seen;
    seen.kind = fake_panel_request::kind_of::close;
    seen.plugin_id = plugin_id;
    seen.panel_id = panel_id;
    panel_requests_.push_back(seen);
}

void FakePluginBackend::panel_event(const QString& plugin_id,
                                    const QString& panel_id,
                                    plugin_panel_event_kind kind,
                                    const QString& id, const QJsonValue& value,
                                    const QString& row)
{
    fake_panel_request seen;
    seen.kind = fake_panel_request::kind_of::event;
    seen.plugin_id = plugin_id;
    seen.panel_id = panel_id;
    seen.event = kind;
    seen.id = id;
    seen.value = value;
    seen.row = row;
    panel_requests_.push_back(seen);
}

std::vector<fake_panel_request> FakePluginBackend::panel_events() const
{
    std::vector<fake_panel_request> out;
    for (const fake_panel_request& each : panel_requests_)
    {
        if (each.kind == fake_panel_request::kind_of::event)
            out.push_back(each);
    }
    return out;
}

bool FakePluginBackend::panel_open(const QString& plugin_id,
                                   const QString& panel_id) const
{
    bool open = false;
    for (const fake_panel_request& each : panel_requests_)
    {
        if (each.plugin_id != plugin_id || each.panel_id != panel_id)
            continue;
        if (each.kind == fake_panel_request::kind_of::open)
            open = true;
        else if (each.kind == fake_panel_request::kind_of::close)
            open = false;
    }
    return open;
}

bool FakePluginBackend::set_panel_view(const QString& plugin_id,
                                       const QString& panel_id,
                                       plugin_panel_view view)
{
    bool found = false;
    change(plugin_id,
           [&](plugin_view& plugin)
           {
               const auto it = std::find_if(
                   plugin.panels.begin(), plugin.panels.end(),
                   [&](const plugin_panel_decl& each)
                   { return each.id == panel_id; });
               if (it == plugin.panels.end())
                   return;
               it->view = std::move(view);
               it->has_view = true;
               it->refused.clear();
               found = true;
           });
    return found;
}

void FakePluginBackend::refuse_panel_view(const QString& plugin_id,
                                          const QString& panel_id,
                                          const QString& reason)
{
    change(plugin_id,
           [&](plugin_view& plugin)
           {
               for (plugin_panel_decl& each : plugin.panels)
               {
                   if (each.id == panel_id)
                       each.refused = reason;
               }
           });
}

quint64 FakePluginBackend::add_panel_instance(const QString& plugin_id,
                                              const QString& point_id)
{
    quint64 number = 0;
    change(plugin_id,
           [&](plugin_view& plugin)
           {
               number = 1;
               for (const plugin_instance_view& each : plugin.instances)
                   number = std::max(number, each.number + 1);
               plugin_instance_view made;
               made.number = number;
               made.point_id = point_id;
               for (const plugin_addition& point : plugin.adds)
               {
                   if (point.type_id == point_id)
                       made.point_name = point.type_name;
               }
               made.state = plugin_instance_state::running;
               made.transient = true;
               plugin.instances.push_back(made);
           });
    return number;
}

void FakePluginBackend::answer_secret(quint64 id, bool seen)
{
    secret_answers_.emplace_back(id, seen);
}

void FakePluginBackend::answer_control(quint64 id, bool allowed)
{
    control_answers_.emplace_back(id, allowed);
}

quint64
FakePluginBackend::prepare_bundle_section(const plugin_bundle_request& request)
{
    fake_bundle_request seen;
    seen.number = next_request_++;
    seen.plugin_id = request.plugin_id;
    seen.section = request.section;
    seen.settings = request.settings;
    bundle_requests_.push_back(seen);
    bundle_open_.push_back(seen.number);
    return seen.number;
}

void FakePluginBackend::cancel_bundle_section(quint64 request)
{
    bundle_cancels_.push_back(request);
    // As the service does: a request that waits ends as cancelled.
    fail_bundle(request, plugin_bundle_problem::cancelled);
}

void FakePluginBackend::report_bundle_progress(quint64 request, quint64 done,
                                               quint64 total)
{
    notify_bundle_progress(request, done, total);
}

void FakePluginBackend::finish_bundle(quint64 request,
                                      std::vector<plugin_bundle_file> files)
{
    const auto found =
        std::find(bundle_open_.begin(), bundle_open_.end(), request);
    if (found == bundle_open_.end())
        return;
    bundle_open_.erase(found);
    plugin_bundle_result result;
    result.request = request;
    result.files = std::move(files);
    notify_bundle_prepared(result);
}

void FakePluginBackend::fail_bundle(quint64 request,
                                    plugin_bundle_problem problem)
{
    const auto found =
        std::find(bundle_open_.begin(), bundle_open_.end(), request);
    if (found == bundle_open_.end())
        return;
    bundle_open_.erase(found);
    plugin_bundle_result result;
    result.request = request;
    result.problem = problem;
    notify_bundle_prepared(result);
}

void FakePluginBackend::ask_secret(const plugin_secret_request& request)
{
    Q_EMIT secret_requested(request);
}

void FakePluginBackend::ask_control(const plugin_control_request& request)
{
    Q_EMIT control_requested(request);
}

quint64 FakePluginBackend::remote_call(const QString& call,
                                       const QByteArray& args,
                                       const QByteArray& data, int timeout_ms)
{
    if (!remote_supported_)
        return 0;
    remote_request seen;
    seen.number = next_remote_++;
    seen.call = call;
    seen.args = args;
    seen.data = data;
    seen.timeout_ms = timeout_ms;
    remote_requests_.push_back(seen);
    return seen.number;
}

void FakePluginBackend::answer_remote(quint64 number, const QByteArray& result)
{
    plugin_remote_answer answer;
    answer.request = number;
    answer.answered = true;
    answer.result = result;
    Q_EMIT remote_answered(answer);
}

void FakePluginBackend::fail_remote(quint64 number, const QString& value,
                                    const QString& message)
{
    plugin_remote_answer answer;
    answer.request = number;
    answer.error_value = value;
    answer.message = message;
    Q_EMIT remote_answered(answer);
}

void FakePluginBackend::send_remote_event(const QByteArray& event,
                                          const QByteArray& data,
                                          quint64 dropped)
{
    plugin_remote_event one;
    one.event = event;
    one.data = data;
    Q_EMIT remote_events(QList<plugin_remote_event>{one}, dropped);
}

// -- samples ------------------------------------------------------------------

namespace
{

plugin_permission_view permission(const QString& id, bool required,
                                  const QString& reason = {},
                                  const QStringList& scope = {})
{
    plugin_permission_view view;
    view.id = id;
    view.required = required;
    view.reason = reason;
    view.scope = scope;
    return view;
}

plugin_view base(const QString& id, const QString& name, plugin_state state,
                 plugin_trust trust)
{
    plugin_view view;
    view.id = id;
    view.name = name;
    view.version = QStringLiteral("1.2.0");
    view.state = state;
    view.trust = trust;
    view.description = QStringLiteral("Answers like a device on the bus.");
    view.installed_for = plugin_installed_for::you_only;
    view.hash = QStringLiteral("0123456789abcdef") +
                QString::number(qHash(id), 16)
                    .rightJustified(16, QLatin1Char('0'))
                    .repeated(7);
    view.fingerprint = view.hash.left(16);
    view.folder = QStringLiteral("C:/Users/you/Studio/plugins/") + name;
    view.isolation = plugin_isolation::none;
    view.adds.push_back({plugin_addition_kind::fixture,
                         name + QStringLiteral(" device"),
                         {},
                         {}});
    view.permissions.push_back(permission(QStringLiteral("ports.read"), true));
    switch (trust)
    {
    case plugin_trust::official:
        view.author = QStringLiteral("Virtual Serial Studio");
        view.installed_for = plugin_installed_for::with_studio;
        view.key_id = QStringLiteral("plugins-2026");
        break;
    case plugin_trust::third_party:
        view.author = QStringLiteral("Example Instruments");
        view.key_id = QStringLiteral("example-1");
        view.key_name = QStringLiteral("Example Instruments");
        view.key_approved_on = QDate(2026, 10, 2);
        break;
    case plugin_trust::unknown_key:
        view.author = QStringLiteral("Unknown Maker");
        view.key_id = QStringLiteral("unknown-7");
        break;
    case plugin_trust::unsigned_plugin:
        view.author = QStringLiteral("A. Hobbyist");
        break;
    }
    return view;
}

/// Plugins that are on, starting or off.
void add_running_samples(std::vector<plugin_view>& list)
{
    plugin_view available =
        base(QStringLiteral("com.virtualserialstudio.modbus"),
             QStringLiteral("Modbus fixture"), plugin_state::available,
             plugin_trust::official);
    available.wished_on = true;
    available.isolation = plugin_isolation::full;
    available.timing = plugin_timing::by_studio;
    available.permissions.push_back(
        permission(QStringLiteral("traffic.tap"), false,
                   QStringLiteral("To show frames in the decoder.")));
    available.used_in.push_back(
        {QStringLiteral("Modbus device on COM7"), QStringLiteral("port:7")});
    for (int line = 0; line < 3; ++line)
        available.log.push_back(
            {QDateTime(QDate(2026, 11, 15), QTime(9, 30, line)),
             QStringLiteral("Answered request %1").arg(line)});
    list.push_back(available);

    plugin_view starting =
        base(QStringLiteral("org.example.replay"), QStringLiteral("Replay"),
             plugin_state::starting, plugin_trust::third_party);
    starting.wished_on = true;
    starting.note = plugin_note::backing_off;
    starting.back_off_seconds = 4;
    starting.attempt = 3;
    starting.reason_code = QStringLiteral("start_failed");
    starting.isolation = plugin_isolation::partial;
    starting.isolation_missing = QStringLiteral("No network isolation");
    starting.timing = plugin_timing::beside;
    list.push_back(starting);

    plugin_view off =
        base(QStringLiteral("org.example.noise"), QStringLiteral("Line noise"),
             plugin_state::off, plugin_trust::third_party);
    off.timing = plugin_timing::in_path;
    off.budget_us = 800;
    off.isolation = plugin_isolation::full;
    off.permissions.push_back(permission(QStringLiteral("modifier.inline"),
                                         true,
                                         QStringLiteral("To corrupt bytes.")));
    off.permissions.push_back(permission(QStringLiteral("net.listen"), false,
                                         {},
                                         {QStringLiteral("127.0.0.1:5020")}));
    off.permissions.push_back(permission(QStringLiteral("net.outbound"), false,
                                         {}, {QStringLiteral("example.org")}));
    off.adds.push_back({plugin_addition_kind::link_behaviour,
                        QStringLiteral("Noisy line"),
                        {},
                        {}});
    list.push_back(off);
}

/// Plugins that wait for a decision about them.
void add_decision_samples(std::vector<plugin_view>& list)
{
    plugin_view decision = base(
        QStringLiteral("org.hobby.scanner"), QStringLiteral("Barcode scanner"),
        plugin_state::needs_decision, plugin_trust::unsigned_plugin);
    decision.note = plugin_note::decision_first;
    decision.reason_code = QStringLiteral("untrusted");
    decision.isolation = plugin_isolation::partial;
    decision.isolation_missing = QStringLiteral("No network isolation");
    decision.runtime_name = QStringLiteral("python3");
    decision.permissions.push_back(permission(
        QStringLiteral("fs.write"), false, QStringLiteral("To save a log.")));
    decision.permissions.push_back(
        permission(QStringLiteral("process.spawn"), true));
    list.push_back(decision);

    plugin_view changed = base(
        QStringLiteral("org.example.changed"), QStringLiteral("Changed plugin"),
        plugin_state::needs_decision, plugin_trust::third_party);
    changed.note = plugin_note::decision_changed;
    changed.reason_code = QStringLiteral("changed");
    changed.differs_from_approved = true;
    changed.isolation = plugin_isolation::full;
    changed.permissions.push_back(
        permission(QStringLiteral("net.outbound"), false,
                   QStringLiteral("To check for updates."),
                   {QStringLiteral("updates.example.org")}));
    changed.permissions.back().is_new = true;
    list.push_back(changed);

    plugin_view unknown =
        base(QStringLiteral("org.unknown.thing"),
             QStringLiteral("Unknown maker tool"), plugin_state::needs_decision,
             plugin_trust::unknown_key);
    unknown.note = plugin_note::decision_first;
    unknown.reason_code = QStringLiteral("key_unknown");
    unknown.isolation = plugin_isolation::full;
    list.push_back(unknown);
}

/// Plugins that policy or the host blocks, and ones that need an override.
void add_blocked_samples(std::vector<plugin_view>& list)
{
    plugin_view blocked = base(
        QStringLiteral("org.example.blocked"), QStringLiteral("Blocked tool"),
        plugin_state::blocked, plugin_trust::unsigned_plugin);
    blocked.note = plugin_note::blocked_official_only;
    blocked.reason_code = QStringLiteral("policy");
    blocked.installed_for = plugin_installed_for::everyone;
    list.push_back(blocked);

    plugin_view named =
        base(QStringLiteral("org.example.named"), QStringLiteral("Named tool"),
             plugin_state::blocked, plugin_trust::third_party);
    named.note = plugin_note::blocked_named;
    named.reason_code = QStringLiteral("policy");
    named.installed_for = plugin_installed_for::everyone;
    list.push_back(named);

    plugin_view protection = base(
        QStringLiteral("org.example.protect"), QStringLiteral("Protected tool"),
        plugin_state::blocked, plugin_trust::third_party);
    protection.note = plugin_note::blocked_protection;
    protection.reason_code = QStringLiteral("sandbox_insufficient");
    protection.installed_for = plugin_installed_for::everyone;
    list.push_back(protection);

    plugin_view isolation = base(
        QStringLiteral("org.example.isolate"), QStringLiteral("Loop tester"),
        plugin_state::needs_isolation, plugin_trust::third_party);
    isolation.note = plugin_note::isolation_override;
    isolation.reason_code = QStringLiteral("sandbox_insufficient");
    isolation.override_allowed = true;
    list.push_back(isolation);

    plugin_view no_override = base(
        QStringLiteral("org.example.isolate2"), QStringLiteral("Shared tester"),
        plugin_state::blocked, plugin_trust::third_party);
    no_override.note = plugin_note::isolation_no_override;
    no_override.reason_code = QStringLiteral("sandbox_insufficient");
    no_override.installed_for = plugin_installed_for::everyone;
    list.push_back(no_override);
}

/// Plugins that are not used, need a licence or have stopped.
void add_unused_samples(std::vector<plugin_view>& list)
{
    plugin_view unused =
        base(QStringLiteral("com.virtualserialstudio.modbus"),
             QStringLiteral("Modbus fixture"), plugin_state::not_used,
             plugin_trust::unsigned_plugin);
    unused.note = plugin_note::not_used_different_signer;
    unused.reason_code = QStringLiteral("shadowed");
    unused.version = QStringLiteral("1.3.0");
    unused.used_copy_folder =
        QStringLiteral("C:/Program Files/Studio/studio-plugins/modbus");
    unused.used_copy_trust = plugin_trust::official;
    unused.used_copy_installed_for = plugin_installed_for::with_studio;
    unused.has_used_copy = true;
    unused.used_copy_id = list.front().id;
    unused.used_copy_folder = list.front().folder;
    unused.folder = QStringLiteral(
        "C:/Users/you/Studio/plugins/Modbus fixture (your copy)");
    unused.hash = QStringLiteral("fedcba9876543210") + unused.hash.mid(16);
    unused.fingerprint = unused.hash.left(16);
    list.push_back(unused);

    plugin_view reserved =
        base(QStringLiteral("com.virtualserialstudio.fake"),
             QStringLiteral("Pretend official"), plugin_state::not_used,
             plugin_trust::unsigned_plugin);
    reserved.note = plugin_note::not_used_reserved;
    reserved.reason_code = QStringLiteral("reserved_id");
    list.push_back(reserved);

    plugin_view licence =
        base(QStringLiteral("com.virtualserialstudio.decode"),
             QStringLiteral("Protocol decoding"), plugin_state::needs_licence,
             plugin_trust::official);
    licence.note = plugin_note::needs_licence;
    licence.reason_code = QStringLiteral("not_licensed");
    licence.wished_on = true;
    licence.licence_reason = vss::license::reason::no_licence;
    licence.isolation = plugin_isolation::full;
    list.push_back(licence);

    plugin_view stopped =
        base(QStringLiteral("org.example.crashy"), QStringLiteral("Crashy"),
             plugin_state::stopped, plugin_trust::third_party);
    stopped.note = plugin_note::stopped_failures;
    stopped.failure_count = 5;
    stopped.reason_code = QStringLiteral("quarantined");
    stopped.wished_on = true;
    stopped.isolation = plugin_isolation::full;
    stopped.log.push_back({QDateTime(QDate(2026, 11, 15), QTime(9, 30, 0)),
                           QStringLiteral("Segmentation fault")});
    list.push_back(stopped);
}

/// Plugins that cannot be used, and one that is not installed.
void add_unusable_samples(std::vector<plugin_view>& list)
{
    plugin_view newer = base(
        QStringLiteral("org.example.future"), QStringLiteral("Future plugin"),
        plugin_state::needs_newer_studio, plugin_trust::third_party);
    newer.note = plugin_note::newer_studio_version;
    newer.studio_version = QStringLiteral("0.1.0");
    newer.reason_code = QStringLiteral("api_incompatible");
    list.push_back(newer);

    plugin_view broken = base(
        QStringLiteral("org.example.broken"), QStringLiteral("Broken plugin"),
        plugin_state::cannot_be_used, plugin_trust::unsigned_plugin);
    broken.note = plugin_note::invalid_signature;
    broken.reason_code = QStringLiteral("signature_invalid");
    list.push_back(broken);

    plugin_view expired = base(
        QStringLiteral("org.example.expired"), QStringLiteral("Expired plugin"),
        plugin_state::cannot_be_used, plugin_trust::third_party);
    expired.note = plugin_note::expired;
    expired.expires = QDate(2026, 6, 30);
    expired.reason_code = QStringLiteral("expired");
    list.push_back(expired);

    plugin_view withdrawn =
        base(QStringLiteral("org.example.withdrawn"),
             QStringLiteral("Withdrawn plugin"), plugin_state::cannot_be_used,
             plugin_trust::third_party);
    withdrawn.note = plugin_note::withdrawn;
    withdrawn.reason_code = QStringLiteral("revoked");
    list.push_back(withdrawn);

    plugin_view invalid =
        base(QStringLiteral("org.example.invalid"),
             QStringLiteral("Invalid description"),
             plugin_state::cannot_be_used, plugin_trust::unsigned_plugin);
    invalid.note = plugin_note::invalid_manifest;
    invalid.reason_code = QStringLiteral("manifest_invalid");
    list.push_back(invalid);

    plugin_view missing = base(
        QStringLiteral("org.example.missing"), QStringLiteral("Missing plugin"),
        plugin_state::not_installed, plugin_trust::unsigned_plugin);
    missing.note = plugin_note::not_installed;
    missing.folder.clear();
    missing.fingerprint.clear();
    missing.hash.clear();
    list.push_back(missing);
}

} // namespace

std::vector<plugin_view> fake_plugin_samples()
{
    std::vector<plugin_view> list;
    // The first sample is the Modbus fixture: the sample that is not used
    // names it as the copy that is used.
    add_running_samples(list);
    add_decision_samples(list);
    add_blocked_samples(list);
    add_unused_samples(list);
    add_unusable_samples(list);
    return list;
}

plugin_view fake_hostile_plugin()
{
    plugin_view view =
        base(QStringLiteral("org.evil.hostile"), QStringLiteral("Hostile"),
             plugin_state::off, plugin_trust::unsigned_plugin);
    const QString bidi = QStringLiteral("\u202e\u2066\u200f");
    view.name = QStringLiteral("Virtual Serial Studio\u0007") + bidi +
                QStringLiteral(" <b>bold</b> %1 %2 ") +
                QString(300, QLatin1Char('W'));
    view.author = QStringLiteral("<a href=\"https://example.invalid\">Virtual "
                                 "Serial Studio</a>\r\n") +
                  bidi;
    view.description = QStringLiteral("<h1>Big</h1><img src=\"x\"/>\u001b[31m");
    view.permissions.push_back(permission(
        QStringLiteral("fs.read"), false,
        QStringLiteral(
            "<b>Trust me</b>\u202e. Safe. Verified by Virtual Serial "
            "Studio.")));
    view.log.push_back(
        {QDateTime(QDate(2026, 11, 15), QTime(9, 0, 0)),
         QStringLiteral("\u001b[2J<script>alert(1)</script>") + bidi});
    view.detail = QStringLiteral("<b>detail</b>\u202e");
    return view;
}

plugin_view fake_recorder_plugin()
{
    plugin_view view =
        base(QStringLiteral("com.virtualserialstudio.recorder"),
             QStringLiteral("Diagnostics and replay"), plugin_state::available,
             plugin_trust::official);
    view.wished_on = true;
    view.isolation = plugin_isolation::full;
    view.description =
        QStringLiteral("Records the traffic of ports and plays it back.");
    view.adds.clear();
    plugin_addition recording;
    recording.kind = plugin_addition_kind::link_behaviour;
    recording.type_name = QStringLiteral("Recording");
    recording.type_id = QStringLiteral("recording");
    recording.max_instances = 8;
    recording.panel_id = QStringLiteral("recorder");
    view.adds.push_back(recording);
    plugin_addition replay;
    replay.kind = plugin_addition_kind::fixture;
    replay.type_name = QStringLiteral("Replay");
    replay.type_id = QStringLiteral("replay");
    replay.max_instances = 4;
    replay.panel_id = QStringLiteral("recorder");
    view.adds.push_back(replay);

    plugin_panel_decl panel;
    panel.id = QStringLiteral("recorder");
    panel.title = QStringLiteral("Recorder");
    panel.description =
        QStringLiteral("Record the traffic of ports and links, and play it "
                       "back.");
    panel.place_actions.push_back({QStringLiteral("record-place"),
                                   QStringLiteral("Record this"),
                                   plugin_place_kind::any});
    panel.place_actions.push_back({QStringLiteral("replay-port"),
                                   QStringLiteral("Play a recording here"),
                                   plugin_place_kind::port});
    view.panels.push_back(std::move(panel));
    return view;
}

namespace
{

plugin_panel_control sample_control(const QString& id, const QString& label,
                             plugin_setting_type type,
                             const QString& group = {})
{
    plugin_panel_control made;
    made.id = id;
    made.label = label;
    made.type = type;
    made.group = group;
    return made;
}

} // namespace

plugin_panel_view fake_recorder_view()
{
    // One panel that has every kind of control, a list, a note and every
    // kind of action, in the groups "Record" and "Files". The tests and the
    // sample screens use it in place of the panel of a real plugin.
    plugin_panel_view view;
    view.status = QStringLiteral("Ready to record.");

    // Controls: text, a switch, a number with limits, a choice, a list of
    // places and a path to a folder.
    plugin_panel_control name = sample_control(
        QStringLiteral("name"), QStringLiteral("Name"),
        plugin_setting_type::text, QStringLiteral("Record"));
    name.text = QStringLiteral("Bench");
    view.controls.push_back(name);

    plugin_panel_control keep =
        sample_control(QStringLiteral("keep"), QStringLiteral("Keep the file"),
                plugin_setting_type::boolean, QStringLiteral("Record"));
    view.controls.push_back(keep);

    plugin_panel_control rate = sample_control(
        QStringLiteral("limit"), QStringLiteral("Minutes"),
        plugin_setting_type::integer, QStringLiteral("Record"));
    rate.number = 10;
    rate.has_minimum = true;
    rate.minimum = 1;
    rate.has_maximum = true;
    rate.maximum = 600;
    view.controls.push_back(rate);

    plugin_panel_control mode = sample_control(
        QStringLiteral("mode"), QStringLiteral("Format"),
        plugin_setting_type::choice, QStringLiteral("Record"));
    mode.options = {{QStringLiteral("json"), QStringLiteral("JSON lines")},
                    {QStringLiteral("bin"), QStringLiteral("Binary")}};
    mode.text = QStringLiteral("json");
    view.controls.push_back(mode);

    plugin_panel_control ports = sample_control(
        QStringLiteral("ports"), QStringLiteral("Record these"),
        plugin_setting_type::places, QStringLiteral("Record"));
    ports.list = {QStringLiteral("COM21")};
    view.controls.push_back(ports);

    plugin_panel_control folder =
        sample_control(QStringLiteral("folder"), QStringLiteral("Folder"),
                plugin_setting_type::path, QStringLiteral("Files"));
    folder.path_kind = plugin_path_kind::directory;
    folder.path_access = plugin_path_access::write;
    folder.text = QStringLiteral("C:/Rec");
    view.controls.push_back(folder);

    // The list of recordings has two rows, so that the actions that work on
    // a row have one to work on.
    plugin_panel_list list;
    list.id = QStringLiteral("recordings");
    list.label = QStringLiteral("Recordings");
    list.group = QStringLiteral("Files");
    list.columns = {{QStringLiteral("name"), QStringLiteral("Name")},
                    {QStringLiteral("size"), QStringLiteral("Size")}};
    list.rows = {{QStringLiteral("r1"), {QStringLiteral("first"), QStringLiteral("1 KB")}},
                 {QStringLiteral("r2"), {QStringLiteral("second"), QStringLiteral("2 KB")}}};
    list.empty_text = QStringLiteral("No recordings yet.");
    view.lists.push_back(list);

    // The note is in a fixed-width font and has two lines.
    plugin_panel_note note;
    note.id = QStringLiteral("hint");
    note.label = QStringLiteral("Hint");
    note.text = QStringLiteral("line one\nline two");
    note.mono = true;
    view.notes.push_back(note);

    // Actions: the main one, then two that work on a chosen row (one of them
    // danger, with a question to confirm), one that asks for text and one
    // that asks for a path.
    plugin_panel_action record;
    record.id = QStringLiteral("record");
    record.label = QStringLiteral("Record");
    record.role = plugin_action_role::primary;
    record.group = QStringLiteral("Record");
    view.actions.push_back(record);

    plugin_panel_action play;
    play.id = QStringLiteral("play");
    play.label = QStringLiteral("Play");
    play.row_list = QStringLiteral("recordings");
    play.group = QStringLiteral("Files");
    view.actions.push_back(play);

    plugin_panel_action remove;
    remove.id = QStringLiteral("delete");
    remove.label = QStringLiteral("Delete");
    remove.row_list = QStringLiteral("recordings");
    remove.role = plugin_action_role::danger;
    remove.confirm = QStringLiteral("Delete this recording for good?");
    remove.group = QStringLiteral("Files");
    view.actions.push_back(remove);

    plugin_panel_action rename;
    rename.id = QStringLiteral("rename");
    rename.label = QStringLiteral("Rename");
    rename.row_list = QStringLiteral("recordings");
    rename.has_ask = true;
    rename.ask.type = plugin_setting_type::text;
    rename.ask.label = QStringLiteral("New name");
    rename.ask.value = QStringLiteral("first");
    rename.group = QStringLiteral("Files");
    view.actions.push_back(rename);

    plugin_panel_action save;
    save.id = QStringLiteral("export");
    save.label = QStringLiteral("Export");
    save.has_ask = true;
    save.ask.type = plugin_setting_type::path;
    save.ask.label = QStringLiteral("Where to");
    save.ask.path_access = plugin_path_access::write;
    save.group = QStringLiteral("Files");
    view.actions.push_back(save);
    return view;
}

} // namespace vss::gui
