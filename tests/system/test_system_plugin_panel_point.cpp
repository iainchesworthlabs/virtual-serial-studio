//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The extension point of the panels (`panel_hub::make_point`) on its own.  A
// test makes the handler with a hand-made `extension_context`: the link
// records what is answered and sent, the plugin's instances are a real
// `plugin_instances` whose requests are kept, and the two functions that make
// and stop a transient instance are fakes that a service would stand for.
// Nothing here starts a process.  The same point with a real service and a
// real plugin process is in test_system_plugin_service.cpp.
//

#include <vss/core/error.hpp>
#include <vss/plugin/api_message.hpp>
#include <vss/plugin/api_panel.hpp>
#include <vss/plugin/host/extension.hpp>
#include <vss/plugin/host/instances.hpp>
#include <vss/plugin/host/panel_point.hpp>
#include <vss/plugin/manifest.hpp>
#include <vss/plugin/panel_view.hpp>
#include <vss/plugin/protocol.hpp>

#include <boost/asio/io_context.hpp>

#include "test_framework.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using namespace std::chrono_literals;
using vss::plugin::api_errc;
using vss::plugin::api_message;
using vss::plugin::decode_as;
using vss::plugin::encode_as;
using vss::plugin::error_message;
using vss::plugin::extension_kind;
using vss::plugin::extension_point;
using vss::plugin::ok_message;
using vss::plugin::panel_event_kind;
using vss::plugin::panel_event_message;
using vss::plugin::panel_instance_action;
using vss::plugin::panel_instance_message;
using vss::plugin::panel_open_message;
using vss::plugin::panel_spec;
using vss::plugin::panel_state_message;
using vss::plugin::panel_view;
using vss::plugin::permission;
using vss::plugin::host::extension_context;
using vss::plugin::host::instance_spec;
using vss::plugin::host::panel_counts;
using vss::plugin::host::panel_hub;
using vss::plugin::host::panel_point;
using vss::plugin::host::panel_sink;
using vss::plugin::host::plugin_instances;

namespace
{

constexpr std::string_view plugin_id = "com.example.recorder";
constexpr std::uint64_t first_transient = 1000;

using steady = std::chrono::steady_clock;

struct answered
{
    std::uint64_t re = 0;
    api_message message{};
};

panel_spec panel_named(std::string id)
{
    panel_spec panel;
    panel.id = std::move(id);
    panel.title.entries.emplace_back("", "Title");
    return panel;
}

extension_point point_of(extension_kind kind, std::string id,
                         std::string panel, std::uint32_t most = 2)
{
    extension_point point;
    point.kind = kind;
    point.id = std::move(id);
    point.panel = std::move(panel);
    point.max_instances = most;
    return point;
}

/// The manifest's part of the plugin: a panel `recorder` that manages the
/// adapter `recorder` (at most two) and the decoder `watch`, a panel `other`
/// that manages nothing, and an adapter `manual` that no panel manages.
struct world
{
    explicit world(const std::vector<permission>& granted = {})
        : hub(panel_hub::create(
              panel_sink{[this](const std::string& plugin,
                                const std::string& panel, const panel_view& view)
                         { views.push_back({plugin, panel, view}); },
                         [this](const std::string& plugin)
                         { gone.push_back(plugin); }},
              [this] { return clock; }))
    {
        std::vector<extension_point> declared{
            point_of(extension_kind::adapter, "recorder", "recorder"),
            point_of(extension_kind::decoder, "watch", "recorder"),
            point_of(extension_kind::adapter, "manual", "")};
        declared[0].parameters.push_back(parameter_of("ring"));
        instances = std::make_shared<plugin_instances>(
            declared,
            [this](api_message message,
                   plugin_instances::answer_handler on_answer)
            {
                creates.push_back({std::move(message), std::move(on_answer)});
            });
        extension_context context;
        context.plugin_id = std::string(plugin_id);
        context.plugin_name = "Recorder";
        context.plugin_version = "1.0.0";
        context.granted = granted;
        context.instances = instances;
        context.executor = io.get_executor();
        context.declared_points = std::move(declared);
        context.declared_panels = {panel_named("recorder"),
                                   panel_named("other")};
        context.link.answer = [this](std::uint64_t re, api_message message)
        { answers.push_back(answered{re, std::move(message)}); };
        context.link.notify = [this](api_message message)
        { notices.push_back(std::move(message)); };
        context.add_transient_instance = [this](instance_spec spec)
        {
            if (full)
                return std::uint64_t{0};
            spec.instance = next++;
            spec.transient = true;
            transient.push_back(spec);
            instances->want(wanted());
            return spec.instance;
        };
        context.remove_transient_instance = [this](std::uint64_t number)
        {
            std::erase_if(transient, [number](const instance_spec& spec)
                          { return spec.instance == number; });
            instances->want(wanted());
        };
        handler = hub->make_point(context);
    }

    world(const world&) = delete;
    world& operator=(const world&) = delete;

    static vss::plugin::parameter parameter_of(std::string id)
    {
        vss::plugin::parameter parameter;
        parameter.id = std::move(id);
        parameter.type = vss::plugin::parameter_type::boolean;
        parameter.default_value = false;
        parameter.required = false;
        return parameter;
    }

    /// What the owner wants and the instances that panels made.
    std::vector<instance_spec> wanted() const
    {
        std::vector<instance_spec> out = owners;
        out.insert(out.end(), transient.begin(), transient.end());
        return out;
    }

    void pump()
    {
        io.poll();
        io.restart();
    }

    void ready()
    {
        handler->plugin_ready();
        instances->plugin_ready();
    }

    /// Offers the handler a message from the plugin and says whether it took
    /// it.
    bool offer(const api_message& message) { return handler->take(message); }

    template <class Message>
    static api_message message_of(const Message& body, std::uint64_t id = 0)
    {
        auto encoded = encode_as(body, id);
        if (encoded.has_error())
            throw vss_test::failure("a message would not encode: " +
                                    std::string(Message::op()));
        return std::move(encoded).value();
    }

    /// A `panel.state` for `panel` with the view `view`.
    api_message state_of(std::string panel, std::string view = "{}") const
    {
        panel_state_message body;
        body.panel = std::move(panel);
        body.view = std::move(view);
        return message_of(body);
    }

    api_message instance_request(panel_instance_action action,
                                 std::string panel, std::string type,
                                 std::string params = "{}",
                                 std::optional<std::uint64_t> instance = {},
                                 std::uint64_t id = 5) const
    {
        panel_instance_message body;
        body.action = action;
        body.panel = std::move(panel);
        body.type = std::move(type);
        if (action == panel_instance_action::create)
            body.params = std::move(params);
        else
            body.instance = instance;
        return message_of(body, id);
    }

    /// What the plugin has been sent, of one op.
    std::vector<api_message> sent(std::string_view op) const
    {
        std::vector<api_message> out;
        for (const api_message& notice : notices)
        {
            if (notice.op == op)
                out.push_back(notice);
        }
        return out;
    }

    bool answered_error(api_errc code) const
    {
        if (answers.empty())
            return false;
        const auto* body = std::get_if<error_message>(&answers.back().message.body);
        return body != nullptr && body->value == to_string(code);
    }

    bool answered_ok() const
    {
        return !answers.empty() &&
               std::holds_alternative<ok_message>(answers.back().message.body);
    }

    struct seen
    {
        std::string plugin;
        std::string panel;
        panel_view view;
    };
    struct created
    {
        api_message message{};
        plugin_instances::answer_handler handler;
    };

    boost::asio::io_context io{};
    steady::time_point clock = steady::now();
    std::shared_ptr<panel_hub> hub;
    std::shared_ptr<plugin_instances> instances;
    std::unique_ptr<panel_point> handler;
    std::vector<answered> answers{};
    std::vector<api_message> notices{};
    std::vector<seen> views{};
    std::vector<std::string> gone{};
    std::vector<created> creates{};
    std::vector<instance_spec> owners{};
    std::vector<instance_spec> transient{};
    std::uint64_t next = first_transient;
    bool full = false;
};

std::string valid_view()
{
    return R"({"status":"Ready","controls":[{"id":"ring","label":"Ring",)"
           R"("type":"bool","value":false}]})";
}

} // namespace

// -- open and close ------------------------------------------------------------

TEST_CASE("panels: open and close are sent for a declared panel only")
{
    world w;
    // Before the plugin is ready nothing is sent, but it is remembered.
    REQUIRE(w.hub->open(std::string(plugin_id), "recorder"));
    w.pump();
    REQUIRE(w.notices.empty());
    REQUIRE(!w.hub->is_open(std::string(plugin_id), "recorder"));

    w.ready();
    REQUIRE_EQ(w.sent("panel.open").size(), std::size_t{1});
    REQUIRE(w.hub->is_open(std::string(plugin_id), "recorder"));
    REQUIRE(w.handler->is_open("recorder"));
    const auto opened = decode_as<panel_open_message>(w.sent("panel.open")[0]);
    REQUIRE(opened.has_value());
    REQUIRE_EQ(opened->panel, std::string("recorder"));

    // Another panel of the plugin opens at once now.
    REQUIRE(w.hub->open(std::string(plugin_id), "other"));
    w.pump();
    REQUIRE_EQ(w.sent("panel.open").size(), std::size_t{2});

    // A panel that is not declared, and a plugin that is not running, are
    // refused at the call and nothing is sent.
    REQUIRE(!w.hub->open(std::string(plugin_id), "missing"));
    REQUIRE(!w.hub->open("com.example.nobody", "recorder"));
    REQUIRE(!w.hub->close(std::string(plugin_id), "missing"));
    w.pump();
    REQUIRE_EQ(w.sent("panel.open").size(), std::size_t{2});

    REQUIRE(w.hub->close(std::string(plugin_id), "recorder"));
    w.pump();
    REQUIRE_EQ(w.sent("panel.close").size(), std::size_t{1});
    REQUIRE(!w.hub->is_open(std::string(plugin_id), "recorder"));
    REQUIRE(w.hub->is_open(std::string(plugin_id), "other"));
    // A close of a panel that is closed says nothing more.
    REQUIRE(w.hub->close(std::string(plugin_id), "recorder"));
    w.pump();
    REQUIRE_EQ(w.sent("panel.close").size(), std::size_t{1});

    const panel_counts counts = w.handler->counts();
    REQUIRE_EQ(counts.opened, std::uint64_t{2});
    REQUIRE_EQ(counts.closed, std::uint64_t{1});
}

TEST_CASE("panels: a panel that was open is opened again when the plugin is")
{
    world w;
    w.ready();
    REQUIRE(w.hub->open(std::string(plugin_id), "recorder"));
    w.pump();
    REQUIRE_EQ(w.sent("panel.open").size(), std::size_t{1});

    w.handler->plugin_gone();
    REQUIRE_EQ(w.gone.size(), std::size_t{1});
    REQUIRE_EQ(w.gone[0], std::string(plugin_id));
    REQUIRE(!w.hub->is_open(std::string(plugin_id), "recorder"));
    REQUIRE(w.hub->last_view(std::string(plugin_id), "recorder") == nullptr);

    w.handler->plugin_ready();
    REQUIRE_EQ(w.sent("panel.open").size(), std::size_t{2});
    REQUIRE(w.hub->is_open(std::string(plugin_id), "recorder"));

    // A panel that the user closed stays closed.
    REQUIRE(w.hub->close(std::string(plugin_id), "recorder"));
    w.pump();
    w.handler->plugin_gone();
    w.handler->plugin_ready();
    REQUIRE_EQ(w.sent("panel.open").size(), std::size_t{2});
}

TEST_CASE("panels: events go to a declared panel of a plugin that is ready")
{
    world w;
    panel_event_message event;
    event.panel = "recorder";
    event.kind = panel_event_kind::change;
    event.item = "ring";
    event.value = "true";

    // Not ready: it is accepted by the call and dropped, and counted.
    REQUIRE(w.hub->send_event(std::string(plugin_id), event));
    w.pump();
    REQUIRE(w.sent("panel.event").empty());
    REQUIRE_EQ(w.handler->counts().events_dropped, std::uint64_t{1});

    w.ready();
    REQUIRE(w.hub->send_event(std::string(plugin_id), event));
    w.pump();
    REQUIRE_EQ(w.sent("panel.event").size(), std::size_t{1});
    const auto read = decode_as<panel_event_message>(w.sent("panel.event")[0]);
    REQUIRE(read.has_value());
    REQUIRE(*read == event);

    // An event for a panel that is not declared is refused at the call.
    panel_event_message other = event;
    other.panel = "missing";
    REQUIRE(!w.hub->send_event(std::string(plugin_id), other));
    REQUIRE(!w.hub->send_event("com.example.nobody", event));
    // One that cannot be written is dropped and counted.
    panel_event_message bad = event;
    bad.item = "NOT A TOKEN";
    REQUIRE(w.hub->send_event(std::string(plugin_id), bad));
    w.pump();
    REQUIRE_EQ(w.sent("panel.event").size(), std::size_t{1});
    REQUIRE_EQ(w.handler->counts().events_dropped, std::uint64_t{2});
    REQUIRE_EQ(w.handler->counts().events_sent, std::uint64_t{1});
}

TEST_CASE("panels: a number with a fraction in a field reaches the plugin")
{
    // What the window writes for a number field is the plain text of the
    // number, as `QString::number` prints it.  The plugin must read the same
    // number, so the text is sent in the form that the codec writes and reads.
    struct sample
    {
        std::string typed;
        std::string wire;
    };
    const std::vector<sample> samples = {
        {"0.5", "5E-1"},
        {"0.25", "2.5E-1"},
        {"0.4", "4E-1"},
        // A double of 17 digits is the same double as the short text.
        {"0.40000000000000002", "4E-1"},
        {"0.34999999999999998", "3.5E-1"},
        {"0.1", "1E-1"},
        {"1.5", "1.5E0"},
        {"2", "2"},
        {"30", "30"},
        {"0.01", "1E-2"},
        {"100", "100"},
        {"100.0", "1E2"},
        {"-0.5", "-5E-1"},
        {"0.000001", "1E-6"},
        {"1e21", "1E21"},
        {"1e-300", "1E-300"},
        {"1.7976931348623157e308", "1.7976931348623157E308"}};

    world w;
    w.ready();
    std::size_t sent = 0;
    for (const sample& each : samples)
    {
        panel_event_message event;
        event.panel = "recorder";
        event.kind = panel_event_kind::change;
        event.item = "time-scale";
        event.value = each.typed;
        REQUIRE(w.hub->send_event(std::string(plugin_id), event));
        w.pump();
        ++sent;
        const auto messages = w.sent("panel.event");
        REQUIRE_EQ(messages.size(), sent);
        const auto read = decode_as<panel_event_message>(messages.back());
        REQUIRE(read.has_value());
        REQUIRE_EQ(read->value, each.wire);
        // No digit is lost: the number on the wire is the number typed.
        REQUIRE_EQ(std::bit_cast<std::uint64_t>(
                       std::strtod(read->value.c_str(), nullptr)),
                   std::bit_cast<std::uint64_t>(
                       std::strtod(each.typed.c_str(), nullptr)));
    }
    REQUIRE_EQ(w.handler->counts().events_dropped, std::uint64_t{0});
    REQUIRE_EQ(w.handler->counts().events_sent, std::uint64_t{samples.size()});
}

TEST_CASE("panels: a value that is not one boolean, number, text or list of "
          "text is still dropped")
{
    world w;
    w.ready();
    std::uint64_t dropped = 0;
    for (const std::string_view value :
         {"1e400", "-1e400", "{\"a\":1}", "null", "[0.5]", "[[\"a\"]]",
          "\"a\\nb\"", "0.5 0.25", "0.5,", "not json", "0x10", "NaN",
          "Infinity", "\"\\u0000\""})
    {
        panel_event_message event;
        event.panel = "recorder";
        event.kind = panel_event_kind::change;
        event.item = "time-scale";
        event.value = std::string(value);
        REQUIRE(w.hub->send_event(std::string(plugin_id), event));
        w.pump();
        ++dropped;
        REQUIRE(w.sent("panel.event").empty());
        REQUIRE_EQ(w.handler->counts().events_dropped, dropped);
    }
    REQUIRE_EQ(w.handler->counts().events_sent, std::uint64_t{0});
}

// -- views ---------------------------------------------------------------------

TEST_CASE("panels: a valid view goes to the sink and is kept")
{
    world w;
    w.ready();
    REQUIRE(w.offer(w.state_of("recorder", valid_view())));
    REQUIRE_EQ(w.views.size(), std::size_t{1});
    REQUIRE_EQ(w.views[0].plugin, std::string(plugin_id));
    REQUIRE_EQ(w.views[0].panel, std::string("recorder"));
    REQUIRE_EQ(w.views[0].view.status, std::string("Ready"));
    REQUIRE_EQ(w.views[0].view.controls.size(), std::size_t{1});
    const auto last = w.hub->last_view(std::string(plugin_id), "recorder");
    REQUIRE(last != nullptr);
    REQUIRE(*last == w.views[0].view);
    REQUIRE(w.hub->last_view(std::string(plugin_id), "other") == nullptr);
    REQUIRE_EQ(w.handler->counts().views_accepted, std::uint64_t{1});
    // A view is a notification: nothing is answered.
    REQUIRE(w.answers.empty());
}

TEST_CASE("panels: a view is accepted whether or not the panel is open")
{
    world w;
    w.ready();
    REQUIRE(!w.handler->is_open("recorder"));
    // A plugin that records with the tab closed must be able to say that it
    // stopped.
    REQUIRE(w.offer(w.state_of("recorder", R"({"activity":"recording"})")));
    REQUIRE(w.offer(
        w.state_of("recorder", R"({"activity":"idle","status":"Stopped"})")));
    REQUIRE_EQ(w.views.size(), std::size_t{2});
    REQUIRE(w.views[0].view.activity == vss::plugin::panel_activity::recording);
    REQUIRE(w.views[1].view.activity == vss::plugin::panel_activity::idle);
}

TEST_CASE("panels: a view that is not valid is dropped and counted")
{
    world w;
    w.ready();
    // A member that is not listed.
    REQUIRE(w.offer(w.state_of("recorder", R"({"title":"x"})")));
    // A value outside its limit.
    REQUIRE(w.offer(w.state_of("recorder", R"({"progress":2})")));
    REQUIRE(w.views.empty());
    const panel_counts counts = w.handler->counts();
    REQUIRE_EQ(counts.views_invalid, std::uint64_t{2});
    REQUIRE_EQ(counts.views_accepted, std::uint64_t{0});
    REQUIRE(counts.last_problem.find("progress") != std::string::npos);
    REQUIRE(w.hub->last_view(std::string(plugin_id), "recorder") == nullptr);
    // The view before it is the one that stands.
    REQUIRE(w.offer(w.state_of("recorder", valid_view())));
    REQUIRE(w.offer(w.state_of("recorder", R"({"status":7})")));
    REQUIRE_EQ(w.views.size(), std::size_t{1});
    const auto last = w.hub->last_view(std::string(plugin_id), "recorder");
    REQUIRE(last != nullptr);
    REQUIRE_EQ(last->status, std::string("Ready"));
}

TEST_CASE("panels: the program is told that a view was dropped, and why")
{
    world w;
    w.ready();
    std::vector<std::string> told;
    vss::plugin::host::panel_sink sink;
    sink.refused = [&told](const std::string& plugin, const std::string& panel,
                           const std::string& problem)
    { told.push_back(plugin + " " + panel + " " + problem); };
    w.hub->set_sink(sink);
    REQUIRE(w.offer(w.state_of("recorder", valid_view())));
    REQUIRE(told.empty());
    REQUIRE(w.offer(w.state_of("recorder", R"({"status":7})")));
    REQUIRE_EQ(told.size(), std::size_t{1});
    REQUIRE_EQ(told[0], std::string(plugin_id) + " recorder " +
                            w.handler->counts().last_problem);
}

TEST_CASE("panels: a view for a panel that is not declared is not taken")
{
    world w;
    w.ready();
    // The handler leaves it: the service then answers it as a message that
    // the host does not know.
    REQUIRE(!w.offer(w.state_of("missing", valid_view())));
    REQUIRE(w.views.empty());
    REQUIRE(w.answers.empty());
    REQUIRE_EQ(w.handler->counts().views_invalid, std::uint64_t{0});
    // A message that is not one of the panel's is not taken either.
    api_message ping;
    ping.op = "other.thing";
    REQUIRE(!w.offer(ping));
}

TEST_CASE("panels: at most five views of a panel are taken in a second")
{
    world w;
    w.ready();
    for (int i = 0; i < 5; ++i)
    {
        REQUIRE(w.offer(w.state_of("recorder", valid_view())));
        w.clock += 100ms;
    }
    REQUIRE_EQ(w.views.size(), std::size_t{5});
    // The sixth in the same second is dropped, and so is the seventh.
    REQUIRE(w.offer(w.state_of("recorder", valid_view())));
    REQUIRE(w.offer(w.state_of("recorder", valid_view())));
    REQUIRE_EQ(w.views.size(), std::size_t{5});
    REQUIRE_EQ(w.handler->counts().views_rate_limited, std::uint64_t{2});

    // Another panel has a limit of its own.
    REQUIRE(w.offer(w.state_of("other", valid_view())));
    REQUIRE_EQ(w.views.size(), std::size_t{6});

    // The first view of the second is one second old after a while, and the
    // room it took is free again.
    w.clock += 600ms;
    REQUIRE(w.offer(w.state_of("recorder", valid_view())));
    REQUIRE_EQ(w.views.size(), std::size_t{7});
    // A second later all of them are free.
    w.clock += 2s;
    for (int i = 0; i < 5; ++i)
        REQUIRE(w.offer(w.state_of("recorder", valid_view())));
    REQUIRE_EQ(w.views.size(), std::size_t{12});
    REQUIRE_EQ(w.handler->counts().views_rate_limited, std::uint64_t{2});
}

TEST_CASE("panels: a view that is invalid counts toward the limit too")
{
    world w;
    w.ready();
    for (int i = 0; i < 5; ++i)
        REQUIRE(w.offer(w.state_of("recorder", R"({"x":1})")));
    REQUIRE(w.offer(w.state_of("recorder", valid_view())));
    REQUIRE(w.views.empty());
    REQUIRE_EQ(w.handler->counts().views_invalid, std::uint64_t{5});
    REQUIRE_EQ(w.handler->counts().views_rate_limited, std::uint64_t{1});
}

TEST_CASE("panels: a message that is not as the API says is counted")
{
    world w;
    w.ready();
    api_message bad;
    bad.op = "panel.state";
    bad.body = vss::plugin::other_message{
        R"({"op":"panel.state","panel":"recorder","view":[]})"};
    REQUIRE(w.offer(bad));
    REQUIRE_EQ(w.handler->counts().bad_messages, std::uint64_t{1});
    REQUIRE(w.views.empty());
    // A message of the host's own side that a plugin sent.
    panel_open_message wrong;
    wrong.panel = "recorder";
    REQUIRE(w.offer(world::message_of(wrong)));
    REQUIRE_EQ(w.handler->counts().wrong_side, std::uint64_t{1});
    REQUIRE(w.notices.empty());
}

// -- instances -----------------------------------------------------------------

TEST_CASE("panels: an instance is made while the panel is open, and is not "
          "saved")
{
    world w;
    w.ready();
    // Closed: refused.
    REQUIRE(w.offer(
        w.instance_request(panel_instance_action::create, "recorder",
                           "recorder")));
    REQUIRE(w.answered_error(api_errc::refused));
    REQUIRE(w.transient.empty());

    REQUIRE(w.hub->open(std::string(plugin_id), "recorder"));
    w.pump();
    REQUIRE(w.offer(w.instance_request(panel_instance_action::create,
                                       "recorder", "recorder",
                                       R"({"ring":true})")));
    REQUIRE(w.answered_ok());
    REQUIRE_EQ(w.answers.back().re, std::uint64_t{5});
    REQUIRE_EQ(w.transient.size(), std::size_t{1});
    REQUIRE_EQ(w.transient[0].instance, first_transient);
    REQUIRE(w.transient[0].transient);
    REQUIRE(w.transient[0].kind == extension_kind::adapter);
    REQUIRE_EQ(w.transient[0].type, std::string("recorder"));
    REQUIRE_EQ(w.transient[0].params, std::string(R"({"ring":true})"));
    // It is not in the owner's list, which is what is saved.
    REQUIRE(w.owners.empty());
    // The plugin is asked to create it, as any instance.
    REQUIRE_EQ(w.creates.size(), std::size_t{1});
    REQUIRE_EQ(w.handler->counts().instances_created, std::uint64_t{1});

    // The defaults of the manifest are filled in, as the Add dialog does.
    REQUIRE(w.offer(w.instance_request(panel_instance_action::create,
                                       "recorder", "recorder", "{}", {}, 6)));
    REQUIRE(w.answered_ok());
    REQUIRE_EQ(w.transient[1].params, std::string(R"({"ring":false})"));
}

TEST_CASE("panels: an instance is refused when the request is not right")
{
    world w;
    w.ready();
    REQUIRE(w.hub->open(std::string(plugin_id), "recorder"));
    w.pump();
    using vss::plugin::panel_instance_action;
    const auto ask = [&](std::string panel, std::string type,
                         std::string params = "{}")
    {
        REQUIRE(w.offer(w.instance_request(panel_instance_action::create,
                                           std::move(panel), std::move(type),
                                           std::move(params))));
    };
    // No such panel, no such type, and a type that another panel or none
    // manages.
    ask("missing", "recorder");
    REQUIRE(w.answered_error(api_errc::not_declared));
    ask("recorder", "missing");
    REQUIRE(w.answered_error(api_errc::not_declared));
    ask("other", "recorder");
    REQUIRE(w.answered_error(api_errc::not_declared));
    ask("recorder", "manual");
    REQUIRE(w.answered_error(api_errc::not_declared));
    // A parameter that is not allowed.
    ask("recorder", "recorder", R"({"nonsense":1})");
    REQUIRE(w.answered_error(api_errc::refused));
    ask("recorder", "recorder", R"({"ring":"yes"})");
    REQUIRE(w.answered_error(api_errc::refused));
    // Parameters that are not an object are not a message at all.
    api_message loose;
    loose.op = "panel.instance";
    loose.id = 8;
    loose.body = vss::plugin::other_message{
        R"({"op":"panel.instance","id":8,"panel":"recorder",)"
        R"("action":"create","type":"recorder","params":[1]})"};
    REQUIRE(w.offer(loose));
    REQUIRE(w.answered_error(api_errc::bad_request));
    REQUIRE(w.transient.empty());
    // The decoder needs traffic.tap, which this plugin was not granted.
    ask("recorder", "watch");
    REQUIRE(w.answered_error(api_errc::not_granted));
    REQUIRE(w.transient.empty());
    REQUIRE_EQ(w.handler->counts().instances_created, std::uint64_t{0});
}

TEST_CASE("panels: a decoder is made when the plugin holds traffic.tap")
{
    world w{{permission::traffic_tap}};
    w.ready();
    REQUIRE(w.hub->open(std::string(plugin_id), "recorder"));
    w.pump();
    REQUIRE(w.offer(w.instance_request(panel_instance_action::create,
                                       "recorder", "watch")));
    REQUIRE(w.answered_ok());
    REQUIRE(w.transient[0].kind == extension_kind::decoder);
}

TEST_CASE("panels: an instance is busy when the type has no room")
{
    world w;
    w.ready();
    REQUIRE(w.hub->open(std::string(plugin_id), "recorder"));
    w.pump();
    // The user's own instance counts: the limit is the manifest's, for the
    // type, whoever made the instance.
    instance_spec mine;
    mine.instance = 1;
    mine.kind = extension_kind::adapter;
    mine.type = "recorder";
    w.owners.push_back(mine);
    w.instances->want(w.wanted());
    REQUIRE(w.offer(w.instance_request(panel_instance_action::create,
                                       "recorder", "recorder")));
    REQUIRE(w.answered_ok());
    REQUIRE(w.offer(w.instance_request(panel_instance_action::create,
                                       "recorder", "recorder")));
    REQUIRE(w.answered_error(api_errc::busy));
    REQUIRE_EQ(w.transient.size(), std::size_t{1});
}

TEST_CASE("panels: an instance that the program cannot make is answered")
{
    world w;
    w.ready();
    REQUIRE(w.hub->open(std::string(plugin_id), "recorder"));
    w.pump();
    w.full = true;
    REQUIRE(w.offer(w.instance_request(panel_instance_action::create,
                                       "recorder", "recorder")));
    REQUIRE(w.answered_error(api_errc::refused));
    REQUIRE(w.transient.empty());
    // A message that is not as the API says.
    api_message bad;
    bad.op = "panel.instance";
    bad.id = 9;
    bad.body = vss::plugin::other_message{
        R"({"op":"panel.instance","id":9,"panel":"recorder"})"};
    REQUIRE(w.offer(bad));
    REQUIRE(w.answered_error(api_errc::bad_request));
    REQUIRE_EQ(w.answers.back().re, std::uint64_t{9});
}

TEST_CASE("panels: an instance is stopped by its panel")
{
    world w;
    w.ready();
    REQUIRE(w.hub->open(std::string(plugin_id), "recorder"));
    w.pump();
    for (std::uint64_t id = 1; id <= 2; ++id)
    {
        REQUIRE(w.offer(w.instance_request(panel_instance_action::create,
                                           "recorder", "recorder", "{}", {},
                                           id)));
        REQUIRE(w.answered_ok());
    }
    REQUIRE_EQ(w.transient.size(), std::size_t{2});

    // An instance that this panel did not make is refused, whatever its
    // number, and the user's instance is never stopped by a panel.
    instance_spec mine;
    mine.instance = 1;
    mine.kind = extension_kind::adapter;
    mine.type = "manual";
    w.owners.push_back(mine);
    REQUIRE(w.offer(w.instance_request(panel_instance_action::stop, "recorder",
                                       "recorder", "{}", 1)));
    REQUIRE(w.answered_error(api_errc::refused));
    REQUIRE_EQ(w.transient.size(), std::size_t{2});

    // One instance by its number.
    REQUIRE(w.offer(w.instance_request(panel_instance_action::stop, "recorder",
                                       "recorder", "{}", first_transient)));
    REQUIRE(w.answered_ok());
    REQUIRE_EQ(w.transient.size(), std::size_t{1});
    REQUIRE_EQ(w.transient[0].instance, first_transient + 1);

    // All of the type.
    REQUIRE(w.offer(
        w.instance_request(panel_instance_action::stop, "recorder", "recorder")));
    REQUIRE(w.answered_ok());
    REQUIRE(w.transient.empty());
    REQUIRE_EQ(w.handler->counts().instances_stopped, std::uint64_t{2});
    // Nothing left to stop is not an error.
    REQUIRE(w.offer(
        w.instance_request(panel_instance_action::stop, "recorder", "recorder")));
    REQUIRE(w.answered_ok());

    // The panel and the type are checked as for a create.
    REQUIRE(w.offer(w.instance_request(panel_instance_action::stop, "other",
                                       "recorder")));
    REQUIRE(w.answered_error(api_errc::not_declared));
    REQUIRE(w.offer(w.instance_request(panel_instance_action::stop, "recorder",
                                       "manual")));
    REQUIRE(w.answered_error(api_errc::not_declared));
}

TEST_CASE("panels: a closed panel can still stop what it made")
{
    world w;
    w.ready();
    REQUIRE(w.hub->open(std::string(plugin_id), "recorder"));
    w.pump();
    REQUIRE(w.offer(w.instance_request(panel_instance_action::create,
                                       "recorder", "recorder")));
    REQUIRE(w.answered_ok());
    REQUIRE(w.hub->close(std::string(plugin_id), "recorder"));
    w.pump();
    // Instances that a panel made keep running when it is closed.
    REQUIRE_EQ(w.transient.size(), std::size_t{1});
    REQUIRE(w.offer(w.instance_request(panel_instance_action::create,
                                       "recorder", "recorder", "{}", {}, 6)));
    REQUIRE(w.answered_error(api_errc::refused));
    REQUIRE(w.offer(w.instance_request(panel_instance_action::stop, "recorder",
                                       "recorder", "{}", {}, 7)));
    REQUIRE(w.answered_ok());
    REQUIRE(w.transient.empty());
}

TEST_CASE("panels: what a plugin that went made is forgotten")
{
    world w;
    w.ready();
    REQUIRE(w.hub->open(std::string(plugin_id), "recorder"));
    w.pump();
    REQUIRE(w.offer(w.instance_request(panel_instance_action::create,
                                       "recorder", "recorder")));
    REQUIRE(w.answered_ok());
    // The service drops what panels made when the plugin ends.
    w.handler->plugin_gone();
    w.transient.clear();
    w.handler->plugin_ready();
    // The tab opens again by itself, and the plugin has no instance to stop.
    REQUIRE(w.offer(w.instance_request(panel_instance_action::stop, "recorder",
                                       "recorder", "{}", first_transient)));
    REQUIRE(w.answered_error(api_errc::refused));
}

TEST_CASE("panels: the counts are readable from another thread by the hub")
{
    world w;
    w.ready();
    REQUIRE(w.offer(w.state_of("recorder", valid_view())));
    const auto counts = w.hub->counts(std::string(plugin_id));
    REQUIRE(counts.has_value());
    REQUIRE_EQ(counts->views_accepted, std::uint64_t{1});
    REQUIRE(!w.hub->counts("com.example.nobody").has_value());
    // When the handler is gone the hub knows nothing of the plugin.
    w.handler.reset();
    REQUIRE(!w.hub->counts(std::string(plugin_id)).has_value());
    REQUIRE(!w.hub->open(std::string(plugin_id), "recorder"));
    REQUIRE(!w.hub->is_open(std::string(plugin_id), "recorder"));
}

TEST_CASE("panels: a call that is queued when the handler goes does nothing")
{
    world w;
    w.ready();
    REQUIRE(w.hub->open(std::string(plugin_id), "recorder"));
    w.handler.reset();
    w.pump();
    REQUIRE(w.notices.empty());
}
