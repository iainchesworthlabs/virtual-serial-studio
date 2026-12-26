//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_STUDIO_STUDIO_HPP
#define VSS_STUDIO_STUDIO_HPP

#include <vss/config/document.hpp>
#include <vss/core/endpoint.hpp>
#include <vss/core/hub.hpp>
#include <vss/ports/com0com.hpp>
#include <vss/ports/peer_open.hpp>
#include <vss/ports/serial_enumeration.hpp>
#include <vss/ports/serial_transport.hpp>
#include <vss/ports/stable_link.hpp>
#include <vss/ports/vcom_driver.hpp>
#include <vss/ports/virtual_port.hpp>
#include <vss/rules/compile.hpp>
#include <vss/rules/scheduler.hpp>
#include <vss/studio/format_check.hpp>
#include <vss/studio/reconnect.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vss
{

class reconnector;
class responder;

/// How long Windows may take to give a COM number back after the port that
/// had it was removed.  The driver refuses the number with
/// `errc::already_exists` until then.
inline constexpr std::chrono::seconds com_number_removal_wait{90};

/// Calls `make` again for as long as it fails with `errc::already_exists`,
/// which is what the driver says for a COM number that was freed a moment ago
/// and is not free yet.  `since` is when the number was freed; the tries stop
/// `limit` after it, and the last answer is returned.  Any other answer
/// ends it at once.  It sleeps `step` between tries, so call it off the GUI
/// thread.
result<std::shared_ptr<endpoint>> retry_while_number_busy(
    const std::function<result<std::shared_ptr<endpoint>>()>& make,
    std::chrono::steady_clock::time_point since,
    std::chrono::milliseconds step = std::chrono::milliseconds(500),
    std::chrono::milliseconds limit = com_number_removal_wait);

/// A fault `studio::inject_fault` can raise.
///
/// On a mock fixture every one is reported as an error on the fixture's next
/// read, which stops the endpoint and emits an error event.
///
/// On a Windows driver port `parity`, `framing`, `overrun` and
/// `break_condition` are raised at the program that has the port open (see
/// `raise_driver_line_error`); the port keeps running and the studio sees no
/// error event.  `hangup` drops DCD and DSR at that program and `disconnect`
/// takes the port back from it (see `studio::inject_fault`).
enum class fault_kind
{
    parity,
    framing,
    overrun,
    break_condition,
    hangup,
    disconnect,
};

/// What `studio::install_rules` is told besides the set.
struct rules_install_options
{
    /// The seed for a set that has none of its own.
    std::uint64_t run_seed = 0;
    /// How fast the set may fire before it is suspended.
    rules::scheduler_limits limits;
};

/// What `studio::replace_rules` is told besides the new set.
struct rules_replace_options
{
    /// The seed for a new set that has none of its own.
    std::uint64_t run_seed = 0;
    /// How fast the new set may fire before it is suspended.
    rules::scheduler_limits limits;
    /// What a rule of the old set had scheduled is still done when it is
    /// due (a reply that was promised is sent).  When false it is discarded
    /// and counted.
    bool keep_actions = true;
    /// The state the set is in, the slots' values and the rules' counts
    /// carry over to what has the same name in the new set.  When false the
    /// new set starts fresh.
    bool carry_state = false;
};

/// A rule set that was installed.
struct rules_installation
{
    /// The port the set is on.
    endpoint_id place = 0;
    /// Counts the installations of this studio, from 1.
    std::uint64_t generation = 0;
    /// The seed the set draws from: its own, or the run's.
    std::uint64_t seed = 0;
};

/// What the script of a port has done.
struct port_script_counts
{
    /// Requests the rules matched.
    std::uint64_t matches = 0;
    /// Replies and poll steps sent.
    std::uint64_t replies = 0;
    std::uint64_t polls = 0;
};

/// Checks what the scripts of a setup's ports say.  `errc::config_error` for
/// one that `parse_responder_script` refuses, and `problem` then says which
/// and why, such as `ports[1].script: rules[0]: "reply" is missing`.
result<void> check_port_scripts(const config::document& value,
                                std::string& problem);

struct studio_options
{
    hub_options hub;
    /// Start the hub's worker threads immediately.
    bool start_hub = true;
    /// Capture traffic in the ring buffer by default.
    bool capture = true;
    /// Give every pseudo terminal a stable name (a symbolic link named after
    /// the port) and advertise that name instead of `/dev/pts/N`.  Linux and
    /// macOS only; creating a port fails if the link cannot be made.
    bool stable_links = false;
    /// Directory for the links.  Empty means `resolve_link_directory`.
    std::string stable_dir;
    /// Makes the virtual ports of `create_virtual_port`; empty means
    /// `vss::create_virtual_port`.  It is there so that a test can stand in
    /// for the Windows driver, which refuses a COM number for a while after
    /// its port was removed.
    std::function<result<virtual_port_result>(const transport::executor_type&,
                                              virtual_port_kind,
                                              const std::string&, unsigned)>
        make_virtual_port;
    /// Opens the transport of an address, for `attach_serial`, `reopen` and
    /// `reconfigure_port`: the last argument is the settings to open it with,
    /// or null when the address alone describes it.  Empty means the real
    /// one.  It is there so that a test can stand in for a connection that
    /// takes time or fails.
    std::function<std::shared_ptr<transport>(
        const transport::executor_type&, const std::string&,
        const serial_settings*, error_code&)>
        make_transport;
    /// Lists the serial devices, for #studio::set_device_reconnect; empty
    /// means `vss::enumerate_serial_devices`.  It is there so that a test can
    /// unplug a device.
    std::function<std::vector<serial_device_info>()> list_devices;
    /// The first #studio::set_reconnect_policy: a client that loses its
    /// connection is opened again unless this turns it off.
    reconnect_policy reconnect{.enabled = true};
    /// How often a device that went away is looked for.
    std::chrono::milliseconds device_wait_step{1000};
    /// How long `replace` waits for a COM number it freed, and how often it
    /// tries (see `retry_while_number_busy`).
    std::chrono::milliseconds com_number_wait{com_number_removal_wait};
    std::chrono::milliseconds com_number_step{500};
};

/// True when two listening addresses would collide: the same port number on
/// the same kind of socket (TCP and RFC 2217 share one, UDP is the other) and
/// addresses that overlap (equal, or either is every interface).  False when
/// either is not a listening address.
bool listen_uris_overlap(const std::string& first, const std::string& second);

/// The application service shared by the command line tool and the GUI.
///
/// A studio owns a #hub, remembers where every endpoint came from (so the
/// topology can be saved and reloaded) and offers the composite operations
/// the UI is built from: create a virtual port, share a real one, join many
/// into one, bridge to the network.
class studio
{
public:
    explicit studio(const studio_options& options = {});
    ~studio();

    studio(const studio&) = delete;
    studio& operator=(const studio&) = delete;

    vss::hub& engine() noexcept { return *hub_; }
    const studio_options& options() const noexcept { return options_; }

    void start();
    void stop();

    // -- ports -------------------------------------------------------------

    /// Creates an OS virtual port.  `auto` picks the best available: a
    /// pseudo terminal on POSIX, a com0com pair on Windows when one exists,
    /// and an in-process loopback otherwise.
    /// `com_number` is the COM number a port of the Windows driver should have,
    /// 1 to 255; 0 takes whichever Windows picks.  It means something only to
    /// that driver (`virtual_port_kind::windows_driver`, or `auto` where the
    /// driver is installed); every other port ignores it.  A number that
    /// another device has fails with `errc::already_exists` and no port is
    /// made, and a number with no helper service to give it fails with
    /// `errc::unsupported`.
    result<std::shared_ptr<endpoint>>
    create_virtual_port(const std::string& name,
                        virtual_port_kind kind = virtual_port_kind::pty,
                        const endpoint_options& options = {},
                        unsigned com_number = 0);

    /// Gives a port of the Windows driver a different COM number, as Device
    /// Manager's Advanced > COM Port Number does, and returns the new COM name.
    /// The port is restarted, so no program may have it open; see
    /// `set_driver_com_number` for the errors.  The studio remembers the number
    /// the port was given, and `snapshot()` saves it.  `errc::not_found` for an
    /// unknown port and `errc::unsupported` for a port the driver did not make.
    result<std::string> set_com_number(endpoint_id id, unsigned com_number);

    /// Says whether `uri` could be opened as a listening port now.  A port
    /// that listens on the same port number as one the studio already holds,
    /// on the same kind of socket (TCP and RFC 2217 share one, UDP is the
    /// other) and an address that overlaps it (the same address, or either one
    /// is "every interface"), is refused with the system's "address already in
    /// use" value, and so is a bind another program holds when `probe` is
    /// true.  `ignore` is a port to leave out, for the port being edited.  An
    /// address that does not listen is always free.
    result<void> check_listen_free(const std::string& uri,
                                   endpoint_id ignore = 0,
                                   bool probe = false) const;

    /// Attaches a real serial port or a network backend from a URI.
    result<std::shared_ptr<endpoint>>
    attach_serial(const std::string& name, const std::string& uri,
                  const endpoint_options& options = {});

    result<std::shared_ptr<endpoint>>
    attach_serial(const std::string& name, const std::string& uri,
                  const serial_settings& settings,
                  endpoint_options options = {});

    /// Makes a client port (`tcp://` or `rfc2217://`) for a remote end that
    /// refused the connection, or cannot be reached yet.  The port is made
    /// without connecting and stops at once, as a lost connection does, and
    /// the reconnector connects it when the remote end answers.  The policy is
    /// turned on, with its defaults, when it is off.  `errc::invalid_uri` for
    /// an address that does not connect out.
    result<std::shared_ptr<endpoint>>
    attach_waiting(const std::string& name, const std::string& uri,
                   const serial_settings& settings = {});

    /// Changes what a network port is: server or client, its address, bind
    /// port, allow list and every other part of the address.  The port keeps
    /// its id, its name and its links; its connection is made again from
    /// `uri`.  A listener lets go of its address first, so a change that keeps
    /// the address works, and is listening on the old one again when the new
    /// one cannot be opened.  An address another port listens on is refused
    /// (`check_listen_free`).  With `keep_trying`, a client whose remote end
    /// refuses is left waiting, as `attach_waiting` makes it.
    /// `errc::unsupported` for a port that is not a network port,
    /// `errc::invalid_uri` for an address that is not one, `errc::not_found`
    /// for an unknown port.
    result<void> set_address(endpoint_id id, const std::string& uri,
                             bool keep_trying = false);

    /// Creates a scriptable in-memory device.
    result<std::shared_ptr<endpoint>>
    create_mock_port(const std::string& name,
                     const serial_settings& settings = {},
                     const std::string& target = "scripted");

    /// Raises `fault` on a port.
    ///
    /// On a mock fixture the fixture reports `fault` on its next read.  The
    /// call is queued on the endpoint's strand, so it is safe from any thread
    /// and returns before the fault is delivered.
    ///
    /// On a driver port (a virtual port of the Windows driver) `parity`,
    /// `framing`, `overrun` and `break_condition` are raised at the program
    /// that has the port open, and the result is that of
    /// `raise_driver_line_error`: it returns before the driver has applied the
    /// error, and the driver drops the error when no program has the port
    /// open.  Unlike a fixture fault it does not stop the endpoint and reports
    /// no error event.  `hangup` drops DCD and DSR at the program, as
    /// `endpoint::set_line` does, and they stay low until something raises
    /// them again; lines that were low already do not change.  `disconnect`
    /// takes the port back from the program as `revoke_port` does: its handle
    /// stops working, as that of an unplugged device does, and the port can be
    /// opened again at once.  Neither stops the endpoint.
    ///
    /// `errc::not_found` for an unknown endpoint and `errc::unsupported` for
    /// any other port.
    result<void> inject_fault(endpoint_id id, fault_kind fault);

    /// Makes a mock fixture speak: `data` arrives on the fixture as if the
    /// device had sent it, so the hub carries it along the fixture's links.
    /// (`endpoint::write` is the other way round: it hands bytes to the
    /// device, which a mock only records.)  Like `inject_fault` the call is
    /// queued on the endpoint's strand, so it is safe from any thread.
    /// `errc::not_found` for an unknown endpoint and `errc::unsupported` for a
    /// port that is not a fixture.
    result<void> inject_data(endpoint_id id, bytes_view data);

    /// Sends a serial break of `length` (1 microsecond to 10 seconds) from the
    /// port.  A mock fixture speaks it, as `inject_data` does for bytes: one
    /// break arrives on the fixture and the hub carries it along its links.
    /// Any other port is sent a `begin` now and an `end` when `length` has
    /// passed, in order with the bytes written to it, so a port that holds the
    /// line while a break lasts holds it for `length`.  The length on a real
    /// wire is as accurate as the system's timer, about a millisecond on
    /// Windows.  `errc::not_found` for an unknown endpoint, `errc::not_open`
    /// for one that is not open, `errc::invalid_argument` for a length out of
    /// range, and `errc::unsupported` for a port that cannot show a break
    /// (`endpoint_info::can_show_break`).
    result<void> send_break(endpoint_id id, std::chrono::microseconds length);

    /// Makes a mock fixture answer every byte the hub writes to it with the
    /// same byte, as if the device had sent it back, or stops that.  The
    /// same errors as `inject_data`, and `errc::unsupported` for a fixture
    /// that has a script.  Two echoing fixtures linked to each
    /// other pass a byte back and forth for ever.
    result<void> set_fixture_echo(endpoint_id id, bool on);

    /// True while the fixture echoes.
    bool fixture_echo(endpoint_id id) const;

    /// Makes a port answer by itself: `script` is the text of a script for
    /// `responder`, and an empty text ends it.  The script takes the place of
    /// the one that was there and starts at the call.  On a fixture it stands
    /// as the device at the end of the port's links.  On any other port it
    /// stands in for a program, so on a virtual port it answers whatever
    /// opens the port.  `snapshot` saves it.
    ///
    /// `errc::config_error` for a text that is not a valid script, with the
    /// reason in `detail`; `errc::unsupported` for a fixture that echoes (both
    /// would answer); `errc::not_found` for an unknown port.  Nothing changes
    /// on an error.
    result<void> set_port_script(endpoint_id id, std::string_view script,
                                 std::string* detail = nullptr);
    /// The script of a port as compact JSON, or empty for none.
    std::string port_script(endpoint_id id) const;
    /// What the script of a port has done, or nothing when it has none.
    std::optional<port_script_counts> port_script_stats(endpoint_id id) const;

    // -- response timing rules ---------------------------------------------

    /// Installs a compiled rule set on the port it names (see
    /// docs/response-timing.md).  The set's run starts at the call: its
    /// timeline and its seed are counted from it.
    ///
    /// A `peer` set stands for the device on the far side of the port: from
    /// the next chunk the port reads, it matches what the program on the port
    /// wrote, and answers by writing to the port.  A `station` set is the
    /// device at the end of a link, and is taken only for a mock fixture:
    /// from the next bytes its links deliver to the fixture it matches them,
    /// and what it replies is spoken by the fixture, so it travels the
    /// fixture's links like any other byte the device sends.  What the
    /// fixture itself says passes through such a set unnoticed.  Such a set
    /// drives the fixture's own DTR and RTS, which the hub carries across the
    /// link: the program on the other side sees DSR, DCD and CTS move.
    ///
    /// This build installs rules that match `bytes`, `quiet_us` or a
    /// `signal`.  Anything else is refused with `errc::unsupported` and never
    /// approximated: the `inline` role, a `station` set on a port that is not
    /// a fixture (the reason names what that port is), a `station` set on a
    /// fixture that echoes, a rule on `lines` or `port`, an `ask`, a
    /// `line_error` on a port that takes none, a line a device does not
    /// drive, a line other than DTR and RTS in the `lines` action of a
    /// `station` set, RI anywhere, and a `lines` action of a `station` set
    /// at a port that drives no control line.  `errc::not_found` for a port
    /// that does not exist, `errc::already_exists` for one that has a set,
    /// and `errc::queue_full` when the studio has `rules::max_hub_sets` sets
    /// already or the set would take their compiled sizes past
    /// `rules::max_hub_bytes`.  `problems`, when given, says what was
    /// refused and where.
    result<rules_installation>
    install_rules(std::shared_ptr<const rules::compiled_rule_set> set,
                  const rules_install_options& options = {},
                  std::vector<rules::problem>* problems = nullptr);

    /// Puts a new rule set in the place of the one its port has, without
    /// missing or repeating a byte of what the port reads.  The new set is
    /// checked as `install_rules` checks it, and nothing changes if it is
    /// refused.  Bytes the old set had seen and not matched count as the
    /// start of a pattern for the new one, so a frame that straddles the
    /// change is matched once, by the new rules.  The new set's run starts
    /// at the call, with a new generation and a full budget; it is not
    /// suspended even if the old one was.  What is left of the old set's
    /// timeline is discarded.  `options` says what happens to the actions
    /// the old set's rules had scheduled and to its state.
    ///
    /// `errc::not_found` for a port with no set, or no port of that name;
    /// `errc::queue_full` when the new set would take the compiled sizes
    /// past `rules::max_hub_bytes`; otherwise as `install_rules`.
    result<rules_installation>
    replace_rules(std::shared_ptr<const rules::compiled_rule_set> set,
                  const rules_replace_options& options = {},
                  std::vector<rules::problem>* problems = nullptr);

    /// Removes the rule set of a port.  What it had scheduled is discarded,
    /// and when the call returns the set does nothing more: an action that
    /// was under way has finished.  The traffic is not touched.
    /// `errc::not_found` for a port with no set.  Removing a port removes
    /// its set.
    result<void> remove_rules(endpoint_id place);

    /// Raises a signal of a port's rule set: the first rule listed that
    /// matches it fires, as if the bytes it carries had been matched.
    /// `cause` is the time, on the hub's clock, of the event that the
    /// signal is the answer to; a rule may time its actions from it.  A
    /// signal counts against the set's budget of firings.
    ///
    /// `errc::not_found` for a port with no set or a signal the set does
    /// not declare, and `errc::invalid_argument` for more than
    /// `rules::max_signal_bytes` or a `cause` that is in the future or more
    /// than `rules::max_signal_age` old.  A set that is suspended ignores
    /// the signal, and the call succeeds.
    result<void> raise_signal(endpoint_id place, std::string_view signal,
                              bytes_view carried, time_point cause);

    /// Puts new bytes in the slot `slot` of a port's rule set.  A reply
    /// that the set builds after the call has them; one built before has
    /// the old bytes.  `errc::not_found` for a port with no set or a slot
    /// the set does not have, and `errc::invalid_argument` for more than
    /// `rules::max_slot_bytes`.
    result<void> set_slot(endpoint_id place, std::string_view slot,
                          bytes_view value);

    /// Suspends a port's rule set, and ends a suspension (see
    /// `rules::scheduler::suspend`).  A set that fires faster than its
    /// budget is suspended by the engine and stays so until it is resumed;
    /// `rule_stats` says whether it is, and why.  `errc::not_found` for a
    /// port with no set.  Suspending a suspended set and resuming a running
    /// one do nothing and succeed.
    result<void> suspend_rules(endpoint_id place);
    result<void> resume_rules(endpoint_id place);

    /// The counters of a port's rule set, exact at the instant of the call.
    result<rules::scheduler_stats> rule_stats(endpoint_id place) const;

    /// The generation of the set on a port, if it has one.
    std::optional<std::uint64_t> rules_generation(endpoint_id place) const;

    /// Gives a port new serial settings and keeps its name, id and links.
    /// What happens depends on how the port was made:
    /// - a mock fixture gets a new fixture with the settings, under the same
    ///   endpoint (an echo that was on stays on);
    /// - a port made from an address (a serial device, `rfc2217://`) is
    ///   opened again with the settings, as `reopen` does;
    /// - a virtual port or a loopback keeps running: the program that opens
    ///   it sets its own speed, so only the values the studio saves change.
    /// A `tcp://` or `udp://` port has no line settings: `errc::unsupported`.
    /// `errc::invalid_argument` for settings `validate` refuses and
    /// `errc::not_found` for an unknown port.  A port that cannot be opened
    /// with the new settings keeps the old ones and reports why.  It can block
    /// while a transport opens, so do not call it from the GUI thread.
    /// `endpoint_info::serial` keeps the value the endpoint was made with;
    /// `port_settings` returns the current one.
    result<void> reconfigure_port(endpoint_id id,
                                  const serial_settings& settings);

    /// The serial settings the studio keeps for a port, which `snapshot` saves.
    std::optional<serial_settings> port_settings(endpoint_id id) const;

    /// Removes a port and the links that cannot go on without it.  A bus goes
    /// on while it has two members, and a link with several sources (a join)
    /// goes on while it has its target and one source.
    result<void> remove_port(endpoint_id id);
    result<void> remove_port(std::string_view name);

    /// Gives a port a new name, in the hub and in the studio's records, so
    /// events, links and a saved snapshot all use it.  A pseudo terminal is
    /// advertised by a link named after the port; the link is made again
    /// under the new name and the old one removed.  Every other kind keeps
    /// the path it was created with.  `errc::invalid_argument` for an empty
    /// name, `errc::already_exists` when another port has the name and
    /// `errc::not_found` for an unknown port.
    result<void> rename_port(endpoint_id id, const std::string& name);

    /// The ports the studio made through the Windows driver, with the COM name
    /// each has now.  Empty everywhere but Windows.
    std::unordered_map<endpoint_id, std::string> driver_ports() const;

    /// What the driver says about the program that has the driver port `id`
    /// open: its process and line settings.  Empty for a port that is not a
    /// driver port, and for one the driver has not yet reported on.
    std::optional<driver_peer_info> driver_holder(endpoint_id id) const;

    /// Takes the driver port `id` back from the program that has it open: the
    /// program keeps running, but its handle stops working and another program
    /// can open the port.  The answer is the process that had it, or 0 when
    /// none did. `errc::not_found` for an unknown port and `errc::unsupported`
    /// for a port that is not a driver port; see `revoke_driver_port` for the
    /// rest.
    result<std::uint32_t> revoke_port(endpoint_id id);

    /// For each pseudo terminal port, whether a program other than the studio
    /// has its device open.  A port the platform cannot observe is left out,
    /// so a missing entry means "unknown", never "not open".  The process
    /// table is read once for every port, so call it for all of them
    /// together and not more than about once a second.
    std::unordered_map<endpoint_id, peer_open_state> peer_states() const;

    /// Opens the port again from what the studio kept of how it was made,
    /// and puts the new transport under the same endpoint, so the name, the id
    /// and every link stay.  For a port made from an address (a serial device,
    /// `tcp://`, `rfc2217://`, a listener) it opens that address again with the
    /// settings it had; for a port of the Windows driver it makes a new driver
    /// port with the COM number it was asked to have, after closing the dead
    /// one so its number is free, and the COM name can differ when no number
    /// was asked for.  Works on a port that is open too (a restart).
    /// `errc::not_found` for an unknown port and `errc::unsupported` for one
    /// that cannot be made again (a mock fixture, a pseudo terminal, an
    /// in-process loopback).  A port that cannot be opened reports why and is
    /// left as it was.  A port that is removed while the new transport is
    /// being made stays removed: the transport is closed and the result is
    /// `errc::not_found`.  It can block while the transport connects, so do
    /// not call it from the GUI thread.
    result<void> reopen(endpoint_id id);

    /// Turns the retry of lost connections on or off.  With the policy on, a
    /// `tcp://` or `rfc2217://` client whose connection drops (not a listener,
    /// not a serial device) is opened again after a delay that doubles with
    /// each failure; every step is logged as a `log_message` event on the
    /// endpoint.  On from the start (`studio_options::reconnect`).
    void set_reconnect_policy(const reconnect_policy& policy);

    /// Turns the wait for unplugged devices on or off.  With it on, a serial
    /// device that stops is looked for until it is back, and its port is then
    /// opened again with the settings and links it had.  A USB adapter is
    /// known by its identity (`serial_device_info::identity`), so it is found
    /// under a new name too, and another adapter that took the old name is
    /// left alone; `snapshot` then gives the new name.  #connection says
    /// whether a port waits.  Off by default.
    void set_device_reconnect(bool enabled);

    /// Where a network client is in connecting, for a window to show.  Only
    /// a port made from an address has one; `nullopt` for any other port.
    struct connection_status
    {
        /// The address the port was made from, as `snapshot()` writes it.
        std::string uri;
        /// The studio is waiting to try again.
        bool retrying = false;
        /// Tries that have failed in the running sequence.
        unsigned attempts = 0;
        /// Why the last try failed, or empty before one has.
        std::string last_error;
        /// The same error as category and number, such as "system:10061".
        std::string last_error_code;
        /// How long until the next try; zero when none is waiting.
        std::chrono::milliseconds next_try_in{0};
    };
    std::optional<connection_status> connection(endpoint_id id) const;

    /// Closes a port that was made from an address (a network client or
    /// server, or a serial device) and keeps it: its name, id and links stay,
    /// and no try to open it again is made until #start_port.  A client's
    /// retries stop, a server lets go of its address and drops its clients.
    /// `errc::unsupported` for a port with no address (a virtual port, a
    /// fixture) and `errc::not_found` for an unknown one.  Not saved by
    /// `snapshot()`: the setup file has no field for it.
    result<void> stop_port(endpoint_id id);
    /// Opens a stopped port again.  A client whose remote end refuses is left
    /// retrying, as `attach_waiting` makes it; any other port that cannot
    /// open returns the error and stays stopped.
    result<void> start_port(endpoint_id id);
    /// `nullopt` when the port cannot be stopped (see #stop_port), else
    /// whether it is stopped now.  A port that was opened again by other
    /// means is not stopped.
    std::optional<bool> port_stopped(endpoint_id id) const;

    /// Pauses a port that was made from an address: the same close as
    /// #stop_port (the port, its id and links stay, a client does not try to
    /// open it again, a server lets go of its address and drops its clients,
    /// and what a link sends to it is not delivered and not held: the closed
    /// port refuses the write), but a pause is the user's temporary hold, so `snapshot()`
    /// writes it (`paused` in the port's entry) and opening that setup pauses
    /// the port again.  Same errors as #stop_port.
    result<void> pause_port(endpoint_id id);
    /// Opens a paused port again, as #start_port does for a stopped one.
    result<void> resume_port(endpoint_id id);
    /// `nullopt` when the port cannot be paused (see #stop_port), else
    /// whether it is paused now.
    std::optional<bool> port_paused(endpoint_id id) const;
    reconnect_policy current_reconnect_policy() const;

    /// The ports of the Windows driver whose endpoint has stopped: the helper
    /// service or the driver was restarted, or the port was removed from
    /// outside, and the programs that had the COM port lost it.  The ports
    /// are still in the topology with their links; #recreate_lost_ports makes
    /// them again.  Empty on every other platform.
    std::vector<endpoint_id> lost_ports() const;

    /// What #recreate_lost_ports did.
    struct recreate_report
    {
        std::vector<endpoint_id> recreated;
        std::vector<std::pair<endpoint_id, error_code>> failed;
    };

    /// Calls #reopen for every lost port.  A port that fails is reported and
    /// the rest go on.  Blocks for as long as the driver takes to make the
    /// ports, a second or two each.
    recreate_report recreate_lost_ports();
    /// The links whose members run at different baud rates or framing, from
    /// what each port reports now (see #find_format_mismatches).  Cheap; the
    /// window and `vss_cli run` ask on every refresh.
    std::vector<format_mismatch> format_mismatches() const;

    /// What other applications should open for this endpoint.
    std::string advertised_path(endpoint_id id) const;

    endpoint_options default_options() const;

    std::shared_ptr<endpoint> find(std::string_view name) const;
    std::vector<endpoint_info> endpoint_infos() const;
    std::vector<link_info> link_infos() const;

    // -- topology ----------------------------------------------------------

    result<link_id> connect(std::string_view a, std::string_view b);
    result<link_id> split(std::string_view source,
                          const std::vector<std::string>& targets);
    result<link_id> join(const std::vector<std::string>& sources,
                         std::string_view target);
    result<link_id> redirect(std::string_view from, std::string_view to);
    result<link_id> monitor(std::string_view from, std::string_view to);

    /// Puts the named ports on one shared multi-drop bus: each hears every
    /// other and none hears itself.  Modem lines are not carried.  See
    /// #hub::bus for the rules, including how a bus meets other links.
    ///
    /// `options` may carry a `delay_ms` and `jitter_ms`, and a `half_duplex`
    /// line; the other fields are fixed for a bus.
    result<link_id> bus(const std::vector<std::string>& members,
                        const link_options& options = {});
    result<void> disconnect(link_id id);

    /// Adds the named port as one more target of a two-way link or a split
    /// that exists, or takes one out, and leaves the link's other ports
    /// linked and its id unchanged.  See #hub::add_target and
    /// #hub::remove_target for the rules and the errors; an unknown name is
    /// `errc::not_found`.  A removed port stays in the studio.  `snapshot()`
    /// saves the link with the targets it has now: a two-way link that was
    /// given a second target is saved as a split.
    result<void> add_target(link_id id, std::string_view target);
    result<void> remove_target(link_id id, std::string_view target);

    /// Changes the delay, jitter, merge policy, modem lines and wiring of a
    /// link that exists in place: the link keeps its id, ports and counters.
    /// See #hub::set_link_options for the rules and the errors, including that
    /// the bytes a delayed link still holds are discarded when its delay
    /// changes.  `snapshot()` saves the options the link has now (the wiring
    /// only while the lines are on): a one-way link with one source and no
    /// modem lines is saved as a monitor, and as a redirect once it carries
    /// lines.
    result<void> set_link_options(link_id id, const link_options& options);

    /// Adds the named port as one more source of a one-way link that exists
    /// (a join, a redirect or a monitor), or takes one out, and leaves the
    /// link's other ports linked and its id unchanged.  See
    /// #hub::add_source and #hub::remove_source for the rules and the errors;
    /// an unknown name is `errc::not_found`.  A removed port stays in the
    /// studio.  `snapshot()` saves the link with the sources it has now: a
    /// one-way link with several sources is saved as a join, and with one
    /// again as a redirect (or a monitor, when it carries no modem lines).
    result<void> add_source(link_id id, std::string_view source);
    result<void> remove_source(link_id id, std::string_view source);

    /// Puts the named port on a bus that exists, or takes one off it, and
    /// leaves the other members on it and the bus's id unchanged.  See
    /// #hub::add_member and #hub::remove_member for the rules and the errors;
    /// an unknown name is `errc::not_found`.  A removed port stays in the
    /// studio.
    result<void> add_member(link_id id, std::string_view member);
    result<void> remove_member(link_id id, std::string_view member);

    // -- scenarios ---------------------------------------------------------

    struct share_result
    {
        endpoint_id source = 0;
        std::vector<endpoint_id> listeners;
        link_id link = 0;

        friend bool operator==(const share_result&,
                               const share_result&) = default;
    };

    /// Opens `uri` once and gives every listener its own virtual port.
    result<share_result> share_serial(const std::string& uri, int listeners);

    /// Merges several ports into one endpoint named `target_name`.
    result<link_id> join_ports(const std::vector<std::string>& source_uris,
                               const std::string& target_uri);

    struct network_attachment
    {
        endpoint_id port = 0;
        link_id link = 0;
        /// The remote end refused and the port waits for it.
        bool waiting = false;
        /// The port that was made for the network port to link to, when none
        /// was given, or 0.
        endpoint_id created = 0;

        friend bool operator==(const network_attachment&,
                               const network_attachment&) = default;
    };

    /// Puts a network port (a server, or a client of another computer) beside
    /// a port that is already there and links the two, two-way.  The port
    /// that is already there is used as it is; it is never opened again by
    /// address.  Either both are made or nothing is: a failure removes the
    /// network port.  An address that another port listens on is refused by
    /// `check_listen_free`.  With `keep_trying`, a client whose remote end
    /// refuses is made as `attach_waiting` makes it.  `errc::not_found` for
    /// an unknown port.  With 0 for `existing` a Studio port is made first
    /// (named `name`, the best virtual port the system has) for the network
    /// port to link to, and goes again with the rest on a failure.
    result<network_attachment> attach_network(endpoint_id existing,
                                              const std::string& name,
                                              const std::string& uri,
                                              bool keep_trying = false);

    /// Connects two endpoints named by URI and returns the link.
    /// With `follow_program` the real serial port of the two runs at the speed
    /// that the program on the other side sets
    /// (`serial_settings::follow_program`); `errc::invalid_argument` when
    /// neither is one.
    result<link_id> bridge(const std::string& from_uri,
                           const std::string& to_uri,
                           bool follow_program = false);

    // -- persistence -------------------------------------------------------

    /// `apply` makes the ports and links of a setup, and `snapshot` writes
    /// down the ones that are running.  The plugin bindings of a setup (the
    /// `plugins` list of a port or a link) pass through both: `apply` keeps
    /// each list with the port or link it made and runs none of it, and
    /// `snapshot` writes the list back.  A list goes when its port or link
    /// is removed, and a port or link made in any other way has none.
    ///
    /// `apply` only adds: the ports and links of the setup are made on top of
    /// what runs, and a name that is taken gets a number (`a-2`).  It is for a
    /// studio that has nothing yet, such as the start of `vss_cli run` or the
    /// restore of the running setup at start-up.
    ///
    /// A mock port keeps its `mock_target`; for a fixture made from an
    /// address such as `mock://modem` it is the part after `mock://`.  A
    /// document applied to a studio with no ports gives the setup its `name`
    /// and `description`, which `snapshot` writes back; one applied to ports
    /// that are already there leaves them as they were.  Removing the last
    /// port makes the setup `untitled` with no description again, so a new
    /// setup does not take the name of the one before it.  A function that
    /// replaces the running setup may keep ports, and then the rule for
    /// `apply` (no ports before the call) does not hold: it must set the
    /// name and description itself, and put the old ones back if it fails.
    result<void> apply(const config::document& value,
                       bool rollback_on_error = true);

    /// Makes what runs equal to `value`: after it, the ports and links are
    /// the setup's and no others, and the setup has its name and description.
    /// Ports are kept in the order of the document.
    ///
    /// A running port that has the same record as a port of the setup (the
    /// same name and every field, as `snapshot` writes it) is kept as it is,
    /// so its endpoint, its id and, on Windows, its COM number stay.  A link
    /// between kept ports that is the same as a link of the setup is kept
    /// too, with its id, wiring, owner and counters, and the data on it is not
    /// interrupted.  Every other link is removed and the setup's are made;
    /// data a port sends while its links are being changed is lost.  The
    /// other running ports are removed.  Windows does not give a COM number
    /// back for a while after its port was removed, so a port that the call
    /// removes and makes again with the same number is tried again until
    /// Windows lets go, for up to `com_number_removal_wait`.
    ///
    /// A setup that `config::validate` refuses changes nothing.  When
    /// anything else fails, what the call made is removed, what it removed is
    /// made again from what ran as far as that is possible (a port that comes
    /// back is a new endpoint, and the rule sets and echo of what was
    /// removed are lost), the name and description are put back, and the
    /// first error is returned.  `apply` and `replace` run one at a time.  It
    /// can block while ports open, so do not call it from the GUI thread.
    result<void> replace(const config::document& value);
    /// The setup as it is now.  Ports are written in the order they were
    /// made, so a setup that is opened and saved again keeps its order.  The
    /// result always passes `config::validate`.
    config::document snapshot() const;

    /// What only the window shows, as `snapshot` writes it: where the tiles
    /// of the diagram are and what the user chose for each job.  The studio
    /// keeps it with the ports: a port that is renamed takes its notes along,
    /// and one that is removed loses them.
    config::window_notes window_notes() const;
    /// Changes the notes.  An entry for a port that is not there is left out;
    /// a value the file could not hold is `errc::config_error`.
    result<void> set_window_notes(config::window_notes notes);

    // -- environment -------------------------------------------------------

    com0com_installation detect_com0com() const;
    std::vector<serial_device_info> serial_devices() const;
    /// The COM numbers a new Studio port cannot take (see
    /// `vss::unavailable_com_numbers`); `nullopt` when it cannot be asked.
    std::optional<std::vector<unsigned>> reserved_com_numbers() const;
    /// Every number Windows keeps for a port that is not listed, Studio's own
    /// removed ports included (see `vss::reserved_com_numbers`).  A port that
    /// was made here before is made again in a fraction of a second.
    std::optional<std::vector<unsigned>> kept_com_numbers() const;
    /// What holds each COM number (see `vss::com_number_holders`).
    std::optional<std::vector<com_number_holder>> com_number_holders() const;

private:
    struct port_record
    {
        endpoint_id id = 0;
        std::string name;
        std::string kind = "virtual";
        std::string uri;
        std::string target;
        std::string virtual_kind = "auto";
        std::string advertised;
        std::optional<stable_link> link;
        serial_settings serial;
        bool capture = true;
        /// The device to wait for when the port stops, where one is known
        /// (see #watch_device).
        std::optional<remembered_device> device;
        /// The fixture behind a mock port, or empty for every other kind.
        std::weak_ptr<serial_transport> fixture;
        /// The hub subscription of a fixture's echo, or 0.
        subscriber_id echo = 0;
        /// The device a mock fixture plays, so it can be made again.
        std::string mock_target;
        /// What plugins provide at this port, as the setup that was applied
        /// said.  Kept for `snapshot`; the studio runs none of it.
        std::vector<config::plugin_binding> plugins;
        /// The port's script as compact JSON, and what carries it out.
        std::string script;
        std::shared_ptr<responder> scripted;
        /// For a port of the Windows driver: the number it was asked to have
        /// (0 for whichever Windows picked), and its transport, which the
        /// number is changed through.
        unsigned com_number = 0;
        std::weak_ptr<transport> driver;
        /// The port was opened with settings given apart from its address, so
        /// a reopen gives them again; otherwise the address alone describes it.
        bool settings_given = false;
        /// Closed by #stop_port or #pause_port and not to be opened until
        /// #start_port or #resume_port.  Only a pause is written by
        /// `snapshot`.
        enum class run_state : unsigned char
        {
            running,
            stopped,
            paused
        };
        run_state run = run_state::running;
        /// Where the port is in the setup: `snapshot` writes ports in this
        /// order, then by id.  `register_port` gives the next number, and
        /// `apply` and `replace` set it from the place in the document.
        std::size_t order = 0;
    };

    result<void> reconfigure_port_untraced(endpoint_id id,
                                           const serial_settings& settings);
    result<std::string> set_com_number_untraced(endpoint_id id,
                                                unsigned com_number);
    result<void> reopen_untraced(endpoint_id id);
    result<void> stop_port_untraced(endpoint_id id);
    result<void> start_port_untraced(endpoint_id id);
    result<link_id> connect_untraced(std::string_view a, std::string_view b);
    result<link_id> monitor_untraced(std::string_view from,
                                     std::string_view to);
    result<std::shared_ptr<endpoint>>
    create_virtual_port_untraced(const std::string& name,
                                 virtual_port_kind kind,
                                 const endpoint_options& options,
                                 unsigned com_number);
    result<std::shared_ptr<endpoint>>
    attach_serial_untraced(const std::string& name, const std::string& uri,
                           const serial_settings& settings,
                           endpoint_options options);
    result<std::shared_ptr<endpoint>>
    attach_serial_untraced(const std::string& name, const std::string& uri,
                           const endpoint_options& options);
    result<void> hold_port(endpoint_id id, port_record::run_state how);
    result<void> release_port(endpoint_id id);
    std::optional<bool> held_as(endpoint_id id,
                                port_record::run_state wanted) const;

    struct rules_record
    {
        std::shared_ptr<rules::scheduler> scheduler;
        std::uint64_t generation = 0;
        /// Sets that were replaced and may still have promised actions to
        /// carry out.  Closed with the set.
        std::vector<std::shared_ptr<rules::scheduler>> replaced;
    };

    /// What a set needs checked and made before it goes on its port.
    struct rules_plan
    {
        std::shared_ptr<endpoint> place;
        rules::scheduler_hooks hooks;
        /// The role the set asked for, which is `peer` or `station` once the
        /// set is accepted.
        rules::role as = rules::role::peer;
    };

    /// Checks a set against this build and its port.  On a refusal `found`
    /// says what and where.
    result<rules_plan> plan_rules(const rules::compiled_rule_set* set,
                                  std::vector<rules::problem>& found);

    /// The set of a port, if it has one.
    std::shared_ptr<rules::scheduler> rules_of(endpoint_id place) const;

    /// Does one action of a rule set on its port, as the role the set stands
    /// in: a `peer` set writes to the port, a `station` set is spoken by the
    /// fixture.  Called on the set's scheduler strand.
    void carry_out_rule_action(endpoint_id id,
                               const std::shared_ptr<endpoint>& port,
                               rules::role as,
                               const rules::planned_action& action);
    /// Closes every rule set, so that none calls the studio again.
    void close_all_rules();

    /// The transport behind a mock port: `errc::not_found` for an unknown id
    /// and `errc::unsupported` for a port that is not a fixture.
    result<std::shared_ptr<serial_transport>> fixture_for(endpoint_id id) const;

    result<std::shared_ptr<endpoint>>
    register_port(port_record record, std::shared_ptr<transport> transport,
                  const endpoint_options& options);

    result<std::shared_ptr<endpoint>>
    create_auto_virtual_port(const std::string& name,
                             const endpoint_options& options,
                             unsigned com_number = 0);

    /// Makes the stable link for a new pseudo terminal when the options ask
    /// for one, and points the record's advertised path at it.
    result<void> link_pty(port_record& record);

    /// Makes one port of a setup by the call that matches its kind, and keeps
    /// the plugin bindings of the entry with it.  Used by `apply` and
    /// `replace`.
    result<std::shared_ptr<endpoint>> make_port(const config::port_entry& port);

    /// Makes the links of a setup.  `ids` says which port each name is, and
    /// the id of every link that was made is added to `made`, also when a later
    /// one fails.  A name that is not in `ids` is `errc::config_error`.
    result<void>
    make_links(const std::vector<config::link_entry>& links,
               const std::unordered_map<std::string, endpoint_id>& ids,
               std::vector<link_id>& made);

    /// Starts the scripts of the ports a setup made, each a port and its
    /// script.  `apply` and `replace` call it after `make_links`: a script
    /// can speak at once, and what it says before the links are there is
    /// lost.
    result<void> start_scripts(
        const std::vector<std::pair<endpoint_id, std::string>>& scripts);

    /// The entry `snapshot` writes for a record, and what a running port is
    /// compared with when a setup replaces it.
    static config::port_entry entry_of(const port_record& record);

    /// Gives the ports the order numbers `snapshot` sorts by: the order of
    /// `ids`, after every number given before.
    void set_order(const std::vector<endpoint_id>& ids);

    std::string unique_name(std::string_view base) const;
    std::vector<endpoint_id> resolve_all(const std::vector<std::string>& names,
                                         error_code& ec) const;

    /// True when a physical path or an advertised path is already claimed by
    /// this studio, so the same OS port is never wired into the hub twice.
    bool path_in_use(const std::string& path) const;
    void claim_paths(const std::string& target, const std::string& advertised);

    /// Drops the plugin bindings of links that are gone: a link goes with
    /// its ports, and nothing tells the studio when it does.
    void forget_plugins_of_removed_links();
    /// Opens the transport of an address: the one of `make_transport` when a
    /// test set it, otherwise the real one.
    std::shared_ptr<transport> open_address(const std::string& uri,
                                            const serial_settings* settings,
                                            error_code& ec) const;
    /// #open_address for a port that is being made.  A listener that was just
    /// removed can hold its address for a moment longer, so an address that is
    /// refused for that reason is asked for again, for a short time at most.
    std::shared_ptr<transport> open_new_address(const std::string& uri,
                                                const serial_settings* settings,
                                                error_code& ec);
    /// True when a listener on an address that overlaps `uri` was removed so
    /// short a time ago that it can still hold it.
    bool listener_just_removed(const std::string& uri);
    /// Drops the entries of `removed_listeners_` that are too old to matter.
    /// Call it with `record_mutex_` held.
    void forget_old_listeners_locked();
    /// Gives `fresh` to the endpoint `found`, which `reopen` and
    /// `reconfigure_port` made it for while no lock was held.  When the port
    /// was removed in the meantime, `fresh` is closed, nothing is started and
    /// the result is `errc::not_found`.
    result<void> hand_over(endpoint_id id,
                           const std::shared_ptr<endpoint>& found,
                           std::shared_ptr<transport> fresh);
    /// Starts to watch the device of a port, when the wait for unplugged
    /// devices is on and the port is open on a device that is listed.
    void watch_device(endpoint_id id);
    /// The devices now: those of `list_devices` when a test set it.
    std::vector<serial_device_info> list_devices() const;
    /// The port was opened again on `uri`, as its device has a new name.
    /// `path` is the public path of the new transport.
    void note_device_moved(endpoint_id id, const std::string& uri,
                           const std::string& path);
    /// One try of the retry policy for a lost connection, or for a device.
    result<void> reconnect_attempt(endpoint_id id);
    result<void> reconnect_attempt_untraced(endpoint_id id);
    /// True for an endpoint the retry policy applies to.
    static bool reconnects(const port_record& record);
    /// Makes a network port that is not open, for a try to open it later, and
    /// turns the retry policy on when it is off.
    result<std::shared_ptr<endpoint>>
    make_waiting(const std::string& name, const std::string& uri,
                 const serial_settings& settings);

    studio_options options_;
    std::shared_ptr<vss::hub> hub_;
    std::shared_ptr<reconnector> reconnector_;
    std::atomic<bool> device_reconnect_{false};
    subscriber_id reconnect_subscription_ = 0;
    subscriber_id trace_subscription_ = 0;
    mutable std::mutex record_mutex_;
    std::unordered_map<endpoint_id, port_record> records_;
    /// A listener that was removed: the address it was bound to, and when.
    struct removed_listener
    {
        std::string address;
        std::chrono::steady_clock::time_point at;
    };
    /// The listeners removed a short time ago, oldest first.  Guarded by
    /// `record_mutex_`.
    std::vector<removed_listener> removed_listeners_;
    /// The name and description of the setup, from the document that
    /// `apply` made it from.  Guarded by `record_mutex_`.
    std::string setup_name_ = "untitled";
    std::string setup_description_;
    /// See #window_notes.  Guarded by `record_mutex_`.
    config::window_notes window_notes_;
    /// The next order number of a port.  Guarded by `record_mutex_`.
    std::size_t next_order_ = 0;
    /// Held for the whole of `apply` and `replace`, so that two of them never
    /// work on the ports at once.  Taken before `record_mutex_`.
    std::mutex change_mutex_;
    /// The plugin bindings of links, by link, kept for `snapshot` as a
    /// port's are.  Guarded by `record_mutex_`.
    std::unordered_map<link_id, std::vector<config::plugin_binding>>
        link_plugins_;
    std::unordered_set<std::string> claimed_paths_;
    mutable std::mutex rules_mutex_;
    std::unordered_map<endpoint_id, rules_record> rules_;
    std::uint64_t next_rules_generation_ = 1;
    /// The compiled sizes of the installed sets, together.
    std::size_t rules_bytes_ = 0;
};

} // namespace vss

#endif // VSS_STUDIO_STUDIO_HPP
