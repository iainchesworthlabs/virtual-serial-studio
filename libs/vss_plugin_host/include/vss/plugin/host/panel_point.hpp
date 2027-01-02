//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Panels for a plugin: the messages `panel.open`, `panel.close`,
// `panel.state`, `panel.event` and `panel.instance`
// (vss/plugin/api_panel.hpp).  docs/plugins.md, section 7.10, and the
// section "Panels" of docs/plugin-api-reference.md are the design.
//
// A panel is a tab that Studio draws and the plugin fills.  The plugin
// declares it in its manifest (`contributes.panels`).  This file is the host's
// half: it keeps what the plugin sent, checks it, and hands it to the program
// that draws it.  It draws nothing.
//
// ============================================================================
// The interface for the program that draws the panels
// ============================================================================
//
//   auto hub = panel_hub::create(sink);          // once, by the owner
//   ...
//   // In the extension factory, for each plugin that starts:
//   handlers.push_back(hub->make_point(context));
//
// `panel_hub` is the one object the program talks to.  It is shared, so any
// thread may call it, and its calls return at once.  `sink` has two functions,
// and both are called on the service's strand, so they must not block: hand
// the work to the GUI thread with a queued call and copy what you need.
//
//   sink.view(plugin_id, panel_id, view)   A view was accepted: it is valid,
//        inside every limit, and it replaces the earlier view of the panel.
//        The activity of the view (`view.activity`) is what the status bar
//        shows, and it stays until the next view, so a program that shows it
//        must also clear it in `sink.gone`.
//   sink.gone(plugin_id)                   The plugin ended or is starting
//        again.  Every panel of it is closed, and its views are void.  A panel
//        that was open is opened again (`panel.open` is sent) when the plugin
//        is ready again, so a tab that is still showing needs nothing from
//        the program except to say that the view is stale until the next one.
//
// What the program does to a panel, from any thread:
//
//   hub->open(plugin_id, panel_id)         The user opened the tab.  Sends
//        `panel.open`; the plugin answers with `panel.state`.  When the plugin
//        is not ready yet, it is sent when it is.
//   hub->close(plugin_id, panel_id)        The user closed the tab.  Sends
//        `panel.close`.  Instances that the panel made keep running.
//   hub->send_event(plugin_id, event)      The user did something.  `event` is
//        a `panel_event_message`: `panel`, `kind`, `item`, and optional `value`
//        (the text of a JSON boolean, number, text or list of text) and `row`.
//        The text of `value` may be in any form that JSON allows, `0.5` for
//        one half: the handler writes it as the codec does (`5E-1`) before it
//        sends the event.  A value that is not one of those, or that holds a
//        number that does not read back as itself, is dropped and counted.
//        `place` events are sent after `open`.
//   hub->is_open(plugin_id, panel_id)      Whether the plugin was told that the
//        panel is open (`panel.open` sent, no `panel.close` after it).
//   hub->last_view(plugin_id, panel_id)    The view that was accepted last, or
//        null; for a tab that opens after the plugin has sent its view.
//   hub->counts(plugin_id)                 What the handler did and refused.
//
// Each of `open`, `close` and `send_event` returns false when no running plugin
// has that id or the plugin did not declare that panel (the host sends no
// message about a panel the plugin did not declare), and true when the work was
// queued for the service's strand.
//
// ============================================================================
// What the host does
// ============================================================================
//
// - `panel.state` is taken only for a panel that the manifest declares.  For
//   any other panel the host takes no part, and the message is answered as
//   one the host does not know.  A view is checked with `parse_panel_view`
//   (vss/plugin/panel_view.hpp); one that is not valid is dropped whole and
//   counted (`views_invalid`, with the first problem in `last_problem`).  A
//   view is accepted whether or not the panel is open: a plugin that records
//   with the tab closed must be able to say that it stopped.
// - At most `max_panel_views_per_second` views of one panel are taken in one
//   second.  Every `panel.state` that arrives counts toward it, valid or not,
//   so the limit also bounds the work of reading.  The rest are dropped and
//   counted (`views_rate_limited`).
// - `panel.open`, `panel.close` and `panel.event` go to a plugin only for a
//   panel it declares, and only while the plugin is ready.  A plugin that sends
//   one of them has sent a message of the host's own side: it is counted
//   (`wrong_side`) and dropped.
// - `panel.instance` makes and stops the instances of the extension points
//   that name the panel in their `panel` key.  The answer is `ok` once the host
//   has the instance in its list and has begun to send `instance.create`, and
//   otherwise an `error`:
//     `bad_request`   The message is not as the API says.
//     `not_declared`  No such panel, no such type, or the type's `panel` is not
//                     this panel.
//     `refused`       The panel is closed (for `create`), a parameter is not
//                     allowed (the first problem is in the text), the owner
//                     does not allow it, or (for `stop`) the plugin made no
//                     such instance through this panel.
//     `busy`          The type has no room: `max_instances` of the manifest
//                     counts every instance of the type, the user's and the
//                     panel's.
//     `not_granted`   The plugin lacks the permission the type needs: a decoder
//                     needs `traffic.tap`, an inline modifier needs
//                     `modifier.inline`.
//     `unsupported`   The program has no way to make such an instance
//                     (`extension_context::add_transient_instance` is not set).
//   The parameters are checked as the Add dialog checks them
//   (`validate` against the extension point, `value_source::user`).
//   The instance is transient: it is in the service's list next to the owner's
//   (`instance_spec::transient` is true in the snapshot), it is never in the
//   list that the owner gave and so is never saved, and it is gone when the
//   plugin ends.  `stop` without `instance` stops every instance of the type
//   that this panel made.
//
// Threads.  The handler is made, called and destroyed on the service's strand,
// as every handler is.  `panel_hub` is the way across threads: its calls
// post to the service's strand and return.
//

#pragma once

#include <vss/plugin/api_panel.hpp>
#include <vss/plugin/host/extension.hpp>
#include <vss/plugin/host/file_point.hpp>
#include <vss/plugin/panel_view.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace vss::plugin::host
{

/// The most views of one panel that the host takes in one second.
inline constexpr std::size_t max_panel_views_per_second = 5;

/// What the host did with the messages of the panels of one plugin, counted
/// since the handler was made.
struct panel_counts
{
    /// Views that were handed to the sink.
    std::uint64_t views_accepted = 0;
    /// Views that were dropped because they are not valid.
    std::uint64_t views_invalid = 0;
    /// Views that were dropped because more than five came in one second.
    std::uint64_t views_rate_limited = 0;
    /// Messages that were not written as the API says, and messages of the
    /// host's own side that a plugin sent.
    std::uint64_t bad_messages = 0;
    std::uint64_t wrong_side = 0;
    /// `panel.open`, `panel.close` and `panel.event` sent to the plugin.
    std::uint64_t opened = 0;
    std::uint64_t closed = 0;
    std::uint64_t events_sent = 0;
    /// Events that were not sent: the plugin was not ready, or the event
    /// could not be written.
    std::uint64_t events_dropped = 0;
    /// Instances that `panel.instance` made and stopped, and requests that were
    /// answered with an error.
    std::uint64_t instances_created = 0;
    std::uint64_t instances_stopped = 0;
    std::uint64_t instances_refused = 0;
    /// What was wrong with the last view that was dropped for being invalid:
    /// printable ASCII, from `parse_panel_view`.  Empty when none was.
    std::string last_problem;
};

/// What the program is told.  All are called on the service's strand and
/// must return at once.  A function that is not set is not called.
struct panel_sink
{
    /// A view was accepted.  It replaces the earlier view of that panel.
    std::function<void(const std::string& plugin_id,
                       const std::string& panel_id, const panel_view& view)>
        view;
    /// The plugin ended or is starting again: its views are void.
    std::function<void(const std::string& plugin_id)> gone;
    /// A view was dropped because it is not valid, and the earlier view of the
    /// panel stands.  `problem` is `panel_counts::last_problem`.
    std::function<void(const std::string& plugin_id,
                       const std::string& panel_id, const std::string& problem)>
        refused{};
};

/// The extension point of one plugin.  The program does not call it: it calls
/// the `panel_hub` that made it.
class panel_point : public extension_handler
{
public:
    virtual panel_counts counts() const = 0;
    /// Whether the plugin was told that `panel` is open.  Service strand.
    virtual bool is_open(std::string_view panel) const = 0;
};

/// What the program talks to.  See the top of this file.
class panel_hub
{
public:
    /// `now` is the clock of the limit on views; an empty one is the steady
    /// clock.
    static std::shared_ptr<panel_hub>
    create(panel_sink sink = {},
           std::function<std::chrono::steady_clock::time_point()> now = {});

    ~panel_hub();
    panel_hub(const panel_hub&) = delete;
    panel_hub& operator=(const panel_hub&) = delete;

    /// Changes what the program is told.  Any thread.  It takes effect for the
    /// next view.
    void set_sink(panel_sink sink);

    /// Makes the handler of one plugin, for the extension factory.  The hub
    /// knows the plugin by `context.plugin_id` until the handler is
    /// destroyed.  Call it on the service's strand, as the factory is.
    /// `chosen`, when given, receives the paths that the user gives in the
    /// plugin's panels, for `make_file_point`.
    std::unique_ptr<panel_point>
    make_point(const extension_context& context,
               std::shared_ptr<chosen_paths> chosen = nullptr);

    /// The user opened the panel.  Any thread.
    bool open(const std::string& plugin_id, const std::string& panel_id);
    /// The user closed the panel.  Any thread.
    bool close(const std::string& plugin_id, const std::string& panel_id);
    /// The user did something in the panel; `event.panel` names it.  Any
    /// thread.
    bool send_event(const std::string& plugin_id, panel_event_message event);

    /// Whether the plugin was told that the panel is open.  Any thread.  It is
    /// what the service's strand last set: a call that is queued has not
    /// changed it yet.
    bool is_open(const std::string& plugin_id,
                 const std::string& panel_id) const;
    /// The view accepted last for the panel, or null.  Any thread.
    std::shared_ptr<const panel_view>
    last_view(const std::string& plugin_id, const std::string& panel_id) const;
    /// What the handler of the plugin did; nothing when the plugin has no
    /// handler now.  Any thread.
    std::optional<panel_counts> counts(const std::string& plugin_id) const;

    struct shared;

private:
    explicit panel_hub(std::shared_ptr<shared> state);
    std::shared_ptr<shared> state_;
};

} // namespace vss::plugin::host
