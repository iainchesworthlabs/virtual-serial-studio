//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The extension point of a fixture (`make_fixture_point`) on its own.  A test
// makes the handler with a hand-made `extension_context` and a `fixture_owner`
// of fakes that record what they are asked, so nothing starts a process or a
// hub: the point is checked as an object of the host library, which is what
// the plugin service hands a plugin.  Studio puts such a fixture on the canvas
// as a mock port and joins the two halves in
// `apps/vss_gui/src/backend/service_plugin_backend.cpp`, which makes the owner
// of the fixture from `vss::studio` (`inject_data`, `send_break`, `inject_fault`
// and the rule sets).  A replay of a recording for a fixture plays through the
// same owner: see test_system_plugin_timeline.cpp.
//

#include <vss/core/bytes.hpp>
#include <vss/core/error.hpp>
#include <vss/plugin/api_fixture.hpp>
#include <vss/plugin/api_message.hpp>
#include <vss/plugin/host/extension.hpp>
#include <vss/plugin/host/fixture_point.hpp>
#include <vss/plugin/host/instances.hpp>
#include <vss/plugin/manifest.hpp>
#include <vss/plugin/protocol.hpp>

#include "test_framework.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using namespace std::chrono_literals;
using vss::byte_buffer;
using vss::plugin::api_errc;
using vss::plugin::api_message;
using vss::plugin::decode_as;
using vss::plugin::encode_as;
using vss::plugin::error_message;
using vss::plugin::extension_kind;
using vss::plugin::extension_point;
using vss::plugin::fixture_break_message;
using vss::plugin::fixture_create_message;
using vss::plugin::fixture_data_message;
using vss::plugin::fixture_fault_message;
using vss::plugin::fixture_line_message;
using vss::plugin::fixture_line_set_message;
using vss::plugin::fixture_reply_message;
using vss::plugin::line_fault;
using vss::plugin::ok_message;
using vss::plugin::permission;
using vss::plugin::rules_set_message;
using vss::plugin::host::extension_context;
using vss::plugin::host::fixture_owner;
using vss::plugin::host::instance_spec;
using vss::plugin::host::make_fixture_point;
using vss::plugin::host::plugin_instances;
using vss::plugin::host::plugin_link;

namespace
{

constexpr std::uint64_t instance_number = 3;
constexpr std::string_view port = "meter-17";

/// A set that stands as the fixture on its own port, as the rule language
/// says a fixture's set does.
constexpr std::string_view station_set =
    R"({"attach":{"port":"meter-17","role":"station"},"rules":[{"name":"a",)"
    R"("when":{"bytes":"01 02"},"do":[{"reply":["11"]}]}]})";
/// The same, but one rule raises a line error, so it needs `faults`.
constexpr std::string_view fault_set =
    R"({"attach":{"port":"meter-17","role":"station"},"rules":[{"name":"a",)"
    R"("when":{"bytes":"01 02"},"do":[{"line_error":"break"}]}]})";
/// A set for a port, which is the engine handler's message, not this one's.
constexpr std::string_view peer_set =
    R"({"attach":{"port":"meter-17","role":"peer"},"rules":[{"name":"a",)"
    R"("when":{"bytes":"01 02"},"do":[{"mark":"A"}]}]})";

api_message ok_reply()
{
    api_message reply;
    reply.body = ok_message{};
    reply.op = std::string(vss::plugin::op_of(reply.body));
    return reply;
}

template <class Message>
api_message message_of(const Message& body, std::uint64_t id = 0)
{
    auto encoded = encode_as(body, id);
    REQUIRE(encoded.has_value());
    return std::move(encoded).value();
}

api_message rules_request(std::uint64_t id, std::string_view text,
                          std::uint64_t instance = instance_number)
{
    rules_set_message body;
    body.instance = instance;
    body.data = byte_buffer(text.begin(), text.end());
    return message_of(body, id);
}

api_message reply_request(std::string_view bytes,
                          std::optional<std::uint64_t> after_us = {},
                          std::uint64_t instance = instance_number)
{
    fixture_reply_message body;
    body.instance = instance;
    body.data = byte_buffer(bytes.begin(), bytes.end());
    body.after_us = after_us;
    return message_of(body);
}

struct answered
{
    std::uint64_t re = 0;
    api_message message{};
};

/// What the fake program records, and what it answers.
struct program
{
    std::vector<std::string> calls{};
    /// The generation of the set on the port: the user's, or one that was
    /// installed through `install_rules`.
    std::optional<std::uint64_t> generation{};
    std::uint64_t next_generation = 40;
    bool allow = true;
    vss::error_code write_result{};
    std::vector<vss::rules::problem> problem{};
};

struct rig
{
    explicit rig(std::vector<permission> granted, bool all_operations = true)
        : instances(std::make_shared<plugin_instances>(
              std::vector<extension_point>{
                  point_for(extension_kind::fixture, "fx")},
              [this](api_message message,
                     plugin_instances::answer_handler on_answer)
              {
                  creates.push_back({std::move(message), std::move(on_answer)});
              }))
    {
        extension_context context;
        context.plugin_id = "com.example.meter";
        context.plugin_name = "Meter";
        context.plugin_version = "1.0.0";
        context.granted = std::move(granted);
        context.instances = instances;
        context.link.answer = [this](std::uint64_t re, api_message message)
        { answers.push_back(answered{re, std::move(message)}); };
        context.link.notify = [this](api_message message)
        { seen.push_back(std::move(message)); };
        context.link.request = [this](api_message message,
                                      plugin_link::answer_handler on_answer,
                                      std::chrono::milliseconds)
        { sent.push_back({std::move(message), std::move(on_answer)}); };
        fixture_owner owner;
        owner.place_of = [this](std::uint64_t instance)
        {
            return instance == instance_number && port_exists
                       ? std::optional<std::string>(std::string(port))
                       : std::nullopt;
        };
        owner.may_act = [this](std::uint64_t instance, std::string_view place)
        { return world.allow && instance == instance_number && place == port; };
        if (all_operations)
        {
            owner.write =
                [this](std::string_view place, const byte_buffer& data)
            {
                world.calls.push_back("write " + std::string(place) + " " +
                                      std::to_string(data.size()));
                return world.write_result;
            };
            owner.lines =
                [this](std::string_view place,
                       const vss::plugin::fixture_line_set_message& lines)
            {
                world.calls.push_back(
                    "lines " + std::string(place) + " " +
                    std::to_string(lines.dtr.value_or(false)) +
                    std::to_string(lines.rts.value_or(false)));
                return vss::error_code{};
            };
            owner.fault = [this](std::string_view place, line_fault fault)
            {
                world.calls.push_back("fault " + std::string(place) + " " +
                                      std::string(to_string(fault)));
                return vss::error_code{};
            };
            owner.serial_break =
                [this](std::string_view place, std::uint64_t duration_us)
            {
                world.calls.push_back("break " + std::string(place) + " " +
                                      std::to_string(duration_us));
                return vss::error_code{};
            };
            owner.rules_generation = [this](std::string_view)
            { return world.generation; };
            owner.install_rules =
                [this](
                    const std::shared_ptr<const vss::rules::compiled_rule_set>&
                        set,
                    bool replace, std::vector<vss::rules::problem>& found)
                -> vss::result<std::uint64_t>
            {
                world.calls.push_back((replace ? "replace " : "install ") +
                                      std::to_string(set->timeline.size()));
                if (!world.problem.empty())
                {
                    found = world.problem;
                    return vss::make_error_code(vss::errc::unsupported);
                }
                world.generation = ++world.next_generation;
                return *world.generation;
            };
            owner.remove_rules =
                [this](std::string_view, std::uint64_t generation)
            {
                world.calls.push_back("remove " + std::to_string(generation));
                if (world.generation == generation)
                    world.generation.reset();
            };
        }
        handler = make_fixture_point(context, std::move(owner),
                                     [this] { return now; });
    }

    rig(const rig&) = delete;
    rig& operator=(const rig&) = delete;

    static extension_point point_for(extension_kind kind, std::string_view id)
    {
        extension_point point;
        point.kind = kind;
        point.id = std::string(id);
        point.max_instances = 4;
        return point;
    }

    /// The user puts the fixture on a port, and the plugin takes the
    /// instance and the fixture it is asked for.
    void run_instance()
    {
        instance_spec spec;
        spec.instance = instance_number;
        spec.kind = extension_kind::fixture;
        spec.type = "fx";
        spec.params = R"({"gain":2})";
        instances->want({std::move(spec)});
        instances->plugin_ready();
        answer(creates);
        handler->instances_changed();
        answer(sent);
    }

    void stop_instance()
    {
        instances->want({});
        answer(creates);
        handler->instances_changed();
    }

    template <class List> void answer(List& requests)
    {
        for (auto& item : requests)
        {
            if (item.handler)
            {
                auto copy = std::move(item.handler);
                item.handler = nullptr;
                copy(vss::error_code{}, ok_reply());
            }
        }
    }

    /// A message of the plugin that wants no answer.
    void take(const api_message& message)
    {
        const std::size_t before = answers.size();
        REQUIRE(handler->take(message));
        REQUIRE_EQ(answers.size(), before);
    }

    /// A message of the plugin that is answered.
    const answered& ask(const api_message& message)
    {
        const std::size_t before = answers.size();
        REQUIRE(handler->take(message));
        REQUIRE_EQ(answers.size(), before + 1);
        return answers.back();
    }

    static bool is_error(const answered& reply, api_errc code)
    {
        const auto* body = std::get_if<error_message>(&reply.message.body);
        return body != nullptr && body->value == to_string(code);
    }

    /// The answer to a rule set. The test fails when it is another message.
    static std::shared_ptr<const vss::plugin::rules_result_message>
    rules_result(const answered& reply)
    {
        const auto read =
            decode_as<vss::plugin::rules_result_message>(reply.message);
        REQUIRE(read.has_value());
        return std::make_shared<const vss::plugin::rules_result_message>(
            read.value());
    }

    void advance(std::chrono::milliseconds how_long) { now += how_long; }

    struct requested
    {
        api_message message{};
        plugin_link::answer_handler handler;
    };
    /// What the host asked the plugin for: `instance.create` and
    /// `fixture.create`.
    std::vector<requested> creates{};
    std::vector<requested> sent{};
    /// What the host told the plugin without asking for an answer.
    std::vector<api_message> seen{};
    std::shared_ptr<plugin_instances> instances;
    std::vector<answered> answers{};
    program world{};
    /// False while the port of the fixture is not made yet.
    bool port_exists = true;
    std::chrono::steady_clock::time_point now{std::chrono::steady_clock::now()};
    std::unique_ptr<vss::plugin::host::fixture_point> handler{};
};

} // namespace

TEST_CASE(
    "fixture point: a fixture is asked for and its set is put on the port")
{
    rig rig({permission::ports_write, permission::ports_read});
    rig.run_instance();
    REQUIRE_EQ(rig.handler->counts().created, std::uint64_t{1});
    REQUIRE_EQ(rig.sent.size(), std::size_t{1});
    const auto asked =
        decode_as<fixture_create_message>(rig.sent.front().message);
    REQUIRE(asked.has_value());
    REQUIRE_EQ(asked->instance, instance_number);
    REQUIRE_EQ(asked->place, std::string(port));
    REQUIRE_EQ(asked->params, std::string(R"({"gain":2})"));

    const auto answer = rig.ask(rules_request(1, station_set));
    REQUIRE(rig::rules_result(answer)->accepted);
    const std::vector<std::string> expected{"install 0"};
    REQUIRE_EQ(rig.world.calls, expected);
    REQUIRE_EQ(rig.handler->installed_sets(), std::size_t{1});
    REQUIRE_EQ(rig.handler->counts().rule_sets, std::uint64_t{1});
}

TEST_CASE("fixture point: an instance whose port is not made yet is asked "
          "about again, and counted once")
{
    rig rig({permission::ports_write, permission::ports_read});
    // The plugin is ready before the setup has made the port.
    rig.port_exists = false;
    rig.run_instance();
    REQUIRE_EQ(rig.sent.size(), std::size_t{0});
    REQUIRE_EQ(rig.handler->counts().created, std::uint64_t{0});
    REQUIRE_EQ(rig.handler->counts().create_failed, std::uint64_t{1});

    // Another change with the port still missing asks again and counts
    // nothing more.
    rig.handler->instances_changed();
    REQUIRE_EQ(rig.sent.size(), std::size_t{0});
    REQUIRE_EQ(rig.handler->counts().create_failed, std::uint64_t{1});

    // The port is made, and the next change makes the fixture.
    rig.port_exists = true;
    rig.handler->instances_changed();
    rig.answer(rig.sent);
    REQUIRE_EQ(rig.sent.size(), std::size_t{1});
    REQUIRE_EQ(rig.handler->counts().created, std::uint64_t{1});
    const auto asked =
        decode_as<fixture_create_message>(rig.sent.front().message);
    REQUIRE(asked.has_value());
    REQUIRE_EQ(asked->place, std::string(port));
    REQUIRE_EQ(rig.handler->counts().create_failed, std::uint64_t{1});
}

TEST_CASE("fixture point: a reply is written at once, and what arrives is told")
{
    rig rig({permission::ports_write, permission::ports_read,
             permission::faults});
    rig.run_instance();
    REQUIRE(
        rig::rules_result(rig.ask(rules_request(1, station_set)))->accepted);

    rig.take(reply_request("abc"));
    REQUIRE_EQ(rig.world.calls.back(), std::string("write meter-17 3"));
    REQUIRE_EQ(rig.handler->counts().written, std::uint64_t{1});

    rig.take(
        [=]
        {
            fixture_line_set_message body;
            body.instance = instance_number;
            body.dtr = true;
            body.rts = false;
            return message_of(body);
        }());
    REQUIRE_EQ(rig.world.calls.back(), std::string("lines meter-17 10"));
    REQUIRE_EQ(rig.handler->counts().lines_set, std::uint64_t{1});

    rig.take(
        [=]
        {
            fixture_fault_message body;
            body.instance = instance_number;
            body.fault = line_fault::framing;
            return message_of(body);
        }());
    REQUIRE_EQ(rig.world.calls.back(), std::string("fault meter-17 framing"));
    REQUIRE_EQ(rig.handler->counts().faults, std::uint64_t{1});

    rig.take(
        [=]
        {
            fixture_break_message body;
            body.instance = instance_number;
            body.duration_us = 4000;
            return message_of(body);
        }());
    REQUIRE_EQ(rig.world.calls.back(), std::string("break meter-17 4000"));

    // What the port shows goes to the plugin, as the two messages say.
    const byte_buffer bytes{'a', 'b'};
    rig.handler->data_arrived(instance_number, 1234, bytes);
    fixture_line_message lines;
    lines.instance = instance_number;
    lines.ts_ns = 2345;
    lines.dtr = true;
    lines.rts = true;
    rig.handler->lines_arrived(instance_number, 2345, true, true);
    REQUIRE_EQ(rig.seen.size(), std::size_t{2});
    const auto told = decode_as<fixture_data_message>(rig.seen.front());
    REQUIRE(told.has_value());
    REQUIRE_EQ(told->ts_ns, std::uint64_t{1234});
    REQUIRE_EQ(told->data.size(), std::size_t{2});
    const auto shown = decode_as<fixture_line_message>(rig.seen.back());
    REQUIRE(shown.has_value());
    REQUIRE_EQ(shown->ts_ns, std::uint64_t{2345});
    REQUIRE_EQ(rig.handler->counts().forwarded, std::uint64_t{2});
}

TEST_CASE("fixture point: a delayed reply is carried by the set")
{
    rig rig({permission::ports_write});
    rig.run_instance();
    REQUIRE(
        rig::rules_result(rig.ask(rules_request(1, station_set)))->accepted);
    // The bytes are not written here: they go onto the set, whose scheduler
    // writes them at their time, so the delay is the engine's.
    rig.take(reply_request("1122", 2500));
    const std::vector<std::string> expected{"install 0", "replace 1"};
    REQUIRE_EQ(rig.world.calls, expected);
    REQUIRE_EQ(rig.handler->counts().held, std::uint64_t{1});
    REQUIRE_EQ(rig.handler->counts().written, std::uint64_t{0});

    // A second one asks for the set again, and holds two entries.
    rig.take(reply_request("3344", 5000));
    REQUIRE_EQ(rig.world.calls.back(), std::string("replace 2"));
    REQUIRE_EQ(rig.handler->counts().held, std::uint64_t{2});

    // An entry whose time has come was the engine's to do: it is not put on
    // the set a second time.
    rig.advance(3000ms);
    rig.take(reply_request("5566", 1000));
    REQUIRE_EQ(rig.world.calls.back(), std::string("replace 1"));
    REQUIRE_EQ(rig.handler->counts().held, std::uint64_t{3});
}

TEST_CASE("fixture point: the permission is checked")
{
    {
        // A fixture answers on its port, so it needs `ports.write`.
        rig rig({permission::ports_read});
        rig.run_instance();
        REQUIRE_EQ(rig.sent.size(), std::size_t{0});
        REQUIRE_EQ(rig.handler->counts().not_granted, std::uint64_t{1});
        REQUIRE_EQ(rig.handler->counts().create_failed, std::uint64_t{0});
    }
    {
        // A fault needs `faults`, and a message that wants no answer is only
        // counted.
        rig rig({permission::ports_write});
        rig.run_instance();
        rig.take(
            [=]
            {
                fixture_fault_message body;
                body.instance = instance_number;
                body.fault = line_fault::overrun;
                return message_of(body);
            }());
        REQUIRE(rig.world.calls.empty());
        REQUIRE_EQ(rig.handler->counts().not_granted, std::uint64_t{1});
        // A rule set that raises a line error needs it too, and the answer
        // says so.
        REQUIRE(rig::is_error(rig.ask(rules_request(2, fault_set)),
                              api_errc::not_granted));
        REQUIRE_EQ(rig.handler->counts().not_granted, std::uint64_t{2});
        REQUIRE(rig.world.calls.empty());
    }
}

TEST_CASE("fixture point: the instance, the port and the budget are checked")
{
    rig rig({permission::ports_write, permission::faults});
    rig.run_instance();
    // An instance the plugin does not hold is not this handler's message.
    REQUIRE(!rig.handler->take(rules_request(1, station_set, 9)));
    REQUIRE(rig.answers.empty());
    // A set for a port is this handler's message too: the instance is of kind
    // fixture, so it answers, and says what role a fixture's set stands as.
    // Nothing is put on the port.
    const auto wrong_role =
        rig.rules_result(rig.ask(rules_request(2, peer_set)));
    REQUIRE(!wrong_role->accepted);
    REQUIRE_EQ(wrong_role->path, std::string("attach.role"));
    REQUIRE(wrong_role->reason.find("station") != std::string::npos);
    REQUIRE(rig.world.calls.empty());

    REQUIRE(
        rig::rules_result(rig.ask(rules_request(3, station_set)))->accepted);

    // The owner says who may act: a fixture it does not allow is refused.
    rig.world.allow = false;
    REQUIRE(rig::is_error(rig.ask(rules_request(4, station_set)),
                          api_errc::refused));
    rig.world.allow = true;

    // Over the budget of a second the rest are refused.
    rig.advance(1000ms);
    for (std::size_t i = 0;
         i < vss::plugin::host::max_fixture_actions_per_second; ++i)
    {
        rig.take(reply_request("11"));
    }
    REQUIRE_EQ(rig.handler->counts().written,
               static_cast<std::uint64_t>(
                   vss::plugin::host::max_fixture_actions_per_second));
    rig.take(reply_request("11"));
    REQUIRE_EQ(rig.handler->counts().busy, std::uint64_t{1});

    // When the instance stops, the set this handler put on the port goes with
    // it.
    rig.stop_instance();
    REQUIRE_EQ(rig.world.calls.back(), std::string("remove 41"));
    REQUIRE_EQ(rig.handler->installed_sets(), std::size_t{0});
    // And the fixture of an instance that is gone is refused.  Two refusals
    // were counted before: the set of a port, whose role is not the fixture's,
    // and the port the owner would not let the fixture act on.
    rig.take(reply_request("11"));
    REQUIRE_EQ(rig.handler->counts().refused, std::uint64_t{3});
}

TEST_CASE("fixture point: the set goes when the plugin goes")
{
    rig rig({permission::ports_write});
    rig.run_instance();
    REQUIRE(
        rig::rules_result(rig.ask(rules_request(1, station_set)))->accepted);
    REQUIRE_EQ(rig.handler->installed_sets(), std::size_t{1});

    // The plugin stopped, or failed.  Everything done for it is undone: the
    // set this handler put on the fixture's port comes off.  There is no
    // message to tell the plugin so, because it has gone.
    rig.handler->plugin_gone();
    REQUIRE_EQ(rig.world.calls.back(), std::string("remove 41"));
    REQUIRE_EQ(rig.handler->installed_sets(), std::size_t{0});
    REQUIRE(!rig.world.generation.has_value());

    // A plugin that starts again starts from nothing, so it is asked for the
    // fixture of the instance that still runs.
    rig.handler->plugin_ready();
    REQUIRE_EQ(rig.sent.size(), std::size_t{2});
    const auto again =
        decode_as<fixture_create_message>(rig.sent.back().message);
    REQUIRE(again.has_value());
    REQUIRE_EQ(again->place, std::string(port));
}

TEST_CASE("fixture point: the set must stand as the fixture on its own port")
{
    rig rig({permission::ports_write});
    rig.run_instance();
    constexpr std::string_view other =
        R"({"attach":{"port":"another-port","role":"station"},)"
        R"("rules":[{"name":"a","when":{"bytes":"01"},"do":[{"mark":"A"}]}]})";
    auto answer = rig.rules_result(rig.ask(rules_request(1, other)));
    REQUIRE(!answer->accepted);
    REQUIRE_EQ(answer->path, std::string("attach.port"));
    REQUIRE(rig.world.calls.empty());

    // A set that is on the port and is not this instance's is not replaced:
    // it is the user's, or another plugin's.
    rig.world.generation = 7;
    answer = rig.rules_result(rig.ask(rules_request(2, station_set)));
    REQUIRE(!answer->accepted);
    REQUIRE_EQ(answer->path, std::string("attach.port"));
    REQUIRE(rig.world.calls.empty());
    REQUIRE_EQ(rig.handler->installed_sets(), std::size_t{0});

    // The program says it cannot take the set: the reason comes back.
    rig.world.generation.reset();
    rig.world.problem = {
        {"rules[0].do[0].ask",
         "the \"ask\" action is not built in this engine"}};
    answer = rig.rules_result(rig.ask(rules_request(3, station_set)));
    REQUIRE(!answer->accepted);
    REQUIRE_EQ(answer->reason,
               std::string("the \"ask\" action is not built in this engine"));
}

TEST_CASE("fixture point: the host's messages are the host's to send")
{
    rig rig({permission::ports_write, permission::faults});
    rig.run_instance();
    // `fixture.data` and `fixture.line` are the host's to tell, and they carry
    // no number to answer: the handler counts them and sends nothing back.
    fixture_data_message data;
    data.instance = instance_number;
    data.data = byte_buffer{'a'};
    rig.take(message_of(data));
    fixture_line_message lines;
    lines.instance = instance_number;
    rig.take(message_of(lines));
    REQUIRE_EQ(rig.handler->counts().wrong_side, std::uint64_t{2});
    REQUIRE(rig.answers.empty());

    // `fixture.create` is a request, so a plugin that sends one is answered
    // even though only the host sends it.
    fixture_create_message create;
    create.instance = instance_number;
    create.place = std::string(port);
    REQUIRE(
        rig::is_error(rig.ask(message_of(create, 1)), api_errc::bad_request));
    REQUIRE_EQ(rig.handler->counts().wrong_side, std::uint64_t{3});
    // A break of a chosen length has no rule, so its delay cannot be the
    // engine's, and it is not done at the wrong length either.
    rig.take(
        [=]
        {
            fixture_break_message body;
            body.instance = instance_number;
            body.duration_us = 100;
            body.after_us = 5000;
            return message_of(body);
        }());
    REQUIRE(rig.world.calls.empty());
    REQUIRE_EQ(rig.handler->counts().dropped, std::uint64_t{1});
}

TEST_CASE("fixture point: the capability of a host that runs fixtures")
{
    REQUIRE(fixture_owner{}.place_of == nullptr);
    REQUIRE(vss::plugin::host::fixture_capabilities({}).empty());

    fixture_owner owner;
    owner.place_of = [](std::uint64_t) { return std::optional<std::string>{}; };
    owner.may_act = [](std::uint64_t, std::string_view) { return true; };
    owner.write = [](std::string_view, const byte_buffer&)
    { return vss::error_code{}; };
    owner.lines =
        [](std::string_view, const vss::plugin::fixture_line_set_message&)
    { return vss::error_code{}; };
    owner.fault = [](std::string_view, line_fault)
    { return vss::error_code{}; };
    owner.serial_break = [](std::string_view, std::uint64_t)
    { return vss::error_code{}; };
    owner.rules_generation = [](std::string_view)
    { return std::optional<std::uint64_t>{}; };
    owner.install_rules =
        [](const std::shared_ptr<const vss::rules::compiled_rule_set>&, bool,
           std::vector<vss::rules::problem>&) -> vss::result<std::uint64_t>
    { return std::uint64_t{1}; };
    owner.remove_rules = [](std::string_view, std::uint64_t) {};
    const std::vector<std::string> expected{"fixture"};
    REQUIRE_EQ(vss::plugin::host::fixture_capabilities(owner), expected);

    // A host that cannot time a reply does not offer the name at all.
    owner.install_rules = nullptr;
    REQUIRE(vss::plugin::host::fixture_capabilities(owner).empty());
}
