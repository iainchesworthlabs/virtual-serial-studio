//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/plugin/host/panel_point.hpp>

#include <vss/plugin/api_message.hpp>
#include <vss/plugin/api_panel.hpp>
#include <vss/plugin/host/extension.hpp>
#include <vss/plugin/host/instances.hpp>
#include <vss/plugin/manifest.hpp>
#include <vss/plugin/panel_view.hpp>
#include <vss/plugin/parameters.hpp>
#include <vss/plugin/protocol.hpp>

#include <boost/asio/post.hpp>
#include <boost/json/parse.hpp>
#include <boost/json/value.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vss::plugin::host
{

namespace
{

using clock_type = std::chrono::steady_clock;

constexpr std::chrono::seconds view_window{1};

/// An instance that a panel made through this handler.
struct made_instance
{
    std::string panel;
    std::string type;
};

/// What the handler knows of one panel.  Only the service's strand reads or
/// writes it.
struct panel_run
{
    /// The program asked for the panel to be open.
    bool wanted_open = false;
    /// The plugin was told that it is open.
    bool open = false;
    /// When the last views arrived, oldest first: at most
    /// `max_panel_views_per_second` of them, all in the last second.
    std::deque<clock_type::time_point> arrivals;
};

/// The permission that an instance of this extension point needs, which the
/// plugin must hold to have the panel make one.
std::optional<permission> permission_for(const extension_point& point)
{
    if (point.kind == extension_kind::decoder)
        return permission::traffic_tap;
    if (point.timing.type == timing_class::in_line)
        return permission::modifier_inline;
    return std::nullopt;
}

} // namespace

/// What the hub keeps, shared with every handler it made.
struct panel_hub::shared
{
    mutable std::mutex mutex;
    panel_sink sink;
    std::function<clock_type::time_point()> now;
    /// The plugins that have a handler, by id.  A weak pointer: the handler
    /// owns its state, and the hub only finds it.
    std::map<std::string, std::weak_ptr<void>> plugins;
};

namespace
{

using shared_hub = std::shared_ptr<panel_hub::shared>;

} // namespace

/// One plugin's panels.  The strand's members are only touched there; the
/// others are guarded by `mutex` so that any thread can look at them.
namespace
{

struct plugin_state
{
    plugin_state(extension_context context_in, shared_hub hub_in,
                 std::shared_ptr<chosen_paths> chosen_in)
        : context(std::move(context_in)), hub(std::move(hub_in)),
          chosen(std::move(chosen_in))
    {
    }

    bool declares(std::string_view panel) const
    {
        return std::ranges::any_of(
            context.declared_panels,
            [&](const panel_spec& one) { return one.id == panel; });
    }

    clock_type::time_point now() const
    {
        return hub->now ? hub->now() : clock_type::now();
    }

    panel_sink sink() const
    {
        const std::scoped_lock lock(hub->mutex);
        return hub->sink;
    }

    template <class Change> void update(Change change)
    {
        const std::scoped_lock lock(mutex);
        change(counts);
    }

    // -- the service's strand -------------------------------------------------

    const extension_context context;
    const shared_hub hub;
    /// The paths the user gave, for the handler of files.  It can be null.
    const std::shared_ptr<chosen_paths> chosen;
    bool ready = false;
    bool dead = false;
    std::map<std::string, panel_run> panels;
    std::map<std::uint64_t, made_instance> made;

    // -- any thread, under `mutex` ----------------------------------------------

    mutable std::mutex mutex;
    panel_counts counts;
    std::set<std::string> open_now;
    std::map<std::string, std::shared_ptr<const panel_view>> last;
};

// -- sending ------------------------------------------------------------------

template <class Message>
bool send(plugin_state& state, const Message& body)
{
    auto written = encode_as(body);
    if (!written || !state.context.link.notify)
        return false;
    state.context.link.notify(std::move(*written));
    return true;
}

void send_open(plugin_state& state, const std::string& panel)
{
    panel_run& run = state.panels[panel];
    panel_open_message body;
    body.panel = panel;
    if (!send(state, body))
        return;
    run.open = true;
    const std::scoped_lock lock(state.mutex);
    state.open_now.insert(panel);
    ++state.counts.opened;
}

void send_close(plugin_state& state, const std::string& panel)
{
    panel_run& run = state.panels[panel];
    if (!run.open)
        return;
    run.open = false;
    {
        const std::scoped_lock lock(state.mutex);
        state.open_now.erase(panel);
        ++state.counts.closed;
    }
    panel_close_message body;
    body.panel = panel;
    static_cast<void>(send(state, body));
}

void do_open(plugin_state& state, const std::string& panel)
{
    if (state.dead || !state.declares(panel))
        return;
    state.panels[panel].wanted_open = true;
    if (state.ready)
        send_open(state, panel);
}

void do_close(plugin_state& state, const std::string& panel)
{
    if (state.dead || !state.declares(panel))
        return;
    state.panels[panel].wanted_open = false;
    if (state.ready)
        send_close(state, panel);
}

/// Remembers a path that the user gave, in a control of the kind `path` or as
/// the answer to the question of an action.
void note_path(plugin_state& state, const panel_event_message& event)
{
    if (!state.chosen || event.value.empty())
        return;
    std::shared_ptr<const panel_view> view;
    {
        const std::scoped_lock lock(state.mutex);
        const auto found = state.last.find(event.panel);
        if (found == state.last.end())
            return;
        view = found->second;
    }
    boost::system::error_code ec;
    const boost::json::value value = boost::json::parse(event.value, ec);
    if (ec || !value.is_string())
        return;
    std::string path(value.get_string());
    const auto add = [&](path_kind kind, path_access access)
    {
        state.chosen->add(path,
                          access == path_access::write ? file_access::write
                                                       : file_access::read,
                          kind == path_kind::directory);
    };
    if (event.kind == panel_event_kind::change)
    {
        for (const panel_control& control : view->controls)
        {
            if (control.id == event.item &&
                control.type == panel_control_type::path)
                add(control.kind, control.access);
        }
    }
    else if (event.kind == panel_event_kind::action)
    {
        for (const panel_action& action : view->actions)
        {
            if (action.id == event.item && action.ask &&
                action.ask->type == panel_ask_type::path)
                add(action.ask->kind, action.ask->access);
        }
    }
}

void do_event(plugin_state& state, const panel_event_message& event)
{
    if (state.dead || !state.declares(event.panel))
        return;
    note_path(state, event);
    // The program gives the text of a JSON value in any spelling that JSON
    // allows: a number from a field is `0.5`, and the codec writes it `5E-1`.
    // A message is written only in the form it is read in, so the value is put
    // in that form here.  A value that is not JSON is left as it is, and the
    // codec refuses it.
    panel_event_message written = event;
    written.value = json_as_written(event.value);
    if (!state.ready || !send(state, written))
        state.update([](panel_counts& counts) { ++counts.events_dropped; });
    else
        state.update([](panel_counts& counts) { ++counts.events_sent; });
}

// -- what a plugin sends --------------------------------------------------------

void answer(plugin_state& state, std::uint64_t id, api_message message)
{
    if (id != 0 && state.context.link.answer)
        state.context.link.answer(id, std::move(message));
}

void refuse(plugin_state& state, std::uint64_t id, api_errc code,
            const std::string& text)
{
    state.update([](panel_counts& counts) { ++counts.instances_refused; });
    answer(state, id, error_answer(code, text));
}

void take_state(plugin_state& state, const panel_state_message& message)
{
    panel_run& run = state.panels[message.panel];
    // The limit counts every view that arrives, so that what is not read is
    // not paid for either.
    const clock_type::time_point now = state.now();
    while (!run.arrivals.empty() && now - run.arrivals.front() >= view_window)
        run.arrivals.pop_front();
    if (run.arrivals.size() >= max_panel_views_per_second)
    {
        state.update([](panel_counts& counts) { ++counts.views_rate_limited; });
        return;
    }
    run.arrivals.push_back(now);

    std::string problem;
    auto view = parse_panel_view(message.view, &problem);
    if (!view)
    {
        state.update(
            [&problem](panel_counts& counts)
            {
                ++counts.views_invalid;
                counts.last_problem = problem;
            });
        const panel_sink sink = state.sink();
        if (sink.refused)
            sink.refused(state.context.plugin_id, message.panel, problem);
        return;
    }
    auto kept = std::make_shared<const panel_view>(std::move(*view));
    {
        const std::scoped_lock lock(state.mutex);
        ++state.counts.views_accepted;
        state.last[message.panel] = kept;
    }
    const panel_sink sink = state.sink();
    if (sink.view)
        sink.view(state.context.plugin_id, message.panel, *kept);
}

const extension_point* point_of(const plugin_state& state,
                                std::string_view type)
{
    const auto found = std::ranges::find_if(
        state.context.declared_points,
        [&](const extension_point& point) { return point.id == type; });
    return found == state.context.declared_points.end() ? nullptr : &*found;
}

void create_instance(plugin_state& state, std::uint64_t id,
                     const panel_instance_message& asked,
                     const extension_point& point)
{
    if (!state.panels[asked.panel].open)
    {
        refuse(state, id, api_errc::refused,
               "the panel is not open, so it makes no instance");
        return;
    }
    if (const auto needed = permission_for(point);
        needed && !state.context.may(*needed))
    {
        refuse(state, id, api_errc::not_granted,
               "the plugin was not granted the permission that the type "
               "needs");
        return;
    }
    if (!state.context.add_transient_instance)
    {
        refuse(state, id, api_errc::unsupported,
               "this program cannot make an instance for a panel");
        return;
    }
    // The manifest's limit counts every instance of the type: the user's and
    // the panel's.
    std::size_t held = 0;
    if (state.context.instances)
    {
        for (const instance_view& view : state.context.instances->views())
        {
            if (view.spec.kind == point.kind && view.spec.type == point.id)
                ++held;
        }
    }
    if (held >= point.max_instances)
    {
        refuse(state, id, api_errc::busy,
               "the type has no room for another instance");
        return;
    }
    std::string problem;
    const auto given = from_json(asked.params, problem);
    if (!given)
    {
        refuse(state, id, api_errc::refused,
               "the parameters are not allowed: " + problem);
        return;
    }
    const validation checked =
        validate(point.parameters, *given, value_source::user);
    if (!checked.ok())
    {
        refuse(state, id, api_errc::refused,
               checked.errors.empty() ? std::string("a parameter is not allowed")
                                      : checked.errors.front().line);
        return;
    }
    instance_spec spec;
    spec.kind = point.kind;
    spec.type = point.id;
    spec.params = to_json(checked.values, value_source::user);
    const std::uint64_t number =
        state.context.add_transient_instance(std::move(spec));
    if (number == 0)
    {
        refuse(state, id, api_errc::refused,
               "the program did not make the instance");
        return;
    }
    state.made.emplace(number, made_instance{asked.panel, point.id});
    state.update([](panel_counts& counts) { ++counts.instances_created; });
    answer(state, id, ok_answer());
}

void stop_instances(plugin_state& state, std::uint64_t id,
                    const panel_instance_message& asked,
                    const extension_point& point)
{
    std::vector<std::uint64_t> numbers;
    for (const auto& [number, mine] : state.made)
    {
        if (mine.panel != asked.panel || mine.type != point.id)
            continue;
        if (asked.instance && *asked.instance != number)
            continue;
        numbers.push_back(number);
    }
    if (asked.instance && numbers.empty())
    {
        refuse(state, id, api_errc::refused,
               "this panel made no such instance");
        return;
    }
    for (const std::uint64_t number : numbers)
    {
        state.made.erase(number);
        if (state.context.remove_transient_instance)
            state.context.remove_transient_instance(number);
    }
    state.update(
        [count = numbers.size()](panel_counts& counts)
        { counts.instances_stopped += count; });
    answer(state, id, ok_answer());
}

void take_instance(plugin_state& state, std::uint64_t id,
                   const panel_instance_message& asked)
{
    const extension_point* const point = point_of(state, asked.type);
    if (!state.declares(asked.panel) || point == nullptr ||
        point->panel != asked.panel)
    {
        refuse(state, id, api_errc::not_declared,
               "the panel or the type is not declared, or the panel does not "
               "manage the type");
        return;
    }
    if (asked.action == panel_instance_action::create)
        create_instance(state, id, asked, *point);
    else
        stop_instances(state, id, asked, *point);
}

// -- the handler ----------------------------------------------------------------

class panel_handler final : public panel_point
{
public:
    panel_handler(const extension_context& context, shared_hub hub,
                  std::shared_ptr<chosen_paths> chosen)
        : state_(std::make_shared<plugin_state>(context, std::move(hub),
                                                std::move(chosen))),
          hub_(state_->hub)
    {
        const std::scoped_lock lock(hub_->mutex);
        hub_->plugins[state_->context.plugin_id] =
            std::weak_ptr<void>(state_);
    }

    ~panel_handler() override
    {
        state_->dead = true;
        const std::scoped_lock lock(hub_->mutex);
        const auto found = hub_->plugins.find(state_->context.plugin_id);
        if (found != hub_->plugins.end() &&
            found->second.lock().get() == static_cast<void*>(state_.get()))
            hub_->plugins.erase(found);
    }

    bool take(const api_message& message) override
    {
        plugin_state& state = *state_;
        if (message.op == panel_state_message::op())
        {
            const auto asked = decode_as<panel_state_message>(message);
            if (!asked)
            {
                state.update([](panel_counts& counts)
                             { ++counts.bad_messages; });
                answer(state, message.id,
                       error_answer(api_errc::bad_request,
                                    "the view was not sent as it must be"));
                return true;
            }
            // A panel that the manifest does not declare is not this
            // handler's: it is a message that the host does not know.
            if (!state.declares(asked->panel))
                return false;
            take_state(state, *asked);
            return true;
        }
        if (message.op == panel_instance_message::op())
        {
            const auto asked = decode_as<panel_instance_message>(message);
            if (!asked)
            {
                state.update([](panel_counts& counts)
                             { ++counts.bad_messages; });
                answer(state, message.id,
                       error_answer(api_errc::bad_request,
                                    "the panel request was not asked for as "
                                    "it must be"));
                return true;
            }
            take_instance(state, message.id, *asked);
            return true;
        }
        if (message.op == panel_open_message::op() ||
            message.op == panel_close_message::op() ||
            message.op == panel_event_message::op())
        {
            // Messages of the host's own side.
            state.update([](panel_counts& counts) { ++counts.wrong_side; });
            return true;
        }
        return false;
    }

    void plugin_ready() override
    {
        plugin_state& state = *state_;
        state.ready = true;
        // A tab that stayed open while the plugin started again is told so.
        std::vector<std::string> wanted;
        for (const auto& [panel, run] : state.panels)
        {
            if (run.wanted_open)
                wanted.push_back(panel);
        }
        for (const std::string& panel : wanted)
            send_open(state, panel);
    }

    void instances_changed() override
    {
        plugin_state& state = *state_;
        if (state.made.empty() || !state.context.instances)
            return;
        std::set<std::uint64_t> held;
        for (const instance_view& view : state.context.instances->views())
            held.insert(view.spec.instance);
        std::erase_if(state.made, [&held](const auto& each)
                      { return !held.contains(each.first); });
    }

    void plugin_gone() override
    {
        plugin_state& state = *state_;
        state.ready = false;
        state.made.clear();
        for (auto& [panel, run] : state.panels)
        {
            run.open = false;
            run.arrivals.clear();
        }
        {
            const std::scoped_lock lock(state.mutex);
            state.open_now.clear();
            state.last.clear();
        }
        const panel_sink sink = state.sink();
        if (sink.gone)
            sink.gone(state.context.plugin_id);
    }

    panel_counts counts() const override
    {
        const std::scoped_lock lock(state_->mutex);
        return state_->counts;
    }

    bool is_open(std::string_view panel) const override
    {
        const std::scoped_lock lock(state_->mutex);
        return state_->open_now.contains(std::string(panel));
    }

private:
    std::shared_ptr<plugin_state> state_;
    shared_hub hub_;
};

/// The plugin's state, when it has a handler.
std::shared_ptr<plugin_state> find_plugin(const shared_hub& hub,
                                          const std::string& plugin_id)
{
    const std::scoped_lock lock(hub->mutex);
    const auto found = hub->plugins.find(plugin_id);
    if (found == hub->plugins.end())
        return nullptr;
    return std::static_pointer_cast<plugin_state>(found->second.lock());
}

} // namespace

// -- the hub --------------------------------------------------------------------

panel_hub::panel_hub(std::shared_ptr<shared> state) : state_(std::move(state))
{
}

panel_hub::~panel_hub() = default;

std::shared_ptr<panel_hub>
panel_hub::create(panel_sink sink, std::function<clock_type::time_point()> now)
{
    auto state = std::make_shared<shared>();
    state->sink = std::move(sink);
    state->now = std::move(now);
    return std::shared_ptr<panel_hub>(new panel_hub(std::move(state)));
}

void panel_hub::set_sink(panel_sink sink)
{
    const std::scoped_lock lock(state_->mutex);
    state_->sink = std::move(sink);
}

std::unique_ptr<panel_point>
panel_hub::make_point(const extension_context& context,
                      std::shared_ptr<chosen_paths> chosen)
{
    return std::make_unique<panel_handler>(context, state_, std::move(chosen));
}

bool panel_hub::open(const std::string& plugin_id, const std::string& panel_id)
{
    const auto found = find_plugin(state_, plugin_id);
    if (!found || !found->declares(panel_id))
        return false;
    boost::asio::post(found->context.executor,
                      [found, panel_id] { do_open(*found, panel_id); });
    return true;
}

bool panel_hub::close(const std::string& plugin_id, const std::string& panel_id)
{
    const auto found = find_plugin(state_, plugin_id);
    if (!found || !found->declares(panel_id))
        return false;
    boost::asio::post(found->context.executor,
                      [found, panel_id] { do_close(*found, panel_id); });
    return true;
}

bool panel_hub::send_event(const std::string& plugin_id,
                           panel_event_message event)
{
    const auto found = find_plugin(state_, plugin_id);
    if (!found || !found->declares(event.panel))
        return false;
    boost::asio::post(found->context.executor,
                      [found, event = std::move(event)]
                      { do_event(*found, event); });
    return true;
}

bool panel_hub::is_open(const std::string& plugin_id,
                        const std::string& panel_id) const
{
    const auto found = find_plugin(state_, plugin_id);
    if (!found)
        return false;
    const std::scoped_lock lock(found->mutex);
    return found->open_now.contains(panel_id);
}

std::shared_ptr<const panel_view>
panel_hub::last_view(const std::string& plugin_id,
                     const std::string& panel_id) const
{
    const auto found = find_plugin(state_, plugin_id);
    if (!found)
        return nullptr;
    const std::scoped_lock lock(found->mutex);
    const auto view = found->last.find(panel_id);
    return view == found->last.end() ? nullptr : view->second;
}

std::optional<panel_counts>
panel_hub::counts(const std::string& plugin_id) const
{
    const auto found = find_plugin(state_, plugin_id);
    if (!found)
        return std::nullopt;
    const std::scoped_lock lock(found->mutex);
    return found->counts;
}

} // namespace vss::plugin::host
