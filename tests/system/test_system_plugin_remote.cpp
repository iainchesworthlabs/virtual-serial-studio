//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The extension points of the other computer of a seat: `remote.call`,
// `remote.result` and `remote.event` (`make_remote_point`), and the report of
// what an adapter listens on (`adapter.state`, `make_adapter_point`). A test
// makes a handler with a hand-made `extension_context`: the link records what
// is sent and the handler of each request, and the executor is an
// `io_context` that the test runs by hand. Nothing here starts a process.
// docs/plugin-api-reference.md, "The other computer", is the page.
//

#include <vss/plugin/api_adapter.hpp>
#include <vss/plugin/host/adapter_point.hpp>
#include <vss/plugin/host/extension.hpp>
#include <vss/plugin/host/remote_point.hpp>
#include <vss/plugin/protocol.hpp>

#include <boost/asio/io_context.hpp>
#include <boost/json.hpp>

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

using vss::plugin::api_errc;
using vss::plugin::api_message;
using vss::plugin::decode_message;
using vss::plugin::error_message;
using vss::plugin::make_error_code;
using vss::plugin::other_message;
using vss::plugin::host::adapter_report;
using vss::plugin::host::extension_context;
using vss::plugin::host::extension_handler;
using vss::plugin::host::make_adapter_point;
using vss::plugin::host::make_remote_point;
using vss::plugin::host::remote_ask;
using vss::plugin::host::remote_event_in;
using vss::plugin::host::remote_hooks;
using vss::plugin::host::remote_outcome;
using vss::plugin::host::remote_point_allowed;
using vss::plugin::host::remote_relay;
using namespace std::chrono_literals;

namespace
{

namespace json = boost::json;

/// What the handler asked of the plugin: the request and what to call when
/// the plugin answers.
struct asked
{
    api_message message;
    vss::plugin::host::plugin_link::answer_handler handler;
    std::chrono::milliseconds timeout{};
};

class rig
{
public:
    explicit rig(bool official = true,
                 std::string plugin_id = "com.virtualserialstudio.remote")
    {
        context.plugin_id = std::move(plugin_id);
        context.plugin_name = "Remote control";
        context.official = official;
        context.executor = io.get_executor();
        context.link.answer = [this](std::uint64_t re, api_message message)
        { answers.emplace_back(re, std::move(message)); };
        context.link.request =
            [this](api_message message,
                   vss::plugin::host::plugin_link::answer_handler handler,
                   std::chrono::milliseconds timeout)
        {
            requests.push_back(
                asked{std::move(message), std::move(handler), timeout});
        };
        context.adapter_reported = [this](adapter_report said)
        { reports.push_back(std::move(said)); };
    }

    /// The handlers go first: the point tells the program that it has gone
    /// when it is destroyed, and what that touches is below them.
    ~rig()
    {
        remote.reset();
        adapter.reset();
    }

    rig(const rig&) = delete;
    rig& operator=(const rig&) = delete;

    void make_remote()
    {
        remote_hooks hooks;
        hooks.attached = [this](std::shared_ptr<remote_relay> got)
        {
            ++attach_calls;
            relay = std::move(got);
        };
        hooks.event = [this](remote_event_in event)
        { events.push_back(std::move(event)); };
        remote = make_remote_point(context, std::move(hooks));
    }

    void pump()
    {
        io.poll();
        io.restart();
    }

    /// Asks through the relay, from the test's thread, and runs the strand.
    std::optional<remote_outcome> call(remote_ask ask)
    {
        std::optional<remote_outcome> out;
        relay->call(std::move(ask),
                    [&out](remote_outcome got) { out = std::move(got); });
        pump();
        return out;
    }

    /// The plugin answers the request `index` with `reply`.
    void answer(std::size_t index, const api_message& reply)
    {
        requests.at(index).handler({}, reply);
        pump();
    }

    boost::asio::io_context io;
    extension_context context;
    std::unique_ptr<extension_handler> remote;
    std::unique_ptr<extension_handler> adapter;
    std::shared_ptr<remote_relay> relay;
    int attach_calls = 0;
    std::vector<remote_event_in> events;
    std::vector<asked> requests;
    std::vector<std::pair<std::uint64_t, api_message>> answers;
    std::vector<adapter_report> reports;
};

api_message other(std::string_view op, std::uint64_t id,
                  std::string_view header, std::uint64_t re = 0)
{
    api_message message;
    message.op = std::string(op);
    message.id = id;
    message.re = re;
    message.body = other_message{std::string(header)};
    return message;
}

api_message result_of(std::uint64_t re, std::string_view result,
                      std::vector<std::uint8_t> blob = {})
{
    api_message message = other("remote.result", 0,
                                std::string(R"({"op":"remote.result","re":)") +
                                    std::to_string(re) + R"(,"result":)" +
                                    std::string(result) + "}",
                                re);
    message.blob = std::move(blob);
    return message;
}

std::string header_text(const api_message& message)
{
    return std::get<other_message>(message.body).header;
}

json::object header_of(const api_message& message)
{
    return json::parse(header_text(message)).as_object();
}

std::string value_of(const std::optional<remote_outcome>& out)
{
    if (!out)
        throw vss_test::failure("the call was not answered");
    return out->value;
}

remote_ask ask_for(std::string call, std::string args = "{}")
{
    remote_ask ask;
    ask.call = std::move(call);
    ask.args = std::move(args);
    return ask;
}

} // namespace

TEST_CASE("plugin remote: only the official Remote plugin is allowed")
{
    {
        rig fixture;
        REQUIRE(remote_point_allowed(fixture.context));
    }
    {
        rig fixture(false);
        REQUIRE(!remote_point_allowed(fixture.context));
    }
    {
        rig fixture(true, "com.example.remote");
        REQUIRE(!remote_point_allowed(fixture.context));
    }
}

TEST_CASE("plugin remote: the relay is handed out when the point is made and "
          "taken back when it goes")
{
    rig fixture;
    fixture.make_remote();
    REQUIRE_EQ(fixture.attach_calls, 1);
    REQUIRE(fixture.relay != nullptr);
    REQUIRE(!fixture.relay->ready());
    fixture.remote->plugin_ready();
    REQUIRE(fixture.relay->ready());
    const std::shared_ptr<remote_relay> kept = fixture.relay;
    fixture.remote.reset();
    // The point tells the program that it has gone, and a handle that the
    // program kept answers at once.
    REQUIRE_EQ(fixture.attach_calls, 2);
    REQUIRE(fixture.relay == nullptr);
    REQUIRE(!kept->ready());
    std::optional<remote_outcome> out;
    kept->call(ask_for("status"),
               [&out](remote_outcome got) { out = std::move(got); });
    fixture.pump();
    REQUIRE(out.has_value());
    REQUIRE(!out->answered);
    REQUIRE_EQ(out->value, std::string("plugin_unavailable"));
    REQUIRE(fixture.requests.empty());
}

TEST_CASE("plugin remote: a call before the plugin is ready, or after it "
          "went, is plugin_unavailable and sends nothing")
{
    rig fixture;
    fixture.make_remote();
    auto out = fixture.call(ask_for("status"));
    REQUIRE(out.has_value());
    REQUIRE(!out->answered);
    REQUIRE_EQ(out->category, std::string("vss.plugin.api"));
    REQUIRE_EQ(out->value, std::string("plugin_unavailable"));
    fixture.remote->plugin_ready();
    fixture.remote->plugin_gone();
    out = fixture.call(ask_for("status"));
    REQUIRE(out.has_value());
    REQUIRE_EQ(out->value, std::string("plugin_unavailable"));
    REQUIRE(fixture.requests.empty());
}

TEST_CASE("plugin remote: a call goes to the plugin as remote.call and the "
          "result comes back with its bytes")
{
    rig fixture;
    fixture.make_remote();
    fixture.remote->plugin_ready();

    remote_ask ask = ask_for("ports.send", R"({"port":"p_1"})");
    ask.data = {1, 2, 3};
    ask.timeout = 2500ms;
    std::optional<remote_outcome> out;
    fixture.relay->call(std::move(ask),
                        [&out](remote_outcome got) { out = std::move(got); });
    fixture.pump();
    REQUIRE_EQ(fixture.requests.size(), std::size_t{1});
    const asked& sent = fixture.requests.front();
    REQUIRE_EQ(sent.message.op, std::string("remote.call"));
    REQUIRE((sent.message.blob == std::vector<std::uint8_t>{1, 2, 3}));
    const json::object header = header_of(sent.message);
    REQUIRE_EQ(std::string(header.at("call").as_string()),
               std::string("ports.send"));
    REQUIRE_EQ(
        std::string(header.at("args").as_object().at("port").as_string()),
        std::string("p_1"));
    REQUIRE_EQ(header.at("timeout_ms").as_int64(), std::int64_t{2500});
    // The host waits a little longer than the plugin does.
    REQUIRE(sent.timeout > 2500ms);
    REQUIRE(!out.has_value());

    fixture.answer(0, result_of(1, R"({"reply":"done"})", {9, 8}));
    REQUIRE(out.has_value());
    REQUIRE(out->answered);
    REQUIRE_EQ(out->result, std::string(R"({"reply":"done"})"));
    REQUIRE((out->data == std::vector<std::uint8_t>{9, 8}));
}

TEST_CASE("plugin remote: an error answer passes its category, value and "
          "line, and a late or odd answer is a refusal")
{
    rig fixture;
    fixture.make_remote();
    fixture.remote->plugin_ready();

    std::optional<remote_outcome> out;
    fixture.relay->call(ask_for("status"),
                        [&out](remote_outcome got) { out = std::move(got); });
    fixture.pump();
    api_message reply;
    reply.op = "error";
    reply.re = 1;
    reply.body = error_message{"vss.remote", "forbidden", "not allowed"};
    fixture.answer(0, reply);
    REQUIRE(out.has_value());
    REQUIRE(!out->answered);
    REQUIRE_EQ(out->category, std::string("vss.remote"));
    REQUIRE_EQ(out->value, std::string("forbidden"));
    REQUIRE_EQ(out->message, std::string("not allowed"));

    // The plugin does not answer in time.
    out.reset();
    fixture.relay->call(ask_for("status"),
                        [&out](remote_outcome got) { out = std::move(got); });
    fixture.pump();
    fixture.requests.at(1).handler(make_error_code(api_errc::timeout), {});
    REQUIRE(out.has_value());
    REQUIRE_EQ(out->value, std::string("timeout"));

    // The plugin stops while the call waits.
    out.reset();
    fixture.relay->call(ask_for("status"),
                        [&out](remote_outcome got) { out = std::move(got); });
    fixture.pump();
    fixture.requests.at(2).handler(
        make_error_code(api_errc::plugin_unavailable), {});
    REQUIRE(out.has_value());
    REQUIRE_EQ(out->value, std::string("plugin_unavailable"));

    // An answer that is not a result, or whose result is not an object.
    out.reset();
    fixture.relay->call(ask_for("status"),
                        [&out](remote_outcome got) { out = std::move(got); });
    fixture.pump();
    fixture.answer(3, other("remote.event", 0, R"({"op":"remote.event"})", 4));
    REQUIRE(out.has_value());
    REQUIRE(!out->answered);
    REQUIRE_EQ(out->value, std::string("refused"));
    out.reset();
    fixture.relay->call(ask_for("status"),
                        [&out](remote_outcome got) { out = std::move(got); });
    fixture.pump();
    fixture.answer(4, result_of(5, "[1]"));
    REQUIRE(out.has_value());
    REQUIRE(!out->answered);
}

TEST_CASE("plugin remote: a call that is not valid is refused before the "
          "plugin sees it")
{
    rig fixture;
    fixture.make_remote();
    fixture.remote->plugin_ready();
    for (remote_ask ask :
         {ask_for(""), ask_for("Status"), ask_for("ports list"),
          ask_for("1status"), ask_for("hello"), ask_for(std::string(65, 'a')),
          ask_for("status", "[]"), ask_for("status", "not json"),
          ask_for("status", "5")})
    {
        const auto out = fixture.call(std::move(ask));
        REQUIRE(out.has_value());
        REQUIRE(!out->answered);
        REQUIRE_EQ(out->value, std::string("bad_request"));
    }
    remote_ask early = ask_for("status");
    early.timeout = 50ms;
    REQUIRE_EQ(value_of(fixture.call(std::move(early))),
               std::string("bad_request"));
    remote_ask late = ask_for("status");
    late.timeout = 121s;
    REQUIRE_EQ(value_of(fixture.call(std::move(late))),
               std::string("bad_request"));
    remote_ask big = ask_for("ports.send");
    big.data.assign(vss::plugin::host::max_remote_send + 1, 0);
    REQUIRE_EQ(value_of(fixture.call(std::move(big))),
               std::string("bad_request"));
    remote_ask limit = ask_for("ports.send");
    limit.data.assign(vss::plugin::host::max_remote_send, 0);
    std::optional<remote_outcome> out;
    fixture.relay->call(std::move(limit),
                        [&out](remote_outcome got) { out = std::move(got); });
    fixture.pump();
    REQUIRE_EQ(fixture.requests.size(), std::size_t{1});
    REQUIRE(!out.has_value());
}

TEST_CASE("plugin remote: at most 16 calls wait, and one that is answered "
          "frees its place")
{
    rig fixture;
    fixture.make_remote();
    fixture.remote->plugin_ready();
    std::vector<std::optional<remote_outcome>> outs(17);
    for (std::size_t index = 0; index < 17; ++index)
    {
        fixture.relay->call(ask_for("ports.list"),
                            [&outs, index](remote_outcome got)
                            { outs[index] = std::move(got); });
    }
    fixture.pump();
    REQUIRE_EQ(fixture.requests.size(), std::size_t{16});
    REQUIRE_EQ(value_of(outs[16]), std::string("busy"));
    fixture.answer(0, result_of(1, "{}"));
    REQUIRE(outs[0].has_value());
    const auto again = [&]
    {
        std::optional<remote_outcome> out;
        fixture.relay->call(ask_for("ports.list"), [&out](remote_outcome got)
                            { out = std::move(got); });
        fixture.pump();
        return out;
    }();
    REQUIRE(!again.has_value());
    REQUIRE_EQ(fixture.requests.size(), std::size_t{17});
}

TEST_CASE("plugin remote: events reach the program only while the plugin "
          "is ready and only when they are objects")
{
    rig fixture;
    fixture.make_remote();
    const api_message event =
        other("remote.event", 0,
              R"({"op":"remote.event","event":{"event":"batch"}})");
    // Not taken as another point's message, even before the plugin is ready.
    REQUIRE(fixture.remote->take(event));
    REQUIRE(fixture.events.empty());
    fixture.remote->plugin_ready();
    api_message with_bytes = event;
    with_bytes.blob = {7, 7};
    REQUIRE(fixture.remote->take(with_bytes));
    REQUIRE_EQ(fixture.events.size(), std::size_t{1});
    REQUIRE_EQ(fixture.events.front().event,
               std::string(R"({"event":"batch"})"));
    REQUIRE((fixture.events.front().data == std::vector<std::uint8_t>{7, 7}));

    REQUIRE(fixture.remote->take(
        other("remote.event", 0, R"({"op":"remote.event","event":[1]})")));
    REQUIRE(fixture.remote->take(
        other("remote.event", 0, R"({"op":"remote.event","event":"x"})")));
    REQUIRE(fixture.remote->take(
        other("remote.event", 0, R"({"op":"remote.event"})")));
    REQUIRE_EQ(fixture.events.size(), std::size_t{1});

    // A request that wants an answer is told it is not one.
    REQUIRE(fixture.remote->take(other(
        "remote.event", 9, R"({"op":"remote.event","id":9,"event":{}})")));
    REQUIRE_EQ(fixture.answers.size(), std::size_t{1});
    REQUIRE_EQ(fixture.answers.front().first, std::uint64_t{9});
    REQUIRE_EQ(fixture.events.size(), std::size_t{1});

    // What is not this point's is left for the next one.
    REQUIRE(!fixture.remote->take(
        other("secret.show", 3, R"({"op":"secret.show","id":3})")));
}

TEST_CASE("plugin adapter: the state a plugin reports is kept, and an address "
          "is only for a plugin that listens")
{
    rig fixture;
    fixture.adapter = make_adapter_point(fixture.context);

    vss::agent::frame frame;
    frame.header = R"({"op":"adapter.state","listening":true,)"
                   R"("address":"127.0.0.1:5000","protocol":"vss-control/1"})";
    auto good = decode_message(frame);
    REQUIRE(good.has_value());
    REQUIRE(fixture.adapter->take(good.value()));
    REQUIRE_EQ(fixture.reports.size(), std::size_t{1});
    REQUIRE(fixture.reports.front().listening);
    REQUIRE_EQ(fixture.reports.front().address, std::string("127.0.0.1:5000"));
    REQUIRE_EQ(fixture.reports.front().protocol, std::string("vss-control/1"));

    frame.header = R"({"op":"adapter.state","listening":false,)"
                   R"("protocol":"vss-control/1"})";
    auto stopped = decode_message(frame);
    REQUIRE(stopped.has_value());
    REQUIRE(fixture.adapter->take(stopped.value()));
    REQUIRE_EQ(fixture.reports.size(), std::size_t{2});
    REQUIRE(!fixture.reports.back().listening);
    REQUIRE(fixture.reports.back().address.empty());

    // Listening with no address, or an address too long, is not a report.
    frame.header = R"({"op":"adapter.state","listening":true,)"
                   R"("protocol":"vss-control/1"})";
    REQUIRE(fixture.adapter->take(decode_message(frame).value()));
    frame.header = std::string(R"({"op":"adapter.state","listening":true,)"
                               R"("protocol":"p","address":")") +
                   std::string(300, 'a') + R"("})";
    REQUIRE(fixture.adapter->take(decode_message(frame).value()));
    REQUIRE_EQ(fixture.reports.size(), std::size_t{2});
    REQUIRE(fixture.answers.empty());

    // A request is answered, a notification never is, and other messages are
    // left for the other points.
    frame.header = R"({"op":"adapter.state","id":5,"listening":false,)"
                   R"("protocol":"vss-control/1"})";
    REQUIRE(fixture.adapter->take(decode_message(frame).value()));
    REQUIRE_EQ(fixture.answers.size(), std::size_t{1});
    REQUIRE_EQ(fixture.answers.front().first, std::uint64_t{5});
    REQUIRE_EQ(fixture.reports.size(), std::size_t{2});
    REQUIRE(!fixture.adapter->take(
        other("secret.show", 3, R"({"op":"secret.show","id":3})")));
}
