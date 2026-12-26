//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_GUI_BACKEND_VIEW_TYPES_HPP
#define VSS_GUI_BACKEND_VIEW_TYPES_HPP

#include <vss/core/control_lines.hpp>
#include <vss/core/error.hpp>
#include <vss/core/event.hpp>
#include <vss/core/link.hpp>
#include <vss/core/serial_settings.hpp>
#include <vss/core/stats.hpp>
#include <vss/core/types.hpp>

#include <QByteArray>
#include <QByteArrayView>
#include <QDateTime>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QtGlobal>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace vss::gui
{

/// What the studio can know about the program on the other side of a port.
///
/// `unknown` is the honest answer for every transport the engine cannot
/// observe today.  The GUI shows "Open" and omits the waiting sentence; it
/// never claims a program has or has not connected.
enum class peer_state
{
    unknown,
    not_open,
    open
};

/// The plain-language shape of a link, derived from the engine's mode,
/// arity and modem-line setting.  Mirrors `studio::snapshot()`.
enum class link_shape
{
    two_way,
    split,
    join,
    one_way,
    monitor,
    /// A shared bus.  The members are `sources`; `targets` is empty.
    bus
};

/// How the canvas draws a link.  A user preference (Settings, Appearance).
enum class link_style
{
    /// Smooth curves that run level for a short way at each port.
    curved,
    /// Right-angle lines with rounded corners.
    elbow
};

/// Where a network client is in reaching the other computer.
enum class connect_phase
{
    /// A try is under way.
    connecting,
    connected,
    /// The last try failed and none is planned.
    failed,
    /// The last try failed and the studio will try again.
    retrying,
    /// Closed on purpose: no try is made until it is started.
    stopped,
    /// Held by the user for a while: closed, no try is made until it is
    /// resumed, and the setup keeps the pause.
    paused
};

/// One thing that happened to a connection, for the short history the
/// Inspector shows.
struct connection_event
{
    QDateTime when;
    QString text;

    friend bool operator==(const connection_event&,
                           const connection_event&) = default;
};

/// What a network client knows about its connection.  Empty on a port that
/// is not a client, and on a backend that cannot say (capability
/// `network_status`).
struct connection_view
{
    /// The address it connects to, for example `tcp://192.168.1.50:4001`.
    QString target;
    connect_phase phase = connect_phase::connecting;
    /// Tries that have failed in the running sequence.
    unsigned attempts = 0;
    /// Why the last try failed, in the engine's words, or empty.  Kept after
    /// the connection comes up, so it is also the last error.
    QString reason;
    /// When this connection came up, as Studio saw it; invalid unless the
    /// phase is `connected`.
    QDateTime connected_at;
    /// The last error as category and number, such as "system:10061".
    QString error_code;
    /// When Studio will try again; invalid unless the phase is `retrying`.
    QDateTime next_try_at;
    /// How many times the connection has come up again after the first.
    unsigned reconnects = 0;
    /// The last events of the connection, oldest first.
    QVector<connection_event> history;
    /// The port's counters when this connection came up.  What it has moved
    /// since is the port's counters less these, so a counter that changes
    /// does not change the connection.
    quint64 base_bytes_rx = 0;
    quint64 base_bytes_tx = 0;
    quint64 base_reads = 0;
    quint64 base_writes = 0;

    friend bool operator==(const connection_view&,
                           const connection_view&) = default;
};

/// One endpoint as the GUI needs it.  Engine snapshots are converted here,
/// once, so no screen includes a core header for display data.
struct port_view
{
    vss::endpoint_id id = 0;
    QString name;
    QString path;
    QString description;
    vss::endpoint_kind kind = vss::endpoint_kind::virtual_port;
    vss::endpoint_state state = vss::endpoint_state::created;
    vss::serial_settings serial;
    vss::control_lines lines;
    vss::endpoint_stats stats;
    bool supports_control_lines = false;
    bool open = false;
    /// A loopback or mock endpoint: no other program can open it.
    bool studio_only = false;
    peer_state peer = peer_state::unknown;
    /// The baud rate and framing the program on the other side has set, where
    /// the engine can tell (a Windows driver port, a Linux or macOS pseudo
    /// terminal).  Empty means unknown, never "default".
    std::optional<vss::line_format> peer_format;
    /// Connected remote clients of a listening endpoint; empty for any other
    /// kind of port, so "none connected" and "not a listener" differ.
    std::optional<std::size_t> clients;
    /// The target and state of a network client; see #connection_view.
    std::optional<connection_view> connection;
    /// The port was made from an address, so it can be stopped and started
    /// again (capability `port_stop`): a network client or server, or a
    /// serial device.  A virtual port or a fixture cannot.
    bool can_stop = false;
    /// Closed on purpose, with its links kept and no retry running.
    bool stopped = false;
    /// Paused by the user (capability `port_pause`): closed like a stopped
    /// port, but a pause is saved in the setup.  Never set with `stopped`.
    bool paused = false;
    /// The serial device went away, and the port opens again by itself when
    /// the device is back.
    bool waiting_for_device = false;
    /// The names of the ports on a shared link that run at a different baud
    /// rate or framing from this one.  Empty when they all agree or the
    /// formats are not known.
    QStringList format_conflicts;
    /// A port the Windows driver made for this studio.  Its COM number can be
    /// changed, and a program that holds it can be made to let go.
    bool driver_port = false;
    /// The engine can show a break to what is on the port's far side, so Send
    /// may send one.  A mock fixture speaks one, a real serial port holds its
    /// line low, and an RFC 2217 listener notifies a client.  False for any
    /// other port, and then no break is sent.
    bool can_send_break = false;
    /// The number in the COM name of a driver port, or 0.
    unsigned com_number = 0;
};

/// The program that has a driver port open, as the driver names it.
struct holder_view
{
    quint32 process_id = 0;
    /// The program's file name, or empty when Windows will not say.
    QString process_name;
    /// The program runs as the user who runs Studio.  Studio ends only such a
    /// program, unless it was started as administrator.
    bool own_user = false;
    /// Studio may end the program.
    bool can_end = false;
};

/// How a program is made to let go of a driver port.
enum class release_method
{
    /// Take the port back: the program keeps running and keeps its handle,
    /// which stops working, and another program can open the port.
    take_back,
    /// End the program, as Task Manager's End task does.
    end_program
};

/// One link as the GUI needs it.
struct link_view
{
    vss::link_id id = 0;
    link_shape shape = link_shape::two_way;
    vss::link_mode mode = vss::link_mode::duplex;
    vss::link_options options;
    QVector<vss::endpoint_id> sources;
    QVector<vss::endpoint_id> targets;
    vss::endpoint_id owner = 0;
    vss::link_stats stats;
};

/// Which input lines each output line drives on the port at the other end of a
/// link.
///
/// The engine only has the boolean null-modem crossing
/// (`link_options::emulate_modem_lines`), so `Capabilities::line_matrix` is
/// false and the real adapter neither reads nor writes this.  The type is the
/// adapter interface the line matrix dialog is built and tested against; it
/// does not change the topology JSON schema or `vss_core`.
struct line_wiring
{
    bool dtr_to_dsr = true;
    bool dtr_to_cts = false;
    bool dtr_to_dcd = true;
    bool dtr_to_ri = false;
    bool rts_to_dsr = false;
    bool rts_to_cts = true;
    bool rts_to_dcd = false;
    bool rts_to_ri = false;

    friend bool operator==(const line_wiring&, const line_wiring&) = default;
};

/// The engine's wires for a wiring of the window, and back.
inline vss::modem_wiring to_modem_wiring(const line_wiring& wiring)
{
    vss::modem_wiring out;
    out.dtr_to_dsr = wiring.dtr_to_dsr;
    out.dtr_to_cts = wiring.dtr_to_cts;
    out.dtr_to_dcd = wiring.dtr_to_dcd;
    out.dtr_to_ri = wiring.dtr_to_ri;
    out.rts_to_dsr = wiring.rts_to_dsr;
    out.rts_to_cts = wiring.rts_to_cts;
    out.rts_to_dcd = wiring.rts_to_dcd;
    out.rts_to_ri = wiring.rts_to_ri;
    return out;
}

inline line_wiring to_line_wiring(const vss::modem_wiring& wiring)
{
    line_wiring out;
    out.dtr_to_dsr = wiring.dtr_to_dsr;
    out.dtr_to_cts = wiring.dtr_to_cts;
    out.dtr_to_dcd = wiring.dtr_to_dcd;
    out.dtr_to_ri = wiring.dtr_to_ri;
    out.rts_to_dsr = wiring.rts_to_dsr;
    out.rts_to_cts = wiring.rts_to_cts;
    out.rts_to_dcd = wiring.rts_to_dcd;
    out.rts_to_ri = wiring.rts_to_ri;
    return out;
}

/// One captured chunk of traffic from the engine's bounded ring buffer.
struct traffic_view
{
    vss::endpoint_id endpoint = 0;
    QString name;
    vss::data_direction direction = vss::data_direction::rx;
    QByteArray data;
    vss::time_point when{};
};

/// One serial device, as returned by the platform enumeration.
struct device_view
{
    QString path;
    QString description;
    QString hardware_id;
    bool virtual_device = false;
    bool com0com = false;
    int com0com_pair = -1;
    QString com0com_side;
    /// True when another process holds the device.  The engine cannot prove
    /// this today, so `EngineStudioBackend` always leaves it false; tests and
    /// a future platform probe can set it.
    bool in_use = false;
};

/// Facts the setup check, launcher strip and status chip read.
/// What stands between this PC and a virtual COM port that other programs can
/// open (Windows).  Each value is one thing to fix, and the first four are
/// fixed by the same guided set-up.
enum class driver_problem
{
    /// Nothing is wrong, or this system needs no driver.
    none,
    /// The driver package is not installed.
    driver_missing,
    /// The helper service is not installed.
    helper_missing,
    /// The helper service is installed and not running.
    helper_stopped,
    /// The helper is older than this program, or speaks another version.
    helper_incompatible,
    /// The helper is there and refused this user.
    helper_denied,
    /// The driver on this PC makes ports, and they speak another version than
    /// this program: an older driver was kept when this one was installed.
    driver_old,
    /// Something else, or the answer was not understood.
    unknown
};

/// How the driver package in Windows' driver store compares with the one this
/// copy of Studio carries (Windows compares the date, then the four parts).
enum class driver_age
{
    /// One of the two could not be read: no driver store, no package files
    /// beside Studio, or no driver.
    unknown,
    /// The installed package is older than the bundled one.
    older,
    /// The same.
    same,
    /// The installed package is newer than the bundled one.
    newer
};

/// The three versions Studio knows of the driver, as text for the person:
/// `1.5.1.0 (2026-11-18)`, or empty when not known.
struct driver_versions
{
    /// The newest package in the driver store.
    QString installed;
    /// The package carried by this copy of Studio (its driver folder).
    QString bundled;
    /// The interface version of the ports that are running, e.g. `5`.
    QString ports;
    driver_age age = driver_age::unknown;

    bool operator==(const driver_versions&) const = default;
};

/// The answer of a check of the driver set-up.
struct driver_check
{
    driver_problem problem = driver_problem::none;
    /// One English line with what was seen, and the Win32 error behind it; for
    /// the "Copy details" text and the log, never a sentence for the person.
    QString details;
    /// What Studio knows of the driver's versions (Windows).
    driver_versions versions;

    bool operator==(const driver_check&) const = default;
};

struct setup_facts
{
    /// The Virtual Serial Studio COM port driver (`vsscom` or `vsscom_um`) is
    /// installed.  Studio tries it before com0com, and it makes ports on
    /// demand, so there is no pair count for it.
    bool driver_found = false;
    /// The driver's interface version, or empty when it could not be read.
    QString driver_version;
    bool com0com_found = false;
    int com0com_pairs = 0;
    int serial_devices = 0;
    QString platform;
    /// False until a platform helper can prove elevation; the GUI must not
    /// guess.
    bool elevation_known = false;
    bool elevated = false;
    /// What is missing for the driver (Windows).  `facts()` fills it from a
    /// check that sends the helper one harmless request.
    driver_check driver;
};

/// The bytes of a data event.
///
/// The bridge copies the bytes of every event of a batch into one block, and
/// each event's payload is a part of that block. A block of memory for each
/// event, taken when the event arrived and given back when the Monitor
/// dropped its row, was the largest cost of heavy traffic on the GUI thread.
/// A payload keeps its whole block alive, so whoever keeps one for long
/// should keep `to_byte_array()` instead.
class event_payload
{
public:
    event_payload() = default;
    /// All of `bytes`.
    explicit event_payload(const QByteArray& bytes)
        : block_(bytes), size_(bytes.size())
    {
    }
    /// `size` bytes of `block` from `offset`.
    event_payload(const QByteArray& block, qsizetype offset, qsizetype size)
        : block_(block), offset_(offset), size_(size)
    {
    }

    qsizetype size() const noexcept { return size_; }
    bool empty() const noexcept { return size_ == 0; }
    const char* data() const noexcept { return block_.constData() + offset_; }
    /// The bytes, valid while this payload or a copy of it is alive.
    QByteArrayView view() const noexcept { return {data(), size_}; }
    /// The first `count` bytes, or all of them when there are fewer.
    QByteArrayView first(qsizetype count) const noexcept
    {
        return {data(), size_ < count ? size_ : count};
    }
    /// The bytes on their own, without the rest of the block.
    QByteArray to_byte_array() const
    {
        if (offset_ == 0 && size_ == block_.size())
            return block_;
        return QByteArray(data(), size_);
    }

private:
    QByteArray block_;
    qsizetype offset_ = 0;
    qsizetype size_ = 0;
};

/// One selected event from the hub, converted for the GUI thread.
struct gui_event
{
    vss::event_kind kind = vss::event_kind::log_message;
    vss::endpoint_id endpoint = 0;
    QString name;
    vss::data_direction direction = vss::data_direction::rx;
    event_payload data;
    vss::control_lines lines;
    QString message;
    QString error;
    /// The error as category and number, such as "system:10061", or empty.
    QString error_code;
    vss::time_point when{};
    /// For a `line_break`: which part, how long (zero for a begin) and
    /// whether the length was measured.
    vss::break_phase phase = vss::break_phase::complete;
    std::chrono::nanoseconds duration{0};
    bool measured = false;
};

using event_batch = QVector<gui_event>;

/// The result of `studio::share_serial`, flattened for the share wizard.
struct share_view
{
    vss::endpoint_id source = 0;
    QVector<vss::endpoint_id> listeners;
    vss::link_id link = 0;
};

/// The result of `StudioBackend::attach_network`.
struct network_attach_view
{
    /// The network port.
    vss::endpoint_id port = 0;
    /// The two-way link between it and the port it serves.
    vss::link_id link = 0;
    /// The remote end refused, and the port waits and tries again.
    bool waiting = false;
    /// A Studio port made for the network port to link to, or 0 when the
    /// user chose a port that was there already.
    vss::endpoint_id created = 0;
};

/// A length of time as the person reads it: microseconds, milliseconds or
/// seconds, three figures.
QString length_text(std::chrono::nanoseconds length);

/// One-line rendering of an engine error, used by dialogs and the status bar.
QString error_text(const vss::error_code& error);

/// What a break row says in its Detail: the length ("88 µs"), "at least"
/// the length for one that was not measured, and "running" for a begin.
QString break_detail(vss::break_phase phase, std::chrono::nanoseconds duration,
                     bool measured);

} // namespace vss::gui

Q_DECLARE_METATYPE(vss::gui::gui_event)

#endif // VSS_GUI_BACKEND_VIEW_TYPES_HPP
