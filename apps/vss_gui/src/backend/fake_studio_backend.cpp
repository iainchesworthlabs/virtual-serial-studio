//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "backend/fake_studio_backend.hpp"

#include <QMetaObject>
#include <QStringList>
#include <QThread>

#include <boost/system/errc.hpp>
#include <vss/studio/responder.hpp>
#include <vss/studio/studio.hpp>

#include <algorithm>
#include <cstddef>
#include <mutex>
#include <thread>
#include <utility>

namespace vss::gui
{
namespace
{

QString path_for(vss::virtual_port_kind kind, const QString& name,
                 vss::endpoint_id id)
{
    switch (kind)
    {
    case vss::virtual_port_kind::loopback:
        return QStringLiteral("loopback:%1").arg(name);
    case vss::virtual_port_kind::pty:
        return QStringLiteral("/dev/pts/%1").arg(id);
    case vss::virtual_port_kind::named_pipe:
        return QStringLiteral("\\\\.\\pipe\\%1").arg(name);
    case vss::virtual_port_kind::windows_driver:
        return QStringLiteral("COM%1").arg(id);
    }
    return QStringLiteral("fake:%1").arg(name);
}

/// The shape the engine reports for a one-way link: several sources are a
/// join whether or not it carries modem lines, and one source is a one-way
/// link or, without modem lines, a monitor.
void set_one_way_shape(link_view& view)
{
    if (view.sources.size() > 1)
        view.shape = link_shape::join;
    else
        view.shape = view.options.emulate_modem_lines ? link_shape::one_way
                                                      : link_shape::monitor;
}

vss::endpoint_kind kind_for_uri(const QString& uri)
{
    const QString scheme = uri.section(QStringLiteral("://"), 0, 0);
    if (scheme == QLatin1String("tcp") || scheme == QLatin1String("tcp-listen"))
        return vss::endpoint_kind::tcp;
    if (scheme == QLatin1String("udp") || scheme == QLatin1String("udp-listen"))
        return vss::endpoint_kind::udp;
    // A server is the same kind as a client of its protocol, as the engine
    // classifies it (`classify_uri`).
    if (scheme == QLatin1String("rfc2217") ||
        scheme == QLatin1String("rfc2217-listen"))
        return vss::endpoint_kind::rfc2217;
    return vss::endpoint_kind::physical;
}

/// Whether a running port is the one a document entry describes, as far as
/// the fake knows a port: the same name, kind, address and serial settings.
/// `replace` keeps such a port, as the engine does.
bool port_is_entry(const port_view& view, const vss::config::port_entry& entry)
{
    if (view.name.toStdString() != entry.name || !(view.serial == entry.serial))
        return false;
    if (entry.kind == "virtual")
        return view.kind == vss::endpoint_kind::virtual_port &&
               view.studio_only == (entry.virtual_kind == "loopback");
    if (entry.kind == "mock")
        return view.kind == vss::endpoint_kind::mock &&
               view.path.toStdString() == entry.mock_target;
    const auto kind = vss::config::to_endpoint_kind(entry.kind);
    return kind && view.kind == *kind && view.path.toStdString() == entry.uri;
}

} // namespace

FakeStudioBackend::FakeStudioBackend(QObject* parent)
    : StudioBackend(parent), plugins_(std::make_unique<FakePluginBackend>())
{
}

FakeStudioBackend::~FakeStudioBackend() = default;

PluginBackend* FakeStudioBackend::plugin_backend() const
{
    return caps_.plugins ? plugins_.get() : nullptr;
}

FakePluginBackend& FakeStudioBackend::fake_plugins()
{
    return *plugins_;
}

void FakeStudioBackend::set_lost_ports(std::vector<vss::endpoint_id> ids)
{
    lost_ = std::move(ids);
    Q_EMIT ports_changed();
}

std::vector<vss::endpoint_id> FakeStudioBackend::lost_ports() const
{
    return lost_;
}

vss::result<std::size_t> FakeStudioBackend::recreate_lost_ports()
{
    if (next_error_)
    {
        const vss::error_code error = *next_error_;
        next_error_.reset();
        return error;
    }
    const std::size_t made = lost_.size();
    lost_.clear();
    Q_EMIT ports_changed();
    return made;
}

void FakeStudioBackend::set_peer_state(vss::endpoint_id id, peer_state state)
{
    if (port_view* view = find_port(id))
    {
        view->peer = state;
        refresh();
    }
}

void FakeStudioBackend::set_waiting_for_device(vss::endpoint_id id,
                                               bool waiting)
{
    if (port_view* view = find_port(id))
    {
        view->waiting_for_device = waiting;
        view->open = !waiting;
        view->state =
            waiting ? vss::endpoint_state::failed : vss::endpoint_state::open;
        refresh();
    }
}

void FakeStudioBackend::set_stoppable(vss::endpoint_id id, bool stoppable)
{
    if (port_view* view = find_port(id))
    {
        view->can_stop = stoppable;
        refresh();
    }
}

vss::result<void> FakeStudioBackend::set_port_running(vss::endpoint_id id,
                                                      bool run)
{
    if (const auto error = take_error())
        return *error;
    port_view* view = find_port(id);
    if (view == nullptr)
        return vss::make_error_code(vss::errc::not_found);
    if (!view->can_stop)
        return vss::make_error_code(vss::errc::unsupported);
    view->stopped = !run;
    view->paused = false;
    if (view->connection)
        view->connection->phase = run ? connect_phase::connecting
                                      : connect_phase::stopped;
    refresh();
    return {};
}

vss::result<void> FakeStudioBackend::set_port_paused(vss::endpoint_id id,
                                                     bool paused)
{
    if (const auto error = take_error())
        return *error;
    port_view* view = find_port(id);
    if (view == nullptr)
        return vss::make_error_code(vss::errc::not_found);
    if (!view->can_stop)
        return vss::make_error_code(vss::errc::unsupported);
    view->paused = paused;
    view->stopped = false;
    if (view->connection)
        view->connection->phase =
            paused ? connect_phase::paused : connect_phase::connecting;
    refresh();
    return {};
}

void FakeStudioBackend::set_connection(vss::endpoint_id id,
                                       const connection_view& connection)
{
    if (port_view* view = find_port(id))
    {
        view->connection = connection;
        refresh();
    }
}

void FakeStudioBackend::set_devices(std::vector<device_view> devices)
{
    devices_ = std::move(devices);
}

std::vector<traffic_view> FakeStudioBackend::traffic(int limit) const
{
    if (limit <= 0 || static_cast<std::size_t>(limit) >= traffic_.size())
        return traffic_;
    std::vector<traffic_view> out;
    out.reserve(static_cast<std::size_t>(limit));
    const auto first = traffic_.end() - static_cast<std::ptrdiff_t>(limit);
    out.assign(first, traffic_.end());
    return out;
}

std::optional<port_view> FakeStudioBackend::port(vss::endpoint_id id) const
{
    const std::lock_guard<std::recursive_mutex> lock(mutex_);
    const auto it =
        std::find_if(ports_.begin(), ports_.end(),
                     [id](const port_view& view) { return view.id == id; });
    if (it == ports_.end())
        return std::nullopt;
    return *it;
}

std::optional<link_view> FakeStudioBackend::link(vss::link_id id) const
{
    const std::lock_guard<std::recursive_mutex> lock(mutex_);
    const auto it =
        std::find_if(links_.begin(), links_.end(),
                     [id](const link_view& view) { return view.id == id; });
    if (it == links_.end())
        return std::nullopt;
    return *it;
}

QString FakeStudioBackend::unique_name(const QString& base) const
{
    QString stem = base.isEmpty() ? QStringLiteral("port") : base;
    const auto taken = [this](const QString& candidate)
    {
        return std::any_of(ports_.begin(), ports_.end(),
                           [&candidate](const port_view& view)
                           { return view.name == candidate; });
    };
    if (!taken(stem))
        return stem;
    for (int suffix = 2;; ++suffix)
    {
        const QString candidate = QStringLiteral("%1-%2").arg(stem).arg(suffix);
        if (!taken(candidate))
            return candidate;
    }
}

std::optional<vss::error_code> FakeStudioBackend::take_error()
{
    if (!next_error_)
        return std::nullopt;
    if (calls_before_error_ > 0)
    {
        --calls_before_error_;
        return std::nullopt;
    }
    const vss::error_code error = *next_error_;
    next_error_.reset();
    return error;
}

port_view* FakeStudioBackend::find_port(vss::endpoint_id id)
{
    const auto it =
        std::find_if(ports_.begin(), ports_.end(),
                     [id](const port_view& view) { return view.id == id; });
    return it == ports_.end() ? nullptr : &*it;
}

link_view* FakeStudioBackend::find_link(vss::link_id id)
{
    const auto it =
        std::find_if(links_.begin(), links_.end(),
                     [id](const link_view& view) { return view.id == id; });
    return it == links_.end() ? nullptr : &*it;
}

vss::result<vss::endpoint_id>
FakeStudioBackend::create_virtual_port(const QString& name,
                                       vss::virtual_port_kind kind, bool)
{
    if (create_delay_.count() > 0)
        std::this_thread::sleep_for(create_delay_);
    const std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (const auto error = take_error())
        return *error;

    port_view view;
    view.id = next_port_++;
    view.name = unique_name(name);
    view.kind = vss::endpoint_kind::virtual_port;
    view.state = vss::endpoint_state::open;
    view.open = true;
    view.supports_control_lines = true;
    view.stats.started = vss::clock_type::now();
    view.path = path_for(kind, view.name, view.id);
    view.description = QStringLiteral("Virtual port %1").arg(view.name);
    view.studio_only = kind == vss::virtual_port_kind::loopback;
    view.can_send_break = view.studio_only;
    const vss::endpoint_id id = view.id;
    ports_.push_back(std::move(view));
    refresh();
    return id;
}

vss::result<vss::endpoint_id>
FakeStudioBackend::create_driver_port(const QString& name, bool capture,
                                      unsigned com_number)
{
    if (com_number > 255)
        return vss::make_error_code(vss::errc::invalid_argument);
    if (com_number != 0 &&
        (taken_com_numbers_.contains(com_number) ||
         hidden_com_numbers_.contains(com_number) ||
         std::any_of(ports_.begin(), ports_.end(),
                     [com_number](const port_view& view)
                     { return view.com_number == com_number; })))
        return vss::make_error_code(vss::errc::already_exists);

    const auto created = create_virtual_port(
        name, vss::virtual_port_kind::windows_driver, capture);
    if (!created)
        return created;
    if (port_view* view = find_port(*created))
    {
        view->driver_port = true;
        view->com_number = com_number != 0
                               ? com_number
                               : static_cast<unsigned>(next_com_number_++);
        view->path = QStringLiteral("COM%1").arg(view->com_number);
        refresh();
    }
    return created;
}

vss::result<QString> FakeStudioBackend::set_com_number(vss::endpoint_id id,
                                                       unsigned com_number)
{
    if (const auto error = take_error())
        return *error;
    port_view* view = find_port(id);
    if (view == nullptr)
        return vss::make_error_code(vss::errc::not_found);
    if (!view->driver_port)
        return vss::make_error_code(vss::errc::unsupported);
    if (com_number < 1 || com_number > 255)
        return vss::make_error_code(vss::errc::invalid_argument);
    if (view->com_number == com_number)
        return view->path;
    if (taken_com_numbers_.contains(com_number) ||
        hidden_com_numbers_.contains(com_number) ||
        std::any_of(ports_.begin(), ports_.end(),
                    [com_number](const port_view& other)
                    { return other.com_number == com_number; }))
        return vss::make_error_code(vss::errc::already_exists);
    if (view->peer == peer_state::open)
        return vss::make_error_code(vss::errc::device_busy);
    view->com_number = com_number;
    view->path = QStringLiteral("COM%1").arg(com_number);
    return view->path;
}

std::optional<holder_view>
FakeStudioBackend::port_holder(vss::endpoint_id id) const
{
    const auto found = holders_.constFind(id);
    if (found == holders_.constEnd())
        return std::nullopt;
    return *found;
}

void FakeStudioBackend::set_holder(vss::endpoint_id id,
                                   std::optional<holder_view> holder)
{
    if (holder)
        holders_.insert(id, *holder);
    else
        holders_.remove(id);
}

vss::result<void> FakeStudioBackend::release_port(vss::endpoint_id id,
                                                  release_method method)
{
    if (const auto error = take_error())
        return *error;
    port_view* view = find_port(id);
    if (view == nullptr)
        return vss::make_error_code(vss::errc::not_found);
    const auto holder = holders_.constFind(id);
    if (holder == holders_.constEnd())
        return vss::make_error_code(vss::errc::not_found);
    if (method == release_method::end_program && !holder->can_end)
        return vss::make_error_code(vss::errc::permission_denied);
    releases_.emplace_back(id, method);
    holders_.remove(id);
    view->peer = peer_state::not_open;
    refresh();
    return {};
}

vss::result<vss::endpoint_id>
FakeStudioBackend::create_auto_port(const QString& name, bool capture)
{
    return create_virtual_port(name, vss::virtual_port_kind::pty, capture);
}

vss::result<vss::endpoint_id>
FakeStudioBackend::create_mock_port(const QString& name,
                                    const vss::serial_settings& settings,
                                    const QString& target)
{
    const std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (const auto error = take_error())
        return *error;

    port_view view;
    view.id = next_port_++;
    view.name = unique_name(name);
    view.kind = vss::endpoint_kind::mock;
    view.state = vss::endpoint_state::open;
    view.open = true;
    view.supports_control_lines = true;
    view.serial = settings;
    view.stats.started = vss::clock_type::now();
    view.path = target;
    view.description = QStringLiteral("Mock fixture %1").arg(target);
    view.studio_only = true;
    const vss::endpoint_id id = view.id;
    ports_.push_back(std::move(view));
    refresh();
    return id;
}

vss::result<vss::endpoint_id>
FakeStudioBackend::attach_serial(const QString& name, const QString& uri,
                                 const vss::serial_settings& settings, bool)
{
    const std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (const auto error = take_error())
        return *error;

    port_view view;
    view.id = next_port_++;
    view.name = unique_name(name);
    view.kind = kind_for_uri(uri);
    view.state = vss::endpoint_state::open;
    view.open = true;
    // What the engine answers for the backend the URI names.  A real serial
    // port drives its lines, an RFC 2217 session carries them, and a mock port
    // made from a URI holds its own DTR and RTS.  A raw tcp or udp bridge has
    // no line to drive.
    view.supports_control_lines = view.kind != vss::endpoint_kind::tcp &&
                                  view.kind != vss::endpoint_kind::udp;
    view.serial = settings;
    view.stats.started = vss::clock_type::now();
    view.path = uri;
    view.description = uri;
    view.studio_only = false;
    const vss::endpoint_id id = view.id;
    ports_.push_back(std::move(view));
    refresh();
    return id;
}

vss::result<void> FakeStudioBackend::remove_port(vss::endpoint_id id)
{
    const std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (const auto error = take_error())
        return *error;

    const auto it =
        std::find_if(ports_.begin(), ports_.end(),
                     [id](const port_view& view) { return view.id == id; });
    if (it == ports_.end())
        return vss::make_error_code(vss::errc::not_found);
    // What a plugin provided at the port goes with it, as it does in the
    // engine: a port made later with the same name has none.
    const QString gone = it->name;
    ports_.erase(it);
    static_cast<void>(port_plugins_.erase(gone.toStdString()));
    window_notes_.forget_port(gone.toStdString());
    if (plugins_)
        plugins_->port_deleted(gone, id);
    std::erase(echoing_, id);
    static_cast<void>(scripts_.erase(id));

    // A bus loses the member and goes on while two are left, and a join goes
    // on while one source is left, as in the studio.
    for (link_view& view : links_)
    {
        if (view.mode == vss::link_mode::bus && view.sources.size() > 2)
            view.sources.removeAll(id);
        if (view.mode == vss::link_mode::one_way && view.sources.size() > 1 &&
            view.sources.removeAll(id) > 0)
        {
            if (view.owner == id)
                view.owner = 0;
            set_one_way_shape(view);
        }
    }

    std::vector<vss::link_id> removed_links;
    for (const auto& view : links_)
    {
        if (view.sources.contains(id) || view.targets.contains(id))
            removed_links.push_back(view.id);
    }
    for (const vss::link_id link_id : removed_links)
        wiring_.remove(link_id);
    std::erase_if(
        links_, [id](const link_view& view)
        { return view.sources.contains(id) || view.targets.contains(id); });
    refresh();
    return {};
}

vss::result<void> FakeStudioBackend::rename_port(vss::endpoint_id id,
                                                 const QString& name)
{
    if (const auto error = take_error())
        return *error;
    if (name.isEmpty())
        return vss::make_error_code(vss::errc::invalid_argument);
    const auto it =
        std::find_if(ports_.begin(), ports_.end(),
                     [id](const port_view& view) { return view.id == id; });
    if (it == ports_.end())
        return vss::make_error_code(vss::errc::not_found);
    if (it->name == name)
        return {};
    const bool taken =
        std::any_of(ports_.begin(), ports_.end(), [&name](const port_view& view)
                    { return view.name == name; });
    if (taken)
        return vss::make_error_code(vss::errc::already_exists);
    window_notes_.rename_port(it->name.toStdString(), name.toStdString());
    it->name = name;
    refresh();
    return {};
}

vss::result<void>
FakeStudioBackend::set_port_settings(vss::endpoint_id id,
                                     const vss::serial_settings& settings)
{
    if (const auto error = take_error())
        return *error;
    if (const auto invalid = vss::validate(settings))
        return invalid;
    const auto it =
        std::find_if(ports_.begin(), ports_.end(),
                     [id](const port_view& view) { return view.id == id; });
    if (it == ports_.end())
        return vss::make_error_code(vss::errc::not_found);
    if (it->kind == vss::endpoint_kind::tcp ||
        it->kind == vss::endpoint_kind::udp)
        return vss::make_error_code(vss::errc::unsupported);
    // Like the engine, no refresh: the caller may be a worker thread.
    it->serial = settings;
    return {};
}

vss::result<vss::link_id>
FakeStudioBackend::connect_ports(vss::endpoint_id first,
                                 vss::endpoint_id second,
                                 const vss::link_options& options)
{
    if (const auto error = take_error())
        return *error;
    if (first == second)
        return vss::make_error_code(vss::errc::invalid_argument);
    if (!find_port(first) || !find_port(second))
        return vss::make_error_code(vss::errc::not_found);

    return add_link(link_shape::two_way, vss::link_mode::duplex, {first},
                    {second}, options);
}

vss::result<vss::link_id>
FakeStudioBackend::split(vss::endpoint_id source,
                         const std::vector<vss::endpoint_id>& targets,
                         const vss::link_options& options)
{
    if (const auto error = take_error())
        return *error;
    if (targets.empty())
        return vss::make_error_code(vss::errc::invalid_argument);
    if (!find_port(source))
        return vss::make_error_code(vss::errc::not_found);
    for (const vss::endpoint_id target : targets)
    {
        if (!find_port(target) || target == source)
            return vss::make_error_code(vss::errc::invalid_argument);
    }

    return add_link(link_shape::split, vss::link_mode::duplex, {source},
                    targets, options);
}

vss::result<vss::link_id>
FakeStudioBackend::join(const std::vector<vss::endpoint_id>& sources,
                        vss::endpoint_id target,
                        const vss::link_options& options)
{
    if (const auto error = take_error())
        return *error;
    if (sources.empty())
        return vss::make_error_code(vss::errc::invalid_argument);
    if (!find_port(target))
        return vss::make_error_code(vss::errc::not_found);
    for (const vss::endpoint_id source : sources)
    {
        if (!find_port(source) || source == target)
            return vss::make_error_code(vss::errc::invalid_argument);
    }

    return add_link(link_shape::join, vss::link_mode::one_way, sources,
                    {target}, options);
}

vss::result<vss::link_id>
FakeStudioBackend::redirect(vss::endpoint_id from, vss::endpoint_id to,
                            const vss::link_options& options)
{
    if (const auto error = take_error())
        return *error;
    if (from == to)
        return vss::make_error_code(vss::errc::invalid_argument);
    if (!find_port(from) || !find_port(to))
        return vss::make_error_code(vss::errc::not_found);

    return add_link(link_shape::one_way, vss::link_mode::one_way, {from}, {to},
                    options);
}

vss::result<vss::link_id> FakeStudioBackend::monitor(vss::endpoint_id from,
                                                     vss::endpoint_id to)
{
    if (const auto error = take_error())
        return *error;
    if (from == to)
        return vss::make_error_code(vss::errc::invalid_argument);
    if (!find_port(from) || !find_port(to))
        return vss::make_error_code(vss::errc::not_found);

    vss::link_options options;
    options.emulate_modem_lines = false;
    return add_link(link_shape::monitor, vss::link_mode::one_way, {from}, {to},
                    options);
}

vss::result<vss::link_id>
FakeStudioBackend::bus(const std::vector<vss::endpoint_id>& members,
                       const vss::link_options& requested)
{
    if (const auto error = take_error())
        return *error;
    if (!caps_.shared_bus)
        return vss::make_error_code(vss::errc::unsupported);
    if (requested.half_duplex.enabled && !caps_.half_duplex_bus)
        return vss::make_error_code(vss::errc::unsupported);
    if (!vss::valid_half_duplex(requested.half_duplex) ||
        !vss::valid_latency(requested) ||
        !vss::valid_wire_timing(requested.wire_timing))
        return vss::make_error_code(vss::errc::invalid_argument);
    // A bus has a wire of its own.
    if (requested.wire_timing.enabled)
        return vss::make_error_code(vss::errc::unsupported);
    if (members.size() < 2 || members.size() > vss::max_bus_members)
        return vss::make_error_code(vss::errc::invalid_argument);
    for (std::size_t index = 0; index < members.size(); ++index)
    {
        if (!find_port(members[index]))
            return vss::make_error_code(vss::errc::not_found);
        for (std::size_t other = 0; other < index; ++other)
        {
            if (members[other] == members[index])
                return vss::make_error_code(vss::errc::invalid_argument);
        }
        for (const link_view& link : links_)
        {
            if (link.shape == link_shape::bus &&
                link.sources.contains(members[index]))
                return vss::make_error_code(vss::errc::already_exists);
        }
    }

    // Like the engine, a bus takes the delay, the jitter and the half-duplex
    // line from the caller; the rest is fixed.
    vss::link_options options;
    options.delay_ms = requested.delay_ms;
    options.jitter_ms = requested.jitter_ms;
    options.half_duplex = requested.half_duplex;
    options.emulate_modem_lines = false;
    return add_link(link_shape::bus, vss::link_mode::bus, members, {}, options);
}

vss::link_id
FakeStudioBackend::add_link(link_shape shape, vss::link_mode mode,
                            const std::vector<vss::endpoint_id>& sources,
                            const std::vector<vss::endpoint_id>& targets,
                            const vss::link_options& options)
{
    const std::lock_guard<std::recursive_mutex> lock(mutex_);
    link_view view;
    view.id = next_link_++;
    const vss::link_id link_id = view.id;
    view.shape = shape;
    view.mode = mode;
    view.options = options;
    view.sources.reserve(static_cast<qsizetype>(sources.size()));
    for (const vss::endpoint_id id : sources)
        view.sources.push_back(id);
    view.targets.reserve(static_cast<qsizetype>(targets.size()));
    for (const vss::endpoint_id id : targets)
        view.targets.push_back(id);
    links_.push_back(std::move(view));
    refresh();
    return link_id;
}

vss::result<void> FakeStudioBackend::disconnect(vss::link_id id)
{
    const std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (const auto error = take_error())
        return *error;
    const auto it =
        std::find_if(links_.begin(), links_.end(),
                     [id](const link_view& view) { return view.id == id; });
    if (it == links_.end())
        return vss::make_error_code(vss::errc::not_found);
    wiring_.remove(id);
    links_.erase(it);
    refresh();
    return {};
}

vss::result<void> FakeStudioBackend::add_target(vss::link_id link,
                                                vss::endpoint_id target)
{
    if (const auto error = take_error())
        return *error;
    link_view* view = find_link(link);
    if (view == nullptr)
        return vss::make_error_code(vss::errc::not_found);
    if (view->mode != vss::link_mode::duplex)
        return vss::make_error_code(vss::errc::unsupported);
    if (find_port(target) == nullptr)
        return vss::make_error_code(vss::errc::not_found);
    if (view->sources.isEmpty() || target == view->sources.first())
        return vss::make_error_code(vss::errc::invalid_argument);
    if (view->targets.contains(target))
        return vss::make_error_code(vss::errc::already_exists);
    view->targets.push_back(target);
    view->shape = link_shape::split;
    refresh();
    return {};
}

vss::result<void> FakeStudioBackend::remove_target(vss::link_id link,
                                                   vss::endpoint_id target)
{
    if (const auto error = take_error())
        return *error;
    link_view* view = find_link(link);
    if (view == nullptr)
        return vss::make_error_code(vss::errc::not_found);
    if (view->mode != vss::link_mode::duplex)
        return vss::make_error_code(vss::errc::unsupported);
    if (find_port(target) == nullptr)
        return vss::make_error_code(vss::errc::not_found);
    if (view->sources.isEmpty() || target == view->sources.first())
        return vss::make_error_code(vss::errc::invalid_argument);
    const qsizetype at = view->targets.indexOf(target);
    if (at < 0)
        return vss::make_error_code(vss::errc::not_found);
    if (view->targets.size() == 1)
        return vss::make_error_code(vss::errc::invalid_argument);
    view->targets.remove(at);
    if (view->owner == target)
        view->owner = 0;
    refresh();
    return {};
}

vss::result<void> FakeStudioBackend::add_source(vss::link_id link,
                                                vss::endpoint_id source)
{
    if (const auto error = take_error())
        return *error;
    link_view* view = find_link(link);
    if (view == nullptr)
        return vss::make_error_code(vss::errc::not_found);
    if (view->mode != vss::link_mode::one_way)
        return vss::make_error_code(vss::errc::unsupported);
    if (find_port(source) == nullptr)
        return vss::make_error_code(vss::errc::not_found);
    if (view->targets.contains(source))
        return vss::make_error_code(vss::errc::invalid_argument);
    if (view->sources.contains(source))
        return vss::make_error_code(vss::errc::already_exists);
    view->sources.push_back(source);
    set_one_way_shape(*view);
    refresh();
    return {};
}

vss::result<void> FakeStudioBackend::remove_source(vss::link_id link,
                                                   vss::endpoint_id source)
{
    if (const auto error = take_error())
        return *error;
    link_view* view = find_link(link);
    if (view == nullptr)
        return vss::make_error_code(vss::errc::not_found);
    if (view->mode != vss::link_mode::one_way)
        return vss::make_error_code(vss::errc::unsupported);
    const qsizetype at = view->sources.indexOf(source);
    if (at < 0)
        return vss::make_error_code(vss::errc::not_found);
    if (view->sources.size() == 1)
        return vss::make_error_code(vss::errc::invalid_argument);
    view->sources.remove(at);
    if (view->owner == source)
        view->owner = 0;
    set_one_way_shape(*view);
    refresh();
    return {};
}

vss::result<void> FakeStudioBackend::add_member(vss::link_id link,
                                                vss::endpoint_id member)
{
    if (const auto error = take_error())
        return *error;
    link_view* view = find_link(link);
    if (view == nullptr)
        return vss::make_error_code(vss::errc::not_found);
    if (view->mode != vss::link_mode::bus)
        return vss::make_error_code(vss::errc::unsupported);
    if (find_port(member) == nullptr)
        return vss::make_error_code(vss::errc::not_found);
    for (const link_view& other : links_)
    {
        if (other.shape == link_shape::bus && other.sources.contains(member))
            return vss::make_error_code(vss::errc::already_exists);
    }
    if (static_cast<std::size_t>(view->sources.size()) >= vss::max_bus_members)
        return vss::make_error_code(vss::errc::invalid_argument);
    view->sources.push_back(member);
    refresh();
    return {};
}

vss::result<void> FakeStudioBackend::remove_member(vss::link_id link,
                                                   vss::endpoint_id member)
{
    if (const auto error = take_error())
        return *error;
    link_view* view = find_link(link);
    if (view == nullptr)
        return vss::make_error_code(vss::errc::not_found);
    if (view->mode != vss::link_mode::bus)
        return vss::make_error_code(vss::errc::unsupported);
    const qsizetype at = view->sources.indexOf(member);
    if (at < 0)
        return vss::make_error_code(vss::errc::not_found);
    if (view->sources.size() <= 2)
        return vss::make_error_code(vss::errc::invalid_argument);
    view->sources.remove(at);
    refresh();
    return {};
}

vss::result<void>
FakeStudioBackend::set_link_options(vss::link_id id,
                                    const vss::link_options& options)
{
    if (const auto error = take_error())
        return *error;
    // The same rules as the engine, in the same order.
    if (!vss::valid_latency(options) ||
        !vss::valid_half_duplex(options.half_duplex) ||
        !vss::valid_wire_timing(options.wire_timing))
        return vss::make_error_code(vss::errc::invalid_argument);
    link_view* view = find_link(id);
    if (view == nullptr)
        return vss::make_error_code(vss::errc::not_found);
    // Only a monitor chooses which bytes it copies, as in the engine.
    if (view->shape != link_shape::monitor &&
        options.direction != vss::monitor_direction::both)
        return vss::make_error_code(vss::errc::unsupported);
    const bool bus = view->mode == vss::link_mode::bus;
    if (bus && options.policy != vss::merge_policy::interleave)
        return vss::make_error_code(vss::errc::unsupported);
    // A bus has a wire of its own.
    if (bus && options.wire_timing.enabled)
        return vss::make_error_code(vss::errc::unsupported);
    // Only a bus has a half-duplex line, and only where the backend has it.
    if (options.half_duplex.enabled && (!bus || !caps_.half_duplex_bus))
        return vss::make_error_code(vss::errc::unsupported);

    vss::link_options next = options;
    if (bus)
    {
        // A bus has no modem lines to switch or wire.
        next.emulate_modem_lines = false;
        next.wiring = view->options.wiring;
    }
    // A link that interleaves has no owner to name.
    if (view->options.policy == vss::merge_policy::owner &&
        next.policy != vss::merge_policy::owner)
        view->owner = 0;
    view->options = next;
    // A one-way link with one source is a monitor while it carries no lines.
    if (view->mode == vss::link_mode::one_way && view->sources.size() == 1)
    {
        view->shape = next.emulate_modem_lines ? link_shape::one_way
                                               : link_shape::monitor;
    }
    refresh();
    return {};
}

vss::result<void> FakeStudioBackend::set_owner(vss::link_id id,
                                               vss::endpoint_id owner)
{
    if (const auto error = take_error())
        return *error;
    link_view* view = find_link(id);
    if (view == nullptr)
        return vss::make_error_code(vss::errc::not_found);
    if (view->mode == vss::link_mode::bus)
        return vss::make_error_code(vss::errc::unsupported);
    // Like the engine: on a duplex link the owner arbitrates the routes from
    // the targets back to the source, so it is a target; on a one-way link it
    // is one of the sources.
    const bool allowed = view->mode == vss::link_mode::duplex
                             ? view->targets.contains(owner)
                             : view->sources.contains(owner);
    if (!allowed)
        return vss::make_error_code(vss::errc::invalid_argument);
    view->owner = owner;
    refresh();
    return {};
}

vss::result<void> FakeStudioBackend::release_owner(vss::link_id id)
{
    if (const auto error = take_error())
        return *error;
    link_view* view = find_link(id);
    if (view == nullptr)
        return vss::make_error_code(vss::errc::not_found);
    view->owner = 0;
    refresh();
    return {};
}

std::optional<line_wiring> FakeStudioBackend::link_wiring(vss::link_id id) const
{
    const auto it = wiring_.constFind(id);
    if (it == wiring_.constEnd())
        return std::nullopt;
    return it.value();
}

vss::result<void> FakeStudioBackend::set_link_wiring(vss::link_id id,
                                                     const line_wiring& wiring)
{
    if (const auto error = take_error())
        return *error;
    if (find_link(id) == nullptr)
        return vss::make_error_code(vss::errc::not_found);
    if (!caps_.line_matrix)
        return vss::make_error_code(vss::errc::unsupported);
    wiring_.insert(id, wiring);
    find_link(id)->options.wiring = to_modem_wiring(wiring);
    refresh();
    return {};
}

vss::result<vss::benchmark_result> FakeStudioBackend::run_benchmark(
    vss::endpoint_id /*from*/, vss::endpoint_id /*to*/,
    const vss::benchmark_options& options,
    const vss::benchmark_progress_handler& progress,
    const std::atomic<bool>* cancel)
{
    // Runs on a worker thread, so it reads no port or link: the outcome is
    // whatever `set_benchmark_outcome` said.
    if (!caps_.benchmark)
        return vss::make_error_code(vss::errc::unsupported);
    benchmark_seen_ = options;

    vss::benchmark_result result;
    result.expected = options.bytes;
    const std::uint64_t arriving =
        options.bytes > benchmark_lost_ ? options.bytes - benchmark_lost_ : 0;
    constexpr int kSteps = 10;
    for (int step = 1; step <= kSteps; ++step)
    {
        if (cancel != nullptr && cancel->load())
        {
            result.cancelled = true;
            return result;
        }
        std::this_thread::sleep_for(benchmark_duration_ / kSteps);
        result.sent = options.bytes * static_cast<std::uint64_t>(step) / kSteps;
        result.received = arriving * static_cast<std::uint64_t>(step) / kSteps;
        if (progress)
            progress({result.sent, result.received, options.bytes});
    }
    result.elapsed = benchmark_duration_ > std::chrono::milliseconds(0)
                         ? benchmark_duration_
                         : std::chrono::milliseconds(1000);
    result.complete = result.received >= result.sent;
    return result;
}

vss::result<void> FakeStudioBackend::set_echo(vss::endpoint_id id, bool on)
{
    if (const auto error = take_error())
        return *error;
    const port_view* view = find_port(id);
    if (view == nullptr)
        return vss::make_error_code(vss::errc::not_found);
    if (!caps_.fixture_echo || view->kind != vss::endpoint_kind::mock)
        return vss::make_error_code(vss::errc::unsupported);
    if (on && scripts_.contains(id))
        return vss::make_error_code(vss::errc::unsupported);
    std::erase(echoing_, id);
    if (on)
        echoing_.push_back(id);
    return {};
}

bool FakeStudioBackend::echo(vss::endpoint_id id) const
{
    return std::find(echoing_.begin(), echoing_.end(), id) != echoing_.end();
}

vss::result<void> FakeStudioBackend::set_port_script(vss::endpoint_id id,
                                                     const QString& script)
{
    if (const auto error = take_error())
        return *error;
    if (find_port(id) == nullptr)
        return vss::make_error_code(vss::errc::not_found);
    if (!caps_.port_scripts || (!script.isEmpty() && echo(id)))
        return vss::make_error_code(vss::errc::unsupported);
    if (script.isEmpty())
    {
        static_cast<void>(scripts_.erase(id));
        return {};
    }
    const std::string text = script.toStdString();
    if (const auto read = vss::parse_responder_script(text); !read)
        return read.error();
    const auto compact = vss::config::format_port_script(text);
    if (!compact)
        return compact.error();
    scripts_[id] = *compact;
    return {};
}

QString FakeStudioBackend::port_script(vss::endpoint_id id) const
{
    const auto it = scripts_.find(id);
    return it == scripts_.end() ? QString()
                                : QString::fromStdString(it->second);
}

std::optional<vss::port_script_counts>
FakeStudioBackend::port_script_stats(vss::endpoint_id id) const
{
    if (!scripts_.contains(id))
        return std::nullopt;
    return vss::port_script_counts{};
}

vss::result<void> FakeStudioBackend::send_break(vss::endpoint_id id,
                                                int length_us)
{
    if (const auto error = take_error())
        return *error;
    port_view* view = find_port(id);
    if (view == nullptr)
        return vss::make_error_code(vss::errc::not_found);
    if (length_us < 1 || length_us > 10'000'000)
        return vss::make_error_code(vss::errc::invalid_argument);
    if (!view->can_send_break && view->kind != vss::endpoint_kind::mock)
        return vss::make_error_code(vss::errc::unsupported);
    breaks_sent_.emplace_back(id, length_us);
    view->stats.breaks_tx += 1;
    view->stats.last_activity = vss::clock_type::now();
    refresh();
    return {};
}

void FakeStudioBackend::set_can_send_break(vss::endpoint_id id, bool can)
{
    if (port_view* view = find_port(id); view != nullptr)
    {
        view->can_send_break = can;
        refresh();
    }
}

vss::result<void> FakeStudioBackend::inject_fault(vss::endpoint_id id,
                                                  vss::fault_kind fault)
{
    if (const auto error = take_error())
        return *error;
    port_view* view = find_port(id);
    if (view == nullptr)
        return vss::make_error_code(vss::errc::not_found);
    if (caps_.driver_faults && view->driver_port &&
        view->kind != vss::endpoint_kind::mock)
    {
        // A fault is raised at the program on the port; the port keeps
        // running and no error event follows.  A hang-up drops the carrier
        // and the ready line, and a disconnect takes the port from the
        // program.
        injected_.push_back(fault);
        if (fault == vss::fault_kind::hangup)
        {
            view->lines.set(vss::control_line::dcd, false);
            view->lines.set(vss::control_line::dsr, false);
            Q_EMIT lines_changed(id);
            refresh();
        }
        else if (fault == vss::fault_kind::disconnect)
        {
            holders_.remove(id);
            view->peer = peer_state::not_open;
            refresh();
        }
        return {};
    }
    if (!caps_.faults || view->kind != vss::endpoint_kind::mock)
        return vss::make_error_code(vss::errc::unsupported);
    // The engine stops the endpoint on the next read; the fake does so at once.
    injected_.push_back(fault);
    view->state = vss::endpoint_state::failed;
    view->open = false;
    refresh();
    return {};
}

vss::result<void> FakeStudioBackend::send(vss::endpoint_id id,
                                          const QByteArray& data)
{
    if (const auto error = take_error())
        return *error;
    port_view* view = find_port(id);
    if (view == nullptr)
        return vss::make_error_code(vss::errc::not_found);
    if (!view->open)
        return vss::make_error_code(vss::errc::not_open);
    sent_.push_back(data);
    sent_to_.push_back(id);
    view->stats.bytes_tx += static_cast<std::uint64_t>(data.size());
    view->stats.last_activity = vss::clock_type::now();
    traffic_view record;
    record.endpoint = id;
    record.name = view->name;
    record.direction = vss::data_direction::tx;
    record.data = data;
    record.when = view->stats.last_activity;
    traffic_.push_back(std::move(record));
    refresh();
    return {};
}

vss::result<void> FakeStudioBackend::set_line(vss::endpoint_id id,
                                              vss::control_line line,
                                              bool state)
{
    if (const auto error = take_error())
        return *error;
    port_view* view = find_port(id);
    if (view == nullptr)
        return vss::make_error_code(vss::errc::not_found);
    if (!view->supports_control_lines)
        return vss::make_error_code(vss::errc::unsupported);
    view->lines.set(line, state);
    Q_EMIT lines_changed(id);
    refresh();
    return {};
}

void FakeStudioBackend::refresh_lines(vss::endpoint_id id)
{
    if (find_port(id) != nullptr)
        Q_EMIT lines_changed(id);
}

// The setup as a file would hold it: what the window saves, and what a test
// reads to see what the fake made.  The fake keeps its ports and links as
// views with ids, while a file names places, so every id here is turned back
// into a name and every choice into the word the file uses.
vss::config::document FakeStudioBackend::snapshot() const
{
    const std::lock_guard<std::recursive_mutex> lock(mutex_);
    vss::config::document document;
    document.name = "fake";

    // Each port: its name, its serial settings, and the word for what it is.
    for (const auto& view : ports_)
    {
        vss::config::port_entry entry;
        entry.name = view.name.toStdString();
        entry.serial = view.serial;
        if (const auto script = scripts_.find(view.id);
            script != scripts_.end())
            entry.script = script->second;
        // Where the address goes depends on the kind, as it does in the file:
        // a virtual port says whether it is a loopback pair, a mock names what
        // it is made to be, and the rest give a URI.
        switch (view.kind)
        {
        case vss::endpoint_kind::virtual_port:
            entry.kind = "virtual";
            entry.virtual_kind =
                view.path.startsWith(QStringLiteral("loopback:")) ? "loopback"
                                                                  : "auto";
            break;
        case vss::endpoint_kind::mock:
            entry.kind = "mock";
            entry.mock_target = view.path.toStdString();
            break;
        case vss::endpoint_kind::physical:
            entry.kind = "physical";
            entry.uri = view.path.toStdString();
            break;
        case vss::endpoint_kind::tcp:
            entry.kind = "tcp";
            entry.uri = view.path.toStdString();
            break;
        case vss::endpoint_kind::udp:
            entry.kind = "udp";
            entry.uri = view.path.toStdString();
            break;
        case vss::endpoint_kind::rfc2217:
            entry.kind = "rfc2217";
            entry.uri = view.path.toStdString();
            break;
        }
        document.ports.push_back(std::move(entry));
    }

    // Each link: the word for its shape, then its ends by name.  An id whose
    // port has gone is left out, because the view kept the id and the port did
    // not.
    for (const auto& view : links_)
    {
        vss::config::link_entry entry;
        // The shape the fake holds a link in is the mode the file holds it in,
        // under the file's name.
        switch (view.shape)
        {
        case link_shape::two_way:
            entry.mode = "duplex";
            break;
        case link_shape::split:
            entry.mode = "split";
            break;
        case link_shape::join:
            entry.mode = "join";
            break;
        case link_shape::one_way:
            entry.mode = "redirect";
            break;
        case link_shape::monitor:
            entry.mode = "monitor";
            break;
        case link_shape::bus:
            entry.mode = "bus";
            break;
        }
        // Everyone on a bus is a member; every other shape has sources and
        // targets.
        for (const vss::endpoint_id id : view.sources)
        {
            for (const auto& candidate : ports_)
            {
                if (candidate.id == id)
                {
                    (view.shape == link_shape::bus ? entry.members
                                                   : entry.sources)
                        .push_back(candidate.name.toStdString());
                }
            }
        }
        for (const vss::endpoint_id id : view.targets)
        {
            for (const auto& candidate : ports_)
            {
                if (candidate.id == id)
                    entry.targets.push_back(candidate.name.toStdString());
            }
        }
        // What the link was set with, in the file's words.  Only a bus has a
        // half-duplex line, and only the others have their wire timing, so one
        // of the two is written and the other is left out.
        entry.emulate_modem_lines = view.options.emulate_modem_lines;
        entry.policy = view.options.policy;
        entry.direction = view.options.direction;
        entry.delay_ms = view.options.delay_ms;
        entry.jitter_ms = view.options.jitter_ms;
        if (view.shape == link_shape::bus)
            entry.half_duplex = view.options.half_duplex;
        else
            entry.wire_timing = view.options.wire_timing;
        if (view.shape != link_shape::bus && entry.emulate_modem_lines)
            entry.wiring = view.options.wiring;
        document.links.push_back(std::move(entry));
    }
    // What a plugin provides at a port is kept beside the port, as the engine
    // keeps it, and goes back into the entry of that name here; a record whose
    // port has gone is dropped with it.
    apply_recorded_plugins(document, port_plugins_);
    document.window = window_notes_;
    return document;
}

vss::config::window_notes FakeStudioBackend::window_notes() const
{
    const std::lock_guard<std::recursive_mutex> lock(mutex_);
    return window_notes_;
}

vss::result<void>
FakeStudioBackend::set_window_notes(const vss::config::window_notes& notes)
{
    const std::lock_guard<std::recursive_mutex> lock(mutex_);
    const auto known = [this](const std::string& name)
    {
        return std::any_of(ports_.begin(), ports_.end(),
                           [&name](const port_view& port)
                           { return port.name.toStdString() == name; });
    };
    window_notes_ = notes;
    std::erase_if(window_notes_.diagram,
                  [&known](const auto& place) { return !known(place.port); });
    std::erase_if(window_notes_.jobs,
                  [&known](const auto& job) { return !known(job.port); });
    return {};
}

void FakeStudioBackend::set_port_plugins(
    const QString& name,
    const std::vector<vss::config::plugin_binding>& plugins)
{
    const std::lock_guard<std::recursive_mutex> lock(mutex_);
    const std::string key = name.toStdString();
    if (plugins.empty())
    {
        static_cast<void>(port_plugins_.erase(key));
        return;
    }
    port_plugins_[key] = plugins;
}

vss::result<void>
FakeStudioBackend::apply(const vss::config::document& document, bool)
{
    return build_document(document, true);
}

vss::result<void>
FakeStudioBackend::replace(const vss::config::document& document)
{
    return build_document(document, false);
}

vss::result<void>
FakeStudioBackend::build_document(const vss::config::document& document,
                                  bool additive)
{
    if (create_delay_.count() > 0)
        std::this_thread::sleep_for(create_delay_);
    const std::lock_guard<std::recursive_mutex> lock(mutex_);
    // Fail first if a test queued an error, then reject an invalid document.
    // Nothing is changed until the whole document has been built.
    if (const auto error = take_error())
    {
        if (!additive && !lose_on_failed_replace_.isEmpty())
        {
            const auto lost = std::find_if(
                ports_.begin(), ports_.end(), [this](const port_view& view)
                { return view.name == lose_on_failed_replace_; });
            if (lost != ports_.end())
                static_cast<void>(remove_port(lost->id));
        }
        if (!additive && remake_link_on_failed_replace_ && !links_.empty())
        {
            link_view remade = links_.front();
            links_.erase(links_.begin());
            remade.id = next_link_++;
            links_.push_back(std::move(remade));
            // As the engine's rebuild does on the worker thread, before the
            // window learns that the call failed.
            refresh();
        }
        return *error;
    }
    if (const vss::error_code invalid = vss::config::validate(document))
        return invalid;

    // Build the new ports and links on the side.  names maps each port name
    // in the document to the id it was given, for resolving links.  Adding
    // goes on from what is there, as the engine does.  Replacing starts
    // again, but keeps a port that is the same as one of the document's, as
    // the engine does, and no id is used twice.
    std::vector<port_view> next_ports;
    std::vector<link_view> next_links;
    if (additive)
    {
        next_ports = ports_;
        next_links = links_;
    }
    std::vector<std::pair<std::string, vss::endpoint_id>> names;
    vss::endpoint_id next_port = next_port_;

    // Ports: every new port starts open.  Only a raw tcp or udp bridge has no
    // line to drive: a mock port holds its own DTR and RTS, as the engine says.
    std::vector<bool> reused(ports_.size(), false);
    for (const auto& entry : document.ports)
    {
        if (!additive)
        {
            const auto same = std::find_if(
                ports_.begin(), ports_.end(),
                [&](const port_view& view)
                {
                    const auto index =
                        static_cast<std::size_t>(&view - ports_.data());
                    return !reused[index] && port_is_entry(view, entry);
                });
            if (same != ports_.end())
            {
                reused[static_cast<std::size_t>(same - ports_.begin())] = true;
                names.emplace_back(entry.name, same->id);
                next_ports.push_back(*same);
                continue;
            }
        }
        port_view view;
        view.id = next_port++;
        view.name = QString::fromStdString(entry.name);
        if (additive)
        {
            // A name that is taken gets a number, as in the engine.
            const auto taken = [&next_ports](const QString& candidate)
            {
                return std::any_of(next_ports.begin(), next_ports.end(),
                                   [&candidate](const port_view& other)
                                   { return other.name == candidate; });
            };
            const QString base = view.name;
            for (int suffix = 2; taken(view.name); ++suffix)
                view.name = QStringLiteral("%1-%2").arg(base).arg(suffix);
        }
        view.serial = entry.serial;
        view.state = vss::endpoint_state::open;
        view.open = true;
        view.supports_control_lines =
            entry.kind != "tcp" && entry.kind != "udp";
        // The path shown depends on the kind: a loopback exists only inside
        // Studio, and a mock port is shown by its target.
        if (entry.kind == "virtual")
        {
            view.kind = vss::endpoint_kind::virtual_port;
            view.studio_only = entry.virtual_kind == "loopback";
            view.path = view.studio_only
                            ? QStringLiteral("loopback:%1").arg(view.name)
                            : QStringLiteral("auto:%1").arg(view.name);
        }
        else if (entry.kind == "mock")
        {
            view.kind = vss::endpoint_kind::mock;
            view.path = QString::fromStdString(entry.mock_target);
            view.studio_only = true;
        }
        else
        {
            // Physical and network ports use their uri as the path; the
            // kind comes from the document's kind name.
            view.path = QString::fromStdString(entry.uri);
            const auto kind = vss::config::to_endpoint_kind(entry.kind);
            if (!kind)
                return kind.error();
            view.kind = *kind;
        }
        names.emplace_back(entry.name, view.id);
        if (!entry.script.empty())
            scripts_[view.id] = entry.script;
        next_ports.push_back(std::move(view));
    }

    // As the studio does for a setup it applied: the plugin bindings of the
    // document go with the ports they name, and a port made in any other way
    // has none.  The fake keeps them so that `snapshot` writes them back.
    if (!additive)
        port_plugins_.clear();
    for (std::size_t index = 0; index < document.ports.size(); ++index)
    {
        const std::size_t slot =
            additive ? static_cast<std::size_t>(ports_.size()) + index : index;
        const std::string key = next_ports[slot].name.toStdString();
        static_cast<void>(port_plugins_.erase(key));
        if (!document.ports[index].plugins.empty())
            port_plugins_[key] = document.ports[index].plugins;
    }

    // Links: with ports looked up by name.  A name that no
    // port has is a config error.
    vss::link_id next_link = next_link_;
    for (const auto& entry : document.links)
    {
        const auto resolve =
            [&names](const std::string& name) -> std::optional<vss::endpoint_id>
        {
            for (const auto& [candidate, id] : names)
            {
                if (candidate == name)
                    return id;
            }
            return std::nullopt;
        };

        link_view view;
        view.id = next_link++;
        view.options.emulate_modem_lines = entry.emulate_modem_lines;
        view.options.policy = entry.policy;
        view.options.direction = entry.direction;
        view.options.delay_ms = entry.delay_ms;
        view.options.jitter_ms = entry.jitter_ms;
        view.options.wire_timing = entry.wire_timing;
        view.options.wiring = entry.wiring;
        // Map the document's mode name to a shape.  Any other mode is
        // one-way.  A bus needs a backend that supports shared buses.
        if (entry.mode == "duplex")
            view.shape = link_shape::two_way;
        else if (entry.mode == "split")
            view.shape = link_shape::split;
        else if (entry.mode == "join")
            view.shape = link_shape::join;
        else if (entry.mode == "monitor")
            view.shape = link_shape::monitor;
        else if (entry.mode == "bus")
        {
            if (!caps_.shared_bus)
                return vss::make_error_code(vss::errc::unsupported);
            if (entry.half_duplex.enabled && !caps_.half_duplex_bus)
                return vss::make_error_code(vss::errc::unsupported);
            view.shape = link_shape::bus;
            view.options.half_duplex = entry.half_duplex;
        }
        else
            view.shape = link_shape::one_way;
        // Derive the direction of data flow from the shape: join, one-way
        // and monitor links run one way and the rest are duplex.
        view.mode = view.shape == link_shape::bus ? vss::link_mode::bus
                    : view.shape == link_shape::join ||
                            view.shape == link_shape::one_way ||
                            view.shape == link_shape::monitor
                        ? vss::link_mode::one_way
                        : vss::link_mode::duplex;

        // The members of a bus are stored as sources, since a bus has no
        // separate targets.
        for (const auto& name : entry.members)
        {
            const auto id = resolve(name);
            if (!id)
                return vss::make_error_code(vss::errc::config_error);
            view.sources.push_back(*id);
        }

        for (const auto& name : entry.sources)
        {
            const auto id = resolve(name);
            if (!id)
                return vss::make_error_code(vss::errc::config_error);
            view.sources.push_back(*id);
        }
        for (const auto& name : entry.targets)
        {
            const auto id = resolve(name);
            if (!id)
                return vss::make_error_code(vss::errc::config_error);
            view.targets.push_back(*id);
        }
        next_links.push_back(std::move(view));
    }

    // Success: change the state in one step, so a failure above leaves it
    // untouched.  When replacing, the old wiring belongs to the old links, so
    // drop it.
    ports_ = std::move(next_ports);
    links_ = std::move(next_links);
    if (!additive)
    {
        wiring_.clear();
        window_notes_ = document.window;
    }
    for (const auto& link : links_)
    {
        if (link.options.wiring != vss::modem_wiring{})
            wiring_.insert(link.id, to_line_wiring(link.options.wiring));
    }
    next_port_ = next_port;
    next_link_ = next_link;
    refresh();
    return {};
}

vss::result<share_view> FakeStudioBackend::share_serial(const QString& uri,
                                                        int listeners)
{
    const std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (listeners < 1 || listeners > 64)
        return vss::make_error_code(vss::errc::invalid_argument);
    if (const auto error = take_error())
        return *error;

    const auto source = attach_serial(QStringLiteral("shared"), uri,
                                      vss::serial_settings{}, true);
    if (!source)
        return source.error();

    std::vector<vss::endpoint_id> created;
    for (int index = 0; index < listeners; ++index)
    {
        if (share_failure_ && share_failure_->first == index)
        {
            const vss::error_code error = share_failure_->second;
            share_failure_.reset();
            for (const vss::endpoint_id id : created)
                static_cast<void>(remove_port(id));
            static_cast<void>(remove_port(*source));
            return error;
        }
        const QString name = QStringLiteral("listener-%1").arg(index + 1);
        std::optional<vss::endpoint_id> listener;
        if (free_pairs_ < 0 || index < free_pairs_)
        {
            // Mirror a Windows auto port: open one end of a free driver pair
            // and advertise the other.
            port_view view;
            view.id = next_port_++;
            view.name = unique_name(name);
            view.kind = vss::endpoint_kind::virtual_port;
            view.state = vss::endpoint_state::open;
            view.open = true;
            view.supports_control_lines = true;
            view.path = QStringLiteral("COM%1").arg(next_com_number_++);
            view.description = QStringLiteral("Virtual port %1").arg(view.name);
            listener = view.id;
            ports_.push_back(std::move(view));
        }
        else
        {
            const auto made = create_virtual_port(
                name, vss::virtual_port_kind::loopback, true);
            if (!made)
            {
                for (const vss::endpoint_id id : created)
                    static_cast<void>(remove_port(id));
                static_cast<void>(remove_port(*source));
                return made.error();
            }
            listener = *made;
        }
        created.push_back(*listener);
    }

    const auto link = split(*source, created, vss::link_options{});
    if (!link)
    {
        for (const vss::endpoint_id id : created)
            static_cast<void>(remove_port(id));
        static_cast<void>(remove_port(*source));
        return link.error();
    }

    share_view view;
    view.source = *source;
    view.link = *link;
    view.listeners.reserve(static_cast<qsizetype>(created.size()));
    for (const vss::endpoint_id id : created)
        view.listeners.push_back(id);
    return view;
}

vss::result<void> FakeStudioBackend::check_listen_free(const QString& uri,
                                                       vss::endpoint_id ignore,
                                                       bool) const
{
    const std::lock_guard<std::recursive_mutex> lock(mutex_);
    for (const port_view& view : ports_)
    {
        if (view.id != ignore &&
            vss::listen_uris_overlap(view.path.toStdString(),
                                     uri.toStdString()))
            return boost::system::errc::make_error_code(
                boost::system::errc::address_in_use);
    }
    return {};
}

vss::result<network_attach_view>
FakeStudioBackend::attach_network(vss::endpoint_id existing,
                                  const QString& name, const QString& uri,
                                  bool keep_trying)
{
    network_attach_view view;
    if (existing == 0)
    {
        const auto made =
            create_virtual_port(name, vss::virtual_port_kind::loopback, true);
        if (!made)
            return made.error();
        existing = *made;
        view.created = *made;
    }
    else if (!port(existing))
    {
        return vss::make_error_code(vss::errc::not_found);
    }
    const auto undo = [this, &view]
    {
        if (view.created != 0)
            static_cast<void>(remove_port(view.created));
    };

    if (const auto taken = check_listen_free(uri, 0, false); !taken)
    {
        undo();
        return taken.error();
    }
    // A test makes the next client refuse with `fail_next`; with `keep_trying`
    // it is made anyway and waits.
    const auto refused = take_error();
    if (refused && !keep_trying)
    {
        undo();
        return *refused;
    }
    auto added = attach_serial(name, uri, vss::serial_settings{}, true);
    if (!added)
    {
        undo();
        return added.error();
    }
    view.port = *added;
    view.waiting = refused.has_value();
    const auto link = connect_ports(existing, view.port, vss::link_options{});
    if (!link)
    {
        static_cast<void>(remove_port(view.port));
        undo();
        return link.error();
    }
    view.link = *link;
    return view;
}

vss::result<network_attach_view>
FakeStudioBackend::attach_network_alone(const QString& name, const QString& uri,
                                        const vss::serial_settings& settings,
                                        bool keep_trying)
{
    if (const auto taken = check_listen_free(uri, 0, false); !taken)
        return taken.error();
    network_attach_view view;
    // A test makes the next client refuse with `fail_next`; with `keep_trying`
    // it is made anyway and waits.
    const auto refused = take_error();
    if (refused && !keep_trying)
        return *refused;
    const auto added = attach_serial(name, uri, settings, true);
    if (!added)
        return added.error();
    view.port = *added;
    view.waiting = refused.has_value();
    return view;
}

vss::result<void> FakeStudioBackend::set_network_address(vss::endpoint_id id,
                                                         const QString& uri,
                                                         bool)
{
    if (const auto error = take_error())
        return *error;
    const std::lock_guard<std::recursive_mutex> lock(mutex_);
    const auto it =
        std::find_if(ports_.begin(), ports_.end(),
                     [id](const port_view& view) { return view.id == id; });
    if (it == ports_.end())
        return vss::make_error_code(vss::errc::not_found);
    if (it->kind != vss::endpoint_kind::tcp &&
        it->kind != vss::endpoint_kind::udp &&
        it->kind != vss::endpoint_kind::rfc2217)
        return vss::make_error_code(vss::errc::unsupported);
    if (const auto taken = check_listen_free(uri, id, false); !taken)
        return taken.error();
    it->path = uri;
    it->description = uri;
    it->kind = kind_for_uri(uri);
    refresh();
    return {};
}

vss::result<vss::link_id> FakeStudioBackend::bridge(const QString& from_uri,
                                                    const QString& to_uri,
                                                    bool follow_program)
{
    if (const auto error = take_error())
        return *error;

    vss::serial_settings device;
    device.follow_program = follow_program;
    const auto from =
        attach_serial(QStringLiteral("bridge-a"), from_uri, device, true);
    if (!from)
        return from.error();
    const auto to = attach_serial(QStringLiteral("bridge-b"), to_uri,
                                  vss::serial_settings{}, true);
    if (!to)
    {
        static_cast<void>(remove_port(*from));
        return to.error();
    }
    const auto link = connect_ports(*from, *to, vss::link_options{});
    if (!link)
    {
        static_cast<void>(remove_port(*from));
        static_cast<void>(remove_port(*to));
        return link.error();
    }
    return *link;
}

vss::result<void> FakeStudioBackend::create_com0com_pair()
{
    if (const auto error = take_error())
        return *error;

    int next_pair = 0;
    int highest_com = 0;
    for (const auto& device : devices_)
    {
        if (device.com0com && device.com0com_pair >= 0)
            next_pair = std::max(next_pair, device.com0com_pair + 1);
        const QString path = device.path;
        if (path.startsWith(QStringLiteral("COM"), Qt::CaseInsensitive))
        {
            bool ok = false;
            const int number = path.mid(3).toInt(&ok);
            if (ok)
                highest_com = std::max(highest_com, number);
        }
    }
    next_com_number_ = std::max(next_com_number_, highest_com + 1);

    device_view first;
    first.path = QStringLiteral("COM%1").arg(next_com_number_++);
    first.description = QStringLiteral("com0com pair end");
    first.virtual_device = true;
    first.com0com = true;
    first.com0com_pair = next_pair;
    first.com0com_side = QStringLiteral("A");
    devices_.push_back(first);

    device_view second;
    second.path = QStringLiteral("COM%1").arg(next_com_number_++);
    second.description = QStringLiteral("com0com pair end");
    second.virtual_device = true;
    second.com0com = true;
    second.com0com_pair = next_pair;
    second.com0com_side = QStringLiteral("B");
    devices_.push_back(second);

    facts_.com0com_found = true;
    facts_.com0com_pairs += 1;
    return {};
}

void FakeStudioBackend::add_port_dropped(vss::endpoint_id id,
                                         std::uint64_t bytes)
{
    if (port_view* view = find_port(id))
        view->stats.dropped += bytes;
    Q_EMIT stats_changed();
}

void FakeStudioBackend::set_port_delay(
    vss::endpoint_id id, std::optional<std::chrono::microseconds> delay)
{
    if (port_view* view = find_port(id))
        view->stats.worst_delay = delay;
    Q_EMIT stats_changed();
}

void FakeStudioBackend::add_link_dropped(vss::link_id id, std::uint64_t bytes)
{
    if (link_view* view = find_link(id))
        view->stats.dropped += bytes;
    Q_EMIT stats_changed();
}

void FakeStudioBackend::refresh()
{
    // A job on a worker thread makes ports too; the signals are the GUI
    // thread's, like the engine adapter's.
    if (QThread::currentThread() != thread())
    {
        QMetaObject::invokeMethod(
            this, [this] { refresh(); }, Qt::QueuedConnection);
        return;
    }
    Q_EMIT ports_changed();
    Q_EMIT links_changed();
}

void FakeStudioBackend::set_refresh_interval(int milliseconds)
{
    refresh_interval_ms_ = milliseconds;
}

void FakeStudioBackend::set_licence(licence_view view)
{
    licence_ = std::move(view);
    Q_EMIT licence_changed();
}

void FakeStudioBackend::set_import_result(licence_import_result result,
                                          std::optional<licence_view> then)
{
    import_result_ = std::move(result);
    licence_after_import_ = std::move(then);
}

licence_import_result FakeStudioBackend::import_licence(const QString& path)
{
    imported_paths_ << path;
    if (import_result_.outcome == licence_import_outcome::imported &&
        licence_after_import_)
        set_licence(*licence_after_import_);
    return import_result_;
}

bool FakeStudioBackend::remove_licence(const QString& file_name)
{
    removed_licences_ << file_name;
    const auto before = licence_.files.size();
    std::erase_if(
        licence_.files, [&](const licence_file_view& file)
        { return file.file_name == file_name && !file.machine_wide; });
    if (licence_.files.size() == before)
        return false;
    // The fake keeps no folders: with the file in use gone, what is left is
    // the Community edition unless the test sets another licence.
    const bool any_in_use =
        std::ranges::any_of(licence_.files, &licence_file_view::in_use);
    if (!any_in_use)
        licence_.status = vss::license::no_licence();
    Q_EMIT licence_changed();
    return true;
}

} // namespace vss::gui
