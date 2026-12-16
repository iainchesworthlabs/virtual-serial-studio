//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What a running plugin may ask of the host beyond the common messages:
// the extension points.  docs/plugins.md, sections 7.4 to 7.7, 19 and 20,
// are the design; docs/plugin-api-reference.md lists the messages.
//
// The service starts and supervises plugins and knows nothing of ports.
// The program that owns the ports (Studio) gives the service a factory
// that makes, for each plugin that starts, the handlers of the extension
// points that program offers: recording, generators, decoders, the
// control relay.  A message from the plugin that is not one of the common
// ones is offered to each handler in turn; the first that takes it answers
// it.  A message nobody takes is answered as an "op" this host does not
// know, which is what a plugin sees on a Studio that lacks the extension
// point.
//
// A handler does only what the plugin was granted: the context names the
// permissions.  It never trusts a number or a name the plugin sends: an
// instance must be one the host made and the plugin holds (`instances`),
// a place one the plugin's instance was given.
//
// Threads.  Handlers are made, called and destroyed on the service's
// strand.  They must not block and must not wait for the plugin.  Work
// that takes time goes to another executor and comes back.
//

#pragma once

#include <vss/core/error.hpp>
#include <vss/license/license.hpp>
#include <vss/plugin/host/instances.hpp>
#include <vss/plugin/manifest.hpp>
#include <vss/plugin/protocol.hpp>

#include <boost/asio/any_io_executor.hpp>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace vss::plugin::host
{

/// The ways a handler speaks to its plugin.  Each returns at once.  After
/// the plugin has gone they do nothing, and a request's handler is called
/// with `api_errc::plugin_unavailable`.
struct plugin_link
{
    using answer_handler = std::function<void(error_code, const api_message&)>;

    /// Answers a request of the plugin; `re` is the request's `id`.
    std::function<void(std::uint64_t re, api_message message)> answer;
    /// Sends a message that wants no answer.
    std::function<void(api_message message)> notify;
    /// Sends a request; `handler` is called exactly once.
    std::function<void(api_message message, answer_handler handler,
                       std::chrono::milliseconds timeout)>
        request;
};

/// What a plugin said its own check of the licence found.  The plugin's
/// claim: it changes nothing the host does.
struct plugin_licence_report
{
    license::reason reason = license::reason::ok;
    /// The licence the plugin judged; empty when it named none.  Plain
    /// text from the plugin, untrusted.
    std::string licence_id;

    friend bool operator==(const plugin_licence_report&,
                           const plugin_licence_report&) = default;
};

/// What an adapter plugin said it listens on (`adapter.state`).  The
/// plugin's claim, for the screen: nothing here is acted on.
struct adapter_report
{
    bool listening = false;
    /// The exact address; empty when `listening` is false.  Plain text from
    /// the plugin, untrusted.
    std::string address;
    /// The name of the protocol.  Plain text from the plugin, untrusted.
    std::string protocol;

    friend bool operator==(const adapter_report&,
                           const adapter_report&) = default;
};

/// What a handler knows of the plugin it serves.
struct extension_context
{
    std::string plugin_id;
    /// The plugin's name from its manifest: untrusted text.
    std::string plugin_name;
    /// The plugin's version from its manifest.
    std::string plugin_version;
    /// True when the plugin is signed with an official key.
    bool official = false;
    /// The permissions that were granted.  Never what was asked for.
    std::vector<permission> granted;
    /// The plugin's data directory.
    std::filesystem::path data_directory;
    /// The instances the host made for this plugin.  A handler asks
    /// `instances->running(n)` before it acts for instance `n`, and reads
    /// an instance's kind, type and parameters from it.
    std::shared_ptr<const plugin_instances> instances;
    /// The service's strand.
    boost::asio::any_io_executor executor;
    plugin_link link;
    /// Keeps what the plugin reported of the licence, for the service's
    /// snapshot.  Called on the service's strand; may be empty.
    std::function<void(plugin_licence_report)> licence_reported;
    /// Keeps what the plugin reported of what it listens on, for the
    /// service's snapshot.  Called on the service's strand; may be empty.
    std::function<void(adapter_report)> adapter_reported;

    /// What the plugin's manifest declares: its extension points and its
    /// panels (`contributes.panels`).  Empty when the manifest could not be
    /// read.
    std::vector<extension_point> declared_points;
    std::vector<panel_spec> declared_panels;

    /// Makes an instance that a panel asked for, in the list of the plugin's
    /// instances next to the ones the owner wants.  `spec.instance` is
    /// ignored: the service gives the instance a number of its own, from a
    /// range that the owner's numbers never reach, and returns it.  The
    /// instance is made like any other, so the manifest's `max_instances`
    /// holds for it, but it is not the owner's to save: it is gone when the
    /// plugin ends (stops, fails or starts again), and `instance_spec::
    /// transient` is true in the snapshot.  The caller has already checked the
    /// parameters against the manifest.  Called on the service's strand.
    std::function<std::uint64_t(instance_spec spec)> add_transient_instance;
    /// Stops an instance that `add_transient_instance` made.  Nothing when
    /// it is not one.  Called on the service's strand.
    std::function<void(std::uint64_t instance)> remove_transient_instance;

    /// The engine capabilities the plugin's manifest needs (`requires`).  A
    /// plugin only starts on a host that offers all of them.
    std::vector<std::string> needs_capabilities;

    bool may(permission wanted) const noexcept;
    /// True when the plugin's manifest needs the engine capability `name`.
    bool needs(std::string_view name) const noexcept;
};

/// One extension point for one plugin.
class extension_handler
{
public:
    extension_handler() = default;
    virtual ~extension_handler() = default;
    extension_handler(const extension_handler&) = delete;
    extension_handler& operator=(const extension_handler&) = delete;

    /// A message from the plugin that is not one of the common ones.
    /// Returns true when this handler takes it: it then answers a request
    /// (`message.id` is not zero), now or later, exactly once, with `ok`,
    /// its own answer or an `error`.  Returns false when the "op" is not
    /// this handler's.
    virtual bool take(const api_message& message) = 0;

    /// The plugin said hello and is ready.  It has no instances yet.
    virtual void plugin_ready() {}

    /// The state of one of the plugin's instances changed: one runs now,
    /// stopped, or has new parameters.  Called only while the plugin is
    /// ready, and never from inside a call of this handler.
    virtual void instances_changed() {}

    /// The plugin stopped or failed.  Everything done for it is undone:
    /// recordings are closed, sessions ended, queues dropped.  A plugin
    /// that starts again starts from nothing.
    virtual void plugin_gone() {}
};

/// Makes the handlers for a plugin that is being started.  Called on the
/// service's strand.
using extension_factory =
    std::function<std::vector<std::unique_ptr<extension_handler>>(
        const extension_context&)>;

/// An `error` answer for a request, with one of the codes of the plugin
/// API and a plain line for the plugin's log.
api_message error_answer(api_errc code, const std::string& text);

/// The `ok` answer with nothing in it.
api_message ok_answer();

} // namespace vss::plugin::host
