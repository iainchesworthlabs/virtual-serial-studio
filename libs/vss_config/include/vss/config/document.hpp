//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_CONFIG_DOCUMENT_HPP
#define VSS_CONFIG_DOCUMENT_HPP

#include <vss/core/error.hpp>
#include <vss/core/link.hpp>
#include <vss/core/serial_settings.hpp>
#include <vss/core/types.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace vss::config {

/// The most plugin bindings one port or one link may have.
constexpr std::size_t max_plugin_bindings = 16;
/// The most bytes the parameters of one binding may take, written as compact
/// JSON, and how deep they may nest.
constexpr std::size_t max_binding_params_size = std::size_t{64} * 1024;
constexpr std::size_t max_binding_params_depth = 8;
/// The same limits for the script of a port.
constexpr std::size_t max_port_script_size = std::size_t{1024} * 1024;
constexpr std::size_t max_port_script_depth = 8;

/// What a plugin provides at a port or a link, as a saved topology records
/// it.  It is there so that a setup that is shared says which plugins it
/// needs.  This library does not know any plugin: it checks the shape of a
/// binding and keeps it, and a setup is never refused because a plugin it
/// names is not installed.
struct plugin_binding
{
    /// The plugin's id, such as `com.example.modbus-fixture`: lower-case
    /// names of letters and digits joined by `.` or `-`, with at least one
    /// dot, 3 to 128 characters.
    std::string id;
    /// What the plugin provides here.  `fixture` and `generator` belong on a
    /// port, `modifier` on a link, `decoder` on either.  Another kind
    /// (`[a-z][a-z0-9_-]*`, at most 64 characters) is kept as it is, so a
    /// setup written by a newer version still opens.
    std::string kind;
    /// Which of the plugin's types: `[a-z][a-z0-9_-]*`, at most 64
    /// characters.
    std::string type;
    /// For a person who opens the setup without the plugin.  Plain text with
    /// no control characters and no marks that change its direction; at most
    /// 100 characters for `name` and `publisher`, 64 for `version`, 128 for
    /// `key_id` and 256 for `get_it_from`.  Each may be empty and is then
    /// left out of the file.  `get_it_from` is shown and never opened.
    std::string name;
    std::string publisher;
    std::string key_id;
    std::string version;
    std::string get_it_from;
    /// For a `modifier`: `fail_open`, `fail_closed`, or empty for the
    /// plugin's own default.
    std::string on_timeout;
    /// The plugin's parameters as the text of one JSON object, or empty for
    /// none.  The values are the plugin's and are not looked at, beyond
    /// `max_binding_params_size` and `max_binding_params_depth`.  After a
    /// read it is compact JSON with the keys in the order of the file.
    std::string params;

    friend bool operator==(const plugin_binding&,
                           const plugin_binding&) = default;
};

/// One endpoint in a saved topology.
struct port_entry
{
    std::string name;
    /// `virtual`, `physical`, `tcp`, `udp`, `rfc2217` or `mock`.
    std::string kind = "virtual";
    /// Backend URI for everything except `virtual` and `mock`.
    std::string uri;
    /// For `virtual`: `auto`, `pty`, `named-pipe` or `loopback`.
    std::string virtual_kind = "auto";
    /// For `mock`: the fixture's name.
    std::string mock_target = "scripted";
    serial_settings serial;
    bool capture = true;
    /// For `virtual` ports of kind `auto` or `windows-driver`: the COM number the
    /// Windows driver gives the port, 1 to 255.  0 leaves it to Windows, which
    /// takes the lowest free number.  Other systems and other kinds of port have no
    /// COM numbers and ignore it.
    unsigned com_number = 0;
    /// The user paused the port: it is kept, with its links, but closed until
    /// it is resumed.  Only for a port made from an address.  In the file it
    /// is `"paused": true`, left out when false, so a file without it means
    /// the port runs.
    bool paused = false;
    /// What plugins provide at this port: at most one `fixture` or
    /// `generator`, and at most `max_plugin_bindings` in all.  In the file
    /// it is the list `plugins`, left out when empty, so a port without
    /// plugins is written as before.
    std::vector<plugin_binding> plugins;
    /// What makes the port answer by itself: the text of a script for
    /// `vss::responder`, or empty for none.  In the file it is the object
    /// `script`, left out when empty, so a port without one is written as
    /// before.  This library checks that it is one JSON object inside
    /// `max_port_script_size` and `max_port_script_depth`;
    /// `vss::check_port_scripts` checks what it says.  After a read it is
    /// compact JSON with the keys in the order of the file.
    std::string script;

    friend bool operator==(const port_entry&, const port_entry&) = default;
};

/// One link between ports.
struct link_entry
{
    /// `duplex`, `split`, `join`, `redirect`, `monitor` or `bus`.
    std::string mode = "duplex";
    std::vector<std::string> sources;
    std::vector<std::string> targets;
    /// For `bus` only: the ports on the shared bus, 2 to
    /// `vss::max_bus_members`.  A bus has no `sources` or `targets`.
    std::vector<std::string> members;
    /// A `bus` has no modem lines, so it must be `false` there; in the file
    /// it may be left out for a bus.
    bool emulate_modem_lines = true;
    /// A `bus` supports `interleave` only.
    merge_policy policy = merge_policy::interleave;
    /// Milliseconds each chunk is held on the link, 0 to
    /// `vss::max_link_delay_ms`.  Left out of the file when zero, on every
    /// mode including `bus`.
    std::uint32_t delay_ms = 0;
    /// Up to this much either side of `delay_ms`; at most `delay_ms`.
    std::uint32_t jitter_ms = 0;
    /// For `bus` only: the half-duplex line (`vss::half_duplex_options`).
    /// In the file it is the object `half_duplex` with `bit_rate`,
    /// `turnaround_ms`, `collisions` (`report` or `garble`) and
    /// `rts_gating`, each optional; the object being there turns the option
    /// on.  Left out of the file when the option is off, so a bus without
    /// it is written as before.
    half_duplex_options half_duplex;
    /// Carries the link at wire speed (`vss::wire_timing_options`), on any
    /// link but a `bus`.  In the file it is the object `wire_timing` with an
    /// optional `bit_rate` and `framing` (such as `8N1`); the object being
    /// there turns the option on.  Left out of the file when the option is
    /// off, so a link without it is written as before.
    wire_timing_options wire_timing;
    /// For `monitor` only: which bytes of the monitored port it copies.  In
    /// the file it is the text `direction`, `both`, `transmit` or `receive`,
    /// left out when it is `both`, so a file without it, which every file
    /// from before it was added is, means `both`.
    monitor_direction direction = monitor_direction::both;
    /// Which control line drives which across the link.  In the file it is
    /// the object `wiring` with the lists `dtr` and `rts`, each of the input
    /// lines (`dsr`, `cts`, `dcd`, `ri`) that output drives on the other end.
    /// Left out of the file when it is the null-modem cable, so a link
    /// without it is written as before.  Only for a link that carries modem
    /// lines (`emulate_modem_lines`).
    modem_wiring wiring;
    /// What plugins provide on this link, at most `max_plugin_bindings`.
    /// The order of the list is the order `modifier` bindings are applied
    /// in.  In the file it is the list `plugins`, left out when empty.
    std::vector<plugin_binding> plugins;

    friend bool operator==(const link_entry&, const link_entry&) = default;
};

/// Where the window draws a port on its diagram: the top left corner of the
/// tile, in the units of the diagram.
struct diagram_place
{
    std::string port;
    int x = 0;
    int y = 0;

    friend bool operator==(const diagram_place&,
                           const diagram_place&) = default;
};

/// What the user chose for one job in Simple mode.  A setup file can hold
/// several jobs; `port` is one port of the job and says which it is.
struct job_note
{
    std::string port;
    /// The name the user gave the job, or empty for the one Studio makes.
    /// Plain text as in `plugin_binding`, at most `max_job_name_size` bytes.
    std::string name;
    /// The job's page has a field to type in.
    bool type_here = false;
    /// The job's page shows the data.
    bool show_data = false;

    friend bool operator==(const job_note&, const job_note&) = default;
};

/// What only the window shows.  The engine keeps it for `studio::snapshot`
/// and uses none of it.  In the file it is the object `window` with the lists
/// `diagram` and `jobs`, each left out when empty, as is the object itself.
/// An entry names a port of the setup, and no port twice in one list.
struct window_notes
{
    /// The tiles, when the user has arranged them; empty when the diagram
    /// lays itself out.
    std::vector<diagram_place> diagram;
    std::vector<job_note> jobs;

    bool empty() const noexcept { return diagram.empty() && jobs.empty(); }
    /// Leaves out what is said of a port.
    void forget_port(std::string_view name);
    /// Follows a port that has a new name.
    void rename_port(std::string_view from, const std::string& to);

    friend bool operator==(const window_notes&, const window_notes&) = default;
};

/// The furthest a tile may be from the origin, either way.
constexpr int max_diagram_place = 1'000'000;
/// The most bytes of a job's name.
constexpr std::size_t max_job_name_size = 400;

/// A complete saved topology.
struct document
{
    std::string name = "untitled";
    std::string description;
    std::vector<port_entry> ports;
    std::vector<link_entry> links;
    window_notes window;

    friend bool operator==(const document&, const document&) = default;
};

/// The text of a port's script as `port_entry::script` holds it (compact), or
/// indented as `to_json` writes it.  `errc::config_error` for text that is not
/// one JSON object inside the limits.
result<std::string> format_port_script(std::string_view text,
                                       bool pretty = false);

/// Serialises to a stable, human editable JSON shape.
result<std::string> to_json(const document& value, bool pretty = true);

/// Reads a setup.  The text must be one JSON object with `"version": 1`; a
/// file without it is refused.  A member that is there must have the right
/// type, and a member a setup does not have is refused, so a misspelt name is
/// an error and not a missing value.  Every refusal is `errc::config_error`, or
/// the error `validate` gives for a setup that reads but does not make sense.
result<document> from_json(std::string_view text);
/// The same, and on a refusal `problem` says in one sentence which member is
/// wrong and why, such as `ports[1].kind must be text`.  It is empty on
/// success.
result<document> from_json(std::string_view text, std::string& problem);

/// Checks names, kinds, URIs and link arity.
error_code validate(const document& value);

/// The largest setup file `load_file` reads, in bytes.  A real setup is a few
/// kilobytes; a larger file is not one.
constexpr std::uintmax_t max_setup_file_size = std::uintmax_t{16} * 1024 * 1024;

/// What `save_file` puts after the name of the file for the temporary file it
/// writes first, followed by sixteen hex digits, a dash and a count, so a name
/// is never one that is there.  A temporary file is removed when a save fails.
constexpr const char* saving_file_marker = ".saving-";

/// Reads a topology file. A missing path gives `not_found`; a path that is not
/// a regular file (a directory, a device, a pipe) gives `invalid_argument`; a
/// file over `max_setup_file_size` gives `config_error`.
result<document> load_file(const std::string& path);
/// The same, with `problem` as for `from_json`.
result<document> load_file(const std::string& path, std::string& problem);

/// Writes a topology file.  The text goes to a new file beside `path`, which
/// then replaces `path` in one step.  If the disk is full, the write fails,
/// another program holds the file or Studio is stopped during the save, the
/// file that was there is as it was and the temporary file is removed.  Nothing
/// is flushed to the disk, so a power cut during or just after a save can leave
/// the file empty or part written.  An existing file that cannot be written to
/// is refused with `permission_denied`.  On Windows the rename is tried again
/// for about a quarter of a second when another program has the file open.
///
/// What happens to the file that is replaced: a symbolic link is kept and the
/// file it points to is replaced, as is the last of a chain of links; a link
/// that points to nothing is replaced by a regular file; a hard link is split,
/// so the other names keep the old text.  The permission bits are kept and the
/// owner becomes the user who saves.  On Windows only the read-only mark is
/// kept: Hidden, the file's own access list and alternate data streams are
/// lost.
result<void> save_file(const std::string& path, const document& value,
                       bool pretty = true);

/// Maps a document port kind to the endpoint kind it creates.
result<endpoint_kind> to_endpoint_kind(std::string_view kind);

/// The numbers a COM port may be given.
constexpr unsigned min_com_number = 1;
constexpr unsigned max_com_number = 255;

constexpr const char* port_kinds[] = {"virtual", "physical", "tcp", "udp",
                                      "rfc2217", "mock"};
constexpr const char* virtual_port_kinds[] = {"auto", "pty", "named-pipe",
                                              "loopback", "windows-driver"};
constexpr const char* link_modes[] = {"duplex",   "split",   "join",
                                      "redirect", "monitor", "bus"};

} // namespace vss::config

#endif // VSS_CONFIG_DOCUMENT_HPP
