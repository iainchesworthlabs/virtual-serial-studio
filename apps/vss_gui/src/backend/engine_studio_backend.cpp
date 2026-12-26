//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "backend/engine_studio_backend.hpp"

#include "backend/com_numbers.hpp"
#include "backend/connection_text.hpp"
#include "backend/driver_versions.hpp"
#include "backend/event_bridge.hpp"
#include "backend/platform/com0com_platform.hpp"

#include <vss/core/profile.hpp>
#include <vss/ports/com0com.hpp>
#include <vss/ports/driver_setup.hpp>
#include <vss/ports/peer_open.hpp>
#include <vss/ports/permissions.hpp>
#include <vss/ports/process_control.hpp>
#include <vss/ports/serial_enumeration.hpp>
#include <vss/ports/vcom_driver.hpp>
#include <vss/studio/studio.hpp>
#include <vss/studio/studio_access.hpp>

#include <QMetaObject>
#include <QString>
#include <QThread>
#include <QTimer>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <mutex>
#include <thread>
#include <utility>

namespace vss::gui
{
namespace
{

QVector<vss::endpoint_id> to_vector(const std::vector<vss::endpoint_id>& ids)
{
    QVector<vss::endpoint_id> out;
    out.reserve(static_cast<qsizetype>(ids.size()));
    for (const vss::endpoint_id id : ids)
        out.push_back(id);
    return out;
}

peer_state to_peer_state(vss::peer_open_state state)
{
    switch (state)
    {
    case vss::peer_open_state::open:
        return peer_state::open;
    case vss::peer_open_state::not_open:
        return peer_state::not_open;
    case vss::peer_open_state::unknown:
        break;
    }
    return peer_state::unknown;
}

/// The number in a COM name such as `COM7`, or 0.
unsigned com_number_of(const std::string& name)
{
    if (name.size() < 4 || name.compare(0, 3, "COM") != 0)
        return 0;
    unsigned number = 0;
    for (std::size_t index = 3; index < name.size(); ++index)
    {
        if (name[index] < '0' || name[index] > '9' || number > 1000)
            return 0;
        number = number * 10 + static_cast<unsigned>(name[index] - '0');
    }
    return number;
}

/// Whether the Windows driver is installed.  The answer needs a walk of the
/// device list and the window asks about once a second, so it is looked at no
/// more often than every few seconds.
bool driver_installed()
{
    using clock = std::chrono::steady_clock;
    static std::mutex mutex;
    static clock::time_point checked{};
    static bool installed = false;

    const std::lock_guard lock(mutex);
    const auto now = clock::now();
    if (checked == clock::time_point{} ||
        now - checked > std::chrono::seconds(5))
    {
        installed = vss::driver_available();
        checked = now;
    }
    return installed;
}

port_view make_port(const vss::port_status& status)
{
    const vss::endpoint_info& info = status.info;
    port_view view;
    view.id = info.id;
    view.name = QString::fromStdString(info.name);
    view.path = QString::fromStdString(info.path);
    view.description = QString::fromStdString(info.description);
    view.kind = info.kind;
    view.state = info.state;
    view.serial = info.serial;
    view.lines = info.lines;
    view.stats = info.stats;
    view.supports_control_lines = info.supports_control_lines;
    view.open = info.open;
    view.can_send_break =
        info.can_show_break || info.kind == vss::endpoint_kind::mock;
    view.peer_format = info.peer_format;
    view.clients = info.clients;
    view.studio_only = info.kind == vss::endpoint_kind::mock ||
                       view.path.startsWith(QStringLiteral("loopback:"));
    // Only a pseudo terminal on a platform that can inspect other processes has
    // a definite answer.  Every other port stays unknown, and the GUI must
    // not claim what it cannot know.
    view.peer = to_peer_state(status.peer);
    if (status.driver_name)
    {
        view.driver_port = true;
        view.com_number = com_number_of(*status.driver_name);
    }
    if (status.stopped)
    {
        view.can_stop = true;
        view.stopped = *status.stopped;
        view.paused = status.paused;
    }
    return view;
}

link_view make_link(const vss::link_info& info)
{
    link_view view;
    view.id = info.id;
    view.mode = info.mode;
    view.options = info.options;
    view.sources = to_vector(info.sources);
    view.targets = to_vector(info.targets);
    view.owner = info.owner;
    view.stats = info.stats;

    if (info.mode == vss::link_mode::bus)
    {
        view.shape = link_shape::bus;
    }
    else if (info.mode == vss::link_mode::duplex)
    {
        view.shape = info.sources.size() == 1 && info.targets.size() == 1
                         ? link_shape::two_way
                         : link_shape::split;
    }
    else if (info.sources.size() > 1)
    {
        // Many sources are a join with or without modem lines; a tap on a
        // bus is a join without them.
        view.shape = link_shape::join;
    }
    else
    {
        view.shape = info.options.emulate_modem_lines ? link_shape::one_way
                                                      : link_shape::monitor;
    }
    return view;
}

/// Everything about a port except its traffic counters.
bool same_port_shape(const port_view& left, const port_view& right)
{
    return left.id == right.id && left.name == right.name &&
           left.path == right.path && left.description == right.description &&
           left.kind == right.kind && left.state == right.state &&
           left.serial == right.serial && left.lines == right.lines &&
           left.open == right.open &&
           left.can_send_break == right.can_send_break &&
           left.supports_control_lines == right.supports_control_lines &&
           left.studio_only == right.studio_only && left.peer == right.peer &&
           left.peer_format == right.peer_format &&
           left.clients == right.clients &&
           left.connection == right.connection &&
           left.can_stop == right.can_stop && left.stopped == right.stopped &&
           left.paused == right.paused &&
           left.waiting_for_device == right.waiting_for_device &&
           left.format_conflicts == right.format_conflicts &&
           left.driver_port == right.driver_port &&
           left.com_number == right.com_number;
}

bool same_port(const port_view& left, const port_view& right)
{
    return same_port_shape(left, right) &&
           left.stats.bytes_rx == right.stats.bytes_rx &&
           left.stats.bytes_tx == right.stats.bytes_tx &&
           left.stats.read_ops == right.stats.read_ops &&
           left.stats.write_ops == right.stats.write_ops &&
           left.stats.errors == right.stats.errors &&
           left.stats.dropped == right.stats.dropped &&
           left.stats.breaks_rx == right.stats.breaks_rx &&
           left.stats.breaks_tx == right.stats.breaks_tx &&
           left.stats.worst_delay == right.stats.worst_delay;
}

/// Everything about a link except its traffic counters.
bool same_link_shape(const link_view& left, const link_view& right)
{
    return left.id == right.id && left.shape == right.shape &&
           left.mode == right.mode &&
           left.options.policy == right.options.policy &&
           left.options.emulate_modem_lines ==
               right.options.emulate_modem_lines &&
           left.options.delay_ms == right.options.delay_ms &&
           left.options.jitter_ms == right.options.jitter_ms &&
           left.options.half_duplex == right.options.half_duplex &&
           left.options.wire_timing == right.options.wire_timing &&
           left.options.wiring == right.options.wiring &&
           left.sources == right.sources && left.targets == right.targets &&
           left.owner == right.owner;
}

bool same_link(const link_view& left, const link_view& right)
{
    return same_link_shape(left, right) &&
           left.stats.bytes == right.stats.bytes &&
           left.stats.messages == right.stats.messages &&
           left.stats.dropped == right.stats.dropped &&
           left.stats.collisions == right.stats.collisions &&
           left.stats.garbled == right.stats.garbled;
}

/// How often the traffic is handed to the window, for a refresh interval of
/// `refresh_ms`: five times in it, so rows of the Monitor arrive a few at a
/// time and not as a page at once, and at most 30 times a second, which is as
/// often as the Monitor takes them.
int traffic_interval(int refresh_ms)
{
    return std::max(refresh_ms / 5, 33);
}

QString platform_name()
{
#if defined(Q_OS_WIN)
    return QStringLiteral("windows");
#elif defined(Q_OS_MACOS)
    return QStringLiteral("macos");
#else
    return QStringLiteral("linux");
#endif
}

} // namespace

EngineStudioBackend::EngineStudioBackend(vss::studio& studio, QObject* parent)
    : EngineStudioBackend(vss::make_local_access(studio), parent)
{
}

EngineStudioBackend::EngineStudioBackend(
    std::unique_ptr<vss::studio_access> studio, QObject* parent)
    : StudioBackend(parent), studio_(std::move(studio)),
      bridge_(std::make_unique<EventBridge>(*studio_))
{
    connect(bridge_.get(), &EventBridge::batch_ready, this,
            [this](const event_batch& events)
            {
                VSS_PROFILE_ZONE("gui.backend.batch");
                for (const auto& event : events)
                {
                    if (event.kind == vss::event_kind::lines)
                        Q_EMIT lines_changed(event.endpoint);
                    note_failure(event);
                }
                {
                    VSS_PROFILE_ZONE("gui.backend.emit_batch_ready");
                    Q_EMIT batch_ready(events);
                }
                schedule_rebuild();
            });
    set_refresh_interval(refresh_ms_);
    bridge_->start();

    // Opening a pseudo terminal raises no engine event, so a program that
    // connects or goes away is noticed by looking again once a second.
    if (vss::peer_open_supported())
    {
        peer_timer_ = new QTimer(this);
        peer_timer_->setInterval(1000);
        connect(peer_timer_, &QTimer::timeout, this, [this] { rebuild(); });
        peer_timer_->start();
    }
    rebuild();
}

EngineStudioBackend::~EngineStudioBackend()
{
    bridge_->stop();
}

void EngineStudioBackend::note_engine_lost()
{
    away_.store(true);
    Q_EMIT engine_lost();
}

void EngineStudioBackend::set_background_agent(bool on)
{
    background_agent_ = on;
    if (on)
        static_cast<void>(studio_->set_device_reconnect(true));
}

void EngineStudioBackend::note_engine_back()
{
    const auto status = studio_->status();
    // It went again already, which is told as another loss.
    if (!status)
        return;
    // The ids of the new studio start again, so nothing kept by id holds.
    if (status->ports.empty())
    {
        const std::lock_guard lock(history_mutex_);
        histories_.clear();
        last_errors_.clear();
    }
    // A new agent starts without it.
    static_cast<void>(studio_->set_device_reconnect(true));
    Q_EMIT engine_back(status->ports.empty());
    away_.store(false);
    rebuild();
}

capabilities EngineStudioBackend::caps() const
{
    capabilities caps = capabilities{};
    caps.background_agent = background_agent_;
    caps.licences = licences_ != nullptr;
    caps.plugins = plugins_ != nullptr;
    // The plugin host takes the messages of a fixture for a plugin that
    // provides one, so such a type can stand in for a device at one of this
    // setup's ports.  A host that cannot says so, and the toolbox tile of the
    // type keeps its reason.
    caps.plugin_fixtures = plugins_ != nullptr && plugins_->fixture_supported();
    // Boost.VirtualSerial's network backends only connect. Waiting for other
    // computers is `vss_ports`' listen transport (`tcp-listen://`,
    // `udp-listen://` and `rfc2217-listen://`), which
    // `vss::studio::attach_serial` opens.
    caps.network_server = true;
    // `vss::studio::set_address` and `attach_waiting`.
    caps.network_edit = true;
    caps.network_waiting = true;
    // `vss::studio::connection` has the address, the retry state and the
    // reason of the last failed try.
    caps.network_status = true;
    // `vss::studio::stop_port` and `start_port`.
    caps.port_stop = true;
    // `vss::studio::pause_port` and `resume_port`; the setup file keeps it.
    caps.port_pause = true;
    // `vss::run_benchmark` is the core `vss_cli bench` uses, shared with the
    // GUI.
    caps.benchmark = studio_->can_benchmark();
    // `vss::studio::inject_fault` reaches the mock fixture behind a port.
    caps.faults = true;
    // `vss::studio::set_fixture_echo` sends every byte written to a fixture
    // back as if the device had sent it.
    caps.fixture_echo = true;
    // `vss::studio::set_port_script`; the setup file keeps the script.
    caps.port_scripts = true;
    // A pseudo terminal on Linux can be checked for a program that has it
    // open; every other port reads as unknown and the GUI says nothing.
    caps.peer_open = vss::peer_open_supported();
    caps.line_format = true;
    // The Studio driver takes a COM number when a port is made or afterwards,
    // and its revoke request takes a port back from a program.
    caps.com_numbers = driver_installed();
    caps.release_port = driver_installed();
    // `vss::raise_driver_line_error` asks the same driver to raise a line
    // error at the program that has a port open; a hang-up uses the port's
    // lines and a disconnect the revoke request.
    caps.driver_faults = driver_installed();
    caps.recreate_ports = true;
    // The window's Undo history reverses changes with exact inverse
    // operations (see `shell/undo_steps.cpp`), not by restoring a snapshot.
    caps.undo = true;
    // `vss::hub::set_link_wiring` holds the wires of every link.
    caps.line_matrix = true;
    // `vss::serial_settings::follow_program` of a real device.
    caps.follow_program = true;
    // `vss::hub::bus` is a shared multi-drop link, in the JSON as "bus".
    caps.shared_bus = true;
    // `vss::link_options::half_duplex` makes that bus a half-duplex line.
    caps.half_duplex_bus = true;
    // The JSON editor places a schema error on its line with a path index of
    // the text, and asks `vss::config::from_json` which field it refused.
    caps.json_positions = true;
    // `vss::studio::rename_port` renames the endpoint, the studio record
    // and a pseudo terminal's stable link together.
    caps.rename_port = true;
    // `vss::studio::reconfigure_port` gives a port new serial settings.
    caps.port_settings = true;
    caps.com0com_pair_creation =
        detail::platform_supports_com0com_pair_creation();
    // The rule is made by the elevated command-line helper; the platform must
    // have the step and be able to start a program through its own prompt.
    caps.firewall_rule = vss::permissions::can_manage_firewall_rules() &&
                         vss::permissions::can_run_elevated();
    caps.serial_group_step = vss::permissions::can_add_user_to_group();
    return caps;
}

vss::result<vss::benchmark_result> EngineStudioBackend::run_benchmark(
    vss::endpoint_id from, vss::endpoint_id to,
    const vss::benchmark_options& options,
    const vss::benchmark_progress_handler& progress,
    const std::atomic<bool>* cancel)
{
    // Runs on a worker thread.
    return studio_->run_benchmark(from, to, options, progress, cancel);
}

std::optional<line_wiring>
EngineStudioBackend::link_wiring(vss::link_id id) const
{
    const auto info = link(id);
    if (!info)
        return std::nullopt;
    return to_line_wiring(info->options.wiring);
}

vss::result<void>
EngineStudioBackend::set_link_wiring(vss::link_id id, const line_wiring& wiring)
{
    const auto changed = studio_->set_link_wiring(id, to_modem_wiring(wiring));
    if (!changed)
        return changed.error();
    rebuild();
    return {};
}

vss::result<void> EngineStudioBackend::inject_fault(vss::endpoint_id id,
                                                    vss::fault_kind fault)
{
    const auto injected = studio_->inject_fault(id, fault);
    const auto shown = port(id);
    if (!injected || !shown || !shown->driver_port)
        return injected;
    // On a driver port a hang-up moves lines and a disconnect takes the port
    // from its program; the window shows both without waiting for a poll.
    if (fault == vss::fault_kind::hangup)
        Q_EMIT lines_changed(id);
    else if (fault == vss::fault_kind::disconnect)
        rebuild();
    return injected;
}

vss::result<void> EngineStudioBackend::send_break(vss::endpoint_id id,
                                                  int length_us)
{
    return studio_->send_break(id, std::chrono::microseconds(length_us));
}

vss::result<void> EngineStudioBackend::set_echo(vss::endpoint_id id, bool on)
{
    return studio_->set_fixture_echo(id, on);
}

bool EngineStudioBackend::echo(vss::endpoint_id id) const
{
    return studio_->fixture_echo(id);
}

vss::result<void> EngineStudioBackend::set_port_script(vss::endpoint_id id,
                                                       const QString& script)
{
    const std::string text = script.toStdString();
    return studio_->set_port_script(id, vss::as_bytes(text));
}

QString EngineStudioBackend::port_script(vss::endpoint_id id) const
{
    return QString::fromStdString(vss::to_string(studio_->port_script(id)));
}

std::optional<vss::port_script_counts>
EngineStudioBackend::port_script_stats(vss::endpoint_id id) const
{
    return studio_->port_script_stats(id);
}

vss::result<vss::endpoint_id> EngineStudioBackend::create_virtual_port(
    const QString& name, vss::virtual_port_kind kind, bool capture)
{
    const auto created = create_port_with_com_number(name, kind, capture);
    if (!created)
        return created.error();
    rebuild();
    return *created;
}

vss::result<vss::endpoint_id> EngineStudioBackend::create_port_with_com_number(
    const QString& name, vss::virtual_port_kind kind, bool capture)
{
    const std::string port_name = name.toStdString();
    const bool driver_port = kind == vss::virtual_port_kind::pty ||
                             kind == vss::virtual_port_kind::windows_driver;
    if (!driver_port || !driver_installed())
        return studio_->create_virtual_port(port_name, kind, capture, 0);

    // Ask the driver for a number that is not COM1 or COM2 and is above every
    // port the computer already has, so a program that was set up for an
    // on-board port does not find ours, and a port here does not take the
    // number of one that is only unplugged.  Windows keeps names in its COM
    // name database that no list of ports shows; the driver refuses those with
    // `already_exists` and makes no port, so the next number is tried.
    std::vector<std::string> paths;
    for (const auto& device : vss::enumerate_serial_devices())
        paths.push_back(device.path);
    for (const auto& made : ports())
        paths.push_back(made.path.toStdString());
    const std::vector<unsigned> listed = com_numbers_in_use(paths);
    std::vector<unsigned> in_use = listed;
    // The names Windows keeps for ports that are not listed come first, so the
    // refusals below are the exception rather than the rule.
    std::vector<unsigned> kept;
    if (const auto reserved = vss::reserved_com_numbers())
        kept = *reserved;
    in_use.insert(in_use.end(), kept.begin(), kept.end());

    // A number this computer has had before is made in a fraction of a second;
    // a number it has never had takes Windows about 30 seconds to install.  So
    // a port gets a number it had before: first one this window freed a moment
    // ago, waiting for Windows to finish removing it (about 45 seconds), so
    // deleting COM17 and making a port again gives COM17; then the lowest kept
    // number the driver accepts.  Another device's number is refused in about a
    // tenth of a second.  This runs off the GUI thread.
    using clock = std::chrono::steady_clock;
    constexpr auto kRemovalWait = vss::com_number_removal_wait;
    std::map<unsigned, clock::time_point> recent;
    {
        const std::lock_guard lock(removed_mutex_);
        const auto now = clock::now();
        for (auto it = removed_numbers_.begin(); it != removed_numbers_.end();)
        {
            if (now - it->second > kRemovalWait)
                it = removed_numbers_.erase(it);
            else
                ++it;
        }
        recent = removed_numbers_;
    }
    for (const auto& [number, since] : recent)
    {
        // Windows still lists the port it is removing, so the list cannot
        // rule the number out; the driver's answer can.
        for (;;)
        {
            auto again =
                studio_->create_virtual_port(port_name, kind, capture, number);
            if (again)
            {
                const std::lock_guard lock(removed_mutex_);
                removed_numbers_.erase(number);
                return again;
            }
            if (again.error() != vss::errc::already_exists)
            {
                if (again.error() == vss::errc::unsupported)
                    return studio_->create_virtual_port(port_name, kind,
                                                        capture, 0);
                return again;
            }
            if (clock::now() - since > kRemovalWait)
                break;
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
    }

    constexpr std::size_t kReuseTries = 16;
    for (const unsigned number :
         reusable_com_candidates(listed, kept, kReuseTries))
    {
        auto reused =
            studio_->create_virtual_port(port_name, kind, capture, number);
        if (reused)
            return reused;
        if (reused.error() != vss::errc::already_exists)
        {
            if (reused.error() == vss::errc::unsupported)
                return studio_->create_virtual_port(port_name, kind, capture,
                                                    0);
            return reused;
        }
    }

    const unsigned start = first_com_candidate(in_use);
    unsigned candidate = start;
    while (candidate != 0)
    {
        auto created =
            studio_->create_virtual_port(port_name, kind, capture, candidate);
        if (created)
            return created;
        if (created.error() != vss::errc::already_exists)
        {
            // No helper service to give a number: take the one Windows picks.
            if (created.error() == vss::errc::unsupported)
                break;
            return created;
        }
        candidate = next_com_candidate(candidate, start, in_use);
    }
    return studio_->create_virtual_port(port_name, kind, capture, 0);
}

vss::result<vss::endpoint_id>
EngineStudioBackend::create_auto_port(const QString& name, bool capture)
{
    // `studio::create_virtual_port` treats pty as the auto selector and falls
    // back to the best available kind on platforms without a pseudo
    // terminal.  This is the documented auto path, not a simulation.
    return create_virtual_port(name, vss::virtual_port_kind::pty, capture);
}

vss::result<vss::endpoint_id>
EngineStudioBackend::create_mock_port(const QString& name,
                                      const vss::serial_settings& settings,
                                      const QString& target)
{
    const auto created = studio_->create_mock_port(name.toStdString(), settings,
                                                   target.toStdString());
    if (!created)
        return created.error();
    rebuild();
    return *created;
}

vss::result<vss::endpoint_id>
EngineStudioBackend::attach_serial(const QString& name, const QString& uri,
                                   const vss::serial_settings& settings,
                                   bool capture)
{
    const auto attached = studio_->attach_serial(
        name.toStdString(), uri.toStdString(), settings, capture);
    if (!attached)
        return attached.error();
    rebuild();
    return *attached;
}

vss::result<void> EngineStudioBackend::remove_port(vss::endpoint_id id)
{
    unsigned freed = 0;
    QString gone;
    if (const auto view = port(id))
    {
        gone = view->name;
        if (view->driver_port)
            freed = view->com_number;
    }
    const auto removed = studio_->remove_port(id);
    if (!removed)
        return removed.error();
    if (!gone.isEmpty())
    {
        // The part a plugin provided at a port goes with it, as in the
        // engine: a port made later with the same name has none.
        const std::lock_guard lock(snapshot_mutex_);
        static_cast<void>(port_plugins_.erase(gone.toStdString()));
    }
    if (plugins_ && !gone.isEmpty())
        plugins_->port_deleted(gone, id);
    if (freed != 0)
    {
        const std::lock_guard lock(removed_mutex_);
        removed_numbers_[freed] = std::chrono::steady_clock::now();
    }
    rebuild();
    return {};
}

vss::result<vss::endpoint_id>
EngineStudioBackend::create_driver_port(const QString& name, bool capture,
                                        unsigned com_number)
{
    const auto created = studio_->create_virtual_port(
        name.toStdString(), vss::virtual_port_kind::windows_driver, capture,
        com_number);
    if (!created)
        return created.error();
    rebuild();
    return *created;
}

vss::result<QString> EngineStudioBackend::set_com_number(vss::endpoint_id id,
                                                         unsigned com_number)
{
    // Runs on a worker thread: the studio call is safe from any thread, and
    // nothing here touches the snapshots.
    const auto renumbered = studio_->set_com_number(id, com_number);
    if (!renumbered)
        return renumbered.error();
    return QString::fromStdString(*renumbered);
}

std::optional<holder_view>
EngineStudioBackend::port_holder(vss::endpoint_id id) const
{
    const auto peer = studio_->driver_holder(id);
    if (!peer || !peer->open || peer->process_id == 0)
        return std::nullopt;
    holder_view view;
    view.process_id = peer->process_id;
    if (const auto process = vss::describe_process(peer->process_id))
    {
        view.process_name = QString::fromStdString(process->name);
        view.own_user = process->own_user;
        view.can_end = process->can_end;
    }
    return view;
}

vss::result<void> EngineStudioBackend::release_port(vss::endpoint_id id,
                                                    release_method method)
{
    if (method == release_method::take_back)
    {
        const auto taken = studio_->revoke_port(id);
        if (!taken)
            return taken.error();
        rebuild();
        return {};
    }

    const auto peer = studio_->driver_holder(id);
    if (!peer || !peer->open || peer->process_id == 0)
        return vss::make_error_code(vss::errc::not_found);
    const auto ended = vss::terminate_process(peer->process_id);
    if (!ended)
        return ended.error();
    rebuild();
    return {};
}

vss::result<void> EngineStudioBackend::set_port_running(vss::endpoint_id id,
                                                        bool run)
{
    const auto done = run ? studio_->start_port(id) : studio_->stop_port(id);
    if (!done)
        return done.error();
    note_user_event(id, run ? connection_text::event_started()
                            : connection_text::event_stopped());
    rebuild();
    return {};
}

vss::result<void> EngineStudioBackend::set_port_paused(vss::endpoint_id id,
                                                       bool paused)
{
    const auto done =
        paused ? studio_->pause_port(id) : studio_->resume_port(id);
    if (!done)
        return done.error();
    note_user_event(id, paused ? connection_text::event_paused()
                               : connection_text::event_resumed());
    rebuild();
    return {};
}

vss::result<void> EngineStudioBackend::rename_port(vss::endpoint_id id,
                                                   const QString& name)
{
    const auto renamed = studio_->rename_port(id, name.toStdString());
    if (!renamed)
        return renamed.error();
    rebuild();
    return {};
}

vss::result<void>
EngineStudioBackend::set_port_settings(vss::endpoint_id id,
                                       const vss::serial_settings& settings)
{
    // Called from a worker thread: the caller refreshes on the GUI thread.
    return studio_->reconfigure_port(id, settings);
}

std::vector<vss::endpoint_id> EngineStudioBackend::lost_ports() const
{
    return studio_->lost_ports();
}

vss::result<std::size_t> EngineStudioBackend::recreate_lost_ports()
{
    // Runs on a worker thread: the studio is safe to call from any thread, and
    // the refresh that shows the result is the caller's, on the GUI thread.
    return studio_->recreate_lost_ports();
}

std::vector<device_view> EngineStudioBackend::devices() const
{
    std::vector<device_view> out;
    for (const auto& device : vss::enumerate_serial_devices())
    {
        device_view view;
        view.path = QString::fromStdString(device.path);
        view.description = QString::fromStdString(device.description);
        view.hardware_id = QString::fromStdString(device.hardware_id);
        // A port made by the Studio driver is a virtual port, not a device.
        // Its hardware id starts with VSSCOM\ (VSSCOM\PORT, VSSCOM\VSSCOM0).
        view.virtual_device =
            device.virtual_device ||
            view.hardware_id.startsWith(QStringLiteral("VSSCOM\\"),
                                        Qt::CaseInsensitive);
        view.com0com = device.com0com;
        view.com0com_pair = device.com0com_pair;
        view.com0com_side = QString::fromStdString(device.com0com_side);
        out.push_back(std::move(view));
    }
    return out;
}

std::vector<traffic_view> EngineStudioBackend::traffic(int limit) const
{
    std::vector<traffic_view> out;
    const auto records =
        studio_->traffic(static_cast<std::size_t>(std::max(limit, 0)));
    if (!records)
        return out;
    out.reserve(records->size());
    for (const auto& record : *records)
    {
        traffic_view view;
        view.endpoint = record.endpoint;
        view.name = QString::fromStdString(record.name);
        view.direction = record.direction;
        view.when = record.when;
        if (record.data)
        {
            view.data =
                QByteArray(reinterpret_cast<const char*>(record.data->data()),
                           static_cast<qsizetype>(record.data->size()));
        }
        out.push_back(std::move(view));
    }
    return out;
}

driver_check EngineStudioBackend::check_driver() const
{
    VSS_PROFILE_ZONE("gui.setup.facts.driver_check");
    const vss::driver_setup_report report = vss::probe_driver_setup();
    driver_check check;
    switch (report.state)
    {
    case vss::driver_setup_state::driver_missing:
        check.problem = driver_problem::driver_missing;
        break;
    case vss::driver_setup_state::helper_missing:
        check.problem = driver_problem::helper_missing;
        break;
    case vss::driver_setup_state::helper_stopped:
        check.problem = driver_problem::helper_stopped;
        break;
    case vss::driver_setup_state::helper_incompatible:
        check.problem = driver_problem::helper_incompatible;
        break;
    case vss::driver_setup_state::helper_denied:
        check.problem = driver_problem::helper_denied;
        break;
    case vss::driver_setup_state::unknown:
        check.problem = driver_problem::unknown;
        break;
    case vss::driver_setup_state::not_applicable:
    case vss::driver_setup_state::ready:
        break;
    }
    const vss::driver_failure last = vss::last_driver_failure();
    const bool ports_differ = last.step == vss::driver_version_step;
    const auto bundled = bundled_driver_version();
    check.versions = assess_driver_versions(
        report.seen.installed_package, bundled,
        ports_differ ? QString::number(last.code) : QString());
    check.details = QString::fromStdString(report.detail);
    if (bundled)
        check.details += QStringLiteral("; bundled package: version %1")
                             .arg(check.versions.bundled);
    // The set-up looks right, yet the driver in Windows' store is older than
    // the package this program carries, or a port that was made spoke another
    // version: an older driver was kept when this one was installed. Only a
    // driver that is actually behind is called out.
    if (check.problem == driver_problem::none &&
        (ports_differ || driver_is_behind(check.versions)))
    {
        check.problem = driver_problem::driver_old;
        if (ports_differ)
            check.details +=
                QStringLiteral("\nthe driver's ports speak version %1")
                    .arg(last.code);
    }
    return check;
}

setup_facts EngineStudioBackend::facts() const
{
    setup_facts facts;
    {
        VSS_PROFILE_ZONE("gui.setup.facts.driver");
        facts.driver_found = vss::driver_available();
        if (facts.driver_found)
            facts.driver_version =
                QString::fromStdString(vss::driver_version());
    }
    {
        VSS_PROFILE_ZONE("gui.setup.facts.com0com");
        const auto installation = vss::detect_com0com();
        facts.com0com_found = installation.found;
        facts.com0com_pairs = static_cast<int>(installation.pairs.size());
    }
    {
        VSS_PROFILE_ZONE("gui.setup.facts.serial_devices");
        facts.serial_devices =
            static_cast<int>(vss::enumerate_serial_devices().size());
    }
    facts.driver = check_driver();
    facts.platform = platform_name();
    // No platform helper proves elevation yet.  Leave it unknown rather than
    // telling the user something the build cannot check.
    facts.elevation_known = false;
    facts.elevated = false;
    return facts;
}

std::vector<port_view> EngineStudioBackend::ports() const
{
    const std::lock_guard lock(snapshot_mutex_);
    return ports_;
}

std::vector<link_view> EngineStudioBackend::links() const
{
    const std::lock_guard lock(snapshot_mutex_);
    return links_;
}

std::optional<port_view> EngineStudioBackend::port(vss::endpoint_id id) const
{
    const std::lock_guard lock(snapshot_mutex_);
    const auto it =
        std::find_if(ports_.begin(), ports_.end(),
                     [id](const port_view& view) { return view.id == id; });
    if (it == ports_.end())
        return std::nullopt;
    return *it;
}

std::optional<link_view> EngineStudioBackend::link(vss::link_id id) const
{
    const std::lock_guard lock(snapshot_mutex_);
    const auto it =
        std::find_if(links_.begin(), links_.end(),
                     [id](const link_view& view) { return view.id == id; });
    if (it == links_.end())
        return std::nullopt;
    return *it;
}

vss::result<vss::link_id>
EngineStudioBackend::connect_ports(vss::endpoint_id first,
                                   vss::endpoint_id second,
                                   const vss::link_options& options)
{
    const auto linked = studio_->connect(first, second, options);
    if (!linked)
        return linked.error();
    rebuild();
    return *linked;
}

vss::result<vss::link_id>
EngineStudioBackend::split(vss::endpoint_id source,
                           const std::vector<vss::endpoint_id>& targets,
                           const vss::link_options& options)
{
    const auto linked = studio_->split(source, targets, options);
    if (!linked)
        return linked.error();
    rebuild();
    return *linked;
}

vss::result<vss::link_id>
EngineStudioBackend::join(const std::vector<vss::endpoint_id>& sources,
                          vss::endpoint_id target,
                          const vss::link_options& options)
{
    const auto linked = studio_->join(sources, target, options);
    if (!linked)
        return linked.error();
    rebuild();
    return *linked;
}

vss::result<vss::link_id>
EngineStudioBackend::redirect(vss::endpoint_id from, vss::endpoint_id to,
                              const vss::link_options& options)
{
    const auto linked = studio_->redirect(from, to, options);
    if (!linked)
        return linked.error();
    rebuild();
    return *linked;
}

vss::result<vss::link_id> EngineStudioBackend::monitor(vss::endpoint_id from,
                                                       vss::endpoint_id to)
{
    const auto linked = studio_->monitor(from, to);
    if (!linked)
        return linked.error();
    rebuild();
    return *linked;
}

vss::result<vss::link_id>
EngineStudioBackend::bus(const std::vector<vss::endpoint_id>& members,
                         const vss::link_options& options)
{
    const auto linked = studio_->bus(members, options);
    if (!linked)
        return linked.error();
    rebuild();
    return *linked;
}

vss::result<void> EngineStudioBackend::disconnect(vss::link_id id)
{
    const auto removed = studio_->disconnect(id);
    if (!removed)
        return removed.error();
    rebuild();
    return {};
}

vss::result<void> EngineStudioBackend::add_target(vss::link_id link,
                                                  vss::endpoint_id target)
{
    const auto added = studio_->add_target(link, target);
    if (!added)
        return added.error();
    rebuild();
    return {};
}

vss::result<void> EngineStudioBackend::remove_target(vss::link_id link,
                                                     vss::endpoint_id target)
{
    const auto removed = studio_->remove_target(link, target);
    if (!removed)
        return removed.error();
    rebuild();
    return {};
}

vss::result<void> EngineStudioBackend::add_source(vss::link_id link,
                                                  vss::endpoint_id source)
{
    const auto done = studio_->add_source(link, source);
    if (!done)
        return done.error();
    rebuild();
    return {};
}

vss::result<void> EngineStudioBackend::remove_source(vss::link_id link,
                                                     vss::endpoint_id source)
{
    const auto done = studio_->remove_source(link, source);
    if (!done)
        return done.error();
    rebuild();
    return {};
}

vss::result<void> EngineStudioBackend::add_member(vss::link_id link,
                                                  vss::endpoint_id member)
{
    const auto done = studio_->add_member(link, member);
    if (!done)
        return done.error();
    rebuild();
    return {};
}

vss::result<void> EngineStudioBackend::remove_member(vss::link_id link,
                                                     vss::endpoint_id member)
{
    const auto done = studio_->remove_member(link, member);
    if (!done)
        return done.error();
    rebuild();
    return {};
}

vss::result<void>
EngineStudioBackend::set_link_options(vss::link_id link,
                                      const vss::link_options& options)
{
    const auto done = studio_->set_link_options(link, options);
    if (!done)
        return done.error();
    rebuild();
    return {};
}

vss::result<void> EngineStudioBackend::set_owner(vss::link_id id,
                                                 vss::endpoint_id owner)
{
    const auto changed = studio_->set_owner(id, owner);
    if (!changed)
        return changed.error();
    rebuild();
    return {};
}

vss::result<void> EngineStudioBackend::release_owner(vss::link_id id)
{
    const auto changed = studio_->release_owner(id);
    if (!changed)
        return changed.error();
    rebuild();
    return {};
}

vss::result<void> EngineStudioBackend::send(vss::endpoint_id id,
                                            const QByteArray& data)
{
    // A queue-full rejection is published as a hub error event and reaches
    // the GUI through the coalesced batch.
    return studio_->send(
        id,
        vss::bytes_view(reinterpret_cast<const vss::byte*>(data.constData()),
                        static_cast<std::size_t>(data.size())));
}

qint64 EngineStudioBackend::queued_bytes(vss::endpoint_id id) const
{
    return static_cast<qint64>(studio_->queued_bytes(id));
}

vss::result<void> EngineStudioBackend::set_line(vss::endpoint_id id,
                                                vss::control_line line,
                                                bool state)
{
    const auto moved = studio_->set_line(id, line, state);
    if (!moved)
        return moved.error();
    Q_EMIT lines_changed(id);
    return {};
}

void EngineStudioBackend::refresh_lines(vss::endpoint_id id)
{
    if (studio_->refresh_lines(id))
        Q_EMIT lines_changed(id);
}

vss::config::document EngineStudioBackend::snapshot() const
{
    const auto taken = studio_->snapshot();
    const std::scoped_lock lock(snapshot_mutex_);
    if (taken && !away_.load())
        last_snapshot_ = *taken;
    vss::config::document document = last_snapshot_;
    {
        // The merge is the plugin part of a snapshot: what a plugin provides
        // at a port this window made itself, not the engine's own record.
        VSS_PROFILE_ZONE("gui.backend.merge_port_plugins");
        apply_recorded_plugins(document, port_plugins_);
    }
    return document;
}

void EngineStudioBackend::set_port_plugins(
    const QString& name,
    const std::vector<vss::config::plugin_binding>& plugins)
{
    VSS_PROFILE_ZONE("gui.backend.set_port_plugins");
    const std::scoped_lock lock(snapshot_mutex_);
    const std::string key = name.toStdString();
    if (plugins.empty())
    {
        static_cast<void>(port_plugins_.erase(key));
        return;
    }
    port_plugins_[key] = plugins;
}

vss::result<void>
EngineStudioBackend::apply(const vss::config::document& document,
                           bool rollback_on_error)
{
    const auto applied = studio_->apply(document, rollback_on_error);
    if (!applied)
        return applied.error();
    // What the setup says its ports provide is the engine's own now, so the
    // records of ports made here are no longer wanted.
    {
        const std::lock_guard lock(snapshot_mutex_);
        port_plugins_.clear();
    }
    rebuild();
    return {};
}

vss::result<void>
EngineStudioBackend::replace(const vss::config::document& document)
{
    const auto notes = studio_->window_notes();
    const auto replaced = studio_->replace(document);
    // The ports may have changed even when the call failed and put them back.
    rebuild();
    if (!replaced)
        return replaced.error();
    // The same ports and links in another arrangement are a change too.
    if (studio_->window_notes() != notes)
        QMetaObject::invokeMethod(this, &StudioBackend::ports_changed,
                                  Qt::AutoConnection);
    {
        const std::lock_guard lock(snapshot_mutex_);
        port_plugins_.clear();
    }
    return {};
}

vss::config::window_notes EngineStudioBackend::window_notes() const
{
    return studio_->window_notes();
}

vss::result<void>
EngineStudioBackend::set_window_notes(const vss::config::window_notes& notes)
{
    return studio_->set_window_notes(notes);
}

vss::result<share_view> EngineStudioBackend::share_serial(const QString& uri,
                                                          int listeners)
{
    const auto shared = studio_->share_serial(uri.toStdString(), listeners);
    if (!shared)
        return shared.error();

    share_view view;
    view.source = shared->source;
    view.link = shared->link;
    view.listeners.reserve(static_cast<qsizetype>(shared->listeners.size()));
    for (const vss::endpoint_id id : shared->listeners)
        view.listeners.push_back(id);
    rebuild();
    return view;
}

vss::result<vss::link_id> EngineStudioBackend::bridge(const QString& from_uri,
                                                      const QString& to_uri,
                                                      bool follow_program)
{
    const auto linked = studio_->bridge(from_uri.toStdString(),
                                        to_uri.toStdString(), follow_program);
    if (!linked)
        return linked.error();
    rebuild();
    return *linked;
}

vss::result<network_attach_view>
EngineStudioBackend::attach_network(vss::endpoint_id existing,
                                    const QString& name, const QString& uri,
                                    bool keep_trying)
{
    const auto made = studio_->attach_network(existing, name.toStdString(),
                                              uri.toStdString(), keep_trying);
    if (!made)
        return made.error();
    rebuild();
    network_attach_view view;
    view.port = made->port;
    view.link = made->link;
    view.waiting = made->waiting;
    view.created = made->created;
    return view;
}

vss::result<network_attach_view> EngineStudioBackend::attach_network_alone(
    const QString& name, const QString& uri,
    const vss::serial_settings& settings, bool keep_trying)
{
    network_attach_view view;
    const auto made = studio_->attach_serial(name.toStdString(),
                                             uri.toStdString(), settings, true);
    if (made)
    {
        rebuild();
        view.port = *made;
        return view;
    }
    // A client whose remote end refuses is made anyway and connects when the
    // remote end answers. Any other failure, and a server that cannot bind,
    // is the error of the first attempt.
    if (keep_trying)
    {
        const auto waiting = studio_->attach_waiting(
            name.toStdString(), uri.toStdString(), settings);
        if (waiting)
        {
            rebuild();
            view.port = *waiting;
            view.waiting = true;
            return view;
        }
    }
    return made.error();
}

vss::result<void> EngineStudioBackend::set_network_address(vss::endpoint_id id,
                                                           const QString& uri,
                                                           bool keep_trying)
{
    const auto changed =
        studio_->set_address(id, uri.toStdString(), keep_trying);
    rebuild();
    return changed;
}

vss::result<void> EngineStudioBackend::check_listen_free(
    const QString& uri, vss::endpoint_id ignore, bool probe) const
{
    return studio_->check_listen_free(uri.toStdString(), ignore, probe);
}

vss::result<void> EngineStudioBackend::create_com0com_pair()
{
    return detail::platform_create_com0com_pair();
}

bool EngineStudioBackend::hub_running() const
{
    return studio_->running();
}

void EngineStudioBackend::refresh()
{
    rebuild();
}

void EngineStudioBackend::set_refresh_interval(int milliseconds)
{
    refresh_ms_ = std::max(milliseconds, 1);
    bridge_->set_interval(traffic_interval(refresh_ms_));
}

void EngineStudioBackend::schedule_rebuild()
{
    if (rebuild_scheduled_)
        return;
    rebuild_scheduled_ = true;
    // Traffic arrives several times in a refresh interval, but the counters
    // are read again once: every reading asks the engine for its status and
    // has the whole window compare it.
    constexpr qint64 kSettleMs = 50;
    const qint64 left = last_rebuild_.isValid()
                            ? refresh_ms_ - last_rebuild_.elapsed()
                            : qint64{0};
    QTimer::singleShot(static_cast<int>(std::max(kSettleMs, left)), this,
                       [this]
                       {
                           rebuild_scheduled_ = false;
                           last_rebuild_.start();
                           rebuild();
                       });
}

void EngineStudioBackend::note_connection_event(vss::endpoint_id id,
                                                const QString& text)
{
    auto& events = histories_[id].events;
    events.append({QDateTime::currentDateTime(), text});
    constexpr qsizetype kKept = 10;
    if (events.size() > kKept)
        events.remove(0, events.size() - kKept);
}

void EngineStudioBackend::note_user_event(vss::endpoint_id id,
                                          const QString& text)
{
    const std::lock_guard lock(history_mutex_);
    if (histories_.contains(id))
        note_connection_event(id, text);
}

void EngineStudioBackend::note_failure(const gui_event& event)
{
    const std::lock_guard lock(history_mutex_);
    // Only a network client has a history; the first look at it makes one.
    if (!histories_.contains(event.endpoint))
        return;
    connection_history& history = histories_[event.endpoint];
    switch (event.kind)
    {
    case vss::event_kind::started:
        if (!history.connected)
        {
            history.connected = true;
            ++history.opens;
            history.since = QDateTime::currentDateTime();
            history.base_pending = true;
            note_connection_event(event.endpoint,
                                  connection_text::event_connected());
        }
        break;
    case vss::event_kind::stopped:
        if (history.connected)
        {
            history.connected = false;
            note_connection_event(event.endpoint,
                                  connection_text::event_lost());
        }
        break;
    case vss::event_kind::error:
    {
        // A framing, parity or overrun fault is about bytes on the far line;
        // the connection carried on.  Counted as a connection event, one a
        // second changes every port view and the window rebuilds itself.
        if (event.message.startsWith(QLatin1String("line error: ")))
            break;
        const QString text =
            event.error.isEmpty() ? event.message : event.error;
        if (text.isEmpty())
            break;
        last_errors_[event.endpoint] = text;
        history.error_code = event.error_code;
        note_connection_event(
            event.endpoint,
            connection_text::event_error(text, event.error_code));
        break;
    }
    case vss::event_kind::log_message:
        // The reconnector says when it will try again and when it gives up.
        if (!event.message.isEmpty())
            note_connection_event(event.endpoint, event.message);
        break;
    default:
        break;
    }
}

std::optional<connection_view> EngineStudioBackend::connection_of(
    const port_view& port,
    const std::optional<vss::studio::connection_status>& status)
{
    // A listener has a bind address, not a remote one to reach.
    if (!status || status->uri.find("-listen://") != std::string::npos)
        return std::nullopt;

    connection_history& history = histories_[port.id];
    connection_view view;
    view.target = QString::fromStdString(status->uri);
    view.attempts = status->attempts;
    view.reason = QString::fromStdString(status->last_error);
    view.error_code = QString::fromStdString(status->last_error_code);
    if (view.reason.isEmpty())
    {
        if (const auto found = last_errors_.constFind(port.id);
            found != last_errors_.constEnd())
            view.reason = found.value();
    }
    if (view.error_code.isEmpty())
        view.error_code = history.error_code;

    connect_phase raw = connect_phase::failed;
    if (port.stopped)
        raw = connect_phase::stopped;
    else if (port.paused)
        raw = connect_phase::paused;
    else if (status->retrying)
        raw = connect_phase::retrying;
    else if (port.state == vss::endpoint_state::opening ||
             port.state == vss::endpoint_state::created)
        raw = connect_phase::connecting;
    else if (port.state == vss::endpoint_state::open && port.open)
        raw = connect_phase::connected;

    // The last error is kept after the connection comes up.
    if (!view.reason.isEmpty())
        last_errors_[port.id] = view.reason;
    if (!view.error_code.isEmpty())
        history.error_code = view.error_code;

    // When an event was missed, the state still says what happened.
    if (raw == connect_phase::connected && !history.connected)
    {
        history.connected = true;
        ++history.opens;
        history.since = QDateTime::currentDateTime();
        history.base_pending = true;
        note_connection_event(port.id, connection_text::event_connected());
    }
    else if (raw != connect_phase::connected && history.connected)
    {
        history.connected = false;
        note_connection_event(port.id, connection_text::event_lost());
    }
    // The engine's counters run from when the port was made, so Studio
    // notes them when the connection comes up.
    if (history.connected && history.base_pending)
    {
        history.base = port.stats;
        history.base_pending = false;
    }

    // A port that drops and comes back several times a second would flicker
    // on the canvas, so a state is shown for at least a moment.  The history
    // keeps every change.
    using clock = std::chrono::steady_clock;
    constexpr auto kHold = std::chrono::milliseconds(1500);
    const auto now = clock::now();
    if (!history.shown)
    {
        history.shown = raw;
        history.shown_at = now;
    }
    else if (raw != *history.shown)
    {
        const auto shown_for = now - history.shown_at;
        // What the user chose shows at once; only the changes the network
        // makes are held.
        const auto chosen = [](connect_phase phase)
        { return phase == connect_phase::stopped ||
                 phase == connect_phase::paused; };
        if (shown_for >= kHold || chosen(raw) || chosen(*history.shown))
        {
            history.shown = raw;
            history.shown_at = now;
        }
        else if (!hold_refresh_pending_)
        {
            hold_refresh_pending_ = true;
            const auto left =
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    kHold - shown_for);
            QTimer::singleShot(static_cast<int>(left.count()) + 10, this,
                               [this]
                               {
                                   {
                                       const std::lock_guard lock(
                                           history_mutex_);
                                       hold_refresh_pending_ = false;
                                   }
                                   rebuild();
                               });
        }
    }
    view.phase = *history.shown;

    // The time of the next try is worked out once for each try, so it does
    // not change on every look.
    if (status->retrying)
    {
        if (!history.retry_active ||
            history.retry_attempts != status->attempts)
        {
            history.retry_active = true;
            history.retry_attempts = status->attempts;
            history.next_try_at = QDateTime::currentDateTime().addMSecs(
                static_cast<qint64>(status->next_try_in.count()));
        }
        view.next_try_at = history.next_try_at;
    }
    else
    {
        history.retry_active = false;
    }

    if (view.phase == connect_phase::connected && history.connected)
    {
        view.connected_at = history.since;
        view.base_bytes_rx = history.base.bytes_rx;
        view.base_bytes_tx = history.base.bytes_tx;
        view.base_reads = history.base.read_ops;
        view.base_writes = history.base.write_ops;
    }
    view.reconnects = history.opens > 1 ? history.opens - 1 : 0;
    view.history = history.events;
    return view;
}

void EngineStudioBackend::rebuild()
{
    VSS_PROFILE_ZONE("gui.backend.rebuild");
    // A studio in another process may be gone.  The window then keeps showing
    // what it saw last, and says so elsewhere.
    if (away_.load())
        return;
    // Two threads can look at once, and the one that looked first can be the
    // last to get to the lists below.  The numbers tell the looks apart.
    const std::uint64_t look = next_look_.fetch_add(1) + 1;
    const auto status = studio_->status();
    if (!status)
        return;

    // Held until the lists are stored, so that looks are taken in one after
    // the other.  Nothing below asks the engine, so the wait is short.
    std::unique_lock history_lock(history_mutex_);
    // A look that began later is already shown.  It saw every change that this
    // one follows, so this one has nothing to add.
    if (look < shown_look_)
        return;
    shown_look_ = look;

    std::vector<port_view> next_ports;
    std::vector<vss::endpoint_info> infos;
    next_ports.reserve(status->ports.size());
    infos.reserve(status->ports.size());
    for (const vss::port_status& port : status->ports)
    {
        infos.push_back(port.info);
        port_view made = make_port(port);
        if (port.info.kind == vss::endpoint_kind::physical)
        {
            made.waiting_for_device = !made.stopped && !made.paused &&
                                      port.connection &&
                                      port.connection->retrying;
        }
        else
            made.connection = connection_of(made, port.connection);
        // A client has no path of its own; the address it connects to stands
        // in, the way a listener shows the address it waits on.
        if (made.connection && made.path.isEmpty())
            made.path = made.connection->target;
        // The endpoint keeps the settings it was made with; the studio keeps
        // the ones the user gave it since.
        if (port.settings)
            made.serial = *port.settings;
        next_ports.push_back(std::move(made));
    }

    std::vector<link_view> next_links;
    const auto& links = status->links;

    // Name, on each port, the others on its links that run at another speed.
    for (const auto& mismatch : vss::find_format_mismatches(infos, links))
    {
        for (const auto& member : mismatch.members)
        {
            const auto port =
                std::find_if(next_ports.begin(), next_ports.end(),
                             [&member](const port_view& view)
                             { return view.id == member.endpoint; });
            if (port == next_ports.end())
                continue;
            for (const auto& other : mismatch.members)
            {
                if (vss::same_format(other.format, member.format))
                    continue;
                const auto peer =
                    std::find_if(next_ports.begin(), next_ports.end(),
                                 [&other](const port_view& view)
                                 { return view.id == other.endpoint; });
                if (peer != next_ports.end() &&
                    !port->format_conflicts.contains(peer->name))
                    port->format_conflicts << peer->name;
            }
        }
    }
    next_links.reserve(links.size());
    for (const auto& info : links)
        next_links.push_back(make_link(info));

    bool ports_differ = false;
    bool links_differ = false;
    bool stats_differ = false;
    {
        const std::lock_guard lock(snapshot_mutex_);
        ports_differ = next_ports.size() != ports_.size() ||
                       !std::equal(next_ports.begin(), next_ports.end(),
                                   ports_.begin(), same_port_shape);
        links_differ = next_links.size() != links_.size() ||
                       !std::equal(next_links.begin(), next_links.end(),
                                   links_.begin(), same_link_shape);
        // Counters move with every byte; they are a signal of their own so a
        // window does not rebuild itself for a number.
        stats_differ = !ports_differ && !links_differ &&
                       (!std::equal(next_ports.begin(), next_ports.end(),
                                    ports_.begin(), same_port) ||
                        !std::equal(next_links.begin(), next_links.end(),
                                    links_.begin(), same_link));

        ports_ = std::move(next_ports);
        links_ = std::move(next_links);
    }
    // A receiver of the signals below may look again.
    history_lock.unlock();

    const auto emit_changes = [this, ports_differ, links_differ, stats_differ]
    {
        if (ports_differ)
        {
            VSS_PROFILE_ZONE("gui.backend.emit_ports_changed");
            Q_EMIT ports_changed();
        }
        if (links_differ)
        {
            VSS_PROFILE_ZONE("gui.backend.emit_links_changed");
            Q_EMIT links_changed();
        }
        if (stats_differ)
        {
            VSS_PROFILE_ZONE("gui.backend.emit_stats_changed");
            Q_EMIT stats_changed();
        }
    };
    if (QThread::currentThread() == thread())
    {
        emit_changes();
    }
    else if (ports_differ || links_differ || stats_differ)
    {
        // A job on a worker thread has already swapped the snapshots, which
        // it reads back as it goes; the signals belong to the GUI thread.
        QMetaObject::invokeMethod(this, emit_changes, Qt::QueuedConnection);
    }
}

void EngineStudioBackend::set_plugin_backend(
    std::unique_ptr<PluginBackend> host)
{
    plugins_ = std::move(host);
}

void EngineStudioBackend::set_licence_store(
    std::unique_ptr<licence_store> store)
{
    licences_ = std::move(store);
    if (licences_)
        licences_->refresh();
    if (licences_ && licence_timer_ == nullptr)
    {
        // A licence ends, and the clock is noted, while the window is open.
        licence_timer_ = new QTimer(this);
        licence_timer_->setInterval(std::chrono::hours(1));
        connect(licence_timer_, &QTimer::timeout, this,
                [this]
                {
                    if (licences_ && licences_->refresh())
                        Q_EMIT licence_changed();
                });
        licence_timer_->start();
    }
    Q_EMIT licence_changed();
}

licence_view EngineStudioBackend::licence() const
{
    return licences_ ? licences_->view() : licence_view{};
}

licence_import_result EngineStudioBackend::import_licence(const QString& path)
{
    if (!licences_)
        return {};
    licence_import_result result = licences_->import_file(path);
    if (result.outcome == licence_import_outcome::imported)
        Q_EMIT licence_changed();
    return result;
}

bool EngineStudioBackend::remove_licence(const QString& file_name)
{
    if (!licences_ || !licences_->remove(file_name))
        return false;
    Q_EMIT licence_changed();
    return true;
}

} // namespace vss::gui
