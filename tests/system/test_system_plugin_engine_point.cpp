//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The extension point of the engine operations (`make_engine_point`) on its
// own.  A test makes the handler with a hand-made `extension_context` and an
// `engine_owner` of fakes that record what they are asked.  Nothing here
// starts a process or a hub.  The same operations on a real port are in
// test_system_studio_rules.cpp (the slot) and the plugin tests of the GUI
// backend.
//

#include <vss/core/bytes.hpp>
#include <vss/core/error.hpp>
#include <vss/plugin/api_engine.hpp>
#include <vss/plugin/api_fixture.hpp>
#include <vss/plugin/api_licence.hpp>
#include <vss/plugin/api_message.hpp>
#include <vss/plugin/host/engine_point.hpp>
#include <vss/plugin/host/extension.hpp>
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
using vss::plugin::ok_message;
using vss::plugin::permission;
using vss::plugin::host::engine_owner;
using vss::plugin::host::extension_context;
using vss::plugin::host::instance_spec;
using vss::plugin::host::plugin_instances;

namespace
{

constexpr std::uint64_t instance_number = 3;
constexpr std::string_view port = "bus-1";

constexpr std::string_view mark_set =
    R"({"attach":{"port":"bus-1","role":"peer"},"rules":[{"name":"a",)"
    R"("when":{"bytes":"01 02"},"do":[{"mark":"A"}]}]})";
constexpr std::string_view reply_set =
    R"({"attach":{"port":"bus-1","role":"peer"},"slots":{"reading":"00"},)"
    R"("rules":[{"name":"a","when":{"bytes":"01 02"},)"
    R"("do":[{"reply":["11",{"slot":"reading"}]}]}]})";
constexpr std::string_view fault_set =
    R"({"attach":{"port":"bus-1","role":"peer"},"rules":[{"name":"a",)"
    R"("when":{"bytes":"01 02"},"do":[{"line_error":"break"}]}]})";

api_message ok_reply()
{
    api_message reply;
    reply.body = ok_message{};
    reply.op = std::string(vss::plugin::op_of(reply.body));
    return reply;
}

template <class Message>
api_message message_of(const Message& body, std::uint64_t id)
{
    auto encoded = encode_as(body, id);
    REQUIRE(encoded.has_value());
    return std::move(encoded).value();
}

api_message fault_request(std::uint64_t id,
                          std::string place = std::string(port),
                          std::uint64_t instance = instance_number)
{
    vss::plugin::engine_fault_message body;
    body.instance = instance;
    body.place = std::move(place);
    body.fault = vss::plugin::line_fault::break_signal;
    return message_of(body, id);
}

api_message rules_request(std::uint64_t id, std::string_view text,
                          std::uint64_t instance = instance_number)
{
    vss::plugin::rules_set_message body;
    body.instance = instance;
    body.data = byte_buffer(text.begin(), text.end());
    return message_of(body, id);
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
    vss::error_code fault_result{};
    std::vector<vss::rules::problem> problem{};
};

struct rig
{
    explicit rig(std::vector<permission> granted, bool all_operations = true,
                 bool with_update = false)
        : instances(std::make_shared<plugin_instances>(
              std::vector<extension_point>{
                  point_for(extension_kind::decoder, "dec")},
              [this](api_message message,
                     plugin_instances::answer_handler on_answer)
              {
                  creates.push_back({std::move(message), std::move(on_answer)});
              }))
    {
        extension_context context;
        context.plugin_id = "com.example.decoding";
        context.plugin_name = "Decoding";
        context.plugin_version = "1.0.0";
        context.granted = std::move(granted);
        context.instances = instances;
        context.link.answer = [this](std::uint64_t re, api_message message)
        { answers.push_back(answered{re, std::move(message)}); };
        context.link.notify = [](const api_message&) {};
        context.link.request =
            [](const api_message&,
               const vss::plugin::host::plugin_link::answer_handler&,
               std::chrono::milliseconds) {};
        engine_owner owner;
        owner.may_act = [this](std::uint64_t instance, std::string_view place)
        { return world.allow && instance == instance_number && place == port; };
        if (all_operations)
        {
            owner.fault =
                [this](std::string_view place, vss::plugin::line_fault fault)
            {
                world.calls.push_back("fault " + std::string(place) + " " +
                                      std::string(to_string(fault)));
                return world.fault_result;
            };
            owner.lines = [this](std::string_view place,
                                 const vss::plugin::engine_lines_message&)
            {
                world.calls.push_back("lines " + std::string(place));
                return vss::error_code{};
            };
            owner.write = [this](std::string_view place, const byte_buffer& data)
            {
                world.calls.push_back("write " + std::string(place) + " " +
                                      std::to_string(data.size()));
                return vss::error_code{};
            };
            owner.slot = [this](std::string_view place, std::string_view slot,
                                vss::bytes_view value)
            {
                world.calls.push_back("slot " + std::string(place) + " " +
                                      std::string(slot) + " " +
                                      std::to_string(value.size()));
                return vss::error_code{};
            };
            owner.rules_generation = [this](std::string_view)
            { return world.generation; };
            owner.install_rules =
                [this](const std::shared_ptr<const vss::rules::compiled_rule_set>&,
                       bool replace, std::vector<vss::rules::problem>& found)
                -> vss::result<std::uint64_t>
            {
                world.calls.push_back(replace ? "replace" : "install");
                if (!world.problem.empty())
                {
                    found = world.problem;
                    return vss::make_error_code(vss::errc::unsupported);
                }
                world.generation = ++world.next_generation;
                return *world.generation;
            };
            if (with_update)
            {
                owner.update_rules =
                    [this](std::string_view place,
                           const std::vector<vss::plugin::rule_switch>& rules)
                {
                    world.calls.push_back("update " + std::string(place) + " " +
                                          std::to_string(rules.size()));
                    return vss::error_code{};
                };
            }
            owner.remove_rules =
                [this](std::string_view, std::uint64_t generation)
            {
                world.calls.push_back("remove " + std::to_string(generation));
                if (world.generation == generation)
                    world.generation.reset();
            };
        }
        handler = vss::plugin::host::make_engine_point(
            context, std::move(owner), [this] { return now; });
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

    void run_instance()
    {
        instance_spec spec;
        spec.instance = instance_number;
        spec.kind = extension_kind::decoder;
        spec.type = "dec";
        spec.params = "{}";
        instances->want({std::move(spec)});
        instances->plugin_ready();
        for (auto& item : creates)
        {
            if (item.handler)
            {
                auto copy = std::move(item.handler);
                item.handler = nullptr;
                copy(vss::error_code{}, ok_reply());
            }
        }
    }

    void stop_instance()
    {
        instances->want({});
        for (auto& item : creates)
        {
            if (item.handler)
            {
                auto copy = std::move(item.handler);
                item.handler = nullptr;
                copy(vss::error_code{}, ok_reply());
            }
        }
        handler->instances_changed();
    }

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

    static std::optional<std::uint64_t> done_number(const answered& reply)
    {
        const auto read =
            decode_as<vss::plugin::engine_done_message>(reply.message);
        if (!read)
            return std::nullopt;
        return read->action;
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

    struct created
    {
        api_message message{};
        plugin_instances::answer_handler handler;
    };
    std::vector<created> creates{};
    std::shared_ptr<plugin_instances> instances;
    std::vector<answered> answers{};
    program world{};
    std::chrono::steady_clock::time_point now{std::chrono::steady_clock::now()};
    std::unique_ptr<vss::plugin::host::engine_handler> handler{};
};

} // namespace

TEST_CASE("engine point: a fault is done and numbered")
{
    rig rig({permission::faults});
    rig.run_instance();
    const auto first = rig.ask(fault_request(5));
    REQUIRE_EQ(rig.world.calls.size(), std::size_t{1});
    REQUIRE_EQ(rig.world.calls.front(), std::string("fault bus-1 break"));
    REQUIRE_EQ(first.re, std::uint64_t{5});
    REQUIRE(rig::done_number(first) == std::uint64_t{1});
    const auto second = rig.ask(fault_request(6));
    REQUIRE(rig::done_number(second) == std::uint64_t{2});
    REQUIRE_EQ(rig.handler->counts().done, std::uint64_t{2});
}

TEST_CASE(
    "engine point: the permission, the place and the instance are checked")
{
    {
        rig rig({permission::ports_write});
        rig.run_instance();
        REQUIRE(
            rig::is_error(rig.ask(fault_request(1)), api_errc::not_granted));
        REQUIRE(rig.world.calls.empty());
        REQUIRE_EQ(rig.handler->counts().not_granted, std::uint64_t{1});
    }
    {
        rig rig({permission::faults});
        rig.run_instance();
        REQUIRE(rig::is_error(rig.ask(fault_request(1, "other-port")),
                              api_errc::refused));
        REQUIRE(rig.world.calls.empty());
        rig.world.allow = false;
        REQUIRE(rig::is_error(rig.ask(fault_request(2)), api_errc::refused));
        rig.world.allow = true;
        // An instance that does not run is refused as well.
        REQUIRE(rig::is_error(rig.ask(fault_request(3, std::string(port), 9)),
                              api_errc::refused));
        REQUIRE(rig.world.calls.empty());
        rig.stop_instance();
        REQUIRE(rig::is_error(rig.ask(fault_request(4)), api_errc::refused));
    }
}

TEST_CASE("engine point: an engine without the operation says unsupported")
{
    rig rig({permission::faults, permission::ports_write}, false);
    rig.run_instance();
    REQUIRE(rig.handler->take(fault_request(1)));
    REQUIRE(rig::is_error(rig.answers.back(), api_errc::unsupported));
    REQUIRE(rig::is_error(rig.ask(rules_request(2, mark_set)),
                          api_errc::unsupported));
    REQUIRE_EQ(rig.handler->counts().unsupported, std::uint64_t{2});
    REQUIRE(vss::plugin::host::engine_capabilities({}).empty());
}

TEST_CASE("engine point: lines, a write and a slot need a set of the instance")
{
    rig rig({permission::faults, permission::ports_write});
    rig.run_instance();

    vss::plugin::engine_lines_message lines;
    lines.instance = instance_number;
    lines.place = std::string(port);
    lines.cts = true;
    REQUIRE(rig::done_number(rig.ask(message_of(lines, 1))).has_value());

    vss::plugin::engine_write_message write;
    write.instance = instance_number;
    write.place = std::string(port);
    write.data = byte_buffer{1, 2, 3};
    REQUIRE(rig::done_number(rig.ask(message_of(write, 2))).has_value());

    vss::plugin::engine_slot_message slot;
    slot.instance = instance_number;
    slot.place = std::string(port);
    slot.slot = "reading";
    slot.data = byte_buffer{0, 5};
    // No set of this instance is on the port yet.
    REQUIRE(rig::is_error(rig.ask(message_of(slot, 3)), api_errc::refused));
    REQUIRE(rig::rules_result(rig.ask(rules_request(4, reply_set)))->accepted);
    REQUIRE(rig::done_number(rig.ask(message_of(slot, 5))).has_value());

    const std::vector<std::string> expected{"lines bus-1", "write bus-1 3",
                                            "install", "slot bus-1 reading 2"};
    REQUIRE(rig.world.calls == expected);
}

TEST_CASE(
    "engine point: a rule set is checked, installed, replaced and removed")
{
    rig rig({permission::ports_write});
    rig.run_instance();
    const auto first = rig.ask(rules_request(1, reply_set));
    REQUIRE(rig::rules_result(first)->accepted);
    REQUIRE_EQ(rig.handler->installed_sets(), std::size_t{1});
    REQUIRE(rig.world.generation == std::uint64_t{41});

    // The same instance replaces its own set.
    REQUIRE(rig::rules_result(rig.ask(rules_request(2, reply_set)))->accepted);
    REQUIRE(rig.world.generation == std::uint64_t{42});
    // A set that does not compile is told where, and the old one stays.
    const auto bad = rig::rules_result(rig.ask(rules_request(
        3, R"({"attach":{"port":"bus-1","role":"peer"},"bogus":1,)"
           R"("rules":[]})")));
    REQUIRE(!bad->accepted);
    REQUIRE(rig.world.generation == std::uint64_t{42});

    const std::vector<std::string> expected{"install", "replace"};
    REQUIRE(rig.world.calls == expected);

    rig.stop_instance();
    REQUIRE_EQ(rig.handler->installed_sets(), std::size_t{0});
    REQUIRE(!rig.world.generation.has_value());
    REQUIRE_EQ(rig.world.calls.back(), std::string("remove 42"));
}

TEST_CASE("engine point: a set that is not the plugin's is never replaced")
{
    rig rig({permission::ports_write});
    rig.run_instance();
    // The user's set is on the port.
    rig.world.generation = 7;
    const auto result = rig::rules_result(rig.ask(rules_request(1, mark_set)));
    REQUIRE(!result->accepted);
    REQUIRE_EQ(result->path, std::string("attach.port"));
    REQUIRE(rig.world.calls.empty());
    REQUIRE(rig.world.generation == std::uint64_t{7});
    // The plugin ending removes nothing of the user's.
    rig.handler->plugin_gone();
    REQUIRE(rig.world.calls.empty());
}

TEST_CASE("engine point: a rule set needs the permission for what it does")
{
    {
        rig rig({permission::faults});
        rig.run_instance();
        REQUIRE(rig::is_error(rig.ask(rules_request(1, reply_set)),
                              api_errc::not_granted));
        REQUIRE(
            rig::rules_result(rig.ask(rules_request(2, fault_set)))->accepted);
        REQUIRE(
            rig::rules_result(rig.ask(rules_request(3, mark_set)))->accepted);
    }
    {
        rig rig({permission::ports_write});
        rig.run_instance();
        REQUIRE(rig::is_error(rig.ask(rules_request(1, fault_set)),
                              api_errc::not_granted));
        REQUIRE(
            rig::rules_result(rig.ask(rules_request(2, reply_set)))->accepted);
    }
    {
        rig rig({});
        rig.run_instance();
        // A set that only marks needs nothing.
        REQUIRE(
            rig::rules_result(rig.ask(rules_request(1, mark_set)))->accepted);
    }
}

TEST_CASE("engine point: what the engine refuses is told with its reason")
{
    rig rig({permission::ports_write});
    rig.run_instance();
    rig.world.problem = {
        vss::rules::problem{"rules[0]", "a line it cannot do"}};
    const auto result = rig::rules_result(rig.ask(rules_request(1, reply_set)));
    REQUIRE(!result->accepted);
    REQUIRE_EQ(result->reason, std::string("a line it cannot do"));
    REQUIRE_EQ(result->path, std::string("rules[0]"));
    REQUIRE_EQ(rig.handler->installed_sets(), std::size_t{0});
}

TEST_CASE("engine point: a plugin has a budget of actions in a second")
{
    rig rig({permission::faults});
    rig.run_instance();
    for (std::uint64_t i = 1;
         i <= vss::plugin::host::max_engine_actions_per_second; ++i)
        REQUIRE(rig::done_number(rig.ask(fault_request(i))).has_value());
    REQUIRE(rig::is_error(rig.ask(fault_request(500)), api_errc::busy));
    REQUIRE_EQ(rig.handler->counts().busy, std::uint64_t{1});
    rig.now += 1100ms;
    REQUIRE(rig::done_number(rig.ask(fault_request(501))).has_value());
}

TEST_CASE(
    "engine point: a message that is not written as it must be is refused")
{
    rig rig({permission::faults});
    rig.run_instance();
    // A header that decodes as a message but not as an engine.fault.
    api_message odd = fault_request(1);
    std::get<vss::plugin::other_message>(odd.body).header =
        R"({"op":"engine.fault","id":1,"instance":3,"place":"bus-1"})";
    REQUIRE(rig::is_error(rig.ask(odd), api_errc::bad_request));
    // A message of another handler is not taken.
    vss::plugin::licence_get_message not_ours;
    REQUIRE(!rig.handler->take(message_of(not_ours, 2)));
}

TEST_CASE("engine point: the capabilities are the operations the owner has")
{
    engine_owner owner;
    REQUIRE(vss::plugin::host::engine_capabilities(owner).empty());
    owner.may_act = [](std::uint64_t, std::string_view) { return true; };
    owner.fault = [](std::string_view, vss::plugin::line_fault)
    { return vss::error_code{}; };
    owner.write = [](std::string_view, const byte_buffer&)
    { return vss::error_code{}; };
    const std::vector<std::string> expected{"engine_fault", "engine_write"};
    REQUIRE(vss::plugin::host::engine_capabilities(owner) == expected);
}

TEST_CASE(
    "engine point: update_rules switches the rules of the plugin's own set")
{
    vss::plugin::update_rules_message update;
    update.instance = instance_number;
    update.place = std::string(port);
    update.rules = {{"a", false}};

    rig rig({permission::ports_write}, true, true);
    rig.run_instance();
    // No set of this instance is on the port yet.
    REQUIRE(rig::is_error(rig.ask(message_of(update, 1)), api_errc::refused));
    REQUIRE(rig::rules_result(rig.ask(rules_request(2, reply_set)))->accepted);
    REQUIRE(rig::done_number(rig.ask(message_of(update, 3))).has_value());
    const std::vector<std::string> expected{"install", "update bus-1 1"};
    REQUIRE(rig.world.calls == expected);

    // Without the function the engine cannot, and says so.
    struct rig plain({permission::ports_write});
    plain.run_instance();
    REQUIRE(plain.world.calls.empty());
    REQUIRE(rig::is_error(plain.ask(message_of(update, 4)),
                          api_errc::unsupported));
}
