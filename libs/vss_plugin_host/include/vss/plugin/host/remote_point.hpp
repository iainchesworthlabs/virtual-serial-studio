//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// The other computer of a seat: how Studio asks the official Remote plugin
// (`com.virtualserialstudio.remote`) to send a request of the control API to
// the paired computer, and how what that computer sends on its own comes
// back.  docs/plugin-api-reference.md, section "The other computer", has the
// messages, and docs/remote-control.md the API they carry.
//
//   remote.call     host to plugin, request
//     call        the operation of the control API, a token of 1 to 64
//                 bytes (`status`, `ports.list`, `ports.send`)
//     args        the other members of the request, as one JSON object
//     timeout_ms  how long the plugin waits for the far computer: 100 to
//                 120000, default 10000
//   and the bytes of the request in the blob, 0 to 65536.
//   answered `remote.result`, or an error.
//
//   remote.result   plugin to host, answer
//     result      the reply of the far computer, as one JSON object: its
//                 header unchanged
//   and the bytes of the reply in the blob.
//
//   remote.event    plugin to host, notification
//     event       one frame the far computer sent on its own (an event
//                 batch), as one JSON object, unchanged
//   and its bytes in the blob.
//
// An error answer is `error` with the category `vss.remote` and one of the
// codes of the control API (`unauthenticated`, `forbidden`, `unavailable` and
// the others of docs/remote-control.md section 9), or with the category
// `vss.plugin.api` and a value of that API (`refused` for a computer that is
// not paired, `unsupported` for an operation the plugin does not carry).
//
// The host sends `remote.call` only to the plugin whose copy is signed with
// an official key and only for the program that asked.  The words in the
// answer and in the event are the far computer's and are untrusted: nothing
// here reads them for meaning beyond the member names above.
//
// The capability `remote_relay` (`remote_capability`) is what the host
// offers in `hello_ack.capabilities` when it makes this point.
//
// Threads.  `remote_relay::call` may be called from any thread and returns at
// once.  `done` and the event sink are called on the service's strand and
// must not block.
//

#pragma once

#include <vss/core/bytes.hpp>
#include <vss/plugin/host/extension.hpp>

#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace vss::plugin::host
{

/// The name of the capability the host offers a plugin that may use
/// `remote.call` and `remote.event`.
inline constexpr std::string_view remote_capability = "remote_relay";
/// The id of the one plugin that this point serves.
inline constexpr std::string_view remote_plugin_id =
    "com.virtualserialstudio.remote";

/// The longest `call`, in bytes.
inline constexpr std::size_t max_remote_call = 64;
/// The most bytes in the blob of a `remote.call`.
inline constexpr std::size_t max_remote_send = std::size_t{64} * 1024;
/// The most bytes in the blob of a `remote.result` or a `remote.event`.
inline constexpr std::size_t max_remote_reply = std::size_t{1024} * 1024 - 1024;
/// The most calls that wait for the plugin at once.
inline constexpr std::size_t most_remote_calls = 16;

/// One request for the other computer.
struct remote_ask
{
    /// The operation of the control API.
    std::string call;
    /// The other members of the request, as one JSON object.
    std::string args = "{}";
    /// The bytes of the request: only `ports.send` has any.
    byte_buffer data;
    /// How long the plugin may wait for the far computer.
    std::chrono::milliseconds timeout{10'000};
};

/// What came back.
struct remote_outcome
{
    /// The far computer answered, and `result` is its reply.
    bool answered = false;
    /// When it did not: the category (`vss.remote` or `vss.plugin.api`), the
    /// value, and the plugin's one line.  Untrusted text.
    std::string category;
    std::string value;
    std::string message;
    /// The reply of the far computer, as one JSON object.
    std::string result = "{}";
    byte_buffer data;
};

/// One frame that the far computer sent on its own.
struct remote_event_in
{
    /// One JSON object.
    std::string event;
    byte_buffer data;
};

/// The handle that the program keeps to ask the plugin.  It stays good for
/// as long as the program holds it; after the plugin has gone, or before it
/// is ready, every call is answered at once as not answered, with the value
/// `plugin_unavailable`.
class remote_relay
{
public:
    remote_relay() = default;
    virtual ~remote_relay() = default;
    remote_relay(const remote_relay&) = delete;
    remote_relay& operator=(const remote_relay&) = delete;

    /// Asks for one request to be sent.  `done` is called exactly once.
    virtual void call(remote_ask ask,
                      std::function<void(remote_outcome)> done) = 0;
    /// True while the plugin runs and has said hello.
    virtual bool ready() const noexcept = 0;
};

/// What the program is told.
struct remote_hooks
{
    /// Called when the point is made, and with null when the plugin has
    /// gone, on the service's strand.
    std::function<void(std::shared_ptr<remote_relay>)> attached;
    /// Called for each `remote.event`.
    std::function<void(remote_event_in)> event;
};

/// The extension point for one plugin.  The caller makes it only for the
/// plugin that `remote_plugin_id` names and that is official: see
/// `remote_point_allowed`.
std::unique_ptr<extension_handler>
make_remote_point(const extension_context& context, remote_hooks hooks);

/// Whether a plugin may have this point: it is the Remote plugin, signed
/// with an official key.
bool remote_point_allowed(const extension_context& context) noexcept;

} // namespace vss::plugin::host
