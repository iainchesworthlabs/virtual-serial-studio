//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_GUI_BACKEND_STUDIO_BACKEND_HPP
#define VSS_GUI_BACKEND_STUDIO_BACKEND_HPP

#include "backend/capabilities.hpp"
#include "backend/licence_view.hpp"
#include "backend/view_types.hpp"

#include <vss/config/document.hpp>
#include <vss/core/control_lines.hpp>
#include <vss/core/error.hpp>
#include <vss/core/serial_settings.hpp>
#include <vss/core/types.hpp>
#include <vss/ports/virtual_port.hpp>
#include <vss/studio/benchmark.hpp>
#include <vss/studio/studio.hpp>

#include <QByteArray>
#include <QObject>
#include <QString>

#include <atomic>
#include <chrono>
#include <map>
#include <optional>
#include <vector>

namespace vss::gui
{

class PluginBackend;

/// The one narrow interface between every screen and the engine.
///
/// Screens call this, never `vss::studio` directly.  The real implementation
/// (`EngineStudioBackend`) wraps a studio; `FakeStudioBackend` is an
/// in-memory test double.  All signals are emitted on the thread that owns
/// the backend (the GUI thread).
class StudioBackend : public QObject
{
    Q_OBJECT

public:
    explicit StudioBackend(QObject* parent = nullptr);
    ~StudioBackend() override;

    /// What this build can do.  Constant for the lifetime of the backend.
    virtual capabilities caps() const = 0;

    // -- ports -------------------------------------------------------------

    virtual vss::result<vss::endpoint_id>
    create_virtual_port(const QString& name, vss::virtual_port_kind kind,
                        bool capture) = 0;

    /// The "Best available" kind.  The studio treats `pty` as its auto
    /// selector on platforms without a pseudo terminal and falls back to the
    /// best available port, so this is the real auto path.
    virtual vss::result<vss::endpoint_id> create_auto_port(const QString& name,
                                                           bool capture) = 0;

    virtual vss::result<vss::endpoint_id>
    create_mock_port(const QString& name, const vss::serial_settings& settings,
                     const QString& target) = 0;

    virtual vss::result<vss::endpoint_id>
    attach_serial(const QString& name, const QString& uri,
                  const vss::serial_settings& settings, bool capture) = 0;

    virtual vss::result<void> remove_port(vss::endpoint_id id) = 0;

    // -- Windows driver ports (capability: com_numbers, release_port) ------

    /// Makes a port of the Windows driver with the COM number `com_number`
    /// (1 to 255; 0 takes whichever Windows picks).  The default is
    /// `unsupported`.  A number that another device has fails with
    /// `errc::already_exists`, and a number with no helper service to give it
    /// with `errc::unsupported`.
    virtual vss::result<vss::endpoint_id>
    create_driver_port(const QString& /*name*/, bool /*capture*/,
                       unsigned /*com_number*/)
    {
        return vss::make_error_code(vss::errc::unsupported);
    }

    /// Gives a driver port another COM number and returns the new COM name.
    /// The port restarts, which takes a second or two, so the call belongs on
    /// a worker thread and touches no GUI state; call `refresh()` on the GUI
    /// thread afterwards.  Errors: see `vss::set_driver_com_number`.  The
    /// default is `unsupported`.
    virtual vss::result<QString> set_com_number(vss::endpoint_id /*id*/,
                                                unsigned /*com_number*/)
    {
        return vss::make_error_code(vss::errc::unsupported);
    }

    /// The program that has the driver port open, or none.
    virtual std::optional<holder_view>
    port_holder(vss::endpoint_id /*id*/) const
    {
        return std::nullopt;
    }

    /// Makes the program that has a driver port open let go of it.  The
    /// default is `unsupported`.
    virtual vss::result<void> release_port(vss::endpoint_id /*id*/,
                                           release_method /*method*/)
    {
        return vss::make_error_code(vss::errc::unsupported);
    }

    /// Stops a port that was made from an address, or starts it again
    /// (capability `port_stop`).  Its name, id and links are kept and no
    /// retry runs while it is stopped.  `unsupported` for any other port and
    /// without the capability.  The stopped state is not saved in the setup.
    virtual vss::result<void> set_port_running(vss::endpoint_id /*id*/,
                                               bool /*run*/)
    {
        return vss::make_error_code(vss::errc::unsupported);
    }

    /// Pauses a port that was made from an address, or resumes it
    /// (capability `port_pause`).  What stopping keeps and closes, and the
    /// setup records the pause.  `unsupported` for any other port and
    /// without the capability.  Resuming a stopped port starts it.
    virtual vss::result<void> set_port_paused(vss::endpoint_id /*id*/,
                                              bool /*paused*/)
    {
        return vss::make_error_code(vss::errc::unsupported);
    }

    /// Renames a port everywhere the studio keeps its name.  The default is
    /// `unsupported`: a build without `Capabilities::rename_port` never
    /// changes only part of the records.
    virtual vss::result<void> rename_port(vss::endpoint_id /*id*/,
                                          const QString& /*name*/)
    {
        return vss::make_error_code(vss::errc::unsupported);
    }

    /// Gives a port new serial settings and keeps its name, id and links
    /// (capability: port_settings).  A fixture or a device is opened again
    /// with them; a virtual port only saves them, because the program that
    /// opens it sets its own speed.  It can block while a device opens, so a
    /// dialog calls it from a worker thread and calls `refresh()` afterwards.
    /// The default is `unsupported`.
    virtual vss::result<void>
    set_port_settings(vss::endpoint_id /*id*/,
                      const vss::serial_settings& /*settings*/)
    {
        return vss::make_error_code(vss::errc::unsupported);
    }

    // -- snapshots ---------------------------------------------------------

    virtual std::vector<port_view> ports() const = 0;
    virtual std::vector<link_view> links() const = 0;
    virtual std::vector<device_view> devices() const = 0;
    /// The COM numbers Windows keeps for a port that no list shows (the COM
    /// name database holds the number of a port that is unplugged or was
    /// removed), which a new driver port cannot take.  Only a driver port can
    /// be asked for a number, so this is read where `capabilities::com_numbers`
    /// is on.  `nullopt` when the backend cannot tell: the window then does not
    /// offer numbers to choose from and lets Studio pick (see
    /// `08-engine-gaps.md`).  It reads the computer each time.
    ///
    /// These are the numbers a new Studio port cannot take.  A number that
    /// only a removed Studio port keeps, or that only the COM name database
    /// marks with no device, is not here: it is free to choose, and the
    /// helper clears it when a port asks for it.
    virtual std::optional<std::vector<unsigned>> reserved_com_numbers() const
    {
        return std::nullopt;
    }
    /// Every number Windows keeps for a port that is not listed, a removed
    /// Studio port's included.  Making a port on one of these takes a fraction
    /// of a second instead of about half a minute, so the automatic choice
    /// prefers them.  Defaults to `reserved_com_numbers`.
    virtual std::optional<std::vector<unsigned>> kept_com_numbers() const
    {
        return reserved_com_numbers();
    }
    /// What holds each COM number that is in use or kept, for the reasons the
    /// window gives.  `nullopt` when the backend cannot tell.
    virtual std::optional<std::vector<vss::com_number_holder>>
    com_number_holders() const
    {
        return std::nullopt;
    }
    /// The engine's bounded traffic ring, oldest first.  A limit of zero
    /// returns everything retained.  Used by the diagnostic bundle only when
    /// the user opts in to traffic contents.
    virtual std::vector<traffic_view> traffic(int limit) const = 0;
    /// Virtual ports on this machine that another program made and this
    /// studio does not hold (a Windows driver port of a `vss_cli` process, for
    /// example).  The engine cannot attach to them or read their traffic, so
    /// they never appear in `ports()`; the window lists them only to say so.
    /// Empty when `Capabilities::external_ports` is on, because then `ports()`
    /// already has them.  Reads the device list, so call it when a screen
    /// opens or on a slow timer, not for every event.
    virtual std::vector<device_view> other_program_ports() const;
    virtual setup_facts facts() const = 0;

    /// A fresh check of the driver set-up: the driver package, the helper
    /// service and this user's access to it.  The answer of `facts()` may be a
    /// few seconds old; a failed "add port" asks this, so the message names the
    /// piece that is wrong now.  Makes no port.  The default reads `facts()`.
    virtual driver_check check_driver() const { return facts().driver; }

    /// How long the answer of `facts()` and the platform probes behind the
    /// setup report may be reused.  A real backend asks the operating system
    /// (the driver, com0com, the serial devices, the firewall), which takes
    /// tens of milliseconds, so the window must not ask for every event. Zero,
    /// the default, means always ask; the in-memory fake keeps it so a test
    /// sees a change at once.
    virtual std::chrono::milliseconds probe_cache_age() const { return {}; }
    virtual std::optional<port_view> port(vss::endpoint_id id) const = 0;
    virtual std::optional<link_view> link(vss::link_id id) const = 0;

    // -- links -------------------------------------------------------------

    virtual vss::result<vss::link_id>
    connect_ports(vss::endpoint_id first, vss::endpoint_id second,
                  const vss::link_options& options) = 0;
    virtual vss::result<vss::link_id>
    split(vss::endpoint_id source, const std::vector<vss::endpoint_id>& targets,
          const vss::link_options& options) = 0;
    virtual vss::result<vss::link_id>
    join(const std::vector<vss::endpoint_id>& sources, vss::endpoint_id target,
         const vss::link_options& options) = 0;
    virtual vss::result<vss::link_id>
    redirect(vss::endpoint_id from, vss::endpoint_id to,
             const vss::link_options& options) = 0;
    virtual vss::result<vss::link_id> monitor(vss::endpoint_id from,
                                              vss::endpoint_id to) = 0;
    /// Puts the ports on one shared multi-drop bus (capability:
    /// shared_bus).  `options` carries the delay and jitter and, with the
    /// capability half_duplex_bus, the half-duplex line.  The default is
    /// `unsupported`: a build without the capability never fakes a bus out of
    /// other links.
    virtual vss::result<vss::link_id>
    bus(const std::vector<vss::endpoint_id>& /*members*/,
        const vss::link_options& /*options*/)
    {
        return vss::make_error_code(vss::errc::unsupported);
    }
    virtual vss::result<void> disconnect(vss::link_id id) = 0;
    /// Adds one target to a duplex link (a pair or a split) in place: the link
    /// keeps its id, options, owner and counters, and the other targets lose
    /// no bytes.  `unsupported` for a one-way link or a bus, `not_found` for
    /// an unknown link or port, `invalid_argument` for the link's source,
    /// `already_exists` for a port that is a target already.
    virtual vss::result<void> add_target(vss::link_id link,
                                         vss::endpoint_id target) = 0;
    /// Takes one target off a duplex link and leaves the others linked.  The
    /// port stays.  Errors as `add_target`, and `not_found` for a port that is
    /// not a target of the link and `invalid_argument` for the last target.
    virtual vss::result<void> remove_target(vss::link_id link,
                                            vss::endpoint_id target) = 0;
    /// Adds one source to a one-way link (a join, a one-way link or a monitor)
    /// in place: the link keeps its id, options, owner and counters, and the
    /// other sources lose no bytes.  `unsupported` for a duplex link or a bus,
    /// `not_found` for an unknown link or port, `invalid_argument` for the
    /// link's target, `already_exists` for a port that is a source already,
    /// `cycle_detected` for a source that would close a loop.
    virtual vss::result<void> add_source(vss::link_id link,
                                         vss::endpoint_id source) = 0;
    /// Takes one source off a one-way link and leaves the others linked.  The
    /// port stays.  Errors as `add_source`, with `not_found` for a port that
    /// is not a source of the link and `invalid_argument` for the last source.
    virtual vss::result<void> remove_source(vss::link_id link,
                                            vss::endpoint_id source) = 0;
    /// Puts one more port on a bus in place: the bus keeps its id, options
    /// and counters, and the routes between the other members are not
    /// disturbed.  `unsupported` for a link that is not a bus, `not_found`
    /// for an unknown link or port, `already_exists` for a port that is on
    /// a bus already (this one or another), `invalid_argument` for a bus that
    /// would have more members than a bus takes, `cycle_detected` for a port
    /// that would close a loop with it.
    virtual vss::result<void> add_member(vss::link_id link,
                                         vss::endpoint_id member) = 0;
    /// Takes one port off a bus and leaves the others on it.  The port stays.
    /// Errors as `add_member`, with `not_found` for a port that is not a
    /// member of the bus and `invalid_argument` for a bus of two members.
    virtual vss::result<void> remove_member(vss::link_id link,
                                            vss::endpoint_id member) = 0;
    /// Changes the delay, jitter, merge policy, modem lines and wiring of a
    /// link in place: the link keeps its id, ports, owner (unless the policy
    /// leaves `owner`, which clears it) and counters.  A delayed link
    /// discards the bytes its delay still holds when the delay changes.  A bus
    /// stores modem lines off whatever is passed and `unsupported` refuses
    /// any policy but interleave.  `invalid_argument` for a delay over a
    /// minute or a jitter over the delay, `not_found` for an unknown link.
    virtual vss::result<void>
    set_link_options(vss::link_id link, const vss::link_options& options) = 0;
    virtual vss::result<void> set_owner(vss::link_id id,
                                        vss::endpoint_id owner) = 0;
    virtual vss::result<void> release_owner(vss::link_id id) = 0;

    // -- traffic and control lines ----------------------------------------

    /// Queues bytes for an open endpoint.  Completion arrives as
    /// `send_finished` on the GUI thread.
    virtual vss::result<void> send(vss::endpoint_id id,
                                   const QByteArray& data) = 0;
    /// The bytes given to `send` that the port has not written yet, so a long
    /// send can keep pace with a slow port. 0 when it is not known.
    virtual qint64 queued_bytes(vss::endpoint_id /*id*/) const { return 0; }
    virtual vss::result<void> set_line(vss::endpoint_id id,
                                       vss::control_line line, bool state) = 0;
    virtual void refresh_lines(vss::endpoint_id id) = 0;

    // -- per-link line wiring (capability: line_matrix) --------------------

    /// The wiring the engine holds for a link.  Empty when the adapter cannot
    /// report one, which is every real build today.
    virtual std::optional<line_wiring> link_wiring(vss::link_id /*id*/) const
    {
        return std::nullopt;
    }

    /// Applies a wiring change to an existing link.  The default is
    /// `unsupported`: the engine only has the boolean null-modem crossing, and
    /// a build without `Capabilities::line_matrix` must never simulate it.
    virtual vss::result<void> set_link_wiring(vss::link_id /*id*/,
                                              const line_wiring& /*wiring*/)
    {
        return vss::make_error_code(vss::errc::unsupported);
    }

    // -- benchmark (capability: benchmark) ---------------------------------

    /// Sends a test payload from one port and counts what arrives on another.
    ///
    /// The call blocks until the run ends, so it belongs on a worker thread;
    /// `progress` and the checks of `cancel` happen on that thread.  It touches
    /// no GUI state.  The default is `unsupported`: a build without
    /// `Capabilities::benchmark` never invents a result.
    virtual vss::result<vss::benchmark_result>
    run_benchmark(vss::endpoint_id /*from*/, vss::endpoint_id /*to*/,
                  const vss::benchmark_options& /*options*/,
                  const vss::benchmark_progress_handler& /*progress*/,
                  const std::atomic<bool>* /*cancel*/)
    {
        return vss::make_error_code(vss::errc::unsupported);
    }

    // -- break ---------------------------------------------------------------

    /// Sends a break of `length_us` microseconds (1 to 10000000) from the
    /// port: a fixture speaks one, a port that can show one (see
    /// `port_view::can_send_break`) gets it in order with the bytes written to
    /// it.  The default is `unsupported`: a backend that cannot reach the
    /// engine never fakes one.
    virtual vss::result<void> send_break(vss::endpoint_id /*id*/,
                                         int /*length_us*/)
    {
        return vss::make_error_code(vss::errc::unsupported);
    }

    // -- fault injection (capability: faults) ------------------------------

    /// Makes a mock fixture report `fault`.  The default is `unsupported`: a
    /// build without `Capabilities::faults` must never fake an injection.
    virtual vss::result<void> inject_fault(vss::endpoint_id /*id*/,
                                           vss::fault_kind /*fault*/)
    {
        return vss::make_error_code(vss::errc::unsupported);
    }

    // -- lost ports (capability: recreate_ports) ----------------------------

    /// The ports of the Windows driver that were taken away under the programs
    /// that had them, because the helper service or the driver restarted.  They
    /// are still in the topology, stopped.  Empty everywhere else.
    virtual std::vector<vss::endpoint_id> lost_ports() const { return {}; }

    /// Makes the lost ports again, each with the COM number it asked for, and
    /// keeps their links.  Blocks for a second or two a port, so it belongs on
    /// a worker thread.  Returns how many were made; an error when any could
    /// not be, and then the others have still been made.  The default is
    /// `unsupported`: a build without `Capabilities::recreate_ports` never
    /// pretends.
    virtual vss::result<std::size_t> recreate_lost_ports()
    {
        return vss::make_error_code(vss::errc::unsupported);
    }

    // -- fixture echo (capability: fixture_echo) ---------------------------

    /// Makes a mock fixture write back every byte it receives, or stops it.
    /// The default is `unsupported`: a build without
    /// `Capabilities::fixture_echo` never fakes an echo.
    virtual vss::result<void> set_echo(vss::endpoint_id /*id*/, bool /*on*/)
    {
        return vss::make_error_code(vss::errc::unsupported);
    }

    /// True while the fixture echoes.
    virtual bool echo(vss::endpoint_id /*id*/) const { return false; }

    // -- port scripts (capability: port_scripts) ----------------------------

    /// Makes a port answer by itself with a script, or ends it with an empty
    /// text.  See `vss::studio::set_port_script`.  The default is
    /// `unsupported`.
    virtual vss::result<void> set_port_script(vss::endpoint_id /*id*/,
                                              const QString& /*script*/)
    {
        return vss::make_error_code(vss::errc::unsupported);
    }

    /// The script of a port as compact JSON, or empty for none.
    virtual QString port_script(vss::endpoint_id /*id*/) const { return {}; }

    /// What the script of a port has done, or nothing when it has none.
    virtual std::optional<vss::port_script_counts>
    port_script_stats(vss::endpoint_id /*id*/) const
    {
        return std::nullopt;
    }

    // -- licence (capability: licences) -------------------------------------

    /// The licence Studio is using and the other files it found. The default
    /// is no licence: the Community edition.
    virtual licence_view licence() const { return {}; }

    /// Whether the licence in use turns `feature` on, and why not. The
    /// feature names are those of `docs/licensing.md`, such as
    /// `plugins.official`. A screen shows a Pro control disabled with the
    /// reason; it never works the answer out itself.
    virtual vss::license::entitlement entitlement(const QString& feature) const;

    /// Checks a licence file and, when it is one Studio accepts, copies it
    /// to the user's licence folder. Emits `licence_changed` when the
    /// licence in use changed. The default is `unsupported`.
    virtual licence_import_result import_licence(const QString& /*path*/)
    {
        return {};
    }

    /// Removes a licence file of the user's by its
    /// `licence_file_view::file_name`. A file an administrator installed is
    /// never removed. Returns true when a file was removed.
    virtual bool remove_licence(const QString& /*file_name*/) { return false; }

    // -- plugins (capability: plugins) -------------------------------------

    /// The plugin host the Plugins page talks to, or null when this backend
    /// has none. The backend owns it.
    virtual PluginBackend* plugin_backend() const { return nullptr; }

    /// Says what plugins provide at the port named `name`, for a port made
    /// here and not read from a setup (capability `plugin_fixtures`).
    ///
    /// `studio` keeps the `plugins` list of a setup it applied and gives no
    /// way to name one for a port it made by hand, so a backend that can say
    /// this holds the list here and `snapshot` writes it: the canvas, the
    /// Inspector and the setup file then tell the same story. An empty list
    /// says the port has none. The default does nothing, and a backend that
    /// cannot say it shows no plugin part for a new port. On the GUI thread.
    virtual void
    set_port_plugins(const QString& name,
                     const std::vector<vss::config::plugin_binding>& plugins);

    // -- documents ---------------------------------------------------------

    virtual vss::config::document snapshot() const = 0;

    /// What only the window shows and the setup file keeps: where the tiles
    /// of the diagram are, and what the user chose for each job of Simple
    /// mode.  It goes with the ports by name: a renamed port keeps its notes
    /// and a removed one loses them.  A change made here emits no signal; one
    /// that `replace` makes emits `ports_changed`.
    virtual vss::config::window_notes window_notes() const = 0;
    /// Leaves out entries for ports that are not there.
    virtual vss::result<void>
    set_window_notes(const vss::config::window_notes& notes) = 0;

    /// Adds the ports and links of `document` to what is running, as
    /// `studio::apply` does: nothing that runs is removed, and a port name
    /// that is taken gets a number (`a-2`).  It is for a backend that has no
    /// ports yet, such as the restore of the running setup at start-up.  With
    /// `rollback_on_error` a failure removes the ports it made.
    virtual vss::result<void> apply(const vss::config::document& document,
                                    bool rollback_on_error) = 0;

    /// Makes what is running equal to `document`, as `studio::replace` does:
    /// afterwards the ports and links are the document's and no others, a
    /// running port that is identical to one of the document's is kept (same
    /// endpoint and id, so a Windows driver port keeps its COM number), and a
    /// failure leaves the setup as it was as far as that is possible.  File,
    /// Open, a template and Topology JSON, Apply mean this.
    virtual vss::result<void>
    replace(const vss::config::document& document) = 0;

    // -- scenarios ---------------------------------------------------------

    virtual vss::result<share_view> share_serial(const QString& uri,
                                                 int listeners) = 0;
    /// `follow_program`: the real device runs at the speed that the program on
    /// the other side sets (`capabilities::follow_program`).
    virtual vss::result<vss::link_id> bridge(const QString& from_uri,
                                             const QString& to_uri,
                                             bool follow_program) = 0;
    /// Puts a network port (a server, or a client of another computer) beside
    /// the port `existing` and links the two, two-way, as
    /// `vss::studio::attach_network` does.  With 0 for `existing` a Studio port
    /// is made for it first.  Nothing is left behind on a failure.  With
    /// `keep_trying` (capability `network_waiting`) a client whose remote end
    /// refuses is made anyway and connects when the remote end answers.
    virtual vss::result<network_attach_view>
    attach_network(vss::endpoint_id existing, const QString& name,
                   const QString& uri, bool keep_trying) = 0;
    /// Makes a network port that is linked to nothing: a server, or a client
    /// of another computer, with no Studio port made for it.  It can be linked
    /// afterwards, for example a server to a client of another computer, so
    /// that Studio relays between the two.  `settings` are the speed and
    /// framing of an RFC 2217 port (a server gives them to its clients, a
    /// client asks the device for them); TCP and UDP ignore them.  With
    /// `keep_trying` a client whose remote end refuses is made anyway, as
    /// `attach_network` makes it.  The `link` of the result is 0.  The default
    /// is `unsupported` (capability `network_edit`).
    virtual vss::result<network_attach_view>
    attach_network_alone(const QString& /*name*/, const QString& /*uri*/,
                         const vss::serial_settings& /*settings*/,
                         bool /*keep_trying*/)
    {
        return vss::make_error_code(vss::errc::unsupported);
    }
    /// Changes the address of a network port, keeping its id, name and links
    /// (capability `network_edit`).  `unsupported` without the capability.
    virtual vss::result<void> set_network_address(vss::endpoint_id id,
                                                  const QString& uri,
                                                  bool keep_trying) = 0;
    /// Says whether a listening address is free: `address_in_use` (the
    /// system's value) when another port of this setup listens on the same
    /// port number and an overlapping address, or, with `probe`, when another
    /// program holds it.  `ignore` is the port being edited.
    virtual vss::result<void> check_listen_free(const QString& uri,
                                                vss::endpoint_id ignore,
                                                bool probe) const = 0;
    /// Creates one more com0com null-modem pair, prompting for elevation on
    /// Windows.  Returns `errc::unsupported` where the platform has no driver.
    virtual vss::result<void> create_com0com_pair() = 0;

    // -- lifecycle ---------------------------------------------------------

    /// True while the engine hub is running.  A display fact, not a feature
    /// capability: the GUI only reports it.
    virtual bool hub_running() const = 0;

    /// Re-reads the engine snapshots and emits the changed signals.
    virtual void refresh() = 0;

    /// Coalescing interval for engine events, in milliseconds.
    virtual void set_refresh_interval(int milliseconds) = 0;

Q_SIGNALS:
    /// A port was added, removed, renamed, opened or closed, or anything
    /// about it other than its traffic counters changed.
    void ports_changed();
    /// A link was added, removed or changed, other than its counters.
    void links_changed();
    /// Only traffic counters changed: bytes, operations, errors, drops.  Under
    /// load this fires with every batch of engine events, so a listener must
    /// do no more than redraw the numbers.  A change of anything else emits
    /// `ports_changed` or `links_changed` and the counters come with it.
    void stats_changed();
    void lines_changed(vss::endpoint_id id);
    /// One coalesced batch of engine events, on the GUI thread.
    void batch_ready(const vss::gui::event_batch& events);
    /// The licence in use, or the list of licence files, changed.
    void licence_changed();
    /// The program that runs the ports has gone, and the ports with it.  The
    /// backend keeps showing what it saw last until `engine_back`.  Only for
    /// a studio in another process (`capabilities::background_agent`).
    void engine_lost();
    /// There is a studio again.  `empty` when it has no port, so the ports
    /// have to be started again; it is sent before the backend shows that.
    void engine_back(bool empty);
};

/// Writes what `set_port_plugins` recorded into `document`, which is the
/// setup as the engine has it: a port named in `recorded` takes that list,
/// and a record of a port that is no longer there is dropped, so a name that
/// a later setup uses does not take a plugin part from the one before it.
/// Both backends call this from `snapshot`.
void apply_recorded_plugins(
    vss::config::document& document,
    std::map<std::string, std::vector<vss::config::plugin_binding>>& recorded);

} // namespace vss::gui

#endif // VSS_GUI_BACKEND_STUDIO_BACKEND_HPP
