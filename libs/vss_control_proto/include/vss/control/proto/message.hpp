//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The messages of the control API, version 1 (docs/remote-control.md,
// section 9).  Unlike the agent's protocol this one is a public contract:
// within a major version a message only gains optional fields, so a decoder
// here ignores a field it does not know.
//
// A message travels in the agent's frame (a length, a JSON header, a blob for
// bytes):
//
//     client   {"id": 7, "op": "ports.list"}
//     gateway  {"id": 7, "reply": "ports", "revision": 3, "ports": [...]}
//     gateway  {"id": 7, "reply": "error",
//               "error": {"code": "forbidden", "message": "not allowed",
//                         "retryable": false}}
//

#pragma once

#include <vss/agent/proto/frame.hpp>
#include <vss/control/proto/error.hpp>
#include <vss/control/proto/policy.hpp>
#include <vss/control/proto/secret.hpp>
#include <vss/control/proto/token.hpp>
#include <vss/core/error.hpp>

#include <vss/core/bytes.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace vss::control
{

using agent::frame;

/// The major version of the API.  A `hello` that asks for another one is
/// refused.
inline constexpr std::uint32_t api_version = 1;

// -- limits ------------------------------------------------------------------

/// The longest token a reply may carry, in bytes.  A real one is shorter.
inline constexpr std::size_t max_token_text_size = 128;
/// The longest token id a `hello` may name, in bytes.  A real one is shorter.
inline constexpr std::size_t max_token_id_text_size = 64;
/// The most bytes a frame may have before the connection has said `hello`.
inline constexpr std::size_t max_hello_frame_size = 4096;
/// The longest name, path or other text in a message, in bytes.
inline constexpr std::size_t max_text_size = 1024;
/// The most ports, links, link members, scopes or features in a message.
inline constexpr std::size_t max_list_size = 4096;
/// How deep the JSON of a header may nest.
inline constexpr std::size_t max_json_depth = 8;
/// The most bytes one `ports.send` may carry.  The decoder takes more, so
/// that the gateway can answer `limit_exceeded` and keep the session.
inline constexpr std::size_t max_send_size = std::size_t{64} * 1024;
/// The longest pattern `expect.bytes` waits for, and the longest it waits.
inline constexpr std::size_t max_pattern_size = 256;
inline constexpr std::uint32_t max_expect_timeout_ms = 60'000;
inline constexpr std::uint32_t default_expect_timeout_ms = 1000;
/// The longest name of a run or of a check, and the longest message of a
/// check, in bytes; the most checks one run keeps; and the most bytes a
/// report may have.
inline constexpr std::size_t max_run_name_size = 128;
inline constexpr std::size_t max_case_message_size = 512;
inline constexpr std::size_t max_run_cases = 1000;
inline constexpr std::size_t max_report_size = std::size_t{512} * 1024;
/// The most ports a subscription may name.
inline constexpr std::size_t max_port_filter_size = 64;
/// The shortest, the longest and the usual time between two batches of a
/// stream, in milliseconds.  The gateway brings a time outside the range to
/// its nearest end and says in its reply what it took.
inline constexpr std::uint32_t min_stream_interval_ms = 10;
inline constexpr std::uint32_t max_stream_interval_ms = 10'000;
inline constexpr std::uint32_t default_stream_interval_ms = 250;

// -- requests ----------------------------------------------------------------

/// The first request of every connection.
struct hello_request
{
    std::uint32_t api = api_version;
    /// The program that connects, for the audit log (`pytest 8.3`).
    std::string client;
    /// The id of a token, for a connection that wants to be the token and
    /// not the local user.  Empty for none.  The gateway answers it with a
    /// `challenge_reply`, whether or not there is such a token.
    std::string token_id{};

    friend bool operator==(const hello_request&,
                           const hello_request&) = default;
};

/// The answer to the challenge a `hello` with a token id got.  It is the only
/// request a connection may send then, and it may send it once.
struct hello_prove_request
{
    /// `answer_challenge` of the token.
    token_signature signature{};

    friend bool operator==(const hello_prove_request&,
                           const hello_prove_request&) = default;
};

/// Asks what the gateway is and whether the agent behind it runs.
struct status_request
{
    friend bool operator==(const status_request&,
                           const status_request&) = default;
};

/// Asks for the ports and the links.
struct ports_list_request
{
    friend bool operator==(const ports_list_request&,
                           const ports_list_request&) = default;
};

/// Asks for one port, by its id (`p_3`).
struct ports_get_request
{
    std::string port;

    friend bool operator==(const ports_get_request&,
                           const ports_get_request&) = default;
};

/// Asks for the links alone.
struct links_list_request
{
    friend bool operator==(const links_list_request&,
                           const links_list_request&) = default;
};

/// Asks for one link, by its id (`l_2`).
struct links_get_request
{
    std::string link;

    friend bool operator==(const links_get_request&,
                           const links_get_request&) = default;
};

/// Asks the gateway whether it answers.  It asks the agent nothing.
struct ping_request
{
    friend bool operator==(const ping_request&, const ping_request&) = default;
};

/// Asks the gateway to end this session once it has answered.  Other
/// sessions and the ports are not touched.
struct session_close_request
{
    friend bool operator==(const session_close_request&,
                           const session_close_request&) = default;
};

/// Asks the gateway to close every session and exit.  The ports are the
/// agent's and stay.
struct endpoint_stop_request
{
    friend bool operator==(const endpoint_stop_request&,
                           const endpoint_stop_request&) = default;
};

/// Asks for a new token.  Only the administration endpoint may.
struct tokens_create_request
{
    /// What the person calls it: "Lab rig 3".
    std::string label;
    /// The names of the scopes it holds.  `admin` is refused.
    std::vector<std::string> scopes;
    /// How long it lives, in seconds; 0 for the usual 30 days.
    std::uint64_t life_s = 0;
    /// The names of the transports it may be used on (`local`, `loopback`);
    /// empty for `local` alone.  A token is good only where it was made
    /// for.
    std::vector<std::string> transports;

    friend bool operator==(const tokens_create_request&,
                           const tokens_create_request&) = default;
};

struct tokens_list_request
{
    friend bool operator==(const tokens_list_request&,
                           const tokens_list_request&) = default;
};

/// Revokes the token with this id and closes its sessions.
struct tokens_revoke_request
{
    std::string id;

    friend bool operator==(const tokens_revoke_request&,
                           const tokens_revoke_request&) = default;
};

/// What a subscription asks for.
struct stream_options
{
    /// The time between two batches.  One connection has one stream, so the
    /// last subscription says the time for both kinds.
    std::uint32_t interval_ms = default_stream_interval_ms;
    /// The ids of the ports to hear about (`p_3`); empty for every port.
    /// With ports named, what is about no port is left out.
    std::vector<std::string> ports;

    friend bool operator==(const stream_options&,
                           const stream_options&) = default;
};

/// Starts the stream of what happens to the ports: states, control lines,
/// errors, and that bytes moved and how many.  No bytes.  Asking again
/// changes the ports and the time.
struct events_subscribe_request
{
    stream_options options;

    friend bool operator==(const events_subscribe_request&,
                           const events_subscribe_request&) = default;
};

struct events_unsubscribe_request
{
    friend bool operator==(const events_unsubscribe_request&,
                           const events_unsubscribe_request&) = default;
};

/// Starts the stream of the bytes themselves: a read-only tap.
struct traffic_subscribe_request
{
    stream_options options;

    friend bool operator==(const traffic_subscribe_request&,
                           const traffic_subscribe_request&) = default;
};

struct traffic_unsubscribe_request
{
    friend bool operator==(const traffic_unsubscribe_request&,
                           const traffic_unsubscribe_request&) = default;
};

/// Asks the gateway to check its audit log: that every line is a record,
/// that the numbers follow each other and that each line carries the hash of
/// the line before.  Only the administration endpoint may.
struct audit_verify_request
{
    friend bool operator==(const audit_verify_request&,
                           const audit_verify_request&) = default;
};

/// Asks who is connected.  Only the administration endpoint may.
struct sessions_list_request
{
    friend bool operator==(const sessions_list_request&,
                           const sessions_list_request&) = default;
};

/// Closes the session with this number.
struct sessions_kick_request
{
    std::uint64_t session = 0;

    friend bool operator==(const sessions_kick_request&,
                           const sessions_kick_request&) = default;
};

/// Makes a port in the agent.  `kind` is a kind the agent makes; empty for
/// a loopback port.
struct ports_create_request
{
    std::string name;
    std::string kind;

    friend bool operator==(const ports_create_request&,
                           const ports_create_request&) = default;
};

/// Removes the port with this id (`p_3`).
struct ports_remove_request
{
    std::string port;

    friend bool operator==(const ports_remove_request&,
                           const ports_remove_request&) = default;
};

/// Links two ports: both ways, or from `first` to `second` only.
struct links_connect_request
{
    std::string first;
    std::string second;
    bool one_way = false;

    friend bool operator==(const links_connect_request&,
                           const links_connect_request&) = default;
};

/// Takes away the link with this id (`l_2`).  The ports stay.
struct links_disconnect_request
{
    std::string link;

    friend bool operator==(const links_disconnect_request&,
                           const links_disconnect_request&) = default;
};

/// Gives the port with this id (`p_3`) a new name.
struct ports_rename_request
{
    std::string port;
    std::string name;

    friend bool operator==(const ports_rename_request&,
                           const ports_rename_request&) = default;
};

/// Writes bytes to a port.  The bytes are the frame's blob; it is the one
/// request that has one.
struct ports_send_request
{
    std::string port;
    byte_buffer data;

    friend bool operator==(const ports_send_request&,
                           const ports_send_request&) = default;
};

/// Waits, inside the gateway, until `pattern` has gone by on a port, and
/// can send bytes to a port once it is listening: "after I send this, that
/// arrives within a second".  The gateway is listening before it sends, so
/// nothing that the bytes cause can be missed.  One at a time for each
/// connection.
struct expect_bytes_request
{
    /// The port to watch (`p_3`).
    std::string port;
    /// What to wait for: 1 to `max_pattern_size` bytes, found anywhere in
    /// what goes by, also across two chunks.
    byte_buffer pattern;
    /// `rx` for what the port received (the usual, and what is taken when
    /// this is empty) or `tx` for what it sent.
    std::string direction;
    /// How long to wait, 1 to `max_expect_timeout_ms`.
    std::uint32_t timeout_ms = default_expect_timeout_ms;
    /// The port to send to once listening; empty to send nothing.  Sending
    /// needs `control.data` as `ports.send` does.
    std::string send_port;
    /// The bytes to send: the frame's blob.
    byte_buffer send;
    /// What the check is called in the report of a run; empty for
    /// `expect <port>`.
    std::string label;

    friend bool operator==(const expect_bytes_request&,
                           const expect_bytes_request&) = default;
};

/// Begins a named run.  While it is open, the gateway notes how each
/// `expect.bytes` of the same principal ended, and what `runs.record`
/// tells it.  One open run for each principal.
struct runs_begin_request
{
    std::string name;

    friend bool operator==(const runs_begin_request&,
                           const runs_begin_request&) = default;
};

/// Ends the principal's open run.  The run is kept for `report.junit`.
struct runs_end_request
{
    friend bool operator==(const runs_end_request&,
                           const runs_end_request&) = default;
};

/// Adds a check the harness made itself to the open run.
struct runs_record_request
{
    std::string name;
    /// `passed`, `failed`, `error` or `skipped`.
    std::string outcome;
    std::string message;
    std::uint64_t duration_ms = 0;

    friend bool operator==(const runs_record_request&,
                           const runs_record_request&) = default;
};

/// Asks for a run as a JUnit XML document.  `run` is the id `runs.begin`
/// gave (`r_3`); empty for the principal's latest.
struct report_junit_request
{
    std::string run;

    friend bool operator==(const report_junit_request&,
                           const report_junit_request&) = default;
};

using request_body = std::variant<
    hello_request, status_request, ports_list_request, endpoint_stop_request,
    tokens_create_request, tokens_list_request, tokens_revoke_request,
    events_subscribe_request, events_unsubscribe_request,
    traffic_subscribe_request, traffic_unsubscribe_request,
    sessions_list_request, sessions_kick_request, ports_create_request,
    ports_remove_request, links_connect_request, ports_send_request,
    expect_bytes_request, runs_begin_request, runs_end_request,
    runs_record_request, report_junit_request, ports_get_request,
    links_list_request, links_get_request, ping_request, session_close_request,
    links_disconnect_request, ports_rename_request, audit_verify_request,
    hello_prove_request>;

struct request
{
    /// Chosen by the client and returned in the reply.  Never 0.
    std::uint64_t id = 0;
    request_body body;

    friend bool operator==(const request&, const request&) = default;
};

/// The operation a request asks for.
operation operation_of(const request_body& body);

// -- replies -----------------------------------------------------------------

struct done_reply
{
    friend bool operator==(const done_reply&, const done_reply&) = default;
};

struct hello_reply
{
    std::uint32_t api = api_version;
    /// The version of the gateway program, for a person to read.
    std::string version;
    /// Who the gateway takes this connection to be: `local:<user>`.
    std::string principal;
    /// The names of the scopes this connection holds.
    std::vector<std::string> scopes;
    /// The names of what this gateway can do.  A feature that is not listed
    /// is off.
    std::vector<std::string> features;

    friend bool operator==(const hello_reply&, const hello_reply&) = default;
};

/// What a `hello` with a token id gets first.
struct challenge_reply
{
    token_challenge challenge{};

    friend bool operator==(const challenge_reply&,
                           const challenge_reply&) = default;
};

/// Whether `text` names an edition a `status` reply may carry: `community`,
/// `pro` or `enterprise`.
bool is_edition_name(std::string_view text) noexcept;

/// Whether `text` names a state of the licence a `status` reply may carry:
/// `none`, `valid`, `expiring`, `grace`, `expired`, `not_yet_valid`,
/// `clock_suspect` or `invalid`.
bool is_licence_state_name(std::string_view text) noexcept;

/// Whether a licence in the state `text` names is in force: `valid`,
/// `expiring` or `grace`.
bool is_active_licence_state(std::string_view text) noexcept;

struct status_reply
{
    std::uint64_t uptime_ms = 0;
    /// Sessions that have said `hello`, this one included.
    std::uint64_t sessions = 0;
    bool agent_running = false;
    /// Empty when the agent is not running.
    std::string agent_version;
    /// The edition in force on the computer the gateway runs on, and the
    /// state of its licence; see #is_edition_name and
    /// #is_licence_state_name.  `community` unless a licence is in force.
    /// Whose the licence is, its number and its dates are never here: any
    /// caller that may look can read this reply.
    std::string edition = "community";
    std::string licence_state = "none";

    friend bool operator==(const status_reply&, const status_reply&) = default;
};

/// One port.  `id` is an opaque text that stays the same for the life of the
/// port; it is never a COM number or a path.
struct port_entry
{
    std::string id;
    std::string name;
    std::string path;
    /// The engine's name of the kind and of the state.
    std::string kind;
    std::string state;
    bool open = false;
    std::uint64_t bytes_rx = 0;
    std::uint64_t bytes_tx = 0;
    /// Breaks received and sent; zero when the sender does not know breaks.
    std::uint64_t breaks_rx = 0;
    std::uint64_t breaks_tx = 0;

    friend bool operator==(const port_entry&, const port_entry&) = default;
};

struct link_entry
{
    std::string id;
    std::string mode;
    /// The ids of the ports on each side.
    std::vector<std::string> sources;
    std::vector<std::string> targets;
    std::uint64_t bytes = 0;
    /// Breaks carried; zero when the sender does not know breaks.
    std::uint64_t breaks = 0;

    friend bool operator==(const link_entry&, const link_entry&) = default;
};

struct ports_reply
{
    /// Counts the changes to the set of ports and links.
    std::uint64_t revision = 0;
    std::vector<port_entry> ports;
    std::vector<link_entry> links;

    friend bool operator==(const ports_reply&, const ports_reply&) = default;
};

/// One port, as `ports.get` tells it: the entry `ports.list` has for it.
struct port_reply
{
    /// As `ports_reply::revision`.
    std::uint64_t revision = 0;
    port_entry port;

    friend bool operator==(const port_reply&, const port_reply&) = default;
};

/// The links, as `links.list` tells them: the entries `ports.list` has.
struct links_reply
{
    std::uint64_t revision = 0;
    std::vector<link_entry> links;

    friend bool operator==(const links_reply&, const links_reply&) = default;
};

/// One link, as `links.get` tells it.
struct link_reply
{
    std::uint64_t revision = 0;
    link_entry link;

    friend bool operator==(const link_reply&, const link_reply&) = default;
};

/// What the gateway keeps about a token.  Times are milliseconds since
/// 1970-01-01 UTC.
struct token_entry
{
    std::string id;
    std::string label;
    std::vector<std::string> scopes;
    std::vector<std::string> transports;
    std::uint64_t created_ms = 0;
    std::uint64_t expires_ms = 0;
    /// 0 when it was never used.
    std::uint64_t last_used_ms = 0;
    bool revoked = false;

    friend bool operator==(const token_entry&, const token_entry&) = default;
};

/// A token that was just made.  This reply is the one time the token itself
/// is sent; the gateway does not keep it.
struct token_created_reply
{
    secret_string token{};
    token_entry entry;

    friend bool operator==(const token_created_reply&,
                           const token_created_reply&) = default;
};

struct tokens_reply
{
    std::vector<token_entry> tokens;

    friend bool operator==(const tokens_reply&, const tokens_reply&) = default;
};

/// A stream was started or changed.
struct subscribed_reply
{
    /// The time between two batches that the gateway took.
    std::uint32_t interval_ms = default_stream_interval_ms;
    /// The number the next batch of this connection will have.
    std::uint64_t next_seq = 1;

    friend bool operator==(const subscribed_reply&,
                           const subscribed_reply&) = default;
};

/// One session, as `sessions.list` tells it.
struct session_entry
{
    /// The number the audit log knows the session by.
    std::uint64_t number = 0;
    std::string principal;
    std::string transport;
    /// What the program called itself in `hello`, and what the operating
    /// system says it is.
    std::string client;
    std::string program;
    std::uint64_t process = 0;
    /// When it said `hello`: milliseconds since 1970-01-01 UTC.
    std::uint64_t opened_ms = 0;
    std::uint64_t requests = 0;
    /// Which streams it has now.
    bool events = false;
    bool traffic = false;
    /// What its streams have carried and lost so far.
    std::uint64_t events_sent = 0;
    std::uint64_t bytes_sent = 0;
    std::uint64_t events_dropped = 0;

    friend bool operator==(const session_entry&,
                           const session_entry&) = default;
};

struct sessions_reply
{
    std::vector<session_entry> sessions;

    friend bool operator==(const sessions_reply&,
                           const sessions_reply&) = default;
};

/// The pattern of an `expect.bytes` went by.
struct matched_reply
{
    /// How many bytes went by on the port, in that direction, between the
    /// gateway starting to listen and the first byte of the pattern.
    std::uint64_t offset = 0;
    /// The engine's time of the chunk that completed the pattern, on the
    /// steady clock, in nanoseconds.
    std::uint64_t mono_ns = 0;
    /// Events the gateway lost while it listened.  When it is not 0, bytes
    /// may have gone by unseen and `offset` is a lower bound.
    std::uint64_t events_lost = 0;

    friend bool operator==(const matched_reply&,
                           const matched_reply&) = default;
};

/// A run, as `runs.begin` and `runs.end` tell it.
struct run_reply
{
    /// The id of the run (`r_3`).
    std::string run;
    std::string name;
    /// False once it has ended.
    bool open = false;
    std::uint64_t tests = 0;
    std::uint64_t failures = 0;
    std::uint64_t errors = 0;
    std::uint64_t skipped = 0;
    std::uint64_t duration_ms = 0;

    friend bool operator==(const run_reply&, const run_reply&) = default;
};

/// A run as a JUnit XML document.
struct report_reply
{
    std::string xml;

    friend bool operator==(const report_reply&, const report_reply&) = default;
};

/// A port or a link was made: its public id (`p_3`, `l_2`).
struct created_reply
{
    std::string id;

    friend bool operator==(const created_reply&,
                           const created_reply&) = default;
};

struct error_reply
{
    api_error error;

    friend bool operator==(const error_reply&, const error_reply&) = default;
};

/// What the check of the audit log found.  This is evidence and not
/// protection: whoever can write the files can rewrite all of them.
struct audit_reply
{
    /// Every line is a record and the chain holds from the first to the last.
    bool intact = false;
    /// The records read, over all the files.
    std::uint64_t records = 0;
    /// When not intact: the name of the file (never its directory), the
    /// 1-based line where the chain breaks, and what is wrong with it.
    std::string file;
    std::uint64_t line = 0;
    std::string problem;

    friend bool operator==(const audit_reply&, const audit_reply&) = default;
};

using reply_body =
    std::variant<done_reply, hello_reply, status_reply, ports_reply,
                 token_created_reply, tokens_reply, subscribed_reply,
                 sessions_reply, created_reply, matched_reply, run_reply,
                 report_reply, port_reply, links_reply, link_reply, audit_reply,
                 challenge_reply, error_reply>;

struct reply
{
    /// The id of the request, or 0 for an error about the connection itself.
    std::uint64_t id = 0;
    reply_body body;

    friend bool operator==(const reply&, const reply&) = default;
};

// -- events -----------------------------------------------------------------

/// One thing that happened to a port.
struct event_entry
{
    /// The engine's name of the kind: `started`, `stopped`, `data`, `lines`,
    /// `error`, `stats`, `log_message`, `bus_fault`, `break`.  A client ignores a
    /// kind it does not know.
    std::string kind;
    /// The id of the port (`p_3`); empty for an event about no port.
    std::string port;
    std::string name;
    /// For `data`: `rx` or `tx`, as the port saw it.
    std::string direction;
    /// How many bytes moved.
    std::uint64_t size = 0;
    /// The bytes, for a connection with the traffic stream.  Empty
    /// otherwise, and `size` still says how many there were.
    byte_buffer data;
    /// The control lines, as bits.
    std::uint32_t lines = 0;
    std::string message;
    /// For `error`: the name of the engine's error (`engine.not_open`).
    std::string error;
    /// When the engine made the event, in nanoseconds on the steady clock
    /// of the computer the ports are on.  0 when not known.
    std::uint64_t mono_ns = 0;

    friend bool operator==(const event_entry&, const event_entry&) = default;
};

/// The events of one interval.  It is sent by the gateway on its own, not
/// in answer to a request, and has no `id`.
struct event_batch
{
    /// Counts the batches of this connection from 1, without gaps.
    std::uint64_t seq = 0;
    /// As `ports_reply::revision`: when it changes, the ports or links did.
    std::uint64_t revision = 0;
    /// Events of this connection's streams that were not sent since the
    /// batch before, because they came faster than they could be passed on.
    std::uint64_t dropped = 0;
    /// The steady clock and the wall clock of the gateway's computer, read
    /// together when the batch was made.  They turn the `mono_ns` of an
    /// event into a time of day: `wall_ms - (mono_ns - event.mono_ns) / 1e6`.
    std::uint64_t mono_ns = 0;
    std::uint64_t wall_ms = 0;
    std::vector<event_entry> events;

    friend bool operator==(const event_batch&, const event_batch&) = default;
};

/// What the gateway sends: an answer, or a batch nobody asked for by id.
using server_message = std::variant<reply, event_batch>;

// -- wire form ---------------------------------------------------------------

frame encode(const request& value);
frame encode(const reply& value);
/// The bytes of the events go into the frame's blob, in order.
frame encode(const event_batch& value);

/// What a client sent.  `api_errc::invalid_argument` for a header that is not
/// what a request looks like, and `api_errc::unsupported` for an operation
/// name this build does not have.
result<request> decode_request(const frame& value);

/// What the gateway sent in answer to a request.
/// `api_errc::invalid_argument` for anything else, a batch included.
result<reply> decode_reply(const frame& value);

/// What the gateway sent, of either kind.
result<server_message> decode_server_message(const frame& value);

/// The id of a request whose body could not be decoded, so the error can
/// still be sent to the right caller.  0 when the header has none.
std::uint64_t peek_request_id(const frame& value) noexcept;

/// The public id of a port (`p_3`) and of a link (`l_2`).
std::string port_id_text(std::uint64_t endpoint);
std::string link_id_text(std::uint64_t link);

/// The port a public id names, or nothing for a text that is not one.  Only
/// the form `port_id_text` writes is taken: no sign, no space, no leading
/// zero, and a number that fits.
std::optional<std::uint64_t> parse_port_id(std::string_view text) noexcept;

/// The same for the public id of a link (`l_2`).
std::optional<std::uint64_t> parse_link_id(std::string_view text) noexcept;

} // namespace vss::control
