//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The extension point `triggers.query` and `trigger_stats`
// (`make_trigger_point`) on its own, with a hand-made `extension_context` and
// a `trigger_log` that the test fills.
//

#include <vss/plugin/api_decoder.hpp>
#include <vss/plugin/api_message.hpp>
#include <vss/plugin/host/decode_store.hpp>
#include <vss/plugin/host/extension.hpp>
#include <vss/plugin/host/trigger_log.hpp>
#include <vss/plugin/host/trigger_point.hpp>
#include <vss/plugin/manifest.hpp>
#include <vss/plugin/protocol.hpp>

#include "test_framework.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace std::chrono_literals;
using namespace vss::plugin;
using namespace vss::plugin::host;

namespace
{

struct answered
{
    std::uint64_t re = 0;
    api_message message{};
};

template <class Message>
api_message message_of(const Message& body, std::uint64_t id)
{
    auto encoded = encode_as(body, id);
    REQUIRE(encoded.has_value());
    return std::move(encoded).value();
}

decoded_trigger trigger_at(decode_trigger_kind kind, std::string place)
{
    decoded_trigger out;
    out.kind = kind;
    out.place = std::move(place);
    out.when_ns = 5;
    out.expected = "ab12";
    out.actual = "cd34";
    out.text = "bad check value";
    return out;
}

struct rig
{
    explicit rig(std::vector<permission> granted, bool with_log = true)
        : log(std::make_shared<trigger_log>())
    {
        extension_context context;
        context.plugin_id = "com.example.harness";
        context.granted = std::move(granted);
        context.link.answer = [this](std::uint64_t re, api_message message)
        { answers.push_back(answered{re, std::move(message)}); };
        context.link.notify = [](const api_message&) {};
        context.link.request = [](const api_message&,
                                  const plugin_link::answer_handler&,
                                  std::chrono::milliseconds) {};
        handler = make_trigger_point(context, with_log ? log : nullptr,
                                     [this] { return now; });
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

    std::shared_ptr<trigger_log> log;
    std::vector<answered> answers{};
    std::chrono::steady_clock::time_point now{std::chrono::steady_clock::now()};
    std::unique_ptr<trigger_point> handler{};
};

} // namespace

TEST_CASE("trigger point: the triggers kept are listed after a number")
{
    rig rig({permission::ports_read, permission::traffic_tap});
    rig.log->add("com.example.decoding", 2,
                 trigger_at(decode_trigger_kind::check, "bus-1"), 100);
    rig.log->add("com.example.decoding", 2,
                 trigger_at(decode_trigger_kind::timeout, "bus-2"), 200);

    triggers_query_message query;
    const auto first = decode_as<triggers_result_message>(
        rig.ask(message_of(query, 4)).message);
    REQUIRE(first.has_value());
    REQUIRE_EQ(first->triggers.size(), std::size_t{2});
    REQUIRE_EQ(first->last, std::uint64_t{2});
    REQUIRE_EQ(first->triggers[0].from, std::string("com.example.decoding"));
    REQUIRE_EQ(first->triggers[0].trigger.instance, std::uint64_t{2});
    REQUIRE(first->triggers[0].trigger.kind == trigger_kind::check);
    REQUIRE_EQ(first->triggers[0].trigger.text, std::string("bad check value"));
    REQUIRE_EQ(first->triggers[0].received_ns, std::uint64_t{100});

    query.since = 1;
    query.kinds = {trigger_kind::timeout};
    const auto second = decode_as<triggers_result_message>(
        rig.ask(message_of(query, 5)).message);
    REQUIRE(second.has_value());
    REQUIRE_EQ(second->triggers.size(), std::size_t{1});
    REQUIRE_EQ(second->triggers[0].trigger.place, std::string("bus-2"));
    REQUIRE_EQ(rig.handler->counts().queries, std::uint64_t{2});
}

TEST_CASE("trigger point: without traffic.tap no check value or text is sent")
{
    rig rig({permission::ports_read});
    rig.log->add("p", 2, trigger_at(decode_trigger_kind::check, "bus-1"), 100);
    const auto reply = decode_as<triggers_result_message>(
        rig.ask(message_of(triggers_query_message{}, 4)).message);
    REQUIRE(reply.has_value());
    REQUIRE_EQ(reply->triggers.size(), std::size_t{1});
    REQUIRE(reply->triggers[0].trigger.text.empty());
    REQUIRE(reply->triggers[0].trigger.expected.empty());
    REQUIRE(reply->triggers[0].trigger.actual.empty());
    REQUIRE(reply->triggers[0].trigger.kind == trigger_kind::check);
}

TEST_CASE("trigger point: the counts name kinds and places")
{
    rig rig({permission::ports_read});
    rig.log->add("p", 2, trigger_at(decode_trigger_kind::check, "bus-1"), 1);
    rig.log->add("p", 2, trigger_at(decode_trigger_kind::check, "bus-1"), 2);
    rig.log->add("p", 2, trigger_at(decode_trigger_kind::timeout, "bus-2"), 3);
    const auto reply = decode_as<trigger_stats_result_message>(
        rig.ask(message_of(trigger_stats_message{}, 9)).message);
    REQUIRE(reply.has_value());
    REQUIRE_EQ(reply->total, std::uint64_t{3});
    REQUIRE_EQ(reply->kinds.size(), std::size_t{2});
    REQUIRE(reply->kinds[0].kind == trigger_kind::check);
    REQUIRE_EQ(reply->kinds[0].count, std::uint64_t{2});
    REQUIRE_EQ(reply->places[0].place, std::string("bus-1"));
    REQUIRE_EQ(rig.handler->counts().stats, std::uint64_t{1});
}

TEST_CASE("trigger point: the permission, the log and the rate are checked")
{
    {
        rig rig({permission::traffic_tap});
        REQUIRE(rig::is_error(rig.ask(message_of(triggers_query_message{}, 1)),
                              api_errc::not_granted));
        REQUIRE(rig::is_error(rig.ask(message_of(trigger_stats_message{}, 2)),
                              api_errc::not_granted));
        REQUIRE_EQ(rig.handler->counts().refused, std::uint64_t{2});
    }
    {
        rig rig({permission::ports_read}, false);
        REQUIRE(rig::is_error(rig.ask(message_of(triggers_query_message{}, 1)),
                              api_errc::unsupported));
    }
    {
        rig rig({permission::ports_read});
        for (std::uint64_t i = 1; i <= max_trigger_questions_per_second; ++i)
            REQUIRE(
                !rig::is_error(rig.ask(message_of(triggers_query_message{}, i)),
                               api_errc::busy));
        REQUIRE(rig::is_error(rig.ask(message_of(triggers_query_message{}, 99)),
                              api_errc::busy));
        rig.now += 1100ms;
        REQUIRE(
            !rig::is_error(rig.ask(message_of(triggers_query_message{}, 100)),
                           api_errc::busy));
    }
    {
        // Another handler's message is not taken.
        rig rig({permission::ports_read});
        REQUIRE(!rig.handler->take(
            message_of(decoder_stop_message{.instance = 1}, 1)));
    }
}

TEST_CASE("trigger point: a list that would not fit one message is cut")
{
    rig rig({permission::ports_read, permission::traffic_tap});
    decoded_trigger big =
        trigger_at(decode_trigger_kind::custom, std::string(128, 'p'));
    big.code = "x.y";
    big.sender = std::string(128, 's');
    big.expected = std::string(128, 'e');
    big.actual = std::string(128, 'a');
    big.text = std::string(200, 't');
    big.protocol = decode_protocol{std::string(128, 'i'), std::string(64, 'v')};
    big.frame = decode_trigger_frame{0, 8, 1, 2, std::string(64, 'm')};
    big.field = decode_trigger_field{std::string(64, 'f'), 0, 4};
    for (int i = 0; i < 40; ++i)
        rig.log->add(std::string(128, 'f'), 2, big, 1);
    triggers_query_message query;
    query.limit = max_trigger_rows;
    const auto reply = decode_as<triggers_result_message>(
        rig.ask(message_of(query, 4)).message);
    REQUIRE(reply.has_value());
    REQUIRE(!reply->triggers.empty());
    REQUIRE(reply->triggers.size() <= max_trigger_rows);
    REQUIRE(reply->more);
    REQUIRE_EQ(reply->last, std::uint64_t{40});
}
